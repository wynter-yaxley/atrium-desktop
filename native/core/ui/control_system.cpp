// The menu bar's system and battery pages, pages of the control centre. System: the processor, the
// graphics or the memory, its last minute, and the apps that take the most of it (a press goes to the
// app's window). Battery: its level and what is left, energy saver,
// and its health.
#include "ui/control_center.h"
#include "design_tokens.h"

#include "clock.h"
#include "localization.h"
#include "motion.h"
#include "shell/shell_launch.h"
#include "ui/control_layout.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace atrium {

namespace {

using control::kPad;
using control::kRowH;
using control::kW;

constexpr float kIconPx = 24, kShareW = 64, kShareGap = 64; // an app's bar, and the value's room after it
constexpr float kPickRate = 16, kCountRate = 8, kRowRate = 10; // per second
constexpr int kPoints = 60;

std::wstring Gigabytes(uint64_t bytes)
{
    wchar_t s[32];
    swprintf_s(s, L"%.1f GB", double(bytes) / (1024.0 * 1024 * 1024));
    return s;
}

std::wstring MemoryText(uint64_t bytes) { return bytes >= 1024ull * 1024 * 1024 ? Gigabytes(bytes) : std::to_wstring(bytes / (1024 * 1024)) + L" MB"; }

std::wstring Share(double percent)
{
    wchar_t s[16];
    swprintf_s(s, percent < 9.95 ? L"%.1f%%" : L"%.0f%%", percent);
    return s;
}

std::wstring Duration(int minutes) { return minutes >= 60 ? TrFormat(L"%d h %d min", minutes / 60, minutes % 60) : TrFormat(L"%d min", minutes); }

} // namespace

// ---- system ------------------------------------------------------------------------------------

void ControlCenter::AddSystemSample(int cpu, int gpu, int ram)
{
    system_.push_back({cpu, gpu, ram});
    sampleMs_ = ClockMs();
    if (system_.size() > size_t(kPoints) + 1)
        system_.pop_front();
    if (surface_.Visible() && page_ == Page::System)
        surface_.Invalidate();
}

void ControlCenter::OnAppUsage()
{
    usage_ = usageReader_->Latest();
    usageWindows_.clear();
    const auto windows = appWindows();
    for (const AppUsage& app : usage_.apps)
        for (DWORD pid : app.pids)
            if (const auto it = windows.find(pid); it != windows.end()) {
                usageWindows_.emplace(app.key, it->second);
                break;
            }
    if (surface_.Visible() && page_ == Page::System)
        surface_.Invalidate();
}

float ControlCenter::SystemHeight() const
{
    return kSysPickH + kSysNowH + kSysGraphH + kSection + float(AppUsageReader::kTop) * kSysRowH + kFooter + design::kSpaceS;
}

void ControlCenter::StepSystem(Canvas& c)
{
    const bool opened = systemMs_ == 0;
    systemDt_ = std::min(c.now - systemMs_, 1000.0 / 30);
    systemMs_ = c.now;
    auto approach = [&](float& v, float target, float rate, float eps) {
        v = opened ? target : motion::Approach(v, target, systemDt_, rate);
        if (std::fabs(target - v) < eps)
            v = target;
        else
            c.Continue();
    };
    for (size_t m = 0; m < 3; ++m) {
        approach(metricMix_[m], size_t(metric_) == m ? 1.f : 0.f, kPickRate, 0.002f);
        approach(metricNow_[m], system_.empty() ? 0.f : float(std::clamp(system_.back()[m], 0, 100)), kCountRate, 0.1f);
    }
}

void ControlCenter::PaintSystem(Canvas& c, const Theme& t, D2D1_RECT_F card)
{
    if (metric_ == SystemMetric::Gpu && !system_.empty() && system_.back()[size_t(SystemMetric::Gpu)] < 0)
        metric_ = SystemMetric::Cpu;
    StepSystem(c);
    const int pct = system_.empty() ? 0 : system_.back()[size_t(metric_)];
    const D2D1_COLOR_F tint = kit::Mix(kit::Mix(t.accent, kit::Argb(design::kColorOrange), states_.Toggle(c, L"system#warm", pct >= 70)), kit::Red(t),
                                       states_.Toggle(c, L"system#hot", pct >= 90));
    float y = card.top;
    PaintSystemPick(c, t, y);
    y += kSysPickH;
    PaintSystemNow(c, t, y);
    y += kSysNowH;
    PaintSystemGraph(c, y, tint);
    y += kSysGraphH;
    PaintSystemApps(c, t, y, tint);
    y += kSection + float(AppUsageReader::kTop) * kSysRowH;
    c.Line(kPad + 4, y + 2, kW - kPad - 4, y + 2, t.divider);
    Link(c, t, L"taskmanager", Tr(L"Open Task Manager"), kPad - 4, kW - kPad + 4, y, 0);
}

// The segmented control (CONTROLS.md) over the values there are.
void ControlCenter::PaintSystemPick(Canvas& c, const Theme& t, float y)
{
    const wchar_t* names[] = {L"CPU", L"GPU", Tr(L"Memory")};
    std::vector<size_t> metrics{0, 1, 2};
    if (system_.empty() || system_.back()[1] < 0)
        metrics.erase(metrics.begin() + 1);
    const D2D1_RECT_F track = D2D1::RectF(kPad, y + kPad, kW - kPad, y + kPad + design::kControlSegmentHeight);
    const float inset = (design::kControlSegmentHeight - design::kControlSegmentThumb) / 2;
    const float segment = (track.right - track.left - 2 * inset) / float(metrics.size());
    c.Fill(track, design::kControlSegmentHeight / 2, t.card);
    float at = 0;
    for (size_t i = 0; i < metrics.size(); ++i)
        at += metricMix_[metrics[i]] * float(i);
    const float left = track.left + inset + at * segment;
    const D2D1_RECT_F thumb = D2D1::RectF(left, track.top + inset, left + segment, track.bottom - inset);
    c.Fill(thumb, design::kControlSegmentThumb / 2, kit::PairColor(design::kSurfaceSegmentSelected, t.light));
    c.Stroke(thumb, design::kControlSegmentThumb / 2, t.accent, 1);
    c.BeginInkArea(track);
    for (size_t i = 0; i < metrics.size(); ++i) {
        const size_t m = metrics[i];
        const std::wstring id = L"metric:" + std::to_wstring(m);
        const D2D1_RECT_F r = D2D1::RectF(track.left + inset + float(i) * segment, track.top, track.left + inset + float(i + 1) * segment, track.bottom);
        const kit::State s = states_.Of(c, id, hover_ == id, pressed_ == id);
        const float chosen = metricMix_[m];
        if (chosen < 1)
            c.Text(names[m], r, design::kTypeBody, kit::Alpha(kit::Mix(t.subtext, t.text, s.hover), 1 - chosen), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        if (chosen > 0) { // on the thumb's own white or grey, whatever the glass around it shows
            const bool halo = std::exchange(c.halo, false);
            c.Text(names[m], r, design::kTypeBody, kit::Alpha(kit::PairColor(design::kColorSolid, !t.light), chosen), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
            c.halo = halo;
        }
        hits_.push_back({r, id});
    }
    c.EndInkArea();
}

void ControlCenter::PaintSystemNow(Canvas& c, const Theme& t, float y)
{
    const float left = kPad + 4, right = kW - kPad - 4;
    float now = 0;
    for (size_t m = 0; m < 3; ++m)
        now += metricMix_[m] * metricNow_[m];
    const std::wstring number = std::to_wstring(std::lround(now));
    const float unit = left + c.TextWidth(number, design::kTypeDisplay, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 3;
    c.BeginInkArea(D2D1::RectF(left, y, unit + design::kTypeTitle, y + design::kTypeDisplayLine));
    c.Text(number, D2D1::RectF(left, y, right, y + design::kTypeDisplayLine), design::kTypeDisplay, t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    c.Text(L"%", D2D1::RectF(unit, y + 10, right, y + 10 + design::kTypeTitleLine), design::kTypeTitle, t.subtext, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    c.EndInkArea();

    std::array<std::wstring, 3> about{processor_, usage_.graphics, L""};
    if (MEMORYSTATUSEX ms{sizeof(ms)}; GlobalMemoryStatusEx(&ms))
        about[2] = TrFormat(L"%s used of %s", Gigabytes(ms.ullTotalPhys - ms.ullAvailPhys).c_str(), Gigabytes(ms.ullTotalPhys).c_str());
    for (size_t m = 0; m < 3; ++m)
        if (const float shown = 2 * metricMix_[m] - 1; shown > 0) // one leaves before the next comes
            c.Text(about[m], D2D1::RectF(left, y + design::kTypeDisplayLine + 2, right, y + design::kTypeDisplayLine + 20), design::kTypeFootnote,
                   kit::Alpha(t.subtext, shown));
}

// The last minute from edge to edge. The line of one value turns into another's.
void ControlCenter::PaintSystemGraph(Canvas& c, float y, D2D1_COLOR_F tint)
{
    const D2D1_RECT_F plot = D2D1::RectF(0, y + 8, kW - kPad - 4, y + kSysGraphH - 4);
    const float half = (plot.top + plot.bottom) / 2;
    c.Line(kPad + 4, half, plot.right, half, kit::Alpha(c.theme.divider, 0.5f));
    std::vector<float> levels;
    for (const auto& sample : system_) {
        float level = 0;
        for (size_t m = 0; m < 3; ++m)
            level += metricMix_[m] * float(std::clamp(sample[m], 0, 100)) / 100;
        levels.push_back(level);
    }
    kit::Trend(c, plot, levels, kPoints, kit::TrendArrived(c, sampleMs_), tint);
}

void ControlCenter::PaintSystemApps(Canvas& c, const Theme& t, float y, D2D1_COLOR_F tint)
{
    kit::SectionHeader(c, t, D2D1::RectF(kPad + 4, y + 8, kW - kPad, y + kSection), Tr(L"Using the most"));
    y += kSection;
    if (!usage_.read) {
        kit::ActivityLabel(c, t, D2D1::RectF(0, y, kW, y + kSysRowH), Tr(L"Reading…"), pageMs_);
        return;
    }
    auto value = [&](const AppUsage& a) { return metric_ == SystemMetric::Cpu ? a.cpu : metric_ == SystemMetric::Gpu ? a.gpu : double(a.memory); };
    std::vector<const AppUsage*> apps;
    for (const AppUsage& a : usage_.apps)
        if (value(a) >= 0.05)
            apps.push_back(&a);
    std::ranges::sort(apps, std::greater{}, [&](const AppUsage* a) { return value(*a); });
    apps.resize(std::min(apps.size(), AppUsageReader::kTop));
    std::erase_if(usageRows_, [&](const auto& row) { return std::ranges::none_of(apps, [&](const AppUsage* a) { return a->key == row.first; }); });
    if (apps.empty())
        kit::EmptyState(c, t, D2D1::RectF(0, y, kW, y + float(AppUsageReader::kTop) * kSysRowH), {std::nullopt, Tr(L"No app is using it now")});
    for (size_t i = 0; i < apps.size(); ++i) {
        const AppUsage* a = apps[i];
        const auto [it, fresh] = usageRows_.try_emplace(a->key, UsageRow{float(i)});
        UsageRow& moving = it->second;
        const float share = float(value(*a) / value(*apps.front()));
        if (fresh)
            c.Continue();
        else
            for (auto [v, target] : {std::pair{&moving.place, float(i)}, std::pair{&moving.share, share}, std::pair{&moving.shown, 1.f}}) {
                *v = motion::Approach(*v, target, systemDt_, kRowRate);
                if (std::fabs(target - *v) < 0.003f)
                    *v = target;
                else
                    c.Continue();
            }
        const float rowY = y + moving.place * kSysRowH;
        const D2D1_RECT_F row = D2D1::RectF(kPad - 4, rowY + 2, kW - kPad + 4, rowY + kSysRowH - 2);
        const std::wstring id = L"use:" + a->key;
        const bool opens = usageWindows_.contains(a->key);
        c.BeginGroup(moving.shown, 1, kW / 2, rowY);
        const kit::RowParts parts = kit::Row(c, t, row, (row.bottom - row.top) / 2, {}, opens ? states_.Of(c, id, hover_ == id, pressed_ == id) : kit::State{});
        const float cx = (parts.lead.left + parts.lead.right) / 2, cy = (row.top + row.bottom) / 2;
        const D2D1_RECT_F icon = D2D1::RectF(cx - kIconPx / 2, cy - kIconPx / 2, cx + kIconPx / 2, cy + kIconPx / 2);
        if (a->icon.Empty())
            c.Icon(Icon::AppWindow, icon, kIconSm, t.text);
        else
            c.Image(L"use:" + std::to_wstring(audioIconGen_) + a->key + L"|" + std::to_wstring(a->icon.width), a->icon, icon, 1);
        const float barRight = parts.trailRight - kShareGap, barLeft = barRight - kShareW;
        c.Text(a->name, D2D1::RectF(parts.lead.right + design::kSpaceS, row.top, barLeft - design::kSpaceM, row.bottom), design::kTypeBody, t.text);
        c.Fill(D2D1::RectF(barLeft, cy - 2, barRight, cy + 2), 2, t.track);
        c.Fill(D2D1::RectF(barLeft, cy - 2, barLeft + std::max(4.f, kShareW * moving.share), cy + 2), 2, tint);
        c.Text(metric_ == SystemMetric::Memory ? MemoryText(a->memory) : Share(value(*a)),
               D2D1::RectF(parts.trailRight - kShareGap, row.top, parts.trailRight, row.bottom), design::kTypeFootnote, t.subtext, DWRITE_FONT_WEIGHT_SEMI_BOLD,
               2);
        c.EndGroup();
        if (opens)
            hits_.push_back({row, id});
    }
}

bool ControlCenter::ActivateSystem(const std::wstring& id)
{
    if (id.starts_with(L"metric:")) {
        metric_ = SystemMetric(id[7] - L'0');
        surface_.Invalidate();
        return true;
    }
    if (id.starts_with(L"use:")) {
        if (auto it = usageWindows_.find(id.substr(4)); it != usageWindows_.end()) {
            const std::wstring key = it->second;
            Close();
            showApp(key);
        }
        return true;
    }
    if (id == L"taskmanager") {
        Close();
        LaunchRequest req;
        req.target = L"taskmgr.exe";
        req.kind = LaunchTargetKind::Executable;
        ShellLaunchAsync(std::move(req));
        return true;
    }
    return false;
}

// ---- battery -----------------------------------------------------------------------------------

void ControlCenter::ReadBattery()
{
    slowWorker_.Post(L"battery", [this] {
        auto read = ReadBatteryInfo();
        PostResult(WM_CC_BATTERY, [&] { batterySlot_ = read; });
    });
}

void ControlCenter::OnBattery()
{
    if (auto read = TakeResult(batterySlot_))
        battery_ = *read;
    surface_.Invalidate();
}

// Not there on a device without it (its reading came back empty).
bool ControlCenter::SaverShown() const
{
    const auto it = moduleOn_.find(L"energysaver");
    return it == moduleOn_.end() || it->second.has_value();
}

float ControlCenter::BatteryHeight() const
{
    return kHeader + kNowH + (SaverShown() ? kRowH + design::kSpaceS : 0) + (battery_.health >= 0 ? kRowH : 0) + kFooter + design::kSpaceS;
}

void ControlCenter::PaintBattery(Canvas& c, const Theme& t, D2D1_RECT_F card)
{
    PaintHeader(c, t, card, Tr(L"Battery"), false, L"");
    float y = card.top + kHeader;
    auto divide = [&] { c.Line(kPad + 4, y + 2, kW - kPad - 4, y + 2, t.divider); };
    PaintBatteryNow(c, t, y);
    y += kNowH;
    if (SaverShown()) {
        divide();
        const std::wstring id = L"mod:energysaver";
        const auto it = moduleOn_.find(L"energysaver");
        const bool on = it != moduleOn_.end() && it->second.value_or(false);
        const D2D1_RECT_F row = D2D1::RectF(kPad - 4, y + 6, kW - kPad + 4, y + 6 + kRowH - 4);
        const kit::State s = states_.Of(c, id, hover_ == id, pressed_ == id);
        const kit::RowParts parts = kit::Row(c, t, row, (row.bottom - row.top) / 2, {Icon::Leaf, Tr(L"Energy saver"), {}}, s);
        kit::Switch(c, t, D2D1::Point2F(parts.trailRight - design::kControlSwitchWidth, (row.top + row.bottom - design::kControlSwitchHeight) / 2),
                    states_.Toggle(c, id + L"#on", on), s);
        hits_.push_back({row, id});
        y += kRowH + design::kSpaceS;
    }
    if (battery_.health >= 0) {
        divide();
        const float mid = kW / 2;
        auto fact = [&](float left, float right, const wchar_t* name, const std::wstring& value) {
            c.Text(name, D2D1::RectF(left, y + 4, right, y + kRowH), design::kTypeBody, t.subtext);
            c.Text(value, D2D1::RectF(left, y + 4, right, y + kRowH), design::kTypeBody, t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 2);
        };
        const bool counted = battery_.cycles > 0;
        fact(kPad + 4, counted ? mid - 12 : kW - kPad - 4, Tr(L"Battery health"), std::to_wstring(battery_.health) + L"%");
        if (counted)
            fact(mid + 12, kW - kPad - 4, Tr(L"Charge cycles"), std::to_wstring(battery_.cycles));
        y += kRowH;
    }
    divide();
    Link(c, t, L"battery", Tr(L"Battery settings"), kPad - 4, kW - kPad + 4, y, 0);
}

// Its ring and level, how long it lasts or takes to fill, and the power going out or in.
void ControlCenter::PaintBatteryNow(Canvas& c, const Theme& t, float y)
{
    const int pct = std::clamp(status_.batteryPercent, 0, 100);
    const bool filling = status_.charging && battery_.watts10 > 0;
    const float r = 28, cx = kPad + 4 + r, cy = y + kNowH / 2, left = cx + r + design::kSpaceL;
    kit::Ring(c, t, D2D1::Point2F(cx, cy), r, float(pct) / 100, status_.charging ? kit::Argb(design::kColorGreen) : pct <= 20 ? kit::Red(t) : t.text);
    if (status_.charging)
        c.Icon(Icon::Bolt, D2D1::RectF(cx - 12, cy - 12, cx + 12, cy + 12), kIconSm, t.text);
    else
        c.Battery(
            D2D1::RectF(cx - design::kIconWideWidth / 2, cy - design::kIconWideHeight / 2, cx + design::kIconWideWidth / 2, cy + design::kIconWideHeight / 2),
            pct, false, t.text);
    const std::wstring state = !status_.charging ?
                                   (status_.batteryMinutes >= 0 ? TrFormat(L"%s left", Duration(status_.batteryMinutes).c_str()) : Tr(L"On battery")) :
                               pct >= 100                  ? std::wstring(Tr(L"Fully charged")) :
                               !filling                    ? std::wstring(Tr(L"Plugged in, not charging")) :
                               battery_.minutesToFull >= 0 ? TrFormat(L"Full in %s", Duration(battery_.minutesToFull).c_str()) :
                                                             std::wstring(Tr(L"Charging"));
    c.Text(std::to_wstring(pct) + L"%", D2D1::RectF(left, cy - 27, kW - kPad, cy + 1), design::kTypeTitle, t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    c.Text(state, D2D1::RectF(left, cy + 3, kW - kPad, cy + 21), design::kTypeBody, t.subtext);
    if (battery_.watts10 != 0) {
        wchar_t watts[24];
        swprintf_s(watts, L"%.1f W", std::abs(battery_.watts10) / 10.0);
        c.Text(TrFormat(battery_.watts10 > 0 ? L"Charging at %s" : L"Using %s", watts), D2D1::RectF(kW / 2, cy - 23, kW - kPad - 4, cy - 3),
               design::kTypeFootnote, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 2);
    }
}

} // namespace atrium
