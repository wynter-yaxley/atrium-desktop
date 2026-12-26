#include "ui/lyric_stage.h"

#include "motion.h"
#include "render/ui_font.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace atrium {

namespace {

constexpr size_t kY = 0, kScale = 1, kAlpha = 2, kBlur = 3, kFocus = 4;

constexpr double kStaggerMs = 50;             // each line sets off this much after the one above it
constexpr double kLeadMs = 300;               // the next line starts up before it is sung, where the pause allows
constexpr double kHeldMs = 900;               // a word this long swells and glows
constexpr double kRiseMs = 700;               // a word's rise, at least
constexpr float kRise = 0.055f, kSwell = 0.06f; // of the type size; of the word's
constexpr float kFeather = 1.1f;              // the sweep's soft edge, of the type size
constexpr float kNextScale = 0.56f, kTranslationScale = 0.42f;
// Down from the sung line's middle, of the type size.
constexpr float kTranslationDrop = 0.98f, kNextDrop = 1.12f, kNextDropTranslated = 1.72f;
constexpr double kMoteEveryMs = 50, kMoteMs = 1800; // a mote leaves the voice this often, and lasts at most this long
constexpr double kGlowMs = 900;                     // the light goes out after the line's last word
// Skyline: the letters' spread over a line, of the type size; the sung line's share of the room.
constexpr float kSpread = 0.075f, kSkylineRoom = 0.52f, kSkylineNext = 0.42f;
constexpr float kEchoInMs = 650, kEchoAwayMs = 380; // a word adrift surfaces, makes way
constexpr float kLoneSize = 1.25f;                  // a character on its own, beside whole words
constexpr float kSharp = 0.08f;                    // a blur below this is none, DIP
constexpr float kDotStep = 0.52f, kDotRadius = 0.13f;

constexpr float kRoomAbove = 1.15f, kTall = 1.6f;   // a word's picture: over the baseline, in all; of its size

// Skyline: a word a number of steps off the line.
struct Depth {
    float size, soft, shade, light, track; // of the type size; its blur, of the type size; brightness; opacity; between letters, of its own size
};
// The nearest is sharp: its blur is that of its shadow, and of its way in. The last is where they go.
constexpr std::array<Depth, 5> kSteps{{{0.62f, 0.08f, 1, 1, 0},
                                       {0.76f, 0.018f, 0.88f, 0.86f, 0.045f},
                                       {0.93f, 0.045f, 0.76f, 0.64f, 0.095f},
                                       {1.1f, 0.08f, 0.66f, 0.4f, 0.15f},
                                       {1.24f, 0.08f, 0.58f, 0, 0.2f}}};

float Step(float stage, float Depth::* part)
{
    const size_t depth = std::min(size_t(std::max(stage, 0.f)), kSteps.size() - 2);
    return kSteps[depth].*part + (kSteps[depth + 1].*part - kSteps[depth].*part) * std::clamp(stage - float(depth), 0.f, 1.f);
}

// Oklab (Ottosson): mixing there keeps a gradient between two hues clean, where sRGB would go muddy.
struct Lab {
    float l = 0, a = 0, b = 0;
};

Lab ToLab(D2D1_COLOR_F c)
{
    const auto linear = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
    const float r = linear(c.r), g = linear(c.g), b = linear(c.b);
    const float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    const float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    const float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
    return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s, 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
            0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}

std::array<float, 3> LinearRgb(const Lab& c)
{
    const float l = c.l + 0.3963377774f * c.a + 0.2158037573f * c.b, m = c.l - 0.1055613458f * c.a - 0.0638541728f * c.b;
    const float s = c.l - 0.0894841775f * c.a - 1.2914855480f * c.b;
    const float l3 = l * l * l, m3 = m * m * m, s3 = s * s * s;
    return {4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3, -1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3,
            -0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3};
}

D2D1_COLOR_F FromLab(const Lab& c, float alpha = 1)
{
    const auto encoded = [](float v) {
        v = std::clamp(v, 0.f, 1.f);
        return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f;
    };
    const auto rgb = LinearRgb(c);
    return D2D1::ColorF(encoded(rgb[0]), encoded(rgb[1]), encoded(rgb[2]), alpha);
}

Lab Mix(const Lab& a, const Lab& b, float t) { return {a.l + (b.l - a.l) * t, a.a + (b.a - a.a) * t, a.b + (b.b - a.b) * t}; }

// The nearest colour the screen has of the same hue and lightness.
Lab Fit(Lab c)
{
    for (int i = 0; i < 24 && std::ranges::any_of(LinearRgb(c), [](float v) { return v < -0.001f || v > 1.001f; }); ++i)
        c.a *= 0.94f, c.b *= 0.94f;
    return c;
}

D2D1_COLOR_F MixColor(D2D1_COLOR_F a, D2D1_COLOR_F b, float t)
{
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

std::array<Lab, 3> Palette(const LyricInk& ink) { return {ToLab(ink.colors[0]), ToLab(ink.colors[1]), ToLab(ink.colors[2])}; }

// The colours along the line, 0..1, eased from one to the next.
D2D1_COLOR_F ColorAt(const LyricInk& ink, float u, const std::array<Lab, 3>& palette)
{
    u = std::clamp(u, 0.f, 1.f) * 2;
    const size_t i = u < 1 ? 0 : 1;
    const float t = u - float(i);
    return FromLab(Mix(palette[i], palette[i + 1], t * t * (3 - 2 * t)), ink.colors[i].a);
}

// The same hue, deeper: light falling off through the air.
D2D1_COLOR_F Deepen(D2D1_COLOR_F c, float by) { return {std::pow(c.r, by), std::pow(c.g, by), std::pow(c.b, by), c.a}; }

LyricInk DeepInk(LyricInk ink, float by)
{
    for (D2D1_COLOR_F& c : ink.colors)
        c = Deepen(c, by);
    return ink;
}

// Skyline's: the cover's main colour, the others only a shade of it at the ends.
LyricInk SkylineInk(LyricInk ink)
{
    for (const size_t i : {size_t(0), size_t(2)})
        ink.colors[i] = FromLab(Mix(ToLab(ink.colors[1]), ToLab(ink.colors[i]), 0.4f));
    ink.rest = 0.62f;
    return ink;
}

bool IsCjk(wchar_t ch) { return ch >= 0x2E80 && ch < 0xFB00; }

// A word's letters, each with what belongs to it; whole where a script's letters join.
std::vector<std::wstring> Letters(const std::wstring& word)
{
    if (std::ranges::any_of(word, [](wchar_t ch) { return ch >= 0x0590 && ch < 0x10A0; }))
        return {word};
    std::vector<std::wstring> out;
    for (const wchar_t ch : word) {
        const bool joins = iswspace(ch) || (ch >= 0x0300 && ch < 0x0370) || IS_LOW_SURROGATE(ch) || ch == 0x3099 || ch == 0x309A;
        if (joins && !out.empty())
            out.back() += ch;
        else
            out.emplace_back(1, ch);
    }
    return out;
}

// How far into its swell a held word is, 0..1: up with the voice, down as it lets go.
float Held(const LyricWord& w, double posMs)
{
    const double length = w.endMs - w.startMs;
    if (length < kHeldMs || w.text.size() > 12)
        return 0;
    const double t = (posMs - w.startMs) / (length * 1.15);
    if (t <= 0 || t >= 1)
        return 0;
    const float strength = float(std::min(1.0, 0.45 + (length - kHeldMs) / 2400));
    return strength * std::pow(std::sin(std::numbers::pi_v<float> * float(t)), 1.3f);
}

// Takes a text layout's glyphs as outlines, each at its place from the baseline's start.
class OutlineRenderer : public winrt::implements<OutlineRenderer, IDWriteTextRenderer> {
public:
    explicit OutlineRenderer(ID2D1Factory* factory) : factory_(factory) {}
    std::vector<winrt::com_ptr<ID2D1Geometry>> outlines;

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT x, FLOAT, DWRITE_MEASURING_MODE, const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION*,
                                           IUnknown*) noexcept override
    {
        winrt::com_ptr<ID2D1PathGeometry> path;
        winrt::com_ptr<ID2D1GeometrySink> sink;
        winrt::com_ptr<ID2D1TransformedGeometry> placed;
        if (SUCCEEDED(factory_->CreatePathGeometry(path.put())) && SUCCEEDED(path->Open(sink.put())) &&
            SUCCEEDED(run->fontFace->GetGlyphRunOutline(run->fontEmSize, run->glyphIndices, run->glyphAdvances, run->glyphOffsets, run->glyphCount,
                                                        run->isSideways, run->bidiLevel % 2, sink.get())) &&
            SUCCEEDED(sink->Close()) && SUCCEEDED(factory_->CreateTransformedGeometry(path.get(), D2D1::Matrix3x2F::Translation(x, 0), placed.put())))
            outlines.emplace_back(placed);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) noexcept override
    {
        *disabled = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) noexcept override
    {
        *m = {1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* v) noexcept override
    {
        *v = 1;
        return S_OK;
    }

private:
    ID2D1Factory* factory_;
};

} // namespace

// 0..1, one after another from a seed.
class LyricStage::Rolls {
public:
    explicit Rolls(uint32_t seed) : seed_(seed * 2654435761u + 1)
    {
        for (int i = 0; i < 3; ++i)
            (*this)();
    }
    float operator()()
    {
        seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
        return float(seed_ % 4096) / 4095;
    }

private:
    uint32_t seed_;
};

std::array<D2D1_COLOR_F, 3> ArtworkColors(const IconImage& art)
{
    // By hue in Oklab, where equal steps look equal: how much of the cover each has, weighed by how vivid it is.
    constexpr size_t kHues = 36; // 10 degrees each
    struct Hue {
        float weight = 0, l = 0, a = 0, b = 0;
    };
    std::array<Hue, kHues> hues{};
    const auto& px = art.Bytes();
    const size_t step = std::max<size_t>(1, px.size() / 4 / 8000);
    size_t samples = 0, coloured = 0;
    float castA = 0, castB = 0;
    for (size_t i = 0; i + 3 < px.size(); i += 4 * step) {
        const Lab lab = ToLab(D2D1::ColorF(float(px[i + 2]) / 255, float(px[i + 1]) / 255, float(px[i]) / 255));
        const float chroma = std::hypot(lab.a, lab.b);
        ++samples, castA += lab.a, castB += lab.b;
        if (lab.l < 0.2f || chroma < 0.04f) // black and grey have no hue to speak of
            continue;
        ++coloured;
        Hue& hue = hues[size_t((std::atan2(lab.b, lab.a) / (2 * std::numbers::pi_v<float>)+1) * kHues) % kHues];
        const float w = chroma * std::min(1.f, (lab.l - 0.1f) / 0.3f);
        hue.weight += w, hue.l += lab.l * w, hue.a += lab.a * w, hue.b += lab.b * w;
    }
    if (float(coloured) <= float(samples) * 0.025f) { // a grey cover: white, with its cast
        const float n = float(std::max<size_t>(samples, 1));
        const Lab cast{0.9f, castA / n * 0.8f, castB / n * 0.8f};
        return {FromLab(Fit(cast)), D2D1::ColorF(0xFFFFFF), FromLab(Fit({0.86f, cast.a, cast.b - 0.012f}))};
    }
    struct Pick {
        float l, chroma, angle;
    };
    std::vector<Pick> picked;
    std::array<bool, kHues> taken{};
    float first = 0;
    while (picked.size() < 3) {
        size_t best = kHues;
        float most = 0;
        for (size_t i = 0; i < kHues; ++i) {
            const float w = hues[i].weight + 0.5f * (hues[(i + 1) % kHues].weight + hues[(i + kHues - 1) % kHues].weight);
            if (!taken[i] && w > most)
                most = w, best = i;
        }
        if (best == kHues || most < first * 0.14f) // a speck of the cover is not its colour
            break;
        first = std::max(first, most);
        Hue sum;
        for (const size_t n : {best, (best + 1) % kHues, (best + kHues - 1) % kHues})
            sum.weight += hues[n].weight, sum.l += hues[n].l, sum.a += hues[n].a, sum.b += hues[n].b;
        const float a = sum.a / sum.weight, b = sum.b / sum.weight;
        picked.push_back({sum.l / sum.weight, std::hypot(a, b), std::atan2(b, a)});
        for (size_t n = 0; n < 9; ++n) // 40 degrees either way look the same
            taken[(best + kHues + n - 4) % kHues] = true;
    }
    // As text: light, its saturation kept, neither washed out nor glaring.
    const auto text = [](const Pick& p) {
        const float chroma = std::clamp(p.chroma * 1.1f, 0.075f, 0.165f);
        return FromLab(Fit({std::clamp(0.62f + 0.28f * p.l, 0.74f, 0.88f), chroma * std::cos(p.angle), chroma * std::sin(p.angle)}));
    };
    // Too few: the main one's neighbours, on the side away from the other.
    const Pick main = picked[0];
    const float away = picked.size() < 2 || std::sin(picked[1].angle - main.angle) < 0 ? 0.42f : -0.42f;
    const Pick other = picked.size() > 1 ? picked[1] : Pick{main.l * 0.85f, main.chroma, main.angle - away};
    const Pick third = picked.size() > 2 ? picked[2] : Pick{main.l + 0.2f, main.chroma * 0.9f, main.angle + away};
    return {text(other), text(main), text(third)};
}

double LyricClock::PositionMs(double nowMs)
{
    const double told = double(timeline_.PositionUs(nowMs)) / 1000;
    if (!initialized_ || !timeline_.playing) {
        initialized_ = true;
        atMs_ = nowMs;
        shownMs_ = told;
        return shownMs_;
    }
    const double dt = std::max(0.0, nowMs - atMs_);
    atMs_ = nowMs;
    const double expected = shownMs_ + dt * timeline_.rate;
    // A small difference is made up for on the way; a large one is a seek or another track.
    shownMs_ = std::fabs(told - expected) > 400 ? told : expected + (told - expected) * (1 - std::exp(-dt / 400));
    return shownMs_;
}

void LyricStage::SetStyle(const Style& style)
{
    if (style == style_)
        return;
    style_ = style;
    rows_.clear();
    ClearEchoes();
}

void LyricStage::SetLyrics(std::shared_ptr<const Lyrics> lyrics)
{
    if (lyrics == lyrics_)
        return;
    lyrics_ = std::move(lyrics);
    translated_ = lyrics_ && std::ranges::any_of(lyrics_->lines, [](const LyricLine& line) { return !line.translation.empty(); });
    rows_.clear();
    ClearEchoes();
    lastMs_ = 0;
}

float LyricStage::Below(const Style& style) { return style.size * ((style.translation ? kNextDropTranslated : kNextDrop) + kNextScale * 0.75f); }

double LyricStage::LeadMs(size_t index) const
{
    if (index == 0)
        return 0;
    const int gap = lyrics_->lines[index].startMs - lyrics_->lines[index - 1].endMs;
    return std::clamp(gap / 2.0, 60.0, kLeadMs);
}

size_t LyricStage::IndexAt(double posMs) const
{
    const auto& lines = lyrics_->lines;
    size_t i = 0;
    while (i + 1 < lines.size() && lines[i + 1].startMs - LeadMs(i + 1) <= posMs)
        ++i;
    return i;
}

LyricStage::Values LyricStage::Target(int place) const
{
    const float s = style_.size;
    if (place == 0)
        return {0, 1, 1, 0, 1};
    if (!style_.desktop) // up through the bar, out of focus at either end
        return {place < 0 ? -s * 0.95f : s * 0.95f, place < 0 ? 0.94f : 0.9f, 0, s * 0.3f, place < 0 ? 1.f : 0.f};
    const bool translated = style_.translation && translated_;
    const float drop = s * (translated && !style_.skyline ? kNextDropTranslated : kNextDrop);
    if (place < 0)
        return style_.skyline ? Values{-s * 0.5f, 1.2f, 0, s * 0.24f, 1} : Values{-s * 1.02f, 1.12f, 0, s * 0.24f, 1};
    if (style_.skyline) // one small line below: the translation, or the next line
        return {drop, kSkylineNext, place == 1 && !translated ? 0.8f : 0.f, 0, 0};
    if (place == 1)
        return {drop, kNextScale, 0.8f, s * 0.022f, 0};
    return {drop + s * 0.7f, kNextScale * 0.85f, 0, s * 0.16f, 0};
}

winrt::com_ptr<IDWriteTextFormat> LyricStage::Format(float px) const
{
    winrt::com_ptr<IDWriteTextFormat> format;
    if (style_.serif)
        SerifTextFormat(dwrite_.get(), px, format.put());
    else
        UiTextFormat(dwrite_.get(), px, style_.weight, format.put());
    if (format)
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return format;
}

std::vector<LyricStage::Word> LyricStage::Layout(const std::vector<std::wstring>& words, float px, float& width) const
{
    std::vector<Word> out;
    width = 0;
    const auto format = Format(px);
    for (const std::wstring& text : words) {
        Word w;
        if (FAILED(UiTextLayout(dwrite_.get(), text, format.get(), 100000, px * 2, w.layout.put())))
            break;
        DWRITE_TEXT_METRICS m{};
        DWRITE_LINE_METRICS line{};
        UINT32 lines = 0;
        w.layout->GetMetrics(&m);
        w.layout->GetLineMetrics(&line, 1, &lines);
        w.x = width;
        w.width = m.widthIncludingTrailingWhitespace;
        w.baseline = line.baseline;
        width += w.width;
        out.push_back(std::move(w));
    }
    return out;
}

LyricStage::Row LyricStage::MakeRow(size_t index, int place) const
{
    Row row;
    row.index = index;
    row.place = place;
    row.value = Target(place);
    const LyricLine& line = lyrics_->lines[index];
    std::vector<std::wstring> words;
    std::vector<size_t> voices;
    for (size_t i = 0; i < line.words.size(); ++i)
        for (const std::wstring& text : style_.skyline ? Letters(line.words[i].text) : std::vector{line.words[i].text})
            words.push_back(text), voices.push_back(i);
    const float px = style_.size * scale_;
    row.words = Layout(words, px, row.width);
    row.setWidth = row.width;
    for (size_t i = 0; i < row.words.size();) { // a word's time over its letters, by their widths
        const size_t v = voices[i];
        size_t end = i;
        float width = 0;
        for (; end < row.words.size() && voices[end] == v; ++end)
            width += row.words[end].width;
        double at = line.words[v].startMs;
        for (const double perPx = (line.words[v].endMs - at) / std::max(width, 1.f); i < end; ++i) {
            Word& w = row.words[i];
            w.voice = v, w.startMs = at, w.endMs = at += w.width * perPx;
        }
    }
    if (line.kind == LyricLine::Kind::Rest)
        row.width = px * (2 * kDotStep + 2 * kDotRadius);
    if (style_.translation && !line.translation.empty())
        row.translation = Layout({line.translation}, px * kTranslationScale, row.translationWidth);
    return row;
}

// The line's words to set adrift, in no order: single characters where words are not set apart.
std::vector<std::wstring> LyricStage::Loose(size_t index) const
{
    const LyricLine& line = lyrics_->lines[index];
    std::vector<std::wstring> all;
    if (line.kind != LyricLine::Kind::Sung)
        return all;
    bool open = false;
    for (const wchar_t ch : line.Text()) {
        const bool letter = iswalnum(ch) || ch == L'\'' || ch == 0x2019;
        if (letter && (!open || IsCjk(ch)))
            all.emplace_back();
        if (letter)
            all.back() += ch;
        open = letter && !IsCjk(ch);
    }
    std::erase_if(all, [](const std::wstring& word) { return word.size() > 10; }); // they would run into the others
    Rolls roll{uint32_t(index)};
    for (size_t i = all.size(); i > 1; --i)
        std::swap(all[i - 1], all[std::min(size_t(roll() * float(i)), i - 1)]);
    return all;
}

float LyricStage::Width(double posMs, float scale)
{
    if (!lyrics_)
        return 0;
    float width = 0;
    const LyricLine& line = lyrics_->lines[IndexAt(posMs)];
    if (line.kind == LyricLine::Kind::Rest)
        return style_.size * (2 * kDotStep + 2 * kDotRadius);
    if (!dwrite_)
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.put()));
    Layout({line.Text()}, style_.size * scale, width);
    return width / scale;
}

// Where the voice is on the line (px).
float LyricStage::EdgeAt(const Row& row, double posMs) const
{
    const LyricLine& line = lyrics_->lines[row.index];
    if (line.kind == LyricLine::Kind::Title)
        return row.width;
    float edge = 0;
    for (size_t i = 0; i < row.words.size(); ++i) {
        const Word& w = row.words[i];
        if (posMs < w.startMs)
            break;
        edge = w.x + float(i) * row.track + w.width * float(std::min(1.0, (posMs - w.startMs) / std::max(1.0, w.endMs - w.startMs)));
    }
    return edge;
}

// One line towards its place; false once it is there.
bool LyricStage::StepRow(Row& row, double posMs, float dt) const
{
    const motion::Spring move{response_, response_ < 0.6f ? 0.88f : 0.82f}, settle{response_ * 0.8f, 1.f}, leave{0.62f, 1.f}, dissolve{1.3f, 1.f};
    bool moving = false;
    const Values target = Target(row.place);
    for (size_t i = 0; i < target.size(); ++i) {
        const motion::Spring& spring = row.place < 0 ? (style_.desktop && i != kY ? dissolve : leave) : i == kY || i == kScale ? move : settle;
        spring.Step(row.value[i], row.speed[i], target[i], dt);
        const float eps = i == kY || i == kBlur ? 0.03f : 0.001f;
        if (motion::Spring::AtRest(row.value[i], row.speed[i], target[i], eps))
            row.value[i] = target[i], row.speed[i] = 0;
        else
            moving = true;
    }
    if (style_.skyline && row.words.size() > 1) { // the letters move apart, slower and slower
        const LyricLine& line = lyrics_->lines[row.index];
        const float sung = std::max(0.f, float((posMs - line.startMs) / std::max(1500, line.endMs - line.startMs)));
        row.track = style_.size * scale_ * kSpread * (1 - std::exp(-2 * sung));
        row.width = row.setWidth + row.track * float(row.words.size() - 1);
    }
    // The sweep's edge runs after the voice, rounding the corners between words.
    const float edge = EdgeAt(row, posMs + 45);
    row.edge = row.placed && std::fabs(edge - row.edge) < row.width / 2 ? motion::Approach(row.edge, edge, dt * 1000, 22) : edge;
    moving |= std::fabs(edge - row.edge) > 0.2f;
    return moving;
}

// Moves every line on by the time since the last frame; false once all have come to rest.
bool LyricStage::Advance(double nowMs, double posMs)
{
    const float dt = lastMs_ > 0 ? float(std::clamp(nowMs - lastMs_, 0.0, 64.0) / 1000) : 0;
    lastMs_ = nowMs;
    const auto& lines = lyrics_->lines;
    const size_t index = IndexAt(posMs);
    const bool turned = rows_.empty() || index != index_;
    index_ = index;
    const int shown = style_.desktop ? 1 : 0; // the lines after the sung one that show
    if (turned)
        for (size_t i = index; i < lines.size() && i <= index + size_t(shown); ++i)
            if (std::ranges::none_of(rows_, [&](const Row& row) { return row.index == i && row.place >= 0; }))
                rows_.push_back(MakeRow(i, int(i - index) + 1));

    // The spring follows the song: quick lines get a quick one.
    const double interval = index + 1 < lines.size() ? lines[index + 1].startMs - lines[index].startMs : 1000;
    response_ = std::clamp(float(interval) * 0.75f / 1000, 0.48f, 0.72f);
    bool moving = false;
    for (Row& row : rows_) {
        const int place = std::clamp(row.index < index ? -1 : int(row.index - index), -1, shown + 1);
        if (turned && place != row.place)
            row.moveAtMs = nowMs + kStaggerMs * std::max(place, 0);
        if (nowMs >= row.moveAtMs)
            row.place = place;
        else
            moving = true;
        moving |= StepRow(row, posMs, dt);
    }
    std::erase_if(rows_, [&](const Row& row) { return (row.place < 0 || row.index > index + size_t(shown)) && row.value[kAlpha] < 0.01f; });
    return moving;
}

winrt::com_ptr<ID2D1LinearGradientBrush> LyricStage::Brush(Canvas& c, const Row& row, float width, float edge, const LyricInk& ink, float opacity) const
{
    // The album's colours over the line, their opacity falling along the sweep's edge: one brush for both.
    const float feather = style_.size * scale_ * kFeather, from = -feather, span = width + 2 * feather;
    const float middle = -feather / 2 + (width + feather) * (width > 0 ? edge / width : 0);
    std::array<float, 10> at{0, 0.25f, 0.5f, 0.75f, 1};
    for (size_t i = 0; i < 5; ++i)
        at[5 + i] = std::clamp((middle + (float(i) / 4 - 0.5f) * feather - from) / span, 0.f, 1.f);
    std::ranges::sort(at);
    const auto palette = Palette(ink);
    std::array<D2D1_GRADIENT_STOP, 10> stops;
    for (size_t i = 0; i < at.size(); ++i) {
        const float x = from + at[i] * span, t = std::clamp((middle + feather / 2 - x) / feather, 0.f, 1.f);
        const float sung = t * t * (3 - 2 * t) * row.value[kFocus];
        stops[i] = {at[i], ColorAt(ink, width > 0 ? x / width : 0, palette)};
        stops[i].color.a *= opacity * (ink.rest + (1 - ink.rest) * sung);
    }
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    winrt::com_ptr<ID2D1LinearGradientBrush> brush;
    if (SUCCEEDED(c.D2D()->CreateGradientStopCollection(stops.data(), UINT32(stops.size()), collection.put())))
        c.D2D()->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(from, 0), D2D1::Point2F(from + span, 0)), collection.get(),
                                           brush.put());
    return brush;
}

// The word's outline from its baseline's start, made the first time.
void LyricStage::DrawOutline(ID2D1DeviceContext* d2d, Word& w, ID2D1Brush* brush)
{
    winrt::com_ptr<ID2D1DeviceContext1> context;
    if (FAILED(d2d->QueryInterface(IID_PPV_ARGS(context.put()))))
        return;
    if (!w.outline) {
        winrt::com_ptr<ID2D1Factory> factory;
        d2d->GetFactory(factory.put());
        const auto renderer = winrt::make_self<OutlineRenderer>(factory.get());
        w.layout->Draw(nullptr, renderer.get(), 0, 0);
        std::vector<ID2D1Geometry*> parts;
        for (const auto& part : renderer->outlines)
            parts.push_back(part.get());
        winrt::com_ptr<ID2D1GeometryGroup> group;
        if (SUCCEEDED(factory->CreateGeometryGroup(D2D1_FILL_MODE_WINDING, parts.data(), UINT32(parts.size()), group.put())))
            context->CreateFilledGeometryRealization(group.get(), 0.12f, w.outline.put());
    }
    if (w.outline)
        context->DrawGeometryRealization(w.outline.get(), brush);
}

// The light on the words: brightest where the voice is, dying away behind it.
winrt::com_ptr<ID2D1LinearGradientBrush> LyricStage::GlowBrush(Canvas& c, const Row& row, const LyricInk& ink, float opacity) const
{
    static constexpr std::pair<float, float> kTrail[] = {{-5.f, 0.f},    {-3.6f, 0.07f}, {-2.4f, 0.22f}, {-1.4f, 0.46f},
                                                         {-0.6f, 0.78f}, {0.f, 1.f},     {0.25f, 0.5f},  {0.6f, 0.f}};
    const float em = style_.size * scale_, from = row.edge + kTrail[0].first * em, span = (std::rbegin(kTrail)->first - kTrail[0].first) * em;
    const auto palette = Palette(ink);
    std::array<D2D1_GRADIENT_STOP, std::size(kTrail)> stops;
    for (size_t i = 0; i < stops.size(); ++i) {
        const auto [at, light] = kTrail[i];
        const D2D1_COLOR_F color = ColorAt(ink, (row.edge + at * em) / std::max(row.width, 1.f), palette);
        stops[i] = {(at - kTrail[0].first) * em / span, MixColor(color, D2D1::ColorF(0xFFFFFF), 0.15f)};
        stops[i].color.a = light * opacity;
    }
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    winrt::com_ptr<ID2D1LinearGradientBrush> brush;
    if (SUCCEEDED(c.D2D()->CreateGradientStopCollection(stops.data(), UINT32(stops.size()), collection.put())))
        c.D2D()->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(from, 0), D2D1::Point2F(from + span, 0)), collection.get(),
                                           brush.put());
    return brush;
}

// Motes of light that come off the voice, drift up and twinkle out. Each follows from its number alone, so
// they stand still with the music and are the same after a seek. `origin`: the baseline's start, px.
void LyricStage::PaintMotes(Canvas& c, const Row& row, D2D1_POINT_2F origin, double posMs, const LyricInk& ink)
{
    const LyricLine& line = lyrics_->lines[row.index];
    const int first = std::max(1, int((posMs - kMoteMs - line.startMs) / kMoteEveryMs));
    const int last = int((std::min(posMs, double(line.endMs)) - line.startMs) / kMoteEveryMs);
    if (last < first)
        return;
    ID2D1DeviceContext* d2d = c.D2D();
    for (size_t i = 0; i < motes_.size(); ++i) {
        const D2D1_COLOR_F halo = ink.colors[i], old = moteColors_[i];
        if (motes_[i] && halo.r == old.r && halo.g == old.g && halo.b == old.b && halo.a == old.a)
            continue;
        motes_[i] = nullptr;
        moteColors_[i] = halo;
        const D2D1_COLOR_F core = MixColor(halo, D2D1::ColorF(0xFFFFFF), 0.6f);
        const D2D1_GRADIENT_STOP stops[] = {{0, core},
                                            {0.14f, {core.r, core.g, core.b, 0.9f}},
                                            {0.28f, {halo.r, halo.g, halo.b, 0.34f}},
                                            {0.55f, {halo.r, halo.g, halo.b, 0.1f}},
                                            {1, {halo.r, halo.g, halo.b, 0}}};
        winrt::com_ptr<ID2D1GradientStopCollection> collection;
        if (FAILED(d2d->CreateGradientStopCollection(stops, UINT32(std::size(stops)), collection.put())) ||
            FAILED(
                d2d->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(), D2D1::Point2F(), 1, 1), collection.get(), motes_[i].put())))
            return;
    }
    const float em = style_.size * scale_;
    for (int n = first; n <= last; ++n) {
        const double born = line.startMs + n * kMoteEveryMs;
        const float edge = EdgeAt(row, born);
        if (edge - EdgeAt(row, born - kMoteEveryMs) < 0.01f) // the voice rests
            continue;
        Rolls roll(uint32_t(row.index * 1024 + size_t(n)));
        const float life = float(kMoteMs) * (0.5f + 0.5f * roll()), age = float(posMs - born) / life;
        if (age >= 1)
            continue;
        const float side = roll() - 0.5f, height = roll(), drift = roll() - 0.5f, climb = roll(), size = roll(), phase = roll() * 6.2831853f;
        const float out = 1 - (1 - age) * (1 - age); // quick off the word, then afloat
        const D2D1_POINT_2F at = D2D1::Point2F(origin.x + edge + em * (side * 0.8f + drift * 1.2f * out + 0.05f * std::sin(phase + age * 5)),
                                               origin.y - em * (height * 0.95f - 0.1f + (0.2f + 0.65f * climb) * out));
        const float light = std::min(1.f, age / 0.14f) * (1 - age * age) * (0.72f + 0.28f * std::sin(phase + age * 16)) * row.value[kAlpha];
        const float r = em * (0.08f + 0.15f * size * size * size); // the halo's; most are tiny
        ID2D1RadialGradientBrush* brush = motes_[size_t(std::clamp(edge / std::max(row.width, 1.f), 0.f, 0.999f) * 3)].get();
        brush->SetCenter(at);
        brush->SetRadiusX(r);
        brush->SetRadiusY(r);
        brush->SetOpacity(light);
        d2d->FillEllipse(D2D1::Ellipse(at, r, r), brush);
    }
}

float LyricStage::EchoType(const Echo& e) const { return style_.size * scale_ * (IsCjk(e.text.front()) ? kLoneSize : 1); }

float LyricStage::EchoTrack(const Echo& e) const { return EchoType(e) * Step(e.stage, &Depth::track); }

float LyricStage::EchoWidth(const Echo& e) const { return (e.width + EchoTrack(e) * float(e.letters.size() - 1)) * Step(e.stage, &Depth::size); }

float LyricStage::EchoPad(size_t depth) const { return std::ceil(style_.size * scale_ * (kSteps[depth].soft * 3 + kSteps[depth].size * 0.12f)) + 2; }

float LyricStage::EchoCell(const Echo& e, size_t letter, size_t depth) const
{
    return e.letters[letter].x * kSteps[depth].size + 2 * EchoPad(depth) * float(letter);
}

// Where the sharper ones on its side leave the most of slot `n` of `each`, and on the other height than one it has to overlap.
void LyricStage::PlaceEcho(Echo& e, size_t n, size_t each, float half, float reach, Rolls& roll) const
{
    const float px = style_.size * scale_, w = EchoWidth(e), from = reach + px * 1.3f, room = half - px * 1.5f - from; // with some way to grow
    float most = -half;
    for (int i = 0; i < 9; ++i) {
        const float at = std::max(std::min(from + room * (float(n) + (float(i) + roll()) / 9) / float(each), half - px * 1.5f - w * 0.75f), from + w * 0.65f);
        float free = px * 2;
        for (const Echo& other : echoes_)
            if (other.side == e.side && !other.going && other.index + 2 >= e.index)
                free = std::min(free, std::fabs(other.place - at) - w * 0.75f - EchoWidth(other) * 0.7f + (other.index + 2 == e.index ? px : 0));
        if (free > most)
            most = free, e.place = at;
    }
    e.height = ((n + e.index + (e.side > 0 ? 1 : 0)) % 2 ? 1.f : -1.f) * (0.1f + 0.42f * roll());
    for (const Echo& other : echoes_) // one it has to overlap: the other above, this below, or the reverse
        if (other.side == e.side && !other.going && other.index + 2 > e.index && std::fabs(other.place - e.place) < w * 0.75f + EchoWidth(other) * 0.7f)
            e.height = std::copysign(0.46f + 0.14f * roll(), -other.height);
}

// The words that surface with `line`, spread over the room beside it.
void LyricStage::SurfaceLine(size_t line, float half, float reach, double now)
{
    std::vector<std::wstring> words;
    const auto shown = [&](const std::wstring& word) {
        return std::ranges::find(words, word) != words.end() || std::ranges::any_of(echoes_, [&](const Echo& e) { return e.text == word && !e.going; });
    };
    for (size_t back = 0; back < 6 && back <= line; ++back) // a short line's are made up from those before it
        for (std::wstring& word : Loose(line - back))
            if (!shown(word))
                words.push_back(std::move(word));
    const float px = style_.size * scale_;
    const size_t each = size_t(std::clamp(std::lround((half - reach - px * 2.8f) / (px * 5)), 1L, 4L));
    Rolls roll{uint32_t(line + 5)};
    for (size_t k = 0; k < std::min(words.size(), each * 2); ++k) {
        Echo e{.text = std::move(words[k]), .index = line, .side = (k + line) % 2 ? 1.f : -1.f, .stage = float(index_ - line)};
        e.letters = Layout(Letters(e.text), EchoType(e), e.width);
        const size_t n = k / 2; // on its side
        PlaceEcho(e, n, each, half, reach, roll);
        e.atMs = now + kStaggerMs * double(1 + n);
        echoes_.push_back(std::move(e));
    }
}

void LyricStage::PaintEchoGlow(Canvas& c, float middle, float half, float mid, const LyricInk& ink) const
{
    ID2D1DeviceContext* d2d = c.D2D();
    const float px = style_.size * scale_;
    // One faint light behind it all, brightest at the line.
    const D2D1_COLOR_F glow = Deepen(ink.colors[1], 1.8f);
    std::array<D2D1_GRADIENT_STOP, 6> stops;
    for (size_t i = 0; i < stops.size(); ++i) {
        const float u = float(i) / float(stops.size() - 1), fall = (1 - u * u) * (1 - u * u);
        stops[i] = {u, {glow.r, glow.g, glow.b, 0.12f * fall}};
    }
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    winrt::com_ptr<ID2D1RadialGradientBrush> light;
    const D2D1_ELLIPSE lit = D2D1::Ellipse(D2D1::Point2F(middle, mid * scale_), std::min(reach_ + px * 7, half), px * 1.7f);
    if (SUCCEEDED(d2d->CreateGradientStopCollection(stops.data(), UINT32(stops.size()), collection.put())) &&
        SUCCEEDED(d2d->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(lit.point, D2D1::Point2F(), lit.radiusX, lit.radiusY), collection.get(),
                                                 light.put())))
        d2d->FillEllipse(lit, light.get());
}

// The word at a depth's size and blur: made once, then only laid down.
void LyricStage::MakeEchoPicture(Canvas& c, Echo& e, size_t depth) const
{
    ID2D1DeviceContext* d2d = c.D2D();
    winrt::com_ptr<ID2D1Image> target;
    D2D1_MATRIX_3X2_F base;
    d2d->GetTarget(target.put());
    d2d->GetTransform(&base);
    const float size = kSteps[depth].size;
    if (FAILED(d2d->CreateBitmap(
            D2D1::SizeU(UINT32(e.width * size + 2 * EchoPad(depth) * float(e.letters.size())) + 1,
                        UINT32(EchoType(e) * kSteps[depth].size * kTall + 2 * EchoPad(depth))),
            nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
            e.pictures[depth].put()))) {
        e.going = true;
        e.light = 0;
        return;
    }
    solid_->SetColor(D2D1::ColorF(0xFFFFFF));
    d2d->SetTarget(e.pictures[depth].get());
    d2d->Clear();
    c.BeginBlur();
    for (size_t i = 0; i < e.letters.size(); ++i) {
        d2d->SetTransform(D2D1::Matrix3x2F::Scale(size, size) * D2D1::Matrix3x2F::Translation(EchoCell(e, i, depth) + EchoPad(depth),
                                                                                              EchoPad(depth) + EchoType(e) * kSteps[depth].size * kRoomAbove));
        DrawOutline(d2d, e.letters[i], solid_.get());
    }
    c.EndBlur(style_.size * kSteps[depth].soft, true);
    d2d->SetTarget(target.get());
    d2d->SetTransform(base);
}

// Moves the words on; false once all have come to rest. `made`: the pictures made this frame.
bool LyricStage::StepEchoes(Canvas& c, float reach, float dtMs, double posMs, size_t& made)
{
    const double now = c.now;
    const float px = style_.size * scale_;
    // Most of a step goes by along the line, slower and slower; the turn to the next is the rest.
    const double turn = TurnMs(index_), until = index_ + 1 < lyrics_->lines.size() ? TurnMs(index_ + 1) : turn + 4000;
    const float along = 0.7f * (1 - std::exp(-1.7f * std::clamp(float((posMs - turn) / std::max(until - turn, 1500.0)), 0.f, 1.f))) / (1 - std::exp(-1.7f));
    bool moving = false;
    for (Echo& e : echoes_) {
        const float target = float(index_ - std::min(e.index, index_)) + along;
        const size_t depth = std::min(size_t(std::max(e.stage, 0.f)), kDepths - 1);
        if (now >= e.atMs && !e.pictures[depth]) { // a few a frame: at the start there are many
            if (made < 2)
                ++made, MakeEchoPicture(c, e, depth);
            else
                e.atMs = now + 1;
        }
        if (now >= e.atMs) {
            motion::Spring{response_ * 1.6f, 1.f}.Step(e.stage, e.speed, target, dtMs / 1000);
            if (motion::Spring::AtRest(e.stage, e.speed, target, 0.002f))
                e.stage = target, e.speed = 0;
            e.going |= e.place - e.width * kSteps[0].size / 2 < reach + px * 0.5f;
            const float before = e.light;
            e.light = std::clamp(e.light + dtMs / (e.going ? -kEchoAwayMs : kEchoInMs), 0.f, 1.f);
            moving |= e.light != before;
        }
        moving |= e.stage != target || now < e.atMs;
    }
    return moving;
}

void LyricStage::PaintEcho(Canvas& c, Echo& e, float middle, float half, float mid, const LyricInk& ink, size_t& made) const
{
    ID2D1DeviceContext* d2d = c.D2D();
    const float px = style_.size * scale_;
    const size_t depth = std::min(size_t(std::max(e.stage, 0.f)), kDepths - 1);
    const float on = std::clamp(e.stage - float(depth), 0.f, 1.f), shown = e.light * e.light * (3 - 2 * e.light);
    const float size = Step(e.stage, &Depth::size) * (e.going ? 1 : 0.8f + 0.2f * shown), shade = Step(e.stage, &Depth::shade), track = EchoTrack(e);
    const float w = EchoWidth(e), at = e.place, x = middle + e.side * at;
    const float y = mid * scale_ + px * (e.height + (e.going ? 0 : 0.3f * (1 - shown)));
    const float edge = std::clamp((half + px * 0.8f - at - w / 2) / (px * 3), 0.f, 1.f), inner = std::clamp((at - w / 2 - reach_) / px + 0.2f, 0.f, 1.f);
    const float opacity = Step(e.stage, &Depth::light) * edge * (2 - edge) * inner * (2 - inner);
    const D2D1_COLOR_F tint = Deepen(ColorAt(ink, 0.5f + e.side * 0.5f * std::min(at / half, 1.f), Palette(ink)), 1.15f + 0.25f * e.stage);
    const auto brush = [&](D2D1_COLOR_F color, float alpha) {
        solid_->SetColor({color.r * shade, color.g * shade, color.b * shade, alpha * opacity});
        return solid_.get();
    };
    D2D1_MATRIX_3X2_F base;
    d2d->GetTransform(&base);
    // The word as laid out, its middle at (x, y).
    const auto word = D2D1::Matrix3x2F::Translation(-(e.width + track * float(e.letters.size() - 1)) / 2, EchoType(e) * design::kFontCap / 2) *
                      D2D1::Matrix3x2F::Scale(size, size) * D2D1::Matrix3x2F::Translation(x, y) * base;
    const auto lay = [&](size_t of, D2D1_COLOR_F color, float alpha) {
        if (alpha < 0.01f)
            return;
        if (!e.pictures[of]) {
            if (of > depth && made >= 2) // it can wait: hardly there yet
                return;
            ++made, MakeEchoPicture(c, e, of);
            if (!e.pictures[of])
                return;
        }
        const float tall = e.pictures[of]->GetSize().height;
        auto* const with = brush(color, alpha);
        const D2D1_ANTIALIAS_MODE mode = d2d->GetAntialiasMode();
        d2d->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED); // FillOpacityMask asks for it
        for (size_t i = 0; i < e.letters.size(); ++i) {
            const Word& letter = e.letters[i];
            const float from = std::floor(EchoCell(e, i, of)), across = std::ceil(letter.width * kSteps[of].size + 2 * EchoPad(of));
            d2d->SetTransform(
                D2D1::Matrix3x2F::Translation(from - EchoCell(e, i, of) - EchoPad(of), -EchoPad(of) - EchoType(e) * kSteps[of].size * kRoomAbove) *
                D2D1::Matrix3x2F::Scale(1 / kSteps[of].size, 1 / kSteps[of].size) * D2D1::Matrix3x2F::Translation(letter.x + track * float(i), 0) * word);
            const D2D1_RECT_F source = D2D1::RectF(from, 0, from + across, tall), to = D2D1::RectF(0, 0, across, tall);
            d2d->FillOpacityMask(e.pictures[of].get(), with, to, source);
        }
        d2d->SetAntialiasMode(mode);
    };
    // From one depth's picture to the next one's, both whole halfway: no dip in between.
    const float here = std::min(1.f, 2 - 2 * on), next = std::min(1.f, 2 * on);
    if (depth + 1 < kDepths)
        lay(depth + 1, tint, shown * next);
    if (depth > 0) {
        lay(depth, tint, shown * (depth + 1 < kDepths ? here : 1));
    } else {
        lay(0, D2D1::ColorF(0, 0, 0), 0.6f * shown * (1 - on));
        lay(0, tint, 2 * shown * (1 - shown)); // out of focus on its way in
        auto* const with = brush(tint, shown * shown * here);
        for (size_t i = 0; i < e.letters.size(); ++i) {
            d2d->SetTransform(D2D1::Matrix3x2F::Translation(e.letters[i].x + track * float(i), 0) * word);
            DrawOutline(d2d, e.letters[i], with);
        }
    }
    d2d->SetTransform(base);
}

// Skyline's words adrift, one movement with the lines: as the next one springs into its place, every word goes
// a step further off (larger, softer, dimmer), the farthest dissolve, and some of the new line's surface, the
// inner ones first. While a line is sung they are slowly on their way there already, their letters moving apart.
// Each stays in its place and grows to both sides, dimmer as it nears the line; one a longer line needs the
// room of dissolves.
// `reach`: half the sung line's width, px.
bool LyricStage::PaintEchoes(Canvas& c, float left, float right, float mid, float reach, float dtMs, double posMs, const LyricInk& ink)
{
    const float half = (right - left) / 2 * scale_, middle = (left + right) / 2 * scale_;
    if (echoIndex_ != index_) {
        const size_t last = std::exchange(echoIndex_, index_);
        const bool on = last != SIZE_MAX && index_ == last + 1;
        for (Echo& e : echoes_)
            e.going |= !on; // a seek
        const size_t first = index_ < kDepths ? 0 : index_ + 1 - kDepths;
        for (size_t line = on ? index_ : first; line <= index_; ++line)
            SurfaceLine(line, half, reach, c.now);
    }
    PaintEchoGlow(c, middle, half, mid, ink);
    size_t made = 0;
    const bool moving = StepEchoes(c, reach, dtMs, posMs, made);
    std::erase_if(echoes_, [&](const Echo& e) { return (e.going && e.light == 0) || e.stage > float(kDepths) - 0.02f; });
    if (!std::ranges::is_sorted(echoes_, std::greater{}, &Echo::stage))
        std::ranges::stable_sort(echoes_, std::greater{}, &Echo::stage); // the farthest first
    for (Echo& e : echoes_)
        if (e.light > 0)
            PaintEcho(c, e, middle, half, mid, ink, made);
    // The next steps' pictures ahead of time, one a frame: a turn needs them all at once.
    for (const size_t ahead : {size_t(1), size_t(2)})
        for (Echo& e : echoes_)
            if (const size_t next = size_t(std::max(e.stage, 0.f)) + ahead; made == 0 && next < kDepths && !e.pictures[next])
                ++made, MakeEchoPicture(c, e, next);
    return moving;
}

// The words from `origin` (the baseline's start, px), each risen as far as the voice has taken it; `line` null: at rest.
void LyricStage::DrawWords(Canvas& c, std::vector<Word>& words, float track, const LyricLine* line, double posMs, ID2D1Brush* brush, D2D1_POINT_2F origin) const
{
    ID2D1DeviceContext* d2d = c.D2D();
    D2D1_MATRIX_3X2_F base;
    d2d->GetTransform(&base);
    const float px = style_.size * scale_;
    for (size_t i = 0; i < words.size(); ++i) {
        Word& w = words[i];
        float held = 0, rise = 0;
        if (line && line->kind == LyricLine::Kind::Sung) {
            held = lyrics_->byWord && !style_.skyline ? Held(line->words[w.voice], posMs) : 0;
            rise = px * kRise * motion::EaseOut(float((posMs - w.startMs) / std::max(kRiseMs, w.endMs - w.startMs)));
        }
        const D2D1::Matrix3x2F local = D2D1::Matrix3x2F::Scale(1 + kSwell * held, 1 + kSwell * held, D2D1::Point2F(w.width / 2, -px * 0.35f)) *
                                       D2D1::Matrix3x2F::Translation(w.x + float(i) * track, -rise);
        D2D1::Matrix3x2F back = local;
        back.Invert();
        brush->SetTransform(back); // the colours stay the line's
        d2d->SetTransform(local * D2D1::Matrix3x2F::Translation(origin.x, origin.y) * base);
        if (style_.desktop)
            DrawOutline(d2d, w, brush);
        else
            d2d->DrawTextLayout(D2D1::Point2F(0, -w.baseline), w.layout.get(), brush, D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
    }
    d2d->SetTransform(base);
}

void LyricStage::PaintRest(Canvas& c, const Row& row, float left, float right, float mid, double posMs, const LyricInk& ink) const
{
    const LyricLine& line = lyrics_->lines[row.index];
    const float s = style_.size, w = s * (2 * kDotStep + 2 * kDotRadius);
    const float t = std::clamp(float((posMs - line.startMs) / std::max(1, line.endMs - line.startMs)), 0.f, 1.f);
    const float cx = style_.desktop ? (left + right) / 2 : left + w / 2;
    // Breathing; a last deep breath as the voice comes back.
    const float last = std::clamp(1 - float(line.endMs - posMs) / 900, 0.f, 1.f);
    const float breath = 1 + 0.09f * float(std::sin(posMs / 1000 * 2 * std::numbers::pi / 3.2)) + 0.3f * std::sin(std::numbers::pi_v<float> * last);
    c.BeginGroup(1, breath * row.value[kScale], cx, mid, 0, row.value[kY]);
    for (int i = 0; i < 3; ++i) {
        const float lit = std::clamp(t * 3 - float(i), 0.f, 1.f);
        D2D1_COLOR_F color = ink.colors[i];
        color.a *= row.value[kAlpha] * (ink.rest * 0.7f + (1 - ink.rest * 0.7f) * lit * lit * (3 - 2 * lit));
        const float x = cx + float(i - 1) * s * kDotStep;
        if (ink.shadow > 0)
            c.Circle(x, mid + 1, s * kDotRadius * 1.25f, D2D1::ColorF(0, 0, 0, color.a * ink.shadow * 0.3f));
        c.Circle(x, mid, s * kDotRadius, color);
    }
    c.EndGroup();
}

// The line and its translation, their words risen as far as the voice has taken them.
void LyricStage::DrawLine(Canvas& c, Row& row, const Spot& at, double posMs, const LyricInk& ink, ID2D1Brush* with)
{
    c.BeginGroup(1, row.value[kScale] * at.fit, at.pivot, at.mid, 0, row.value[kY]);
    DrawWords(c, row.words, row.track, &lyrics_->lines[row.index], posMs, with, at.origin);
    if (!row.translation.empty() && row.value[kFocus] > 0.02f) {
        const float shrink = std::min(1.f, at.room / std::max(row.translationWidth * at.fit, 1.f)), drop = style_.size * kTranslationDrop;
        c.BeginGroup(1, shrink, at.pivot, at.mid + drop);
        const D2D1_POINT_2F from = D2D1::Point2F(at.pivot * scale_ - row.translationWidth / 2, at.origin.y + drop * scale_ - style_.size * scale_ * 0.2f);
        if (const auto quiet = Brush(c, row, row.translationWidth, row.translationWidth, ink, 0.78f * row.value[kFocus]))
            DrawWords(c, row.translation, 0, nullptr, posMs, quiet.get(), from);
        c.EndGroup();
    }
    c.EndGroup();
}

// The light under the words. Skyline: all of the line, deeper than the letters. Flow: along the voice; the
// bar: where a word is held. It leaves with its line.
float LyricStage::LightOf(const Row& row, double posMs) const
{
    const LyricLine& line = lyrics_->lines[row.index];
    const bool sung = line.kind == LyricLine::Kind::Sung;
    float light = style_.desktop && sung ? 0.6f * std::clamp(float((posMs - line.startMs) / 250), 0.f, 1.f) : 0;
    if (lyrics_->byWord)
        for (const LyricWord& w : line.words)
            light = std::max(light, Held(w, posMs));
    const float after = std::clamp(1 - float((posMs - line.endMs) / kGlowMs), 0.f, 1.f);
    return (style_.skyline ? 0.9f : light * after * after * (3 - 2 * after)) * row.value[kAlpha] * row.value[kFocus];
}

void LyricStage::PaintBarRow(Canvas& c, Row& row, const Spot& at, double posMs, const LyricInk& ink, float blur)
{
    const float light = LightOf(row, posMs);
    const auto brush = Brush(c, row, row.width, row.edge, ink, row.value[kAlpha]);
    if (!brush)
        return;
    if (light > 0.01f)
        if (const auto glow = GlowBrush(c, row, ink, light)) {
            c.BeginBlur();
            DrawLine(c, row, at, posMs, ink, glow.get());
            c.EndBlur(style_.size * 0.2f + blur);
        }
    if (blur > kSharp)
        c.BeginBlur();
    DrawLine(c, row, at, posMs, ink, brush.get());
    if (blur > kSharp)
        c.EndBlur(blur);
}

void LyricStage::PaintDesktopRow(Canvas& c, Row& row, const Spot& at, double posMs, const LyricInk& ink, float blur)
{
    const float light = LightOf(row, posMs);
    const auto brush = Brush(c, row, row.width, row.edge, ink, 1);
    if (!brush)
        return;
    // The desktop's words are drawn once, into a picture; the shadow and the light are cast from it.
    ID2D1DeviceContext* d2d = c.D2D();
    const float px = style_.size * scale_, alpha = row.value[kAlpha], reach = at.room * 1.15f + 2 * px;
    const D2D1_SIZE_U size = D2D1::SizeU(UINT32(reach), UINT32(px * 4.8f));
    if (!picture_ || picture_->GetPixelSize().width != size.width || picture_->GetPixelSize().height != size.height) {
        picture_ = nullptr;
        if (FAILED(d2d->CreateBitmap(
                size, nullptr, 0,
                D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
                picture_.put())))
            return;
    }
    const float ox = std::floor(at.pivot * scale_ - reach / 2), oy = std::floor(at.mid * scale_ - px * 2.2f);
    winrt::com_ptr<ID2D1Image> target;
    D2D1_MATRIX_3X2_F base;
    d2d->GetTarget(target.put());
    d2d->GetTransform(&base);
    d2d->SetTarget(picture_.get());
    d2d->SetTransform(D2D1::Matrix3x2F::Translation(-ox, -oy));
    d2d->Clear();
    DrawLine(c, row, at, posMs, ink, brush.get());
    d2d->SetTarget(target.get());
    d2d->SetTransform(base);
    // Only where the words are: a blur costs by its area.
    const float k = row.value[kScale] * at.fit, middle = at.pivot * scale_, over = (at.mid + row.value[kY]) * scale_;
    const float half = (std::max(row.width, row.translation.empty() ? 0 : row.translationWidth) * k + px) / 2;
    const auto snug = [&](float v, float from, float most) { return std::clamp(std::round(v - from), 0.f, most); };
    const D2D1_RECT_F of =
        D2D1::RectF(snug(middle - half, ox, float(size.width)), snug(over - px * 0.85f * k, oy, float(size.height)), snug(middle + half, ox, float(size.width)),
                    snug(over + px * (row.translation.empty() ? 0.75f : 1.5f) * k, oy, float(size.height)));
    const D2D1_RECT_F to = D2D1::RectF(of.left + ox, of.top + oy, of.right + ox, of.bottom + oy);
    const auto cast = [&](ID2D1Brush* with, float dy, float spread) {
        c.BeginBlur();
        const D2D1_ANTIALIAS_MODE mode = d2d->GetAntialiasMode();
        d2d->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED); // FillOpacityMask asks for it
        d2d->FillOpacityMask(picture_.get(), with, D2D1::RectF(to.left, to.top + dy, to.right, to.bottom + dy), of);
        d2d->SetAntialiasMode(mode);
        c.EndBlur(spread + blur);
    };
    if (ink.shadow > 0 && (!style_.skyline || row.place <= 0)) { // each blur costs; Skyline has its words adrift to do as well
        solid_->SetColor(D2D1::ColorF(0, 0, 0, ink.shadow * alpha));
        cast(solid_.get(), scale_, style_.size * 0.07f);
    }
    if (light > 0.01f) {
        const auto glow = style_.skyline ? Brush(c, row, row.width, row.width, DeepInk(ink, 2.2f), light) : GlowBrush(c, row, ink, light);
        if (glow) {
            glow->SetTransform(D2D1::Matrix3x2F::Translation(at.origin.x, 0) *
                               D2D1::Matrix3x2F::Scale(k, k, D2D1::Point2F(at.pivot * scale_, at.mid * scale_)));
            glow->SetOpacity(0.85f);
            cast(glow.get(), 0, style_.size * (style_.skyline ? 0.2f : 0.36f));
            if (!style_.skyline) {
                glow->SetOpacity(0.6f);
                cast(glow.get(), 0, style_.size * 0.1f);
            }
        }
    }
    if (blur > kSharp)
        c.BeginBlur();
    d2d->DrawBitmap(picture_.get(), to, alpha, D2D1_INTERPOLATION_MODE_LINEAR, of);
    if (blur > kSharp)
        c.EndBlur(blur);
    if (!style_.skyline && lyrics_->lines[row.index].kind == LyricLine::Kind::Sung) {
        c.BeginGroup(1, row.value[kScale] * at.fit, at.pivot, at.mid, 0, row.value[kY]);
        PaintMotes(c, row, at.origin, posMs, ink);
        c.EndGroup();
    }
}

void LyricStage::PaintRow(Canvas& c, Row& row, float left, float right, float mid, double posMs, const LyricInk& ink)
{
    const LyricLine& line = lyrics_->lines[row.index];
    const float blur = row.value[kBlur] + ink.blur;
    if (row.value[kAlpha] < 0.01f)
        return;
    const bool blurred = blur > kSharp;
    if (line.kind == LyricLine::Kind::Rest) {
        if (blurred)
            c.BeginBlur();
        PaintRest(c, row, left, right, mid, posMs, ink);
        if (blurred)
            c.EndBlur(blur);
        return;
    }
    const float px = style_.size * scale_, room = (right - left) * scale_ * (style_.skyline ? kSkylineRoom : 1);
    // Too long: on the desktop as small as it takes, on the menu bar scrolled along with the voice.
    const float fit = style_.desktop ? std::min(1.f, room / std::max(row.setWidth + (style_.skyline ? px * kSpread * float(row.words.size()) : 0), 1.f)) : 1;
    if (!style_.desktop) {
        const float pan = std::clamp(row.edge - room * 0.45f, 0.f, std::max(0.f, row.width - room));
        row.pan = row.placed ? motion::Approach(row.pan, pan, 16, 4) : pan;
    }
    row.placed = true;
    const float baseline = mid * scale_ + px * (design::kFontCap / 2);
    const float x = style_.desktop ? (left + right) / 2 * scale_ - row.width / 2 : left * scale_ - row.pan;
    const Spot at{D2D1::Point2F(x, baseline), style_.desktop ? (left + right) / 2 : left, mid, room, fit};
    if (style_.desktop)
        PaintDesktopRow(c, row, at, posMs, ink, blur);
    else
        PaintBarRow(c, row, at, posMs, ink, blur);
}

double LyricStage::Paint(Canvas& c, float left, float right, float mid, double posMs, bool playing, const LyricInk& cover)
{
    if (!lyrics_ || right <= left)
        return -1;
    winrt::com_ptr<ID2D1Device> device;
    c.D2D()->GetDevice(device.put());
    if (scale_ != c.scale || device != device_) { // laid out in pixels; the outlines are the device's
        scale_ = c.scale;
        device_ = device;
        picture_ = nullptr;
        solid_ = nullptr;
        motes_ = {};
        rows_.clear();
        ClearEchoes();
    }
    if (!dwrite_)
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.put()));
    if ((style_.desktop || style_.skyline) && !solid_ && FAILED(c.D2D()->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF), solid_.put())))
        return -1;
    const LyricInk ink = style_.skyline ? SkylineInk(cover) : cover;
    bool moving = Advance(c.now, posMs);
    if (style_.skyline) {
        const float px = style_.size * scale_, room = (right - left) * scale_ * kSkylineRoom;
        float to = std::min(px * 2, room / 2);
        for (const Row& row : rows_)
            if (row.index == index_)
                to = std::clamp((row.setWidth + px * kSpread * float(row.words.size())) / 2, to, room / 2);
        if (reach_ == 0)
            reach_ = to;
        const float dtMs = float(std::clamp(c.now - reachMs_, 0.0, 64.0));
        motion::Spring{0.9f, 1.f}.Step(reach_, reachSpeed_, to, dtMs / 1000);
        reachMs_ = c.now;
        moving |= PaintEchoes(c, left, right, mid, to, dtMs, posMs, ink);
    }
    for (Row& row : rows_)
        PaintRow(c, row, left, right, mid, posMs, ink);
    if (moving)
        return 0;
    lastMs_ = playing ? lastMs_ : 0; // at rest until the music goes on
    if (!playing)
        return -1;
    const auto& lines = lyrics_->lines;
    const LyricLine& line = lines[index_];
    const bool singing = line.kind == LyricLine::Kind::Rest ||
                         (line.kind == LyricLine::Kind::Sung && (style_.skyline || posMs < line.endMs + (style_.desktop ? kMoteMs : kRiseMs)));
    if (singing && posMs >= line.startMs - 60)
        return 0;
    double next = index_ + 1 < lines.size() ? lines[index_ + 1].startMs - LeadMs(index_ + 1) - posMs : -1;
    if (singing && posMs < line.startMs - 60) {
        const double wake = line.startMs - 60 - posMs;
        next = next < 0 ? wake : std::min(next, wake);
    }
    return next < 0 ? -1 : std::max(next, 1.0);
}

} // namespace atrium
