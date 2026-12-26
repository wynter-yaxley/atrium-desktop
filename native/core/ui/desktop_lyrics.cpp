#include "ui/desktop_lyrics.h"

#include "clock.h"
#include "design_tokens.h"
#include "motion.h"
#include "shell/displays.h"

#include <algorithm>
#include <cmath>

namespace atrium {

namespace {

// Of the type size: the sung line's middle from the top (it leaves upwards), the room under the next line,
// the sides, and the window's width (Skyline's words drift over more of the display).
constexpr float kTop = 1.85f, kBottom = 0.35f, kSide = 0.7f, kWidth = 30, kSkylineWidth = 60;
constexpr float kLamp = 0.85f; // immersive: the lamp's room under the words
constexpr double kPauseMs = 4000, kLightMs = 900; // a pause it stays through; how long it takes to come in

} // namespace

DesktopLyrics::DesktopLyrics(HINSTANCE instance) : surface_(instance, L"Atrium Lyrics", false, 0, false, true), colors_(ArtworkColors({}))
{
    ink_.colors = colors_;
    surface_.SetGlassless(true);
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
}

void DesktopLyrics::Configure(const Options& options)
{
    if (options == options_)
        return;
    options_ = options;
    stage_.SetStyle(Style());
    if (!options_.on || !options_.immersive)
        light_ = {};
    surface_.SetClickThrough(options_.locked || options_.immersive);
    if (options_.on)
        SetTimer(surface_.Hwnd(), kWatchTimer, 1000, nullptr);
    else {
        KillTimer(surface_.Hwnd(), kWatchTimer);
        KillTimer(surface_.Hwnd(), kWakeTimer);
        playing_ = false;
        holdUntilMs_ = 0;
    }
    Update();
    surface_.Invalidate();
}

void DesktopLyrics::SetLyrics(std::shared_ptr<const Lyrics> lyrics)
{
    if (!lyrics) { // the words stay under the closing animation
        active_ = false;
        Update();
        return;
    }
    const bool changed = !active_ || lyrics != stage_.Current();
    active_ = true;
    if (changed)
        clock_.Reset();
    stage_.SetLyrics(std::move(lyrics));
    Update();
    surface_.Invalidate();
}

void DesktopLyrics::SetMedia(const MediaSnapshot& media, bool music)
{
    if (!options_.on)
        return;
    playing_ = music && media.state == MediaPlaybackState::Playing;
    clock_.Set(media.timeline);
    if (media.artworkVersion != artVersion_) {
        artVersion_ = media.artworkVersion;
        colors_ = ArtworkColors(media.artwork ? *media.artwork : IconImage{});
    }
    if (options_.immersive)
        Update();
    else
        surface_.Invalidate();
}

HMONITOR DesktopLyrics::Monitor() const
{
    if (options_.display.empty())
        return MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    return ResolveDisplay(ConnectedDisplays(), options_.display);
}

RECT DesktopLyrics::Room(HMONITOR monitor) const
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    return clearOfBars ? clearOfBars(monitor, mi.rcWork) : mi.rcWork;
}

float DesktopLyrics::Width(float room) const
{
    return std::min(Size() * (options_.skyline ? kSkylineWidth : kWidth), room * (options_.skyline ? 0.96f : 0.9f));
}

RECT DesktopLyrics::Place(HMONITOR monitor) const
{
    const RECT room = Room(monitor);
    const float scale = PopupScale(room), size = Size() * scale;
    const LONG w = std::lround(Width(float(room.right - room.left) / scale) * scale);
    const LONG h = LONG(std::lround(size * (kTop + kBottom) + LyricStage::Below(Style()) * scale));
    const LONG x = room.left + MulDiv(room.right - room.left - w, options_.x, 1000), y = room.top + MulDiv(room.bottom - room.top - h, options_.y, 1000);
    return {x, y, x + w, y + h};
}

void DesktopLyrics::Update()
{
    if (dragging_)
        return;
    const double now = ClockMs();
    if (playing_)
        holdUntilMs_ = now + kPauseMs;
    const bool wanted = options_.on && (options_.immersive ? now < holdUntilMs_ : active_);
    if (!wanted && !band_ && !surface_.Visible())
        return;
    const HMONITOR monitor = wanted ? Monitor() : nullptr;
    const bool clear = monitor && !FullScreenInFront(monitor), band = clear && options_.immersive;
    const bool dock = (band || band_) && dockAside && dockAside(band ? monitor : nullptr);
    pulse_.Listen(band);
    const bool wasBand = std::exchange(band_, band); // Show paints immediately, then PaintBand requests each frame
    if (band) {
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(monitor, &mi);
        RECT at = mi.rcMonitor;
        if (!dock) // the system's taskbar stays
            at.bottom = mi.rcWork.bottom;
        at.top = at.bottom - std::lround((Size() * (kTop + kLamp) + LyricStage::Below(Style())) * PopupScale(at));
        if (surface_.Visible() && (wasBand || lit_ > 0))
            surface_.Move(at, true);
        else
            surface_.Show(at, false, POINT{(at.left + at.right) / 2, at.bottom}, false);
        return;
    }
    if (wasBand)
        surface_.Invalidate(); // the light goes out first
    if (!clear) {
        const bool fading = options_.on && options_.immersive && !wanted && lit_ > 0;
        if (!fading)
            surface_.Hide();
        return;
    }
    lit_ = 0;
    const RECT at = Place(monitor);
    if (surface_.Visible())
        surface_.Move(at);
    else
        surface_.Show(at, false, POINT{(at.left + at.right) / 2, (at.top + at.bottom) / 2});
}

void DesktopLyrics::Paint(Canvas& c)
{
    const float w = float(surface_.Rect().right - surface_.Rect().left) / c.scale, h = float(surface_.Rect().bottom - surface_.Rect().top) / c.scale;
    const double dt = paintedMs_ > 0 ? std::min(c.now - paintedMs_, 64.0) : 0;
    paintedMs_ = c.now;
    bool moving = false;
    for (size_t i = 0; i < colors_.size(); ++i) // another cover: its colours come in
        for (const auto part : {&D2D1_COLOR_F::r, &D2D1_COLOR_F::g, &D2D1_COLOR_F::b, &D2D1_COLOR_F::a}) {
            float& shown = ink_.colors[i].*part;
            const float to = colors_[i].*part;
            shown = std::fabs(to - shown) < 0.004f ? to : motion::Approach(shown, to, dt, 3);
            moving |= shown != to;
        }
    const float plate = !options_.locked && (hover_ || dragging_) ? 1.f : 0.f;
    plate_ = std::fabs(plate - plate_) < 0.01f ? plate : motion::Approach(plate_, plate, dt, plate > 0 ? motion::kHoverIn : motion::kHoverOut);
    moving |= plate_ != plate;
    if (options_.immersive) {
        PaintBand(c, w, h, dt);
        return;
    }
    if (!options_.locked) // never quite clear: the window takes the pointer where it draws
        c.Fill(D2D1::RectF(0, 0, w, h), design::kRadiusL, D2D1::ColorF(0, 0, 0, 0.004f + 0.32f * plate_));

    const float side = Size() * kSide;
    const double next = stage_.Paint(c, side, w - side, Size() * kTop, clock_.PositionMs(c.now), clock_.Playing(), ink_);
    if (moving || next == 0)
        c.Continue();
    else if (next > 0)
        SetTimer(surface_.Hwnd(), kWakeTimer, UINT(std::min(next, 60000.0)), nullptr);
}

void DesktopLyrics::PaintBand(Canvas& c, float w, float h, double dt)
{
    const auto toward = [&](float& value, bool on) { value = std::clamp(value + float(dt / kLightMs) * (on ? 1.f : -1.6f), 0.f, 1.f); };
    toward(lit_, band_);
    toward(words_, band_ && active_);
    light_.Paint(c, {w, h}, ink_.colors, pulse_.Now(), c.now, motion::EaseOut(lit_));
    if (words_ > 0) {
        if (words_ < 1)
            c.D2D()->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), words_),
                               nullptr);
        LyricInk ink = ink_;
        ink.shadow = 0.75f; // the veil is a light one
        const float width = Width(w), left = (w - width) / 2 + Size() * kSide;
        stage_.Paint(c, left, w - left, Size() * kTop, clock_.PositionMs(c.now), clock_.Playing(), ink);
        if (words_ < 1)
            c.D2D()->PopLayer();
    }
    if (band_ || lit_ > 0)
        c.Continue();
    else
        SetTimer(surface_.Hwnd(), kGoneTimer, USER_TIMER_MINIMUM, nullptr);
}

bool DesktopLyrics::Message(UINT m, WPARAM w, LPARAM, LRESULT& result)
{
    const HWND hwnd = surface_.Hwnd();
    POINT p{};
    GetCursorPos(&p);
    const RECT at = surface_.Rect();
    switch (m) {
    case WM_TIMER:
        if (w == kWakeTimer) {
            KillTimer(hwnd, kWakeTimer);
            surface_.Invalidate();
        } else if (w == kWatchTimer) {
            Update();
        } else if (w == kGoneTimer) {
            KillTimer(hwnd, kGoneTimer);
            if (options_.immersive && !band_)
                surface_.Hide(false);
        } else {
            return false;
        }
        break;
    case WM_LBUTTONDOWN:
        grab_ = {p.x - at.left, p.y - at.top};
        dragging_ = true;
        SetCapture(hwnd);
        break;
    case WM_MOUSEMOVE:
        if (!hover_) {
            hover_ = true;
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&track);
            surface_.Invalidate();
        }
        if (dragging_) {
            const LONG x = p.x - grab_.x, y = p.y - grab_.y;
            surface_.Move({x, y, x + at.right - at.left, y + at.bottom - at.top});
        }
        break;
    case WM_MOUSELEAVE:
        hover_ = false;
        surface_.Invalidate();
        break;
    case WM_LBUTTONUP: ReleaseCapture(); break;
    case WM_CAPTURECHANGED: {
        if (!dragging_)
            return false;
        dragging_ = false;
        const HMONITOR monitor = MonitorFromRect(&at, MONITOR_DEFAULTTONEAREST);
        const RECT room = Room(monitor);
        const auto share = [](LONG from, LONG free) { return free > 0 ? int(std::clamp(MulDiv(from, 1000, free), 0, 1000)) : 500; };
        options_.x = share(at.left - room.left, room.right - room.left - (at.right - at.left));
        options_.y = share(at.top - room.top, room.bottom - room.top - (at.bottom - at.top));
        for (const DisplayInfo& d : ConnectedDisplays())
            if (d.monitor == monitor)
                options_.display = d.id;
        Update();
        if (onMoved)
            onMoved(options_.x, options_.y, options_.display);
        break;
    }
    default: return false;
    }
    result = 0;
    return true;
}

} // namespace atrium
