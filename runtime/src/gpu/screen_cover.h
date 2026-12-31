// What a quad of the title's 2D layer covers of the screen.
//
// On a picture wider or higher than 16:9 the 2D layer (Lumen's HUD, menus,
// texts) is drawn in a 16:9 box in its middle (gpu/vulkan/renderer.h,
// Renderer::boxed). A quad over the whole screen is not part of that layout
// but of the screen: a 2D screen's background, which fills the picture, or
// a fade, a flash, a cut to black, which must cover the whole picture or it
// shows as a dark or bright box with the scene beside it; an effect flying
// past the screen's edges must not end at the box's, nor a fill made of
// tiles. Renderer::whole_screen (draw.cpp) finds the quad's corners in
// guest memory and asks these functions; they need no GPU, so tests can.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace cafe::gpu::screen_cover {

enum class Cover : uint8_t {
    kPart,    // part of the screen (or not known): the box
    kFill,    // the whole screen in one colour, no texture (a fade, a flash, a cut)
    kPicture, // the whole screen with a picture of its shape, all of it shown (a cross-fade, a zoom)
    kOther,   // something else made big over the whole screen or past its edge (a word or a streak flying past)
    kCard,    // a kPicture whose border is dark all round (dark_border: a logo on black)
    kTile,    // a tile at the screen's edge of a fill made of tiles (tiles_across: the PAINT screens' dots)
    kBand,    // a band from edge to edge of the screen (across: a bar under a menu), part of it the other way
};

// The screen's edges, give or take 3 of its 1280 x 720 pixels (Lumen sets
// the select screen's background 0.9 pixels left of the middle).
constexpr float kEdge[2] = {1.0f - 3.0f / 640.0f, 1.0f - 3.0f / 360.0f};

// Normalized device coordinates the quad reaches, both ways.
struct Bounds {
    float lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    bool valid = true; // (false: a corner behind the eye or not a number)
};

// The four corners' positions `v` (x, y, z, w) times `m` (4 x 4, row vectors:
// clip = v x m), divided by w.
inline Bounds ndc_bounds(const float v[4][4], const float m[4][4]) {
    Bounds b;
    for (int i = 0; i < 4; ++i) {
        float clip[4];
        for (int c = 0; c < 4; ++c) clip[c] = v[i][0] * m[0][c] + v[i][1] * m[1][c] + v[i][2] * m[2][c] + v[i][3] * m[3][c];
        if (!(clip[3] > 0.0f) || !std::isfinite(clip[0]) || !std::isfinite(clip[1])) {
            b.valid = false;
            return b;
        }
        for (int a = 0; a < 2; ++a) {
            b.lo[a] = std::fmin(b.lo[a], clip[a] / clip[3]);
            b.hi[a] = std::fmax(b.hi[a], clip[a] / clip[3]);
        }
    }
    return b;
}

// What a quad reaching `b` covers. `textured`: it shows a texture of
// `width` x `height` texels, `uv_w` x `uv_h` of it (1 = all of it, once);
// `adds_light`: it is blended by adding to what is under it (a glow).
inline Cover classify(const Bounds& b, bool textured, uint32_t width, uint32_t height, float uv_w, float uv_h,
                      bool adds_light = false) {
    if (!b.valid) return Cover::kPart;
    if (!(b.lo[0] <= -kEdge[0] && b.hi[0] >= kEdge[0] && b.lo[1] <= -kEdge[1] && b.hi[1] >= kEdge[1])) {
        // Part of the screen, but for an effect past one of the screen's
        // edges by a pixel: a texture made big as a whole (drawn at 1.25
        // times its size or more both ways, the one no more than 3 times the
        // other: a word or a glow zooming or flying in or out, GET READY's,
        // FIGHT, K.O., YOU WIN's letters) or light stretched into a streak
        // (blended by adding, 1.25 times its size or more one way: the VS
        // and select screens' streaks). The layout keeps the box: drawn 1:1
        // (panels, portraits and their glows sliding in or waiting off the
        // screen) or a small texture stretched one way into a band.
        const bool past = b.lo[0] < -1.0f - 1.0f / 640.0f || b.hi[0] > 1.0f + 1.0f / 640.0f ||
                          b.lo[1] < -1.0f - 1.0f / 360.0f || b.hi[1] > 1.0f + 1.0f / 360.0f;
        const float texels_w = static_cast<float>(width) * std::fabs(uv_w), texels_h = static_cast<float>(height) * std::fabs(uv_h);
        if (!textured || !past || !(texels_w > 0.0f) || !(texels_h > 0.0f)) return Cover::kPart;
        const float zoom_x = (b.hi[0] - b.lo[0]) * 640.0f / texels_w, zoom_y = (b.hi[1] - b.lo[1]) * 360.0f / texels_h;
        const bool big = zoom_x >= 1.25f && zoom_y >= 1.25f && std::fmax(zoom_x, zoom_y) <= 3.0f * std::fmin(zoom_x, zoom_y);
        const bool streak = adds_light && (zoom_x >= 1.25f || zoom_y >= 1.25f);
        return big || streak ? Cover::kOther : Cover::kPart;
    }
    if (!textured) return Cover::kFill;
    // A picture of the screen's shape (16:9 give or take: 1280x720, 1024x576,
    // 960x544), all of it on the quad.
    const float shape = height ? static_cast<float>(width) / static_cast<float>(height) : 0.0f;
    if (width >= 960 && shape > 1.6f && shape < 1.95f && uv_w > 0.9f && uv_h > 0.9f) return Cover::kPicture;
    return Cover::kOther;
}

// A fill made of tiles: one piece of a texture drawn again and again side
// by side, as quads of the 2D layer (the PAINT screens' fine dots over the
// room are some 900 quads of 32 x 32 pixels, each one 32 x 32 cell of an
// atlas, which cannot repeat by itself as a texture whose sampler wraps
// would). Boxed, the fill ends at the box's edges with the picture going on
// beside it. `Spread`: how far the quads of one piece (all of one size)
// reached, how many there were and their size.
struct Spread {
    float lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY}, size[2] = {0, 0};
    uint32_t count = 0;
    void add(const Bounds& b) {
        for (int a = 0; a < 2; ++a) {
            lo[a] = std::fmin(lo[a], b.lo[a]), hi[a] = std::fmax(hi[a], b.hi[a]);
            size[a] = std::fmax(size[a], b.hi[a] - b.lo[a]);
        }
        ++count;
    }
    void add(const Spread& s) {
        for (int a = 0; a < 2; ++a) {
            lo[a] = std::fmin(lo[a], s.lo[a]), hi[a] = std::fmax(hi[a], s.hi[a]);
            size[a] = std::fmax(size[a], s.size[a]);
        }
        count += s.count;
    }
};

// Whether the quads of one piece `s` tile the screen from edge to edge
// across `axis` (0: x, 1: y): 8 of them or more, and enough to lie side by
// side all the way (a row of icons with gaps between them is not a fill).
inline bool tiles_across(const Spread& s, int axis) {
    return s.count >= 8 && s.lo[axis] <= -kEdge[axis] && s.hi[axis] >= kEdge[axis] &&
           static_cast<float>(s.count) * s.size[axis] >= 0.99f * (s.hi[axis] - s.lo[axis]);
}

// Whether a quad reaching `b` lies at the screen's edge across `axis`, at
// least partly inside, and is no more than half the screen that way: a
// tile at the edge of such a fill.
inline bool at_edge(const Bounds& b, int axis) {
    if (!b.valid || !(b.hi[axis] - b.lo[axis] <= 1.0f)) return false;
    return (b.lo[axis] <= -kEdge[axis] && b.hi[axis] > -1.0f) || (b.hi[axis] >= kEdge[axis] && b.lo[axis] < 1.0f);
}

// How many copies of a tile at the edge go on the fill out to the
// picture's edges, side by side at its own size: `lo`..`hi` where it is
// drawn across `axis` (the picture's normalized device coordinates; the
// box spans -`share`..`share` of them), `before` towards -1 (from the box's
// lower edge), `after` towards 1. At most kMaxCopies each way.
constexpr uint32_t kMaxCopies = 64;
inline void tile_copies(float lo, float hi, float share, int axis, uint32_t& before, uint32_t& after) {
    before = after = 0;
    const float size = hi - lo, edge = share * kEdge[axis];
    if (!(size > 0.0f) || !(share > 0.0f) || !(share < 1.0f)) return;
    const auto copies = [&](float room) {
        // (A thousandth of a tile short counts as there: a fit to the pixel
        // takes no copy past the edge.)
        return room > 0.0f ? static_cast<uint32_t>(std::fmin(std::ceil(room / size - 1e-3f), static_cast<float>(kMaxCopies)))
                           : 0u;
    };
    if (lo <= -edge && hi > -share) before = copies(lo + 1.0f);
    if (hi >= edge && lo < share) after = copies(1.0f - hi);
}

// A band of the 2D layer from edge to edge of the screen (a bar or a line
// under a menu, a shade along the bottom, a plain colour strip), drawn 1:1
// or stretched one way, ended at the box's edges with the picture going on
// beside it; stretched to the picture its middle would stretch too (a
// title on a line). Whether a quad reaching `b` goes from edge to edge
// across `axis`.
inline bool across(const Bounds& b, int axis) {
    return b.valid && b.lo[axis] <= -kEdge[axis] && b.hi[axis] >= kEdge[axis];
}

// What such a band is: light added past the screen's edges is an effect
// sweeping through (the streak behind "K.O.", sliding), which spills as it
// is (kOther), its parts past the screen's edges showing beside the box;
// anything else is a band whose ends go on (kBand).
inline Cover band(const Bounds& b, int axis, bool adds_light) {
    const float pixel = axis == 0 ? 1.0f / 640.0f : 1.0f / 360.0f;
    const bool past = b.lo[axis] < -1.0f - pixel || b.hi[axis] > 1.0f + pixel;
    return adds_light && past ? Cover::kOther : Cover::kBand;
}

// Where a band reaching `lo`..`hi` across the way the picture is wider
// (higher) is drawn as the box shows it, in the picture's normalized device
// coordinates (the box spans -`share`..`share`): `ends`, no further than
// the box's edges. Beyond them, out to the picture's edges, its ends go on
// as the texture is there (its texels at the box's edge, drawn again).
inline void band_ends(float lo, float hi, float share, float ends[2]) {
    ends[0] = std::fmax(lo, -share);
    ends[1] = std::fmin(hi, share);
}

// The scene's finished picture on a quad reaching `b`: whether that shows it
// in a part of the screen (Combot Tuning's screen: a monitor beside the
// lists of moves, drawn over them) and not over all of it, as fights and
// the menus with a room or a stadium behind them do. The interface round
// it then stays: the upscaler must not put its picture over the whole
// screen in the quad's place, and on a picture wider or higher than 16:9
// the quad belongs in the box with the frame it fills. A quad that is not
// known is not one.
inline bool in_part(const Bounds& b) {
    return b.valid && !(b.lo[0] <= -kEdge[0] && b.hi[0] >= kEdge[0] && b.lo[1] <= -kEdge[1] && b.hi[1] >= kEdge[1]);
}

// What such a quad shows of a scene drawn wider or higher than 16:9: its
// 16:9 middle, all the game's own picture has. `uv`: the corners' texture
// coordinates, moved towards their middle; `share`: the 16:9 box's share of
// the picture's width and height.
inline void show_middle(float uv[4][2], const float share[2]) {
    for (int a = 0; a < 2; ++a) {
        float lo = INFINITY, hi = -INFINITY;
        for (int i = 0; i < 4; ++i) lo = std::fmin(lo, uv[i][a]), hi = std::fmax(hi, uv[i][a]);
        const float middle = (lo + hi) / 2;
        for (int i = 0; i < 4; ++i) uv[i][a] = middle + (uv[i][a] - middle) * share[a];
    }
}

// Whether a picture's border is dark all round, black or see-through: a
// logo or a card on black (the CRIWARE logo at boot), which stretched to a
// wider picture would only be squashed, its sides black either way. `data`:
// the picture's level 0 detiled, `ew` x `eh` elements (texels, or the BC
// formats' 4 x 4 blocks) of the hardware format `hw` (the GX2 format's low
// six bits: 8_8_8_8, BC1, BC2, BC3; others are not known: false). The ring
// of elements at its edges is looked at.
inline bool dark_border(uint32_t hw, const uint8_t* data, uint32_t ew, uint32_t eh) {
    constexpr uint32_t k8_8_8_8 = 0x1A, kBc1 = 0x31, kBc2 = 0x32, kBc3 = 0x33;
    constexpr uint32_t kDark = 24; // (of 255)
    const uint32_t bytes = hw == k8_8_8_8 ? 4 : hw == kBc1 ? 8 : hw == kBc2 || hw == kBc3 ? 16 : 0;
    if (bytes == 0 || data == nullptr || ew < 2 || eh < 2) return false;
    const auto u16 = [](const uint8_t* p) { return uint32_t{p[0]} | uint32_t{p[1]} << 8; };
    const auto dark565 = [&](uint32_t c) {
        return (c >> 11) * 255 / 31 <= kDark && ((c >> 5) & 63) * 255 / 63 <= kDark && (c & 31) * 255 / 31 <= kDark;
    };
    // A BC colour block's texels lie between its two RGB565 ends (or are
    // see-through black): dark if both ends are.
    const auto dark_colours = [&](const uint8_t* p) { return dark565(u16(p)) && dark565(u16(p + 2)); };
    const auto dark = [&](const uint8_t* p) {
        if (hw == k8_8_8_8) return std::max({p[0], p[1], p[2]}) <= kDark || p[3] <= kDark;
        if (hw == kBc1) return dark_colours(p);
        bool clear = true; // (its 16 alphas all near 0)
        if (hw == kBc2) {
            for (int i = 0; i < 8; ++i) clear = clear && (p[i] & 0xF) * 17u <= kDark && (p[i] >> 4) * 17u <= kDark;
        } else { // BC3: two alpha ends, 3-bit indices (with ends a0 <= a1, index 7 is 255)
            uint64_t bits = 0;
            for (int i = 0; i < 6; ++i) bits |= uint64_t{p[2 + i]} << (8 * i);
            clear = std::max(p[0], p[1]) <= kDark;
            for (int i = 0; clear && p[0] <= p[1] && i < 16; ++i) clear = ((bits >> (3 * i)) & 7) != 7;
        }
        return clear || dark_colours(p + 8);
    };
    const auto at = [&](uint32_t x, uint32_t y) { return data + (size_t{y} * ew + x) * bytes; };
    for (uint32_t x = 0; x < ew; ++x) {
        if (!dark(at(x, 0)) || !dark(at(x, eh - 1))) return false;
    }
    for (uint32_t y = 1; y + 1 < eh; ++y) {
        if (!dark(at(0, y)) || !dark(at(ew - 1, y))) return false;
    }
    return true;
}

// Whether the quad is drawn over the whole picture rather than in the box.
// A picture of the screen's shape always is, stretched to the picture's
// shape: a 2D screen's background (the select screen's, the Offline menu's
// stadium) fills the screen with no bars, and over the scene a cross-fade
// or a zoom is not cut off at the box's edges. A fill is when the TV image
// already holds a picture as wide as the screen this frame (`wide_under`:
// the scene's, or such a background), which it would else leave showing
// beside the box: a fade, a flash, a cut to black. Over nothing wide the
// fill keeps the box and the bars stay black (a white fill behind the title
// screen's movie would show beside it as white bars). So does a picture on
// a dark border (kCard: a logo on black, not stretched), which over a wide
// picture covers it as a fill would. Others keep the box.
inline bool over_whole_picture(Cover cover, bool wide_under) {
    return cover == Cover::kPicture || (wide_under && (cover == Cover::kFill || cover == Cover::kCard));
}

// Whether the quad spills out of the box: an effect past the screen's
// edges over a wide picture (kOther: a word zooming in past them, as "K.O."
// does, a streak of light flying in) is drawn at the box's scale but not
// cut at its edges, which showed as a word or a streak ending in straight
// lines in mid-picture.
// A tile at the edge of a fill of tiles (kTile) spills too, with copies of
// itself out to the picture's edges, and a band (kBand) with its ends drawn
// on to them (Renderer::out_of_box): the fill goes on at its own density,
// the band at its own size, neither stretched.
inline bool spills(Cover cover, bool wide_under) {
    return wide_under && (cover == Cover::kOther || cover == Cover::kTile || cover == Cover::kBand);
}

// The matrix (4 x 4, row vectors) of such a quad, for a viewport over the
// whole picture rather than the box: x (y) scaled by the box's share of the
// picture's width (height), `kx` (`ky`). A point lands where the box put it;
// what is past the box's edges is drawn rather than cut off.
inline void into_box(float m[4][4], float kx, float ky) {
    for (int r = 0; r < 4; ++r) {
        m[r][0] *= kx;
        m[r][1] *= ky;
    }
}

} // namespace cafe::gpu::screen_cover
