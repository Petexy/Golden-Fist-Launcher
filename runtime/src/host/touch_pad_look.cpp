#include "host/touch_pad_look.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace cafe::host::touch_pad {
namespace {

// ------------------------------------------------------------ labels
// Strokes of the few characters the pad shows, in a box 1 high and 0.7
// wide (x right, y down); a stroke is a polyline, ended by {-1, -1}.
struct P {
    float x, y;
};
constexpr P kEnd{-1, -1};

struct Glyph {
    char c;
    std::array<P, 24> points;
};

// clang-format off
constexpr Glyph kGlyphs[] = {
    {'1', {P{0.18f, 0.22f}, {0.40f, 0.05f}, {0.40f, 0.95f}, kEnd}},
    {'2', {P{0.06f, 0.24f}, {0.16f, 0.09f}, {0.35f, 0.04f}, {0.54f, 0.09f}, {0.64f, 0.24f}, {0.60f, 0.42f},
           {0.06f, 0.95f}, {0.66f, 0.95f}, kEnd}},
    {'3', {P{0.08f, 0.06f}, {0.62f, 0.06f}, {0.32f, 0.42f}, {0.50f, 0.45f}, {0.64f, 0.58f}, {0.64f, 0.78f},
           {0.50f, 0.93f}, {0.30f, 0.96f}, {0.06f, 0.88f}, kEnd}},
    {'4', {P{0.50f, 0.95f}, {0.50f, 0.05f}, {0.04f, 0.68f}, {0.68f, 0.68f}, kEnd}},
    {'L', {P{0.10f, 0.05f}, {0.10f, 0.95f}, {0.62f, 0.95f}, kEnd}},
    {'P', {P{0.10f, 0.95f}, {0.10f, 0.05f}, {0.42f, 0.05f}, {0.58f, 0.12f}, {0.64f, 0.27f}, {0.58f, 0.42f},
           {0.42f, 0.50f}, {0.10f, 0.50f}, kEnd}},
    {'R', {P{0.10f, 0.95f}, {0.10f, 0.05f}, {0.42f, 0.05f}, {0.58f, 0.12f}, {0.64f, 0.27f}, {0.58f, 0.42f},
           {0.42f, 0.50f}, {0.10f, 0.50f}, kEnd, {0.38f, 0.50f}, {0.66f, 0.95f}, kEnd}},
    {'K', {P{0.10f, 0.05f}, {0.10f, 0.95f}, kEnd, {0.64f, 0.05f}, {0.10f, 0.62f}, kEnd, {0.30f, 0.42f},
           {0.66f, 0.95f}, kEnd}},
    {'T', {P{0.04f, 0.05f}, {0.66f, 0.05f}, kEnd, {0.35f, 0.05f}, {0.35f, 0.95f}, kEnd}},
    {'A', {P{0.03f, 0.95f}, {0.35f, 0.05f}, {0.67f, 0.95f}, kEnd, {0.15f, 0.64f}, {0.55f, 0.64f}, kEnd}},
    {'G', {P{0.64f, 0.20f}, {0.52f, 0.07f}, {0.35f, 0.04f}, {0.18f, 0.12f}, {0.07f, 0.32f}, {0.06f, 0.55f},
           {0.13f, 0.80f}, {0.30f, 0.95f}, {0.48f, 0.96f}, {0.64f, 0.88f}, {0.66f, 0.56f}, {0.40f, 0.56f}, kEnd}},
    {'+', {P{0.35f, 0.18f}, {0.35f, 0.82f}, kEnd, {0.03f, 0.50f}, {0.67f, 0.50f}, kEnd}},
    {'-', {P{0.03f, 0.50f}, {0.67f, 0.50f}, kEnd}},
};
// clang-format on
constexpr float kAdvance = 0.88f; // a character's width and the space after it, in heights

float segment_distance(float px, float py, P a, P b) {
    const float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
    const float t = len > 0 ? std::clamp(((px - a.x) * dx + (py - a.y) * dy) / len, 0.0f, 1.0f) : 0.0f;
    return std::hypot(px - (a.x + t * dx), py - (a.y + t * dy));
}

// A line of text centred at cx, cy, `height` pixels high: the distance
// from a pixel to its strokes' middle lines, in pixels.
struct Text {
    const char* text;
    float cx, cy, height;

    float distance(float x, float y) const {
        const size_t n = std::char_traits<char>::length(text);
        const float width = (static_cast<float>(n) * kAdvance - (kAdvance - 0.7f)) * height;
        float best = 1e9f;
        for (size_t i = 0; i < n; ++i) {
            const auto g =
                std::find_if(std::begin(kGlyphs), std::end(kGlyphs), [&](const Glyph& g) { return g.c == text[i]; });
            if (g == std::end(kGlyphs)) continue;
            const float ox = cx - width / 2 + static_cast<float>(i) * kAdvance * height, oy = cy - height / 2;
            const float gx = (x - ox) / height, gy = (y - oy) / height;
            // (The array's points after its last end are zeros: not strokes.)
            size_t last = 0;
            for (size_t k = 0; k < g->points.size(); ++k) {
                if (g->points[k].x < 0) last = k;
            }
            for (size_t k = 0; k + 1 < last; ++k) {
                const P a = g->points[k], b = g->points[k + 1];
                if (a.x < 0 || b.x < 0) continue;
                best = std::min(best, segment_distance(gx, gy, a, b) * height);
            }
        }
        return best;
    }
};

// ------------------------------------------------------------ painting
struct Rgba {
    float r = 0, g = 0, b = 0, a = 0;
};

// `top` over `under` (straight alpha).
Rgba over(Rgba under, Rgba top) {
    const float a = top.a + under.a * (1 - top.a);
    if (a <= 0) return {};
    const auto mix = [&](float t, float u) { return (t * top.a + u * under.a * (1 - top.a)) / a; };
    return {mix(top.r, under.r), mix(top.g, under.g), mix(top.b, under.b), a};
}

float coverage(float signed_distance) { return std::clamp(0.5f - signed_distance, 0.0f, 1.0f); }

Rgba with(Rgba c, float cover) { return {c.r, c.g, c.b, c.a * cover}; }

constexpr Rgba kShade{0, 0, 0, 0.30f};            // a control's see-through dark body
constexpr Rgba kHeld{0.25f, 0.78f, 0.92f, 0.80f}; // held: cyan
constexpr Rgba kLine{1, 1, 1, 0.80f};             // the light outline
constexpr Rgba kLineHeld{1, 1, 1, 1};
constexpr Rgba kEdge{0, 0, 0, 0.45f}; // the dark edge outside it, and the labels' halo
constexpr Rgba kInk{1, 1, 1, 0.95f};

// A control's body: `sd` its shape's signed distance (pixels), then labels.
Rgba body(float sd, bool held, float line) {
    Rgba c = with(kEdge, coverage(std::fabs(sd - line) - line / 2 - 1.5f)); // dark edge round the outline
    c = over(c, with(held ? kHeld : kShade, coverage(sd)));
    c = over(c, with(held ? kLineHeld : kLine, coverage(std::fabs(sd + line / 2) - line / 2)));
    return c;
}

Rgba ink(Rgba c, float distance, float stroke) {
    c = over(c, with(kEdge, coverage(distance - stroke / 2 - 2.5f)));
    return over(c, with(kInk, coverage(distance - stroke / 2)));
}

float circle_sd(float x, float y, float cx, float cy, float r) { return std::hypot(x - cx, y - cy) - r; }

float pill_sd(float x, float y, float cx, float cy, float hw, float hh) {
    const float r = hh;
    const float qx = std::max(std::fabs(x - cx) - (hw - r), 0.0f), qy = std::fabs(y - cy);
    return std::hypot(qx, qy) - r;
}

// ------------------------------------------------------------ the atlas
enum Cell : int {
    kDisc,
    kArrow, // up, down, left, right
    kDiag = kArrow + 4,
    kZoneCell,
    kButtonCell, // 1-4
    kShoulderL = kButtonCell + 4,
    kShoulderR,
    kMinusCell,
    kPlusCell,
    kCells
};

struct CellSize {
    int w, h;
    float nominal_w, nominal_h; // the shape's size as drawn in the cell (the control's size maps to it)
};

CellSize size_of(int cell) {
    if (cell == kDisc) return {256, 256, 248, 248};
    if (cell >= kArrow && cell < kDiag) return {64, 64, 64, 64};
    if (cell == kDiag) return {32, 32, 32, 32};
    if (cell == kZoneCell) return {48, 48, 40, 40};
    if (cell >= kButtonCell && cell < kShoulderL) return {128, 128, 116, 116};
    if (cell == kShoulderL || cell == kShoulderR) return {176, 104, 168, 96};
    return {152, 104, 144, 96};
}

struct Placed {
    int x, y; // the idle picture's corner; the held one is right of it
};

struct Packed {
    std::shared_ptr<gpu::overlay::Atlas> atlas;
    std::array<Placed, kCells> at{};
};

Rgba paint(int cell, bool held, float x, float y) {
    const CellSize s = size_of(cell);
    const float cx = s.w / 2.0f, cy = s.h / 2.0f;
    if (cell == kDisc) {
        const float r = s.nominal_w / 2;
        Rgba c = body(circle_sd(x, y, cx, cy, r), false, 5);
        // The neutral circle, faint.
        const float n = r * (mm::kNeutral / (mm::kDpad / 2));
        return over(c, with({1, 1, 1, 0.35f}, coverage(std::fabs(circle_sd(x, y, cx, cy, n)) - 1.2f)));
    }
    if (cell >= kArrow && cell < kDiag) {
        // Pointing up, turned for the others.
        float u = x - cx, v = y - cy;
        const int turn = cell - kArrow; // up, down, left, right
        if (turn == 1) u = -u, v = -v;
        if (turn == 2) std::swap(u, v);
        if (turn == 3) std::swap(u, v), v = -v;
        // A triangle: its tip at (0, -22), its base at v = 16, 44 wide. The
        // distance to a side (from the tip to (22, 16): outward normal
        // (38, -22)) or the base, the larger (exact but at the corners).
        const float len = std::hypot(38.0f, 22.0f);
        const float sd = std::max(v - 16, (std::fabs(u) * 38.0f - (v + 22.0f) * 22.0f) / len);
        Rgba c = with(kEdge, coverage(sd - 2.5f));
        return over(c, with(held ? Rgba{0.35f, 0.85f, 1, 1} : Rgba{1, 1, 1, 0.75f}, coverage(sd)));
    }
    if (cell == kDiag) {
        const float sd = circle_sd(x, y, cx, cy, 7);
        Rgba c = with(kEdge, coverage(sd - 2.5f));
        return over(c, with(held ? Rgba{0.35f, 0.85f, 1, 1} : Rgba{1, 1, 1, 0.6f}, coverage(sd)));
    }
    if (cell == kZoneCell) {
        Rgba c = body(circle_sd(x, y, cx, cy, s.nominal_w / 2), held, 3);
        return over(c, with({1, 1, 1, held ? 1.0f : 0.6f}, coverage(circle_sd(x, y, cx, cy, 4))));
    }
    if (cell >= kButtonCell && cell < kShoulderL) {
        static const char* const kDigits[] = {"1", "2", "3", "4"};
        static const char* const kNames[] = {"LP", "RP", "LK", "RK"};
        const int b = cell - kButtonCell;
        Rgba c = body(circle_sd(x, y, cx, cy, s.nominal_w / 2), held, 5);
        c = ink(c, Text{kDigits[b], cx, cy - 9, 40}.distance(x, y), 7);
        return ink(c, Text{kNames[b], cx, cy + 32, 15}.distance(x, y), 3.2f);
    }
    // The pills.
    Rgba c = body(pill_sd(x, y, cx, cy, s.nominal_w / 2, s.nominal_h / 2), held, 4);
    if (cell == kShoulderL) return ink(c, Text{"L", cx, cy, 44}.distance(x, y), 7);
    if (cell == kShoulderR) {
        c = ink(c, Text{"R", cx, cy - 11, 38}.distance(x, y), 6.5f);
        return ink(c, Text{"TAG", cx, cy + 27, 16}.distance(x, y), 3.2f);
    }
    return ink(c, Text{cell == kMinusCell ? "-" : "+", cx, cy, 52}.distance(x, y), 8);
}

const Packed& packed() {
    static const Packed p = [] {
        Packed k;
        constexpr int kWidth = 1024;
        int x = 0, y = 0, row = 0;
        for (int cell = 0; cell < kCells; ++cell) {
            const CellSize s = size_of(cell);
            const int w = s.w * (cell == kDisc ? 1 : 2) + 2; // idle and held side by side (the disc: one)
            if (x + w > kWidth) x = 0, y += row, row = 0;
            k.at[static_cast<size_t>(cell)] = {x + 1, y + 1};
            x += w;
            row = std::max(row, s.h + 2);
        }
        auto atlas = std::make_shared<gpu::overlay::Atlas>();
        atlas->width = kWidth;
        atlas->height = static_cast<uint32_t>(y + row);
        atlas->pixels.assign(size_t{atlas->width} * atlas->height * 4, 0);
        for (int cell = 0; cell < kCells; ++cell) {
            const CellSize s = size_of(cell);
            for (int held = 0; held < (cell == kDisc ? 1 : 2); ++held) {
                const int ox = k.at[static_cast<size_t>(cell)].x + held * s.w, oy = k.at[static_cast<size_t>(cell)].y;
                for (int py = 0; py < s.h; ++py) {
                    for (int px = 0; px < s.w; ++px) {
                        const Rgba c =
                            paint(cell, held != 0, static_cast<float>(px) + 0.5f, static_cast<float>(py) + 0.5f);
                        const size_t at = static_cast<size_t>(oy + py) * atlas->width + static_cast<size_t>(ox + px);
                        uint8_t* out = &atlas->pixels[at * 4];
                        const auto byte = [](float v) {
                            return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255));
                        };
                        out[0] = byte(c.r), out[1] = byte(c.g), out[2] = byte(c.b), out[3] = byte(c.a);
                    }
                }
            }
        }
        k.atlas = std::move(atlas);
        return k;
    }();
    return p;
}

} // namespace

std::shared_ptr<const gpu::overlay::Atlas> atlas() { return packed().atlas; }

std::vector<gpu::overlay::Quad> quads(const Pad& pad, Rect picture) {
    std::vector<gpu::overlay::Quad> out;
    if (picture.w <= 0 || picture.h <= 0) return out;
    const Packed& p = packed();
    const float aw = static_cast<float>(p.atlas->width), ah = static_cast<float>(p.atlas->height);
    const float sx = gpu::overlay::kWidth / picture.w, sy = gpu::overlay::kHeight / picture.h;
    // A cell (held: its second picture) centred at cx, cy (window pixels),
    // its shape w x h pixels.
    const auto add = [&](int cell, bool held, float cx, float cy, float w, float h) {
        const CellSize s = size_of(cell);
        const float qw = w * s.w / s.nominal_w, qh = h * s.h / s.nominal_h;
        const Placed at = p.at[static_cast<size_t>(cell)];
        const float u0 = static_cast<float>(at.x + (held ? s.w : 0)), v0 = static_cast<float>(at.y);
        gpu::overlay::Quad q;
        q.x0 = (cx - qw / 2 - picture.x) * sx, q.x1 = (cx + qw / 2 - picture.x) * sx;
        q.y0 = (cy - qh / 2 - picture.y) * sy, q.y1 = (cy + qh / 2 - picture.y) * sy;
        q.u0 = u0 / aw, q.u1 = (u0 + static_cast<float>(s.w)) / aw;
        q.v0 = v0 / ah, q.v1 = (v0 + static_cast<float>(s.h)) / ah;
        q.top = q.bottom = 0xFFFFFFFF;
        out.push_back(q);
    };
    const Layout& l = pad.layout();
    for (int i = 0; i < kControls; ++i) {
        const Control& c = l.controls[static_cast<size_t>(i)];
        if (!c.enabled) continue;
        const bool held = pad.lit(static_cast<Id>(i));
        switch (i) {
        case kDpad: {
            add(kDisc, false, c.x, c.y, c.w, c.h);
            const uint32_t d = pad.dpad();
            const float r = c.w / 2 * 0.70f, arrow = c.w * 0.21f, dot = c.w * 0.075f;
            add(kArrow + 0, (d & bits::kUp) != 0, c.x, c.y - r, arrow, arrow);
            add(kArrow + 1, (d & bits::kDown) != 0, c.x, c.y + r, arrow, arrow);
            add(kArrow + 2, (d & bits::kLeft) != 0, c.x - r, c.y, arrow, arrow);
            add(kArrow + 3, (d & bits::kRight) != 0, c.x + r, c.y, arrow, arrow);
            const float k = r * 0.7071f;
            add(kDiag, d == (bits::kUp | bits::kRight), c.x + k, c.y - k, dot, dot);
            add(kDiag, d == (bits::kUp | bits::kLeft), c.x - k, c.y - k, dot, dot);
            add(kDiag, d == (bits::kDown | bits::kRight), c.x + k, c.y + k, dot, dot);
            add(kDiag, d == (bits::kDown | bits::kLeft), c.x - k, c.y + k, dot, dot);
            break;
        }
        case kOne:
        case kTwo:
        case kThree:
        case kFour: add(kButtonCell + (i - kOne), held, c.x, c.y, c.w, c.h); break;
        case kL: add(kShoulderL, held, c.x, c.y, c.w, c.h); break;
        case kR: add(kShoulderR, held, c.x, c.y, c.w, c.h); break;
        case kMinus: add(kMinusCell, held, c.x, c.y, c.w, c.h); break;
        case kPlus: add(kPlusCell, held, c.x, c.y, c.w, c.h); break;
        default: add(kZoneCell, held, c.x, c.y, c.w, c.h); break; // the zones
        }
    }
    return out;
}

} // namespace cafe::host::touch_pad
