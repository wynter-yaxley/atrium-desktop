// The immersive lyrics' ground: a dark veil over the bottom of the display, and along its very edge a lamp
// in the album's colours that moves with the music (the light under the Xiaomi YU7's Skyline display).
#pragma once

#include "shell/music_pulse.h"
#include "ui/surface.h"

#include <array>

namespace atrium {

class ImmersiveLight {
public:
    void Paint(Canvas& c, D2D1_SIZE_F size, const std::array<D2D1_COLOR_F, 3>& colors, const MusicPulse::Levels& music, double nowMs, float strength);

private:
    // Each band has its own fixed falloff. Only geometry and opacity follow the music.
    struct Lamp {
        winrt::com_ptr<ID2D1RadialGradientBrush> brush;
        D2D1_COLOR_F tint{};
        void Glow(Canvas& c, float x, float y, float rx, float ry, D2D1_COLOR_F color, float power);
    };
    winrt::com_ptr<ID2D1Device> device_;
    Lamp air_, core_;
    std::array<Lamp, 3> bands_;
};

} // namespace atrium
