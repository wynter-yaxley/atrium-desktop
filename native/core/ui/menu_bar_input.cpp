#include "ui/menu_bar.h"

#include "clock.h"
#include "motion.h"
#include "shell/tray_model.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <utility>

namespace atrium {

MenuBarDragOverlay::MenuBarDragOverlay(HINSTANCE instance) : surface_(instance, L"Atrium MenuBar Drag", false, 0, false, true)
{
    surface_.SetGlassless(true);
    surface_.SetRadius(0);
    surface_.paint = [this](Canvas& c) {
        constexpr float kSide = 38, kIcon = 22;
        const bool light = MenuBarSystemUsesLight();
        c.halo = false;
        const D2D1_RECT_F bounds = D2D1::RectF(0, 0, kSide, kSide);
        c.Fill(bounds, 9, light ? D2D1::ColorF(0xF8F8F8, 0.94f) : D2D1::ColorF(0x282828, 0.94f));
        c.Stroke(bounds, 9, light ? D2D1::ColorF(0x000000, 0.16f) : D2D1::ColorF(0xFFFFFF, 0.22f), 1);
        const D2D1_RECT_F at = D2D1::RectF((kSide - kIcon) / 2, (kSide - kIcon) / 2, (kSide + kIcon) / 2, (kSide + kIcon) / 2);
        const float dark = light ? 1.f : 0.f;
        const float useInked = !inked_ ? 0.f : inkedOnLight_ ? dark : 1 - dark;
        if (image_ && useInked < 0.999f)
            c.Image(L"menubar-drag|normal", *image_, at, 1 - useInked);
        if (inked_ && useInked > 0.001f)
            c.Image(L"menubar-drag|inked", *inked_, at, useInked);
    };
    surface_.message = [this](UINT m, WPARAM w, LPARAM, LRESULT& result) {
        if (m != WM_TIMER || w != kDropTimer)
            return false;
        result = 0;
        if (!dropping_)
            return true;
        const float t = float(std::clamp((ClockMs() - dropStarted_) / kDropMs, 0.0, 1.0));
        const float k = motion::EaseOut(t);
        Place(POINT{LONG(std::lround(dropFrom_.x + (dropTo_.x - dropFrom_.x) * k)), LONG(std::lround(dropFrom_.y + (dropTo_.y - dropFrom_.y) * k))});
        if (t >= 1) {
            KillTimer(surface_.Hwnd(), kDropTimer);
            dropping_ = false;
            surface_.Hide(false);
        }
        return true;
    };
}

void MenuBarDragOverlay::Place(POINT center)
{
    center_ = center;
    const float scale = PopupScale(RECT{center.x, center.y, center.x + 1, center.y + 1});
    const int size = std::max(1, int(std::lround(38 * scale)));
    const RECT rect{center.x - size / 2, center.y - size / 2, center.x - size / 2 + size, center.y - size / 2 + size};
    if (surface_.Visible())
        surface_.Move(rect);
    else
        surface_.Show(rect, false, center, false);
}

void MenuBarDragOverlay::Show(const TrayIcon& icon, POINT center)
{
    KillTimer(surface_.Hwnd(), kDropTimer);
    dropping_ = false;
    image_ = icon.image;
    inked_ = icon.inked;
    inkedOnLight_ = icon.inkedOnLight;
    surface_.ForgetImage(L"menubar-drag|normal");
    surface_.ForgetImage(L"menubar-drag|inked");
    Place(center);
    surface_.Invalidate();
}

void MenuBarDragOverlay::Move(POINT center)
{
    if (dropping_)
        return;
    Place(center);
}

void MenuBarDragOverlay::Drop(POINT center)
{
    if (!surface_.Visible())
        return;
    if (!MenuBarAnimationsEnabled()) {
        Place(center);
        surface_.Hide(false);
        return;
    }
    dropFrom_ = center_;
    dropTo_ = center;
    dropStarted_ = ClockMs();
    dropping_ = true;
    SetTimer(surface_.Hwnd(), kDropTimer, 16, nullptr);
}

void MenuBarDragOverlay::Cancel()
{
    KillTimer(surface_.Hwnd(), kDropTimer);
    dropping_ = false;
    surface_.Hide(false);
}

void MenuBar::ResetAppDropPreview()
{
    dropPreview_ = false;
    dropSourceSlot_.reset();
    dropSourceApp_.reset();
    dropCenters_.clear();
    dropApps_.clear();
    dropInsert_ = 0;
}

void MenuBar::BeginAppDropPreview(std::optional<size_t> sourceSlot)
{
    dropDirty_ = false;
    dropSourceSlot_ = sourceSlot;
    if (sourceSlot && *sourceSlot < appSlots_.size())
        dropSourceApp_ = appSlots_[*sourceSlot].appIndex;
    dropCenters_.clear();
    dropApps_.clear();
    for (size_t slot = 0; slot < appSlots_.size(); ++slot) {
        if (sourceSlot && slot == *sourceSlot)
            continue;
        const std::wstring key = L"#app:" + std::to_wstring(slot);
        const auto item = std::ranges::find_if(items_, [&](const Item& it) { return it.key == key; });
        if (item == items_.end())
            continue;
        dropCenters_.push_back((item->left + item->right) * 0.5f);
        dropApps_.push_back(appSlots_[slot].appIndex);
    }
    dropInsert_ = sourceSlot ? std::min(*sourceSlot, dropCenters_.size()) : 0;
    dropPreview_ = true;
}

std::optional<MenuBarDropTarget> MenuBar::TrackAppDropAt(POINT screen, bool external)
{
    RECT bounds = rect_;
    const bool inside = on_ && shown_ && PtInRect(&bounds, screen);
    if (!inside) {
        if (external && dropPreview_ && !appDragging_)
            CancelAppDrop();
        return std::nullopt;
    }
    if (external && appDragging_)
        return std::nullopt;
    const bool began = !dropPreview_;
    if (began)
        BeginAppDropPreview(external ? std::nullopt : std::optional<size_t>(draggedSlot_));
    const float x = (screen.x - rect_.left) / scale_;
    const size_t insert = MenuBarInsertSlot(dropCenters_, x);
    if (began || insert != dropInsert_) {
        dropInsert_ = insert;
        Layout();
        surface_.Invalidate();
    }
    const auto hole = std::ranges::find_if(items_, [](const Item& it) { return it.key == L"#app-hole"; });
    if (hole == items_.end())
        return std::nullopt;
    return MenuBarDropTarget{
        MenuBarAppDropIndex(dropApps_, dropInsert_, apps_.size(), dropSourceApp_),
        POINT{rect_.left + LONG(std::lround((hole->left + hole->right) * 0.5f * scale_)), rect_.top + LONG(std::lround(kHeight * 0.5f * scale_))}};
}

std::optional<MenuBarDropTarget> MenuBar::TrackAppDrop(POINT screen) { return TrackAppDropAt(screen, true); }

std::optional<MenuBarDropTarget> MenuBar::TakeAppDrop(POINT screen)
{
    auto target = TrackAppDropAt(screen, !appDragging_);
    if (target) {
        dropDirty_ = true;
        ResetAppDropPreview();
    }
    return target;
}

void MenuBar::CancelAppDrop()
{
    const bool redraw = dropPreview_ || dropDirty_;
    ResetAppDropPreview();
    dropDirty_ = false;
    if (on_ && redraw) {
        dropDirty_ = true;
        Layout();
        dropDirty_ = false;
        surface_.Invalidate();
    }
}

void MenuBar::CancelAppDragging()
{
    appDragArmed_ = appDragging_ = false;
    pressed_ = -1;
    SharedMenuBarDragOverlay().Cancel();
    CancelAppDrop();
    if (surface_.Hwnd() && GetCapture() == surface_.Hwnd())
        ReleaseCapture();
    surface_.Invalidate();
}

bool MenuBar::StartKeptAppDrag(POINT screen)
{
    if (pressed_ < 0 || size_t(pressed_) >= items_.size() || !items_[size_t(pressed_)].key.starts_with(L"#app:"))
        return false;
    draggedSlot_ = std::stoul(items_[size_t(pressed_)].key.substr(5));
    if (draggedSlot_ >= appSlots_.size())
        return false;
    TrayIcon shown;
    if (const auto tray = TrayForSlot(draggedSlot_))
        shown = *tray;
    else
        shown.image = DragImageForSlot(draggedSlot_);
    draggedApp_ = appSlots_[draggedSlot_].appIndex;
    appDragging_ = true;
    appDragArmed_ = false;
    pressed_ = hover_ = -1;
    HideHoverTip();
    SharedMenuBarDragOverlay().Show(shown, screen);
    TrackAppDropAt(screen, false);
    return true;
}

bool MenuBar::OnMenuMouseMove(WPARAM w, POINT pt)
{
    if ((appDragArmed_ || appDragging_) && (w & MK_LBUTTON) == 0) {
        CancelAppDragging();
        return true;
    }
    const POINT screen = surface_.ContentToScreen(pt);
    if (appDragArmed_ && !appDragging_ &&
        (std::abs(pt.x - appDragStart_.x) > GetSystemMetrics(SM_CXDRAG) || std::abs(pt.y - appDragStart_.y) > GetSystemMetrics(SM_CYDRAG)))
        if (StartKeptAppDrag(screen))
            return true;
    if (appDragging_) {
        SharedMenuBarDragOverlay().Move(screen);
        TrackAppDropAt(screen, false);
        return true;
    }
    if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
    }
    const int key = MediaKeyAt(std::exchange(pointerX_, float(pt.x) / scale_));
    if (key != MediaKeyAt(pointerX_))
        surface_.Invalidate();
    if (const int i = ItemAt(pt); i != hover_) {
        hover_ = i;
        surface_.Invalidate();
        ArmHoverTip();
        if (onTrayHover) {
            if (i >= 0 && items_[size_t(i)].key.starts_with(L"#app:")) {
                const size_t slot = std::stoul(items_[size_t(i)].key.substr(5));
                if (const auto tray = TrayForSlot(slot))
                    onTrayHover(tray.get(), EntryRect(items_[size_t(i)].key));
                else
                    onTrayHover(nullptr, {});
            } else {
                onTrayHover(nullptr, {});
            }
        }
    }
    return true;
}

bool MenuBar::OnMenuMouseLeave()
{
    tracking_ = false;
    HideHoverTip();
    if (onTrayHover)
        onTrayHover(nullptr, {});
    if (appDragging_)
        return true;
    if (pressed_ >= 0 || hover_ >= 0)
        pressed_ = hover_ = -1, surface_.Invalidate();
    return true;
}

bool MenuBar::OnMenuLeftDown(POINT pt)
{
    HideHoverTip();
    const int i = ItemAt(pt);
    if (i >= 0) {
        pressed_ = i;
        mediaKeyDown_ = MediaKeyAt(float(pt.x) / scale_);
        appDragStart_ = pt;
        appDragArmed_ = items_[size_t(i)].key.starts_with(L"#app:");
        SetCapture(surface_.Hwnd());
        surface_.Invalidate();
    }
    return true;
}

bool MenuBar::OnMenuLeftUp(POINT pt)
{
    if (appDragging_) {
        auto target = TakeAppDrop(surface_.ContentToScreen(pt));
        const size_t from = draggedApp_;
        appDragging_ = appDragArmed_ = false;
        pressed_ = -1;
        if (GetCapture() == surface_.Hwnd())
            ReleaseCapture();
        if (!target) {
            SharedMenuBarDragOverlay().Cancel();
            CancelAppDrop();
            return true;
        }
        const bool saved = from == target->appIndex || (onAppReorder && onAppReorder(from, target->appIndex));
        if (saved) {
            SharedMenuBarDragOverlay().Drop(target->center);
            if (dropDirty_) {
                dropDirty_ = false;
                Layout();
            }
            surface_.Invalidate();
        } else {
            SharedMenuBarDragOverlay().Cancel();
            CancelAppDrop();
        }
        return true;
    }
    const int i = ItemAt(pt);
    const bool same = i >= 0 && i == pressed_;
    pressed_ = -1;
    appDragArmed_ = false;
    if (GetCapture() == surface_.Hwnd())
        ReleaseCapture();
    surface_.Invalidate();
    pressX_ = float(pt.x) / scale_;
    if (same)
        Press(i);
    return true;
}

bool MenuBar::OnMenuRightUp(POINT pt)
{
    const int i = ItemAt(pt);
    if (i >= 0 && items_[size_t(i)].key.starts_with(L"#app:"))
        if (const auto tray = TrayForSlot(std::stoul(items_[size_t(i)].key.substr(5))); tray && onTrayClick)
            onTrayClick(*tray, EntryRect(items_[size_t(i)].key), true);
    return true;
}

bool MenuBar::MouseMessage(UINT m, WPARAM w, POINT pt)
{
    if (slide_.retracting)
        return false;
    switch (m) {
    case WM_MOUSEMOVE: return OnMenuMouseMove(w, pt);
    case WM_MOUSELEAVE: return OnMenuMouseLeave();
    case WM_LBUTTONDOWN: return OnMenuLeftDown(pt);
    case WM_LBUTTONUP: return OnMenuLeftUp(pt);
    case WM_RBUTTONDOWN: HideHoverTip(); return true;
    case WM_RBUTTONUP: return OnMenuRightUp(pt); // a kept app's tray icon: its own menu, as in the tray
    default: return false;
    }
}

} // namespace atrium
