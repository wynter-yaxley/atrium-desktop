// Lyrics in motion, for the menu bar's entry and Atrium's desktop lyrics (ui/desktop_lyrics.h). One line is
// sung at a time: a soft edge sweeps over it with the voice, each word rises a little as it is reached, and
// one held long swells and glows. The next line springs into its place while the sung one leaves out of
// focus, every line on its own spring, a beat after the one before it (Apple Music); on the desktop the next
// line waits small and blurred below, and the sung one grows as it dissolves (the Xiaomi YU7's Skyline
// display). An interlude shows three dots filling up.
//
// The desktop has two looks. Flow: a light follows the voice, and small motes drift off it. Skyline, after
// that display: letters that move apart as the line is sung, and to either side words of the
// song adrift over the whole width, a step further off with every line, as the next one's surface. UI thread.
#pragma once

#include "icon_image.h"
#include "shell/lyrics.h"
#include "shell/media_timeline.h"
#include "ui/surface.h"

#include <array>
#include <memory>
#include <vector>

namespace atrium {

// The line's colours from its start to its end; what is not sung yet has them at `rest` of their opacity.
struct LyricInk {
    std::array<D2D1_COLOR_F, 3> colors{};
    float rest = 0.54f;
    float shadow = 0; // the dark halo that carries it over any wallpaper
    float blur = 0;   // over all of it, DIP
};

// Three colours of an album's cover, its main one in the middle, light enough to read on the desktop; a
// grey cover gives near-whites.
std::array<D2D1_COLOR_F, 3> ArtworkColors(const IconImage& art);

// The player's position, without the small steps back and forth its reports make.
class LyricClock {
public:
    void Set(const MediaTimeline& timeline)
    {
        if (timeline.playing != timeline_.playing || timeline.rate != timeline_.rate)
            initialized_ = false;
        timeline_ = timeline;
    }
    void Reset() { initialized_ = false; }
    bool Playing() const { return timeline_.playing; }
    double PositionMs(double nowMs);

private:
    MediaTimeline timeline_;
    double shownMs_ = 0, atMs_ = 0;
    bool initialized_ = false;
};

class LyricStage {
public:
    struct Style {
        float size = 13; // DIP
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_MEDIUM;
        bool desktop = false;     // centred, the next line and the translation below; else one line from the left
        bool translation = false; // desktop: the line's translation under it
        bool skyline = false;     // desktop: the Skyline look
        bool serif = false;       // in the serif (ui_font.h)
        bool operator==(const Style&) const = default;
    };
    void SetStyle(const Style& style);
    void SetLyrics(std::shared_ptr<const Lyrics> lyrics);
    const std::shared_ptr<const Lyrics>& Current() const { return lyrics_; }
    // Draws the lyrics at `posMs`, the line's middle on `mid`, between `left` and `right` (DIP). The result: ms
    // until there is something new to draw, 0 for the next frame, below 0 for not before the player says so.
    double Paint(Canvas& c, float left, float right, float mid, double posMs, bool playing, const LyricInk& cover);
    size_t LineAt(double posMs) const { return IndexAt(posMs); }
    // The line shown at `posMs`, its width (DIP).
    float Width(double posMs, float scale);
    // The desktop style's height from the line's middle down to the next line's bottom (DIP).
    static float Below(const Style& style);

private:
    struct Word {
        winrt::com_ptr<IDWriteTextLayout> layout;
        winrt::com_ptr<ID2D1GeometryRealization> outline; // desktop: drawn at any size without a step
        float x = 0, width = 0, baseline = 0;             // px
        size_t voice = 0;                                 // the line's word it is, or is a letter of
        double startMs = 0, endMs = 0;
    };
    struct Row {
        size_t index = 0;
        std::vector<Word> words, translation;
        float width = 0, translationWidth = 0; // px; as it is spread now
        float setWidth = 0, track = 0;         // px: unspread; between each two words
        // Each value and its speed: the middle's offset (DIP), scale, opacity, blur (DIP), the sung line's share.
        std::array<float, 5> value{}, speed{};
        int place = 1;       // what it moves to: 0 sung, 1 next, 2 below, -1 gone
        double moveAtMs = 0; // a beat after the row above
        float edge = 0, pan = 0; // px: the sweep's edge as shown; what a line too long has scrolled
        bool placed = false;
    };
    // Where a line is drawn: its baseline's start (px), the point it scales about (DIP), its room (px) and how far it shrinks to fit.
    struct Spot {
        D2D1_POINT_2F origin{};
        float pivot = 0, mid = 0, room = 0, fit = 1;
    };
    using Values = std::array<float, 5>;
    class Rolls;
    // Skyline: a word adrift beside the line.
    static constexpr size_t kDepths = 4; // steps off, one with every line
    struct Echo {
        std::wstring text;
        size_t index = 0; // the line it surfaced with
        float side = 1, place = 0, height = 0; // left -1, right 1; its middle from the line's, px; off the line's, em
        float stage = 0, speed = 0;            // how many steps off it is
        float light = 0;                       // how far it has surfaced
        bool going = false;
        double atMs = 0; // it sets off
        std::vector<Word> letters;
        float width = 0; // px, before the letters move apart
        std::array<winrt::com_ptr<ID2D1Bitmap1>, kDepths> pictures; // blurred, for each step: the letters in a row, well apart
    };

    size_t IndexAt(double posMs) const;
    double LeadMs(size_t index) const;
    double TurnMs(size_t index) const { return lyrics_->lines[index].startMs - LeadMs(index); }
    Values Target(int place) const;
    std::vector<Word> Layout(const std::vector<std::wstring>& words, float px, float& width) const;
    winrt::com_ptr<IDWriteTextFormat> Format(float px) const;
    Row MakeRow(size_t index, int place) const;
    std::vector<std::wstring> Loose(size_t index) const;
    void ClearEchoes() { echoes_.clear(), echoIndex_ = SIZE_MAX; }
    float EdgeAt(const Row& row, double posMs) const;
    bool StepRow(Row& row, double posMs, float dt) const;
    bool Advance(double nowMs, double posMs);
    void DrawLine(Canvas& c, Row& row, const Spot& at, double posMs, const LyricInk& ink, ID2D1Brush* with);
    float LightOf(const Row& row, double posMs) const;
    void PaintBarRow(Canvas& c, Row& row, const Spot& at, double posMs, const LyricInk& ink, float blur);
    void PaintDesktopRow(Canvas& c, Row& row, const Spot& at, double posMs, const LyricInk& ink, float blur);
    void PaintRow(Canvas& c, Row& row, float left, float right, float mid, double posMs, const LyricInk& ink);
    void PaintRest(Canvas& c, const Row& row, float left, float right, float mid, double posMs, const LyricInk& ink) const;
    winrt::com_ptr<ID2D1LinearGradientBrush> Brush(Canvas& c, const Row& row, float width, float edge, const LyricInk& ink, float opacity) const;
    winrt::com_ptr<ID2D1LinearGradientBrush> GlowBrush(Canvas& c, const Row& row, const LyricInk& ink, float opacity) const;
    static void DrawOutline(ID2D1DeviceContext* d2d, Word& w, ID2D1Brush* brush);
    void DrawWords(Canvas& c, std::vector<Word>& words, float track, const LyricLine* line, double posMs, ID2D1Brush* brush, D2D1_POINT_2F origin) const;
    void PaintMotes(Canvas& c, const Row& row, D2D1_POINT_2F origin, double posMs, const LyricInk& ink);
    float EchoType(const Echo& e) const;  // its type size, px
    float EchoTrack(const Echo& e) const; // between its letters, px before its size
    float EchoWidth(const Echo& e) const; // px, as it is now
    float EchoPad(size_t depth) const;    // about a letter in its picture
    float EchoCell(const Echo& e, size_t letter, size_t depth) const;
    void PlaceEcho(Echo& e, size_t n, size_t each, float half, float reach, Rolls& roll) const;
    void SurfaceLine(size_t line, float half, float reach, double now);
    void PaintEchoGlow(Canvas& c, float middle, float half, float mid, const LyricInk& ink) const;
    void MakeEchoPicture(Canvas& c, Echo& e, size_t depth) const;
    bool StepEchoes(Canvas& c, float reach, float dtMs, double posMs, size_t& made);
    void PaintEcho(Canvas& c, Echo& e, float middle, float half, float mid, const LyricInk& ink, size_t& made) const;
    bool PaintEchoes(Canvas& c, float left, float right, float mid, float reach, float dtMs, double posMs, const LyricInk& ink);

    Style style_;
    float scale_ = 0;
    std::shared_ptr<const Lyrics> lyrics_;
    bool translated_ = false; // the lyrics have a translation
    std::vector<Row> rows_;
    std::vector<Echo> echoes_;
    size_t echoIndex_ = SIZE_MAX; // the line they were told of
    float response_ = 0.6f;       // of the spring the lines move by
    float reach_ = 0, reachSpeed_ = 0; // Skyline: half the sung line's width, px
    double reachMs_ = 0;
    size_t index_ = 0;
    double lastMs_ = 0;
    winrt::com_ptr<IDWriteFactory> dwrite_;
    winrt::com_ptr<ID2D1Device> device_;      // the outlines' and the picture's
    winrt::com_ptr<ID2D1SolidColorBrush> solid_; // echo masks and desktop shadow
    std::array<winrt::com_ptr<ID2D1RadialGradientBrush>, 3> motes_;
    std::array<D2D1_COLOR_F, 3> moteColors_{};
    winrt::com_ptr<ID2D1Bitmap1> picture_;    // desktop: a line's words, for its shadow and light
};

} // namespace atrium
