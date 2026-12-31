// What a quad of the 2D layer covers of the screen (gpu/screen_cover.h): its
// corners through Lumen's matrix to the screen's coordinates, and what of it
// is drawn over a whole picture wider than 16:9 rather than in the 16:9 box.

#include "gpu/screen_cover.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {
using namespace cafe::gpu::screen_cover;

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool near(float a, float b) { return std::fabs(a - b) <= 1e-4f; }

// A 2D matrix as Lumen's (row vectors): pixels of a 1280x720 screen, y down,
// to -1..1 (y up), with a zoom about the middle.
void matrix(float m[4][4], float zoom = 1.0f) {
    const float k[4][4] = {{zoom * 2.0f / 1280, 0, 0, 0}, {0, -zoom * 2.0f / 720, 0, 0}, {0, 0, 1, 0}, {-zoom, zoom, 0, 1}};
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) m[r][c] = k[r][c];
}

// A strip's corners for the rectangle x0,y0 - x1,y1 in pixels.
void quad(float v[4][4], float x0, float y0, float x1, float y1) {
    const float corners[4][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
    for (int i = 0; i < 4; ++i) {
        v[i][0] = corners[i][0], v[i][1] = corners[i][1], v[i][2] = 0, v[i][3] = 1;
    }
}

void bounds() {
    float m[4][4], v[4][4];
    matrix(m);
    quad(v, 0, 0, 1280, 720);
    Bounds b = ndc_bounds(v, m);
    check(b.valid && near(b.lo[0], -1) && near(b.hi[0], 1) && near(b.lo[1], -1) && near(b.hi[1], 1), "whole screen");
    quad(v, 320, 180, 960, 540);
    b = ndc_bounds(v, m);
    check(near(b.lo[0], -0.5f) && near(b.hi[0], 0.5f) && near(b.lo[1], -0.5f) && near(b.hi[1], 0.5f), "middle quarter");
    matrix(m, 3.5f); // (a picture zoomed past the screen's edges)
    quad(v, 0, 0, 1280, 720);
    b = ndc_bounds(v, m);
    check(b.lo[0] < -3 && b.hi[0] > 3, "zoomed");
    matrix(m);
    v[2][3] = 0; // (a corner at infinity)
    check(!ndc_bounds(v, m).valid, "w = 0");
}

// The scene's picture over the whole screen, or in a part of it (Combot
// Tuning's monitor): there the upscaler leaves the screen round it alone.
void parts() {
    float m[4][4], v[4][4];
    matrix(m);
    quad(v, 0, 0, 1280, 720);
    check(!in_part(ndc_bounds(v, m)), "a fight's scene is over the whole screen");
    quad(v, 1, 1, 1279, 719);
    check(!in_part(ndc_bounds(v, m)), "a pixel short of the edges: the whole screen");
    quad(v, -40, -22, 1320, 742);
    check(!in_part(ndc_bounds(v, m)), "past the edges: the whole screen");
    quad(v, 655, 94, 1167, 382);
    check(in_part(ndc_bounds(v, m)), "a monitor beside a list");
    quad(v, 0, 0, 1280, 360);
    check(in_part(ndc_bounds(v, m)), "as wide as the screen, half as high");
    quad(v, 640, 0, 1280, 720);
    check(in_part(ndc_bounds(v, m)), "as high as the screen, half as wide");
    v[2][3] = 0;
    check(!in_part(ndc_bounds(v, m)), "not known: as before, the whole screen");
}

// What a monitor in the 16:9 box shows of a scene drawn wider or higher.
void middles() {
    const auto corners = [](float uv[4][2], float u0, float v0, float u1, float v1) {
        const float k[4][2] = {{u0, v0}, {u1, v0}, {u0, v1}, {u1, v1}};
        for (int i = 0; i < 4; ++i) uv[i][0] = k[i][0], uv[i][1] = k[i][1];
    };
    float uv[4][2];
    corners(uv, 0, 0, 1, 1);
    const float same[2] = {1, 1};
    show_middle(uv, same);
    check(near(uv[0][0], 0) && near(uv[3][0], 1) && near(uv[0][1], 0) && near(uv[3][1], 1), "16:9: all of it");
    const float wide[2] = {0.8f, 1}; // (20:9)
    show_middle(uv, wide);
    check(near(uv[0][0], 0.1f) && near(uv[1][0], 0.9f) && near(uv[2][0], 0.1f) && near(uv[3][0], 0.9f), "20:9: a tenth less at each side");
    check(near(uv[0][1], 0) && near(uv[3][1], 1), "20:9: all its height");
    corners(uv, 1, 1, 0, 0); // (turned round: it stays so)
    const float high[2] = {1, 0.9f}; // (16:10)
    show_middle(uv, high);
    check(near(uv[0][0], 1) && near(uv[3][0], 0) && near(uv[0][1], 0.95f) && near(uv[3][1], 0.05f), "16:10: less above and below");
}

void kinds() {
    float m[4][4], v[4][4];
    matrix(m);
    quad(v, 0, 0, 1280, 720);
    const Bounds whole = ndc_bounds(v, m);
    quad(v, -1.0f, 0.5f, 1278.2f, 718.0f); // (a pixel or two off the edges: still the whole screen)
    const Bounds almost = ndc_bounds(v, m);
    quad(v, 0, 0, 1275.0f, 720); // (5 pixels short of the right edge: part)
    const Bounds short_x = ndc_bounds(v, m);
    quad(v, 0, 4.0f, 1280, 720); // (4 short of the top: part)
    const Bounds short_y = ndc_bounds(v, m);
    quad(v, 0, 0, 1280, 700); // (a band 20 pixels short at the bottom: part)
    const Bounds band = ndc_bounds(v, m);
    check(classify(whole, false, 0, 0, 0, 0) == Cover::kFill, "fade: no texture");
    check(classify(almost, false, 0, 0, 0, 0) == Cover::kFill, "fade a little short of the edges");
    check(classify(band, false, 0, 0, 0, 0) == Cover::kPart, "a band");
    check(classify(short_x, false, 0, 0, 0, 0) == Cover::kPart, "5 pixels short at the right");
    check(classify(short_y, false, 0, 0, 0, 0) == Cover::kPart, "4 pixels short at the top");
    check(classify(almost, true, 1280, 720, 1, 1) == Cover::kPicture, "a picture a pixel off the middle");
    check(classify(whole, true, 1280, 720, 1, 1) == Cover::kPicture, "a 1280x720 picture");
    check(classify(whole, true, 1024, 576, 1, 1) == Cover::kPicture, "a 1024x576 picture");
    check(classify(whole, true, 1280, 720, 0.5f, 1) == Cover::kOther, "half of a picture, stretched");
    check(classify(whole, true, 720, 168, 1, 1) == Cover::kOther, "a word made big");
    // Past an edge of the screen: made big (a word, a glow, a streak flying
    // in) or 1:1 (the layout sliding in).
    quad(v, -1158, 14, 2477, 565); // (GET READY's "READY" zooming, 528x80 at 6.9 times)
    check(classify(ndc_bounds(v, m), true, 528, 80, 1, 1) == Cover::kOther, "a word zooming past both sides");
    quad(v, 441, 320, 1952, 536); // (the VS screen's glow, 560x80 at 2.7 times, out at the right)
    check(classify(ndc_bounds(v, m), true, 560, 80, 1, 1) == Cover::kOther, "a glow past the right edge");
    quad(v, -1094, 378, 173, 414); // (a line: 4 x 36 texels of a 512x512 texture stretched 1267 wide)
    check(classify(ndc_bounds(v, m), true, 512, 512, 0.0078f, 0.0703f) == Cover::kPart, "a line sliding in: the box");
    check(classify(ndc_bounds(v, m), true, 512, 512, 0.0078f, 0.0703f, true) == Cover::kOther,
          "a streak of light flying in (added to what is under it)");
    quad(v, -725, 383, 1365, 410); // (the VS screen's streak: 200 x 28 texels drawn 2090 wide, light)
    check(classify(ndc_bounds(v, m), true, 512, 512, 0.39f, 0.0547f, true) == Cover::kOther, "a streak past both sides");
    quad(v, -909, 104, -745, 268); // (the select screen's portrait glow, 164x164 at its size, waiting off the screen)
    check(classify(ndc_bounds(v, m), true, 512, 512, 0.32f, 0.32f, true) == Cover::kPart,
          "light at its size off the screen: the box");
    quad(v, -140, 64, 1420, 109); // (GET READY's top band: 260 x 32 texels at 6 x 1.4 times)
    check(classify(ndc_bounds(v, m), true, 512, 256, 0.508f, 0.125f) == Cover::kPart, "a band stretched one way: the box");
    quad(v, -826, 25, 2106, 695); // (K.O. zooming, 892x100 at 3.3 x 6.7 times, short of the top and bottom)
    check(classify(ndc_bounds(v, m), true, 892, 100, 1, 1) == Cover::kOther, "K.O. made big, taller than wide");
    quad(v, -36, 233, 546, 346); // (GET READY's glow, settling: 412 x 80 texels at 1.41 times)
    check(classify(ndc_bounds(v, m), true, 512, 512, 0.8047f, 0.1563f) == Cover::kOther, "a glow a little past the edge");
    quad(v, -44, 76, 1324, 98); // (the main menu's band, 64 x 22 texels 1368 wide, past both sides)
    check(classify(ndc_bounds(v, m), true, 256, 256, 0.25f, 0.0859f) == Cover::kPart, "a band: the box");
    quad(v, -787, 493, 13, 608); // (a menu's panel sliding in, 800x116 at its size)
    check(classify(ndc_bounds(v, m), true, 800, 116, 1, 1) == Cover::kPart, "a panel sliding in: the box");
    quad(v, -787, 493, 173, 632); // (the same at 1.2 times both ways: short of 1.25)
    check(classify(ndc_bounds(v, m), true, 800, 116, 1, 1) == Cover::kPart, "a panel at 1.2 times: the box");
    quad(v, 1267, 54, 1623, 666); // (a VS screen portrait, 356x612, partly past the right edge)
    check(classify(ndc_bounds(v, m), true, 356, 612, 1, 1) == Cover::kPart, "a portrait past the edge: the box");
    quad(v, 100, 100, 1100, 300); // (a word at twice its size inside the screen)
    check(classify(ndc_bounds(v, m), true, 500, 100, 1, 1) == Cover::kPart, "a big word inside the screen");
    quad(v, -200, 100, 1500, 300); // (a plain colour band past both sides)
    check(classify(ndc_bounds(v, m), false, 0, 0, 0, 0) == Cover::kPart, "a colour band past the sides");
    check(classify(whole, true, 512, 512, 0.625f, 0.625f) == Cover::kOther, "part of a square texture");
    Bounds bad = whole;
    bad.valid = false;
    check(classify(bad, false, 0, 0, 0, 0) == Cover::kPart, "not known");
}

void decisions() {
    check(over_whole_picture(Cover::kFill, true), "a fade over the scene or a 2D screen's background");
    check(!over_whole_picture(Cover::kFill, false), "a fill over nothing wide (behind the title's movie): the box");
    check(over_whole_picture(Cover::kPicture, true), "a picture over the scene");
    check(over_whole_picture(Cover::kPicture, false), "a 2D screen's background: the whole picture");
    check(!over_whole_picture(Cover::kCard, false), "a logo on black over nothing wide: the box, not stretched");
    check(over_whole_picture(Cover::kCard, true), "a logo on black over the scene: the whole picture");
    check(!over_whole_picture(Cover::kOther, true) && !over_whole_picture(Cover::kPart, true) &&
              !over_whole_picture(Cover::kOther, false) && !over_whole_picture(Cover::kPart, false),
          "the rest: the box");
}

// Pictures of w x h elements of `bytes` each, every element `inside`, the
// ring at the edges `edge`.
std::vector<uint8_t> picture(uint32_t w, uint32_t h, std::vector<uint8_t> edge, std::vector<uint8_t> inside) {
    std::vector<uint8_t> out;
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const bool on_edge = x == 0 || y == 0 || x == w - 1 || y == h - 1;
            out.insert(out.end(), on_edge ? edge.begin() : inside.begin(), on_edge ? edge.end() : inside.end());
        }
    }
    return out;
}

void borders() {
    constexpr uint32_t k8_8_8_8 = 0x1A, kBc1 = 0x31, kBc2 = 0x32, kBc3 = 0x33, k5_6_5 = 0x08;
    // BC1 blocks: two RGB565 ends (little-endian), 2-bit indices.
    const std::vector<uint8_t> black1 = {0, 0, 0, 0, 0, 0, 0, 0}, white1 = {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0};
    const std::vector<uint8_t> grey1 = {0x41, 0x08, 0x41, 0x08, 0, 0, 0, 0}; // (8, 8, 8 of 255: near black)
    const std::vector<uint8_t> red1 = {0x00, 0xF8, 0x00, 0x00, 0, 0, 0, 0};  // (one end bright red)
    auto p = picture(320, 180, black1, white1);
    check(dark_border(kBc1, p.data(), 320, 180), "BC1: a logo on black");
    p = picture(320, 180, grey1, white1);
    check(dark_border(kBc1, p.data(), 320, 180), "BC1: on near black");
    p = picture(320, 180, red1, white1);
    check(!dark_border(kBc1, p.data(), 320, 180), "BC1: a red border");
    p = picture(320, 180, black1, white1);
    std::copy(white1.begin(), white1.end(), p.begin() + (size_t{90} * 320 + 319) * 8); // (one block at the right edge)
    check(!dark_border(kBc1, p.data(), 320, 180), "BC1: one bright block at the right edge");
    p = picture(320, 180, white1, black1);
    check(!dark_border(kBc1, p.data(), 320, 180), "BC1: a background reaching its edges");
    // BC3: alpha ends + 3-bit indices, then a BC1 colour block.
    std::vector<uint8_t> clear3 = {0, 0, 0, 0, 0, 0, 0, 0};
    clear3.insert(clear3.end(), white1.begin(), white1.end());
    std::vector<uint8_t> opaque3 = {255, 255, 0, 0, 0, 0, 0, 0};
    opaque3.insert(opaque3.end(), white1.begin(), white1.end());
    std::vector<uint8_t> six3 = {0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}; // (ends 0 <= 0: index 7 is 255)
    six3.insert(six3.end(), white1.begin(), white1.end());
    p = picture(320, 180, clear3, opaque3);
    check(dark_border(kBc3, p.data(), 320, 180), "BC3: see-through at the edges");
    p = picture(320, 180, six3, opaque3);
    check(!dark_border(kBc3, p.data(), 320, 180), "BC3: alpha 255 at the edges (six-alpha block)");
    p = picture(320, 180, opaque3, clear3);
    check(!dark_border(kBc3, p.data(), 320, 180), "BC3: opaque white at the edges");
    // BC2: 4-bit alphas, then a BC1 colour block.
    std::vector<uint8_t> clear2(8, 0), opaque2(8, 0xFF);
    clear2.insert(clear2.end(), white1.begin(), white1.end());
    opaque2.insert(opaque2.end(), white1.begin(), white1.end());
    p = picture(320, 180, clear2, opaque2);
    check(dark_border(kBc2, p.data(), 320, 180), "BC2: see-through at the edges");
    p = picture(320, 180, opaque2, clear2);
    check(!dark_border(kBc2, p.data(), 320, 180), "BC2: opaque white at the edges");
    // 8_8_8_8 texels.
    p = picture(1280, 720, {0, 0, 0, 255}, {255, 255, 255, 255});
    check(dark_border(k8_8_8_8, p.data(), 1280, 720), "8_8_8_8: opaque black at the edges");
    p = picture(1280, 720, {255, 255, 255, 0}, {255, 255, 255, 255});
    check(dark_border(k8_8_8_8, p.data(), 1280, 720), "8_8_8_8: see-through at the edges");
    p = picture(1280, 720, {200, 30, 30, 255}, {0, 0, 0, 255});
    check(!dark_border(k8_8_8_8, p.data(), 1280, 720), "8_8_8_8: a red border");
    check(!dark_border(k5_6_5, p.data(), 1280, 720) && !dark_border(kBc1, nullptr, 320, 180),
          "formats not known, no data: not dark");
}

// A word made big over a wide picture spills out of the box, at the box's
// scale: with the matrix scaled into the box and a viewport over the whole
// picture, every point lands where the box's viewport put it.
void spilling() {
    check(spills(Cover::kOther, true), "a word made big over the scene or a background spills");
    check(!spills(Cover::kCard, true), "a logo on black does not spill");
    check(!spills(Cover::kOther, false) && !spills(Cover::kFill, true) && !spills(Cover::kPicture, true) &&
              !spills(Cover::kPart, true),
          "nothing else spills");
    const float picture_w = 2560, box_w = 1280, picture_h = 800, box_h = 720; // (a box both ways, for the test)
    float m[4][4], v[4][4];
    matrix(m, 3.0f);
    quad(v, 100, 50, 1200, 650);
    const Bounds in_box = ndc_bounds(v, m);
    into_box(m, box_w / picture_w, box_h / picture_h);
    const Bounds whole = ndc_bounds(v, m);
    for (int a = 0; a < 2; ++a) {
        const float box = a == 0 ? box_w : box_h, pic = a == 0 ? picture_w : picture_h, at = (pic - box) / 2;
        for (int end = 0; end < 2; ++end) {
            const float n_box = end ? in_box.hi[a] : in_box.lo[a], n_whole = end ? whole.hi[a] : whole.lo[a];
            const float by_box = at + (n_box + 1) / 2 * box, by_picture = (n_whole + 1) / 2 * pic;
            check(std::fabs(by_box - by_picture) < 0.01f, "the same pixel by the box or by the whole picture");
        }
    }
}

// A fill made of tiles (the PAINT screens' dots: 32 x 32 pixel quads of one
// cell of an atlas side by side over the screen): its tiles at the screen's
// edges are found, and their copies go on to a wider (higher) picture's
// edges at the fill's own size, on its grid.
void tiles() {
    float m[4][4], v[4][4];
    matrix(m);
    Spread grid, band, middle;
    for (int y = 0; y < 736; y += 32) {
        for (int x = 0; x < 1280; x += 32) {
            quad(v, x, y, x + 32, y + 32);
            grid.add(ndc_bounds(v, m));
            if (y == 320) band.add(ndc_bounds(v, m));
        }
    }
    for (int i = 0; i < 20; ++i) {
        quad(v, 400 + 16 * i, 300, 432 + 16 * i, 332);
        middle.add(ndc_bounds(v, m));
    }
    check(grid.count == 920 && tiles_across(grid, 0) && tiles_across(grid, 1), "a grid of tiles over the screen");
    check(tiles_across(band, 0) && !tiles_across(band, 1), "a row of tiles across the screen");
    check(!tiles_across(middle, 0) && !tiles_across(middle, 1), "a piece drawn 20 times in the middle");
    Spread few;
    for (int x = 0; x < 1280; x += 200) {
        quad(v, x, 0, x + 32, 32);
        few.add(ndc_bounds(v, m));
    }
    check(few.count == 7 && !tiles_across(few, 0), "7 copies: not a fill");
    Spread icons; // (12 icons of 64 pixels, 112 apart: gaps between them)
    for (int x = 0; x < 1280; x += 112) {
        quad(v, x > 1216 ? 1216 : x, 600, (x > 1216 ? 1216 : x) + 64, 664);
        icons.add(ndc_bounds(v, m));
    }
    check(icons.count == 12 && !tiles_across(icons, 0), "a row of icons with gaps: not a fill");
    Spread parts[2]; // (a fill drawn over two frames' counts: put together)
    for (int x = 0; x < 1280; x += 32) {
        quad(v, x, 0, x + 32, 32);
        parts[x < 640].add(ndc_bounds(v, m));
    }
    check(!tiles_across(parts[0], 0) && !tiles_across(parts[1], 0), "half a row each");
    parts[0].add(parts[1]);
    check(tiles_across(parts[0], 0), "the halves together");

    quad(v, 0, 64, 32, 96);
    check(at_edge(ndc_bounds(v, m), 0) && !at_edge(ndc_bounds(v, m), 1), "a tile at the left edge");
    quad(v, 1248, 64, 1280, 96);
    check(at_edge(ndc_bounds(v, m), 0), "a tile at the right edge");
    quad(v, 1260, 64, 1292, 96);
    check(at_edge(ndc_bounds(v, m), 0), "a tile across the right edge");
    quad(v, 64, 688, 96, 720);
    check(at_edge(ndc_bounds(v, m), 1) && !at_edge(ndc_bounds(v, m), 0), "a tile at the bottom edge");
    quad(v, 640, 64, 672, 96);
    check(!at_edge(ndc_bounds(v, m), 0), "a tile in the middle");
    quad(v, -64, 64, -32, 96);
    check(!at_edge(ndc_bounds(v, m), 0), "a tile wholly past the left edge");
    quad(v, 0, 64, 700, 96);
    check(!at_edge(ndc_bounds(v, m), 0), "more than half the screen: not a tile");

    // Copies, in the picture's coordinates (the box spans -share..share):
    // they reach the picture's edges and lie on the fill's grid.
    const auto picture = [&](float x0, float x1, float share, uint32_t& before, uint32_t& after) {
        tile_copies((x0 / 640.0f - 1.0f) * share, (x1 / 640.0f - 1.0f) * share, share, 0, before, after);
    };
    for (const float pic_w : {1600.0f, 1706.0f, 2560.0f, 1280.0f * 1.25f}) {
        const float share = 1280.0f / pic_w, side = (pic_w - 1280.0f) / 2; // (pixels beside the box)
        uint32_t before = 0, after = 0;
        picture(0, 32, share, before, after);
        check(after == 0 && before * 32.0f >= side && (before - 1) * 32.0f < side, "the left edge's tile: copies to the left edge");
        picture(1248, 1280, share, before, after);
        check(before == 0 && after * 32.0f >= side && (after - 1) * 32.0f < side, "the right edge's tile: to the right edge");
        picture(1260, 1292, share, before, after);
        check(before == 0 && after * 32.0f >= side - 12 && (after - 1) * 32.0f < side - 12, "a tile across the edge");
        picture(640, 672, share, before, after);
        check(before == 0 && after == 0, "a tile in the middle: none");
    }
    uint32_t before = 0, after = 0;
    tile_copies(0.5f * 0.9f, (0.5f + 64.0f / 360.0f) * 0.9f, 0.9f, 1, before, after); // (16:10: not at an edge)
    check(before == 0 && after == 0, "16:10, a tile inside: none");
    tile_copies((1.0f - 32.0f / 360.0f) * 0.9f, 0.9f, 0.9f, 1, before, after); // (16:10, at the top: 40 rows beside)
    check(before == 0 && after == 2, "16:10, a tile at the edge: two rows of 32 cover the 40 beside the box");
    tile_copies(-0.5f, -0.5f + 1e-6f, 0.5f, 0, before, after);
    check(before == kMaxCopies, "a tiny tile: at most kMaxCopies");
    tile_copies(-1.0f, -0.95f, 1.0f, 0, before, after);
    check(before == 0 && after == 0, "a 16:9 picture: none");

    check(spills(Cover::kTile, true) && !spills(Cover::kTile, false), "a tile at the fill's edge spills over a wide picture");
}

// A band from edge to edge of the screen (a line under a menu, a shade along
// the bottom): found, and drawn as the box shows it, its ends going on.
void bands() {
    float m[4][4], v[4][4];
    matrix(m);
    quad(v, 0, 660, 1280, 712); // (the Gallery's line, 1280 x 52 at 1:1)
    const Bounds line = ndc_bounds(v, m);
    check(across(line, 0) && !across(line, 1), "a line from edge to edge");
    check(classify(line, true, 1280, 52, 1, 1) == Cover::kPart, "... is part of the screen (classify)");
    quad(v, -44, 640, 1324, 662); // (the main menu's band: 64 x 22 texels drawn 1368 x 22)
    check(across(ndc_bounds(v, m), 0) && classify(ndc_bounds(v, m), true, 256, 256, 0.25f, 0.086f) == Cover::kPart,
          "a band past both edges, stretched one way");
    quad(v, 0.1f, 600, 1279.9f, 712); // (a tenth of a pixel short of each edge)
    check(across(ndc_bounds(v, m), 0), "a band a tenth of a pixel short");
    quad(v, 6, 600, 1280, 712);
    check(!across(ndc_bounds(v, m), 0), "6 pixels short at the left: not from edge to edge");
    quad(v, 600, 0, 680, 720);
    check(across(ndc_bounds(v, m), 1) && !across(ndc_bounds(v, m), 0), "a column from top to bottom (16:10's way)");
    float ends[2];
    band_ends(-1.0f * 0.5f, 1.0f * 0.5f, 0.5f, ends);
    check(near(ends[0], -0.5f) && near(ends[1], 0.5f), "32:9: the band in the box, its ends on from the box's edges");
    band_ends(-1.069f * 0.8f, 1.069f * 0.8f, 0.8f, ends);
    check(near(ends[0], -0.8f) && near(ends[1], 0.8f), "a band past the screen's edges: cut at the box's edges, then on");
    band_ends(-0.9998f * 0.8f, 0.9998f * 0.8f, 0.8f, ends);
    check(ends[0] > -0.8f && ends[1] < 0.8f, "a band short of the edges: its own ends");
    quad(v, -256, 310, 1344, 410); // (the streak behind K.O.: 1280 x 100 at 1.25 times, sliding, adding light)
    check(band(ndc_bounds(v, m), 0, true) == Cover::kOther, "added light past the edges: an effect, spills as it is");
    check(band(ndc_bounds(v, m), 0, false) == Cover::kBand, "blended over, past the edges: a band");
    check(band(line, 0, true) == Cover::kBand && band(line, 0, false) == Cover::kBand, "at the edges: a band either way");
    check(spills(Cover::kBand, true) && !spills(Cover::kBand, false), "a band spills over a wide picture");
    check(!over_whole_picture(Cover::kBand, true), "... at the box's scale");
    check(!over_whole_picture(Cover::kTile, true) && !over_whole_picture(Cover::kTile, false), "... at the box's scale");
}

} // namespace

int main() {
    bounds();
    borders();
    parts();
    middles();
    kinds();
    decisions();
    spilling();
    tiles();
    bands();
    if (g_failures) return 1;
    std::printf("screen_cover_test: all passed\n");
    return 0;
}
