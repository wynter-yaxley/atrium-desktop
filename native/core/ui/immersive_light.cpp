#include "ui/immersive_light.h"

#include <cmath>

namespace atrium {

namespace {

D2D1_COLOR_F Deep(D2D1_COLOR_F c, float by, float alpha) { return {std::pow(c.r, by), std::pow(c.g, by), std::pow(c.b, by), alpha}; }

} // namespace

// A soft ellipse of light about (x, y), DIP.
void ImmersiveLight::Lamp::Glow(Canvas& c, float x, float y, float rx, float ry, D2D1_COLOR_F color, float power)
{
    ID2D1DeviceContext* d2d = c.D2D();
    const D2D1_ELLIPSE at = D2D1::Ellipse(D2D1::Point2F(x * c.scale, y * c.scale), rx * c.scale, ry * c.scale);
    if (!brush || tint.r != color.r || tint.g != color.g || tint.b != color.b) {
        brush = nullptr;
        tint = color;
        std::array<D2D1_GRADIENT_STOP, 9> stops;
        for (size_t i = 0; i < stops.size(); ++i) {
            const float u = float(i) / float(stops.size() - 1);
            stops[i] = {u, {color.r, color.g, color.b, std::pow(1 - u * u, power)}};
        }
        winrt::com_ptr<ID2D1GradientStopCollection> collection;
        if (FAILED(d2d->CreateGradientStopCollection(stops.data(), UINT32(stops.size()), collection.put())) ||
            FAILED(d2d->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(at.point, D2D1::Point2F(), at.radiusX, at.radiusY), collection.get(),
                                                  brush.put())))
            return;
    } else {
        brush->SetCenter(at.point);
        brush->SetRadiusX(at.radiusX);
        brush->SetRadiusY(at.radiusY);
    }
    brush->SetOpacity(color.a);
    d2d->FillEllipse(at, brush.get());
}

void ImmersiveLight::Paint(Canvas& c, D2D1_SIZE_F size, const std::array<D2D1_COLOR_F, 3>& colors, const MusicPulse::Levels& music, double nowMs,
                           float strength)
{
    winrt::com_ptr<ID2D1Device> device;
    c.D2D()->GetDevice(device.put());
    if (device_ != device) {
        *this = {};
        device_ = std::move(device);
    }
    const float w = size.width, h = size.height;
    const auto veil = [&](float at, float alpha) { return D2D1_GRADIENT_STOP{at, {0, 0, 0, alpha * strength}}; };
    const std::array<D2D1_GRADIENT_STOP, 5> dark{veil(0, 0), veil(0.14f, 0.09f), veil(0.36f, 0.42f), veil(0.6f, 0.55f), veil(1, 0.6f)};
    c.Gradient(D2D1::RectF(0, 0, w, h), 0, dark, true);

    // From the back: the air it lights, the lamp's body in the three colours, each to its own band of the
    // sound and swaying a little, and the bright core. Half of each is below the edge. The music breathes in
    // their brightness and hardly in their size, which would tire the eye.
    const float all = (music.low + music.mid + music.high) / 3;
    air_.Glow(c, w / 2, h, w * 0.4f, h * (0.4f + 0.05f * all), Deep(colors[1], 2, (0.16f + 0.14f * all + 0.06f * music.beat) * strength), 2);
    const std::array<float, 3> bands{music.mid, music.low, music.high};
    for (const size_t i : {size_t(0), size_t(2), size_t(1)}) {
        const float sway = float(std::sin(nowMs / (2600.0 + 700.0 * double(i)) + double(i) * 2));
        bands_[i].Glow(c, w * (0.5f + (float(i) - 1) * 0.13f + 0.01f * sway), h, w * 0.205f, h * (0.105f + 0.03f * bands[i]),
                       Deep(colors[i], 1.5f, (0.4f + 0.32f * bands[i]) * strength), 1.5f);
    }
    D2D1_COLOR_F core = colors[1];
    for (float* part : {&core.r, &core.g, &core.b})
        *part += (1 - *part) * (0.12f + 0.14f * music.beat);
    core.a = (0.6f + 0.14f * music.low + 0.16f * music.beat) * strength;
    core_.Glow(c, w / 2, h, w * 0.23f, h * (0.042f + 0.012f * music.beat), core, 1.4f);
}

} // namespace atrium
