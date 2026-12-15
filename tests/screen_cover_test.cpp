// What a quad of the 2D layer covers of the screen (gpu/screen_cover.h): its
// corners through Lumen's matrix to the screen's coordinates, and what of it
// is drawn over a whole picture wider than 16:9 rather than in the 16:9 box.

#include "gpu/screen_cover.h"

#include <cmath>
#include <cstdio>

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
    check(classify(whole, true, 512, 512, 0.625f, 0.625f) == Cover::kOther, "part of a square texture");
    Bounds bad = whole;
    bad.valid = false;
    check(classify(bad, false, 0, 0, 0, 0) == Cover::kPart, "not known");
}

void decisions() {
    check(over_whole_picture(Cover::kFill, true), "a fade over the scene");
    check(!over_whole_picture(Cover::kFill, false), "a fill on a 2D-only screen (behind the title's movie): the box");
    check(over_whole_picture(Cover::kPicture, true), "a picture over the scene");
    check(!over_whole_picture(Cover::kPicture, false), "a 2D screen's background: the box");
    check(!over_whole_picture(Cover::kOther, true) && !over_whole_picture(Cover::kPart, true), "the rest: the box");
}

// A word made big over the scene spills out of the box, at the box's scale:
// with the matrix scaled into the box and a viewport over the whole picture,
// every point lands where the box's viewport put it.
void spilling() {
    check(spills(Cover::kOther, true), "a word made big over the scene spills");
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

} // namespace

int main() {
    bounds();
    kinds();
    decisions();
    spilling();
    if (g_failures) return 1;
    std::printf("screen_cover_test: all passed\n");
    return 0;
}
