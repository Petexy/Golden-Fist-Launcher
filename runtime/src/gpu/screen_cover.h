// What a quad of the title's 2D layer covers of the screen.
//
// On a picture wider or higher than 16:9 the 2D layer (Lumen's HUD, menus,
// texts) is drawn in a 16:9 box in its middle (gpu/vulkan/renderer.h,
// Renderer::boxed). A quad over the whole screen is not part of that layout
// but of the screen: a fade, a flash, a cut to black, which must cover the
// whole picture or it shows as a dark or bright box with the scene beside
// it. Renderer::whole_screen (draw.cpp) finds the quad's corners in guest
// memory and asks these functions; they need no GPU, so tests can.

#pragma once

#include <cmath>
#include <cstdint>

namespace cafe::gpu::screen_cover {

enum class Cover : uint8_t {
    kPart,    // part of the screen (or not known): the box
    kFill,    // the whole screen in one colour, no texture (a fade, a flash, a cut)
    kPicture, // the whole screen with a picture of its shape, all of it shown (a cross-fade, a zoom)
    kOther,   // the whole screen with something else made big (a word zooming past)
};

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
// `width` x `height` texels, `uv_w` x `uv_h` of it (1 = all of it, once).
inline Cover classify(const Bounds& b, bool textured, uint32_t width, uint32_t height, float uv_w, float uv_h) {
    // The screen's edges, give or take 3 of its 1280 x 720 pixels (Lumen sets
    // the select screen's background 0.9 pixels left of the middle).
    constexpr float kEdge[2] = {1.0f - 3.0f / 640.0f, 1.0f - 3.0f / 360.0f};
    if (!b.valid || !(b.lo[0] <= -kEdge[0] && b.hi[0] >= kEdge[0] && b.lo[1] <= -kEdge[1] && b.hi[1] >= kEdge[1])) {
        return Cover::kPart;
    }
    if (!textured) return Cover::kFill;
    // A picture of the screen's shape (16:9 give or take: 1280x720, 1024x576,
    // 960x544), all of it on the quad.
    const float shape = height ? static_cast<float>(width) / static_cast<float>(height) : 0.0f;
    if (width >= 960 && shape > 1.6f && shape < 1.95f && uv_w > 0.9f && uv_h > 0.9f) return Cover::kPicture;
    return Cover::kOther;
}

// Whether the quad is drawn over the whole picture rather than in the box:
// a fill or a picture of the screen's shape when the TV image already holds
// a picture as wide as the screen this frame (the scene's: `scene_under`),
// which it would else leave showing beside the box. On a 2D-only screen it
// keeps the box: there the bars are black and stay so (a white fill behind
// the title screen's movie would show beside it as white bars), and a
// picture is that screen's own background. Others always keep the box.
inline bool over_whole_picture(Cover cover, bool scene_under) {
    return scene_under && (cover == Cover::kFill || cover == Cover::kPicture);
}

// Whether the quad spills out of the box: something made big over the
// scene (a word zooming in past the screen's edges, as "K.O." does) is
// drawn at the box's scale but not cut at its edges, which over a wider
// picture showed as a word ending in two straight lines in mid-picture.
inline bool spills(Cover cover, bool scene_under) { return scene_under && cover == Cover::kOther; }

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
