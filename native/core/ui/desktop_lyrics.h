// Atrium's desktop lyrics (nowPlayingLyrics "atrium"): the song's words over everything, in the colours of its
// album's cover (ui/lyric_stage.h). Clicks go through it while its place is locked; unlocked it is dragged
// anywhere, a plate showing under the pointer. Immersive, it is the display's whole bottom edge while music
// plays: a dark veil, the words, and a lamp that moves with the sound (ui/immersive_light.h), the taskbar
// tucked away. It goes for a full-screen app in front. UI thread.
#pragma once

#include "shell/media_snapshot.h"
#include "shell/music_pulse.h"
#include "ui/immersive_light.h"
#include "ui/lyric_stage.h"
#include "ui/surface.h"

#include <functional>
#include <memory>
#include <string>

namespace atrium {

class DesktopLyrics {
public:
    struct Options {
        bool on = false, locked = true, translation = true, skyline = false, serif = false, immersive = false;
        float size = 36;      // DIP
        int x = 500, y = 940; // its place in the room it has on the display, thousandths
        std::wstring display; // a monitor's device-interface ID; the main one when empty or away
        bool operator==(const Options&) const = default;
    };
    explicit DesktopLyrics(HINSTANCE instance);

    void Configure(const Options& options);
    void SetLyrics(std::shared_ptr<const Lyrics> lyrics);
    void SetMedia(const MediaSnapshot& media, bool music);

    std::function<RECT(HMONITOR monitor, RECT work)> clearOfBars;
    // The taskbar along the bottom of `monitor` makes way, any other comes back; whether there is one.
    std::function<bool(HMONITOR monitor)> dockAside;
    std::function<void(int x, int y, const std::wstring& display)> onMoved;

private:
    static constexpr UINT_PTR kWakeTimer = 0x4C31, kWatchTimer = 0x4C32, kGoneTimer = 0x4C33;
    float Size() const { return options_.size * (options_.skyline ? 1.18f : 1); } // the sung line leads there
    LyricStage::Style Style() const { return {Size(), DWRITE_FONT_WEIGHT_SEMI_BOLD, true, options_.translation, options_.skyline, options_.serif}; }
    HMONITOR Monitor() const;
    RECT Room(HMONITOR monitor) const; // the display less its bars
    RECT Place(HMONITOR monitor) const;
    float Width(float room) const; // the words', of the room there is
    void Update(); // on screen or not, and where
    void Paint(Canvas& c);
    void PaintBand(Canvas& c, float w, float h, double dt);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);

    Surface surface_;
    Options options_;
    LyricStage stage_;
    ImmersiveLight light_;
    LyricClock clock_;
    LyricInk ink_{.shadow = 0.55f};
    std::array<D2D1_COLOR_F, 3> colors_{}; // the cover's, faded to
    uint64_t artVersion_ = 0;
    double paintedMs_ = 0;
    bool active_ = false, hover_ = false, dragging_ = false;
    float plate_ = 0;
    MusicPulse pulse_;
    bool playing_ = false, band_ = false; // music plays; immersive, on screen
    double holdUntilMs_ = 0;
    float lit_ = 0, words_ = 0; // how far the light and the words have come in
    POINT grab_{}; // the pointer from the window's corner
};

} // namespace atrium
