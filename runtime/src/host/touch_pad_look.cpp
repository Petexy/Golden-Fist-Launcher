#include "host/touch_pad_look.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace cafe::host::touch_pad {
namespace {

// ------------------------------------------------------------ labels
// The few characters the pad shows, as the middle lines of their strokes:
// straight lines and true arcs, so that no curve has a kink. A capital is 1
// high (y down from its top); `width` is the room it takes, not always its
// drawn width: the eye centres a 1 by its stem.
struct Stroke {
    enum Kind : uint8_t { kNone, kLine, kArc } kind = kNone;
    float a = 0, b = 0, c = 0, d = 0, e = 0;
};
constexpr Stroke line(float x0, float y0, float x1, float y1) { return {Stroke::kLine, x0, y0, x1, y1, 0}; }
// Round x, y: from an angle on through `sweep` degrees (0 right, 90 down).
constexpr Stroke arc(float x, float y, float r, float from, float sweep) {
    return {Stroke::kArc, x, y, r, from, sweep};
}

struct Glyph {
    char c;
    float width;
    std::array<Stroke, 6> strokes;
};

// clang-format off
constexpr Glyph kGlyphs[] = {
    {'1', 0.42f, {line(0.29f, 0, 0.29f, 1), line(0.29f, 0, 0.02f, 0.23f)}},
    // (The bowl opens into a wider curve, and that into the slope: each
    // begins the way the last one ends.)
    {'2', 0.60f, {arc(0.30f, 0.29f, 0.29f, 192, 168), arc(0.13f, 0.29f, 0.46f, 0, 50), line(0.426f, 0.642f, 0, 1),
                  line(0, 1, 0.60f, 1)}},
    {'3', 0.57f, {arc(0.28f, 0.24f, 0.24f, 200, 250), line(0.17f, 0.48f, 0.28f, 0.48f),
                  arc(0.28f, 0.74f, 0.26f, 270, 250)}},
    {'4', 0.67f, {line(0.48f, 0, 0.48f, 1), line(0.48f, 0, 0, 0.70f), line(0, 0.70f, 0.64f, 0.70f)}},
    {'L', 0.50f, {line(0, 0, 0, 1), line(0, 1, 0.50f, 1)}},
    {'P', 0.54f, {line(0, 0, 0, 1), line(0, 0, 0.27f, 0), arc(0.27f, 0.275f, 0.275f, 270, 180),
                  line(0.27f, 0.55f, 0, 0.55f)}},
    {'R', 0.56f, {line(0, 0, 0, 1), line(0, 0, 0.27f, 0), arc(0.27f, 0.275f, 0.275f, 270, 180),
                  line(0.27f, 0.55f, 0, 0.55f), line(0.29f, 0.55f, 0.56f, 1)}},
    {'K', 0.55f, {line(0, 0, 0, 1), line(0.52f, 0, 0, 0.62f), line(0.19f, 0.393f, 0.56f, 1)}},
    {'T', 0.56f, {line(0, 0, 0.56f, 0), line(0.28f, 0, 0.28f, 1)}},
    {'A', 0.62f, {line(0, 1, 0.31f, 0), line(0.31f, 0, 0.62f, 1), line(0.105f, 0.66f, 0.515f, 0.66f)}},
    {'G', 0.60f, {arc(0.30f, 0.30f, 0.30f, 180, 145), line(0, 0.30f, 0, 0.70f), arc(0.30f, 0.70f, 0.30f, 0, 180),
                  line(0.60f, 0.70f, 0.60f, 0.54f), line(0.60f, 0.54f, 0.35f, 0.54f)}},
    {'+', 0.66f, {line(0.33f, 0.17f, 0.33f, 0.83f), line(0, 0.50f, 0.66f, 0.50f)}},
    {'-', 0.66f, {line(0, 0.50f, 0.66f, 0.50f)}},
};
// clang-format on

float segment_distance(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy;
    const float t = len > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / len, 0.0f, 1.0f) : 0.0f;
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

// A line of text centred at cx, cy, its capitals `height` high, its strokes
// `stroke` wide (all in millimetres).
class Text {
public:
    Text() = default;
    Text(std::string_view text, float cx, float cy, float height, float stroke) : half_(stroke / 2) {
        constexpr float kSpace = 0.40f; // between two characters, in heights
        const auto glyph = [](char c) { // (only characters of the table are asked for)
            return std::find_if(std::begin(kGlyphs), std::end(kGlyphs), [&](const Glyph& g) { return g.c == c; });
        };
        float width = -kSpace;
        for (const char c : text) width += glyph(c)->width + kSpace;
        float x = cx - width / 2 * height;
        const float y = cy - height / 2;
        x0_ = x - height * 0.2f, x1_ = cx + width / 2 * height + height * 0.2f, y0_ = y, y1_ = y + height;
        for (const char c : text) {
            for (Stroke s : glyph(c)->strokes) {
                if (s.kind == Stroke::kNone) continue;
                s.a = x + s.a * height, s.b = y + s.b * height, s.c *= height;
                Mark p{s, 0, 0, 0, 0, 0, 0, 0};
                if (s.kind == Stroke::kLine) {
                    p.s.c += x, p.s.d = y + s.d * height;
                } else {
                    // The arc's middle and half its angle tell a point
                    // nearest to the curve from one past its round ends.
                    const float rad = 3.14159265f / 180, half = s.e / 2 * rad, from = s.d * rad;
                    p.mx = std::cos(from + half), p.my = std::sin(from + half), p.cos_half = std::cos(half);
                    p.ax = s.a + s.c * std::cos(from), p.ay = s.b + s.c * std::sin(from);
                    p.bx = s.a + s.c * std::cos(from + 2 * half), p.by = s.b + s.c * std::sin(from + 2 * half);
                }
                strokes_.push_back(p);
            }
            x += (glyph(c)->width + kSpace) * height;
        }
    }

    // The signed distance to the strokes' edges; `reach` where it is more
    // than that anyway (most of a control is: no need to measure).
    float distance(float x, float y, float reach) const {
        const float room = half_ + reach;
        if (x < x0_ - room || x > x1_ + room || y < y0_ - room || y > y1_ + room) return reach;
        float best = 1e9f;
        for (const Mark& p : strokes_) {
            if (p.s.kind == Stroke::kLine) {
                best = std::min(best, segment_distance(x, y, p.s.a, p.s.b, p.s.c, p.s.d));
                continue;
            }
            const float dx = x - p.s.a, dy = y - p.s.b, len = std::hypot(dx, dy);
            if (dx * p.mx + dy * p.my >= len * p.cos_half) {
                best = std::min(best, std::fabs(len - p.s.c));
            } else {
                best = std::min({best, std::hypot(x - p.ax, y - p.ay), std::hypot(x - p.bx, y - p.by)});
            }
        }
        return best - half_;
    }

private:
    struct Mark {
        Stroke s;               // in millimetres
        float mx, my, cos_half; // an arc's middle (a direction), half its angle
        float ax, ay, bx, by;   // and its ends
    };
    float half_ = 0, x0_ = 0, x1_ = 0, y0_ = 0, y1_ = 0;
    std::vector<Mark> strokes_;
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

// How much of a pixel a shape covers, from its signed distance (millimetres;
// `d`: pixels a millimetre).
float coverage(float signed_distance, float d) { return std::clamp(0.5f - signed_distance * d, 0.0f, 1.0f); }

Rgba with(Rgba c, float cover) { return {c.r, c.g, c.b, c.a * cover}; }

float mix(float a, float b, float t) { return a + (b - a) * std::clamp(t, 0.0f, 1.0f); }

Rgba mix(Rgba a, Rgba b, float t) { return {mix(a.r, b.r, t), mix(a.g, b.g, t), mix(a.b, b.b, t), mix(a.a, b.a, t)}; }

// 1 at an edge, falling softly to 0 at `reach` from it.
float falloff(float distance, float reach) {
    const float t = std::clamp(1 - std::max(distance, 0.0f) / reach, 0.0f, 1.0f);
    return t * t;
}

float smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

float circle_sd(float x, float y, float r) { return std::hypot(x, y) - r; }

// A box with round corners (a pill where they are half its height).
float box_sd(float x, float y, float hw, float hh, float r) {
    const float qx = std::fabs(x) - hw + r, qy = std::fabs(y) - hh + r;
    return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
}

// ------------------------------------------------------------ the look
// All sizes in millimetres. Dark glass with a fine light rim; what is held
// is lit in the project's cyan, its label dark on it.
constexpr float kMargin = 1.7f;     // round an idle shape: what its shadow may take
constexpr float kHeldMargin = 2.6f; // round a held one: its glow is seen beside a thumb

constexpr float kDish = mm::kDpad / 2; // the d-pad's round, a cross in it:
constexpr float kArm = 13.4f, kArmHalf = 4.8f, kArmCorner = 1.9f;
constexpr float kChevron = 10.1f; // its arrow heads, from the middle
constexpr float kMark = 8.0f;     // a diagonal's dot, to the side and up

constexpr float kPillTrim = 0.8f; // - and + are drawn this much smaller on each side: seldom used
constexpr float kLinkGap = 0.75f, kLinkHalf = 0.95f; // a link's distance from its buttons, half its width

constexpr Rgba kGlassTop{0.21f, 0.23f, 0.28f, 0.56f}, kGlassBottom{0.09f, 0.10f, 0.14f, 0.66f};
constexpr Rgba kLitTop{0.62f, 0.92f, 1.00f, 0.98f}, kLitBottom{0.26f, 0.74f, 0.96f, 0.98f};
constexpr Rgba kGlow{0.38f, 0.83f, 1.00f, 0.80f}; // 62d4ff, the launcher's cyan
constexpr Rgba kInk{0.96f, 0.97f, 0.99f, 0.97f}, kDarkInk{0.02f, 0.09f, 0.15f, 0.96f};

// The pictures.
enum Cell : int {
    kPadCell,    // the d-pad, nothing held
    kPadUp,      // the light of a held direction, laid over it (down: upside down)
    kPadLeft,    // (right: turned round)
    kPadUpLeft,  // (the other diagonals: turned round)
    kButtonCell, // 1-4
    kShoulderL = kButtonCell + 4,
    kShoulderR,
    kMinusCell,
    kPlusCell,
    kLinkCell, // the zones, kOneTwo to kOneThree and kTwoTag
    kCells = kLinkCell + 5
};

struct Size {
    float w, h;
};

Size size_of(int cell) {
    if (cell < kButtonCell) return {mm::kDpad, mm::kDpad};
    if (cell < kShoulderL) return {mm::kButton, mm::kButton};
    if (cell <= kShoulderR) return {mm::kShoulderW, mm::kShoulderH};
    if (cell <= kPlusCell) return {mm::kPillW - 2 * kPillTrim, mm::kPillH - 2 * kPillTrim};
    return {5.8f, 5.8f}; // (a link lies in it as its zone has it, not quite in the middle)
}

// A link's two ends, from the middle of its zone: round shapes it joins.
struct Ends {
    float x0, y0, r0, x1, y1, r1;
};

Ends link_ends(int cell) {
    constexpr float s = mm::kFaceSpread / 2, r = mm::kButton / 2;
    if (cell < kLinkCell + 4) { // (1 to 2 and 3 to 4 rise, 2 to 4 and 1 to 3 fall)
        const float y = (cell - kLinkCell) % 2 == 0 ? -s : s;
        return {-s, -y, r, s, y, r};
    }
    // 2 to R: to the round end of R's pill, so that it leaves both squarely.
    constexpr float x = (mm::kFaceX - mm::kShoulderX) / 2, y = (mm::kFaceY + mm::kFaceSpread - mm::kShoulderY) / 2;
    return {-x, -y, r, x - (mm::kShoulderW - mm::kShoulderH) / 2, y, mm::kShoulderH / 2};
}

float cross_sd(float x, float y) {
    const float a = box_sd(x, y, kArm, kArmHalf, kArmCorner), b = box_sd(x, y, kArmHalf, kArm, kArmCorner);
    const float k = 2.2f, h = std::max(k - std::fabs(a - b), 0.0f) / k; // round inner corners
    return std::min(a, b) - h * h * k / 4;
}

// A cell's shape: the signed distance to its edge.
float shape_sd(int cell, float x, float y) {
    const Size s = size_of(cell);
    if (cell < kButtonCell) return circle_sd(x, y, kDish);
    if (cell < kShoulderL) return circle_sd(x, y, s.w / 2);
    if (cell < kLinkCell) return box_sd(x, y, s.w / 2, s.h / 2, s.h / 2);
    // A short bar from one button to the other, its ends following their
    // edges.
    const Ends e = link_ends(cell);
    const float wx = e.x1 - e.x0, wy = e.y1 - e.y0, r = 0.6f;
    const float gap = std::min(circle_sd(x - e.x0, y - e.y0, e.r0), circle_sd(x - e.x1, y - e.y1, e.r1));
    const float along = kLinkGap - gap + r;
    const float across = std::fabs((x - e.x0) * wy - (y - e.y0) * wx) / std::hypot(wx, wy) - kLinkHalf + r;
    return std::hypot(std::max(along, 0.0f), std::max(across, 0.0f)) + std::min(std::max(along, across), 0.0f) - r;
}

// How much an edge faces up (0 to 1), where the light comes from.
template <typename Shape>
float facing_up(const Shape& sd, float x, float y) {
    constexpr float e = 0.05f;
    return std::clamp(0.5f - (sd(x, y + e) - sd(x, y - e)) / (4 * e), 0.0f, 1.0f);
}

// Dark glass: a soft shadow under it, a rim that catches the light above
// and a little below, a soft shine inside its upper edge. `v`: 0 at its
// top, 1 at its bottom; `strength` of the glass, `rim` of the rim.
template <typename Shape>
Rgba glass(const Shape& shape, float x, float y, float v, float d, float strength, float rim) {
    const float sd = shape(x, y), in = coverage(sd, d);
    // (The shadow falls 0.35 down and is gone at the cell's edge.)
    Rgba c;
    if (in < 1) c.a = 0.42f * (0.2f + 0.8f * rim) * falloff(shape(x, y - 0.35f), kMargin - 0.4f) * (1 - in);
    if (in <= 0) return c;
    Rgba fill = mix(kGlassTop, kGlassBottom, v);
    fill.a *= strength;
    c = over(c, with(fill, in));
    if (sd > -2.0f) {
        const float up = facing_up(shape, x, y), width = std::max(0.24f, 1.2f / d);
        c = over(c, with({1, 1, 1, 0.13f * rim * up * up * falloff(-sd - width, 1.6f)}, in));
        const float light = 0.34f + 0.54f * up * up + 0.12f * (1 - up) * (1 - up);
        c = over(c, with({1, 1, 1, light * rim}, coverage(std::fabs(sd + width / 2) - width / 2, d)));
    }
    return c;
}

// The same held: lit from inside, its glow round it.
template <typename Shape>
Rgba lit(const Shape& shape, float x, float y, float v, float d, float rim) {
    const float sd = shape(x, y), in = coverage(sd, d);
    // (A thin dark line first: it stands out from a bright sky too.)
    Rgba c{kGlow.r, kGlow.g, kGlow.b, kGlow.a * falloff(sd, kHeldMargin - 0.1f) * (1 - in)};
    c = over(c, {0, 0.12f, 0.2f, 0.30f * falloff(sd, 0.6f) * (1 - in)});
    if (in <= 0) return c;
    c = over(c, with(mix(kLitTop, kLitBottom, v), in));
    const float width = std::max(rim, 1.2f / d);
    return over(c, with({1, 1, 1, 0.95f}, coverage(std::fabs(sd + width / 2) - width / 2, d)));
}

// A label's ink: light on the glass, with a soft dark edge that keeps it
// readable on white; dark on a held control.
Rgba ink(Rgba c, float sd, bool held, float strength, float d) {
    if (!held) c = over(c, {0, 0, 0, 0.34f * falloff(sd, 0.6f)});
    return over(c, with(with(held ? kDarkInk : kInk, strength), coverage(sd, d)));
}

// An arrow head in the d-pad: pointing away from its middle, x to its side,
// y from the middle (up is negative).
float chevron_sd(float x, float y) {
    return segment_distance(std::fabs(x), y + kChevron, 0, -0.95f, 1.9f, 0.95f) - 0.36f;
}

Rgba paint_pad(float x, float y, float d) {
    const auto dish = [](float px, float py) { return circle_sd(px, py, kDish); };
    Rgba c = glass(dish, x, y, y / mm::kDpad + 0.5f, d, 0.42f, 0.55f);
    if (dish(x, y) > 0) return c;
    // The cross stands on the dish.
    c = over(c, glass(cross_sd, x, y, y / (2 * kArm) + 0.5f, d, 0.86f, 0.80f));
    // A hollow for the thumb in its middle.
    const float r = std::hypot(x, y);
    const float hollow = r - 2.7f, low = y / 5.4f + 0.5f, fine = std::max(0.16f, 1.0f / d);
    c = over(c, with({0, 0, 0, mix(0.26f, 0.08f, low)}, coverage(hollow, d)));
    c = over(c, with({1, 1, 1, mix(0.10f, 0.34f, low)}, coverage(std::fabs(hollow) - fine / 2, d)));
    // The diagonals' marks, small, and the arrow heads.
    const float ax = std::fabs(x), ay = std::fabs(y);
    c = over(c, with({1, 1, 1, 0.50f}, coverage(circle_sd(ax - kMark, ay - kMark, 0.36f), d)));
    return ink(c, ay > ax ? chevron_sd(x, -ay) : chevron_sd(y, -ax), false, 0.95f, d);
}

// The light of a held direction: its arm of the cross lit (a diagonal's
// two), and an eighth of the dish's rim, its shine reaching inwards: that is
// what is seen past a thumb, and what tells a diagonal at a glance.
Rgba paint_pad_light(int cell, float x, float y, float d) {
    const bool diagonal = cell == kPadUpLeft;
    if (cell == kPadLeft) std::swap(x, y); // (drawn as up)
    const float r = std::hypot(x, y);
    // The rim's eighth.
    const float mx = diagonal ? -0.7071f : 0.0f, my = diagonal ? -0.7071f : -1.0f, half = 0.3927f - 0.05f;
    const float along = x * mx + y * my, across = std::fabs(x * my - y * mx), mid = kDish - 0.5f;
    const float angle = std::atan2(across, along);
    float rim = std::fabs(r - mid);
    if (angle > half) rim = std::hypot(across - mid * std::sin(half), along - mid * std::cos(half));
    rim -= 0.7f;
    const float beam = smooth((r - 5) / 8) * (1 - smooth((angle - half * 0.7f) / (half * 0.7f)));
    Rgba c{kGlow.r, kGlow.g, kGlow.b, 0.72f * beam * coverage(r - kDish, d)};
    c = over(c, with(kGlow, falloff(rim, 2.2f)));
    if (diagonal) c = over(c, with({1, 1, 1, 1}, coverage(circle_sd(x + kMark, y + kMark, 0.55f), d)));
    // The arms, fading into the cross's middle, which stays as it is.
    const auto arm = [](float side, float out) {
        return smooth((out - 3.0f) / 4.6f) * (1 - smooth((std::fabs(side) - kArmHalf) / 1.5f));
    };
    const float cross = cross_sd(x, y), up = arm(x, -y), left = diagonal ? arm(y, -x) : 0.0f;
    const float most = std::max(up, left);
    if (r < kDish && most > 0) {
        c = over(c, {kGlow.r, kGlow.g, kGlow.b, 0.5f * falloff(cross, 1.6f) * most * (1 - coverage(cross, d))});
        c = over(c, with(mix(kLitTop, kLitBottom, 1.25f - r / kArm), coverage(cross, d) * most));
        c = over(c, with({1, 1, 1, 0.95f}, coverage(std::fabs(cross + 0.15f) - 0.15f, d) * most));
        c = ink(c, chevron_sd(x, y), true, up, d);
        if (diagonal) c = ink(c, chevron_sd(y, x), true, left, d);
    }
    return over(c, with(mix({0.92f, 0.99f, 1.0f, 1.0f}, kLitBottom, 1 + rim / 0.35f), coverage(rim, d)));
}

// What a cell shows, idle or held.
struct Picture {
    int cell = 0;
    bool held = false;
    Text label, name;

    Picture(int which, bool is_held) : cell(which), held(is_held) {
        static constexpr std::string_view kDigits[] = {"1", "2", "3", "4"}, kNames[] = {"LP", "RP", "LK", "RK"};
        if (cell >= kButtonCell && cell < kShoulderL) {
            const size_t b = static_cast<size_t>(cell - kButtonCell);
            label = Text(kDigits[b], 0, -1.3f, 4.0f, 0.68f);
            name = Text(kNames[b], 0, 3.0f, 1.5f, 0.31f);
        } else if (cell == kShoulderL) {
            label = Text("L", 0.12f, 0, 3.1f, 0.56f);
        } else if (cell == kShoulderR) {
            label = Text("R", 0, -0.95f, 2.9f, 0.54f);
            name = Text("TAG", 0, 2.15f, 1.3f, 0.29f);
        } else if (cell == kMinusCell || cell == kPlusCell) {
            label = Text(cell == kMinusCell ? "-" : "+", 0, 0, 3.6f, 0.52f);
        }
    }

    // Its colour at x, y (millimetres from its middle); `d` pixels a
    // millimetre.
    Rgba at(float x, float y, float d) const {
        if (cell == kPadCell) return paint_pad(x, y, d);
        if (cell < kButtonCell) return paint_pad_light(cell, x, y, d);
        const auto shape = [this](float px, float py) { return shape_sd(cell, px, py); };
        const float sd = shape(x, y), v = y / size_of(cell).h + 0.5f;
        if (sd > (held ? kHeldMargin : kMargin)) return {};
        const bool link = cell >= kLinkCell;
        // (A link comes second to the buttons it joins: a finer rim.)
        Rgba c = held ? lit(shape, x, y, v, d, link ? 0.2f : 0.3f)
                      : glass(shape, x, y, v, d, link ? 0.85f : 1.0f, link ? 0.6f : 1.0f);
        if (link || sd > 0) return c;
        constexpr float kReach = 0.7f; // the ink's dark edge
        c = ink(c, label.distance(x, y, kReach), held, 1, d);
        return ink(c, name.distance(x, y, kReach), held, 0.92f, d);
    }
};

} // namespace

Look::Look(float px_per_mm, float scale) {
    scale_ = scale > 0 ? scale : 1;
    density_ = std::clamp(px_per_mm * scale_, 2.0f, 48.0f);
    scale_ = density_ / std::max(px_per_mm, 0.01f);
    static_assert(kCells * 2 <= kMostCells);
    const auto pixels = [&](float millimetres) { return static_cast<int>(std::ceil(millimetres * density_)); };
    const int pad = pixels(mm::kDpad + 2 * kHeldMargin);
    auto atlas = std::make_shared<gpu::overlay::Atlas>();
    const int width = std::max(std::clamp(pad * 11 / 5, 1024, 2048), pad + 2);
    int x = 0, y = 0, row = 0;
    for (int i = 0; i < kCells * 2; ++i) { // idle, held
        const int cell = i / 2;
        const Size s = size_of(cell);
        Placed& p = at_[static_cast<size_t>(i)];
        if (cell < kButtonCell) {
            if (i % 2 == 1) { // (what is held of the d-pad has cells of its own)
                p = at_[static_cast<size_t>(i - 1)];
                continue;
            }
            // The d-pad's light is laid over it pixel on pixel: its cells
            // are parts of the same square.
            p.whole_w = p.whole_h = p.w = p.h = pad;
            const int middle = pad / 2, side = pixels(9.4f), past = pixels(kArmHalf + 1.6f);
            if (cell == kPadUp) p.left = middle - side, p.w = pad - 2 * p.left, p.h = middle;
            if (cell == kPadLeft) p.top = middle - side, p.h = pad - 2 * p.top, p.w = middle;
            if (cell == kPadUpLeft) p.w = p.h = middle + past;
        } else {
            const float margin = i % 2 == 1 ? kHeldMargin : kMargin;
            p.whole_w = p.w = pixels(s.w + 2 * margin), p.whole_h = p.h = pixels(s.h + 2 * margin);
        }
        if (x + p.w + 2 > width) x = 0, y += row, row = 0;
        p.x = x + 1, p.y = y + 1;
        x += p.w + 2, row = std::max(row, p.h + 2);
    }
    atlas->width = static_cast<uint32_t>(width);
    atlas->height = static_cast<uint32_t>(y + row);
    atlas->pixels.assign(size_t{atlas->width} * atlas->height * 4, 0);
    // A pixel's place in a control's picture, millimetres from its middle.
    const auto place = [&](int pixel, int whole) {
        return (static_cast<float>(pixel) + 0.5f - static_cast<float>(whole) / 2) / density_;
    };
    const auto byte = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    for (int i = 0; i < kCells * 2; ++i) {
        if (i / 2 < kButtonCell && i % 2 == 1) continue;
        const Placed& p = at_[static_cast<size_t>(i)];
        const Picture picture(i / 2, i % 2 == 1);
        for (int py = 0; py < p.h; ++py) {
            const size_t first = static_cast<size_t>(p.y + py) * atlas->width + static_cast<size_t>(p.x);
            uint8_t* out = &atlas->pixels[first * 4];
            const float my = place(p.top + py, p.whole_h);
            for (int px = 0; px < p.w; ++px, out += 4) {
                const Rgba c = picture.at(place(p.left + px, p.whole_w), my, density_);
                out[0] = byte(c.r), out[1] = byte(c.g), out[2] = byte(c.b), out[3] = byte(c.a);
            }
        }
    }
    atlas_ = std::move(atlas);
}

std::vector<gpu::overlay::Quad> Look::quads(const Pad& pad, Rect picture) const {
    std::vector<gpu::overlay::Quad> out;
    if (picture.w <= 0 || picture.h <= 0) return out;
    const float aw = static_cast<float>(atlas_->width), ah = static_cast<float>(atlas_->height);
    const float sx = gpu::overlay::kWidth / picture.w, sy = gpu::overlay::kHeight / picture.h;
    // A cell's picture centred at cx, cy (window pixels), moved onto whole
    // pixels of the shown picture: each of its own is one there.
    const auto add = [&](int cell, bool held, float cx, float cy, bool flip_x = false, bool flip_y = false) {
        const Placed& p = at_[static_cast<size_t>(cell * 2 + (held ? 1 : 0))];
        const int left = flip_x ? p.whole_w - p.left - p.w : p.left;
        const int top = flip_y ? p.whole_h - p.top - p.h : p.top;
        const float w = static_cast<float>(p.w), h = static_cast<float>(p.h);
        const auto whole = [&](float at, int size) { return std::round(at * scale_ - static_cast<float>(size) / 2); };
        const float x0 = whole(cx - picture.x, p.whole_w) + static_cast<float>(left);
        const float y0 = whole(cy - picture.y, p.whole_h) + static_cast<float>(top);
        gpu::overlay::Quad q;
        q.x0 = x0 / scale_ * sx, q.x1 = (x0 + w) / scale_ * sx;
        q.y0 = y0 / scale_ * sy, q.y1 = (y0 + h) / scale_ * sy;
        q.u0 = static_cast<float>(p.x) / aw, q.u1 = static_cast<float>(p.x + p.w) / aw;
        q.v0 = static_cast<float>(p.y) / ah, q.v1 = static_cast<float>(p.y + p.h) / ah;
        if (flip_x) std::swap(q.u0, q.u1);
        if (flip_y) std::swap(q.v0, q.v1);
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
            add(kPadCell, false, c.x, c.y);
            const uint32_t d = pad.dpad();
            const bool right = (d & bits::kRight) != 0, down = (d & bits::kDown) != 0;
            const bool side = right || (d & bits::kLeft) != 0, up_down = down || (d & bits::kUp) != 0;
            if (!side && !up_down) break;
            add(side && up_down ? kPadUpLeft : side ? kPadLeft : kPadUp, false, c.x, c.y, right, down);
            break;
        }
        case kOne:
        case kTwo:
        case kThree:
        case kFour: add(kButtonCell + (i - kOne), held, c.x, c.y); break;
        case kL: add(kShoulderL, held, c.x, c.y); break;
        case kR: add(kShoulderR, held, c.x, c.y); break;
        case kMinus: add(kMinusCell, held, c.x, c.y); break;
        case kPlus: add(kPlusCell, held, c.x, c.y); break;
        case kTwoTag: add(kLinkCell + 4, held, c.x, c.y); break;
        default: add(kLinkCell + (i - kOneTwo), held, c.x, c.y); break;
        }
    }
    return out;
}

} // namespace cafe::host::touch_pad
