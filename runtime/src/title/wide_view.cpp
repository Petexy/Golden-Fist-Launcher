// The scene's view on a screen that is not 16:9 (display.ini's `picture =
// fill`): the renderer draws a picture of the screen's shape
// (gpu/vulkan/renderer.h), and the title's camera sees as much more of the
// world as that picture is wider (the same height of the world: Hor+) or
// higher (the same width: Vert+). Its 16:9 middle shows what the 16:9
// picture shows; the HUD stays there.
//
// A camera keeps its projection at +0xA0 and its view-projection at +0x60
// (4 x 4, row vectors: clip = (x, y, z, 1) x M), the picture's shape it was
// made for at +0x50 (16:9). The camera's update (sub_0878CA8C, r3 the
// camera + 0x10) makes both every frame: the projection from the field of
// view and +0x50, the view-projection from it and the view. After it, the
// projection's x scale (Vert+: y) is set for the picture's shape, and the
// view-projection's x column (y) scaled the same (unless the update left
// the projection as it was set, and made the view-projection from it
// already). The title updates several cameras each frame and draws the
// scene with one of them: the fight's render camera (*(*(*0x1084FEBC + 732)
// + 392)), but in the intros, the round call ("ROUND 1", "FIGHT") and the
// customization screens others; widening only the render camera left
// those shots drawn with the 16:9 projection, stretched across the wider
// picture, and the view jumped wider as the fight began. Every camera the
// update makes for a 16:9 picture is widened, and the render camera as
// before.
// Everything after it sees the wider camera: the scene's culling (sub_050F54E4
// reads both), its draws, the effects. The camera's logic, which places it,
// goes by its field of view and +0x50, which stay as they are (sub_05F3BF98,
// sub_05FBC2EC): the camera moves exactly as on a 16:9 screen, and nothing
// the fight does depends on what is drawn.

#include "cafe/ppc_ops.h"
#include "gpu/gpu.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

namespace ppc = cafe::ppc;

constexpr uint32_t kCameraHolder = 0x1084FEBC, kCameraManager = 732, kRenderCamera = 392;
constexpr uint32_t kAspect = 0x50, kViewProjection = 0x60, kProjection = 0xA0;

float ldf(uint8_t* base, uint32_t address) {
    const uint32_t v = ppc::ld32(base, address);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

void stf(uint8_t* base, uint32_t address, float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    ppc::st32(base, address, v);
}

uint32_t render_camera(uint8_t* base) {
    const uint32_t holder = ppc::ld32(base, kCameraHolder);
    const uint32_t manager = holder ? ppc::ld32(base, holder + kCameraManager) : 0;
    return manager ? ppc::ld32(base, manager + kRenderCamera) : 0;
}

// The projection's x and y scales as the title made them (`made`) and as
// this file set them (`set`), for the camera at `camera`: set ones still
// in its projection are ours, others the title's. One for each camera
// (the title has a handful; the oldest is given up past kCameras).
struct Widened {
    uint32_t camera = 0;
    float made[2] = {}, set[2] = {};
};
constexpr int kCameras = 16;
Widened g_widened[kCameras];
int g_next = 0;

Widened& widened(uint32_t camera) {
    for (Widened& w : g_widened) {
        if (w.camera == camera) return w;
    }
    Widened& w = g_widened[g_next];
    g_next = (g_next + 1) % kCameras;
    w = {camera, {}, {}};
    return w;
}

bool near(float a, float b) { return std::fabs(a - b) <= 1e-4f * std::fabs(b); }

void widen(uint8_t* base, uint32_t camera) {
    const float picture = cafe::gpu::picture_aspect();
    if (camera < 0x10000000u || camera >= 0x50000000u) return; // (the title's heap: anything else is not a camera)
    float p[2] = {ldf(base, camera + kProjection), ldf(base, camera + kProjection + 20)}; // [0][0], [1][1]
    if (!(p[0] > 0 && p[1] > 0 && std::isfinite(p[0]) && std::isfinite(p[1]))) return;
    Widened& w = widened(camera);
    const bool ours = near(p[0], w.set[0]) && near(p[1], w.set[1]);
    const float made[2] = {ours ? w.made[0] : p[0], ours ? w.made[1] : p[1]};
    // The shape the title made it for: its own aspect, checked against the
    // projection (a camera of another make is left alone), and the TV
    // picture's, 16:9 (a camera for a target of another shape, a shadow's
    // or a reflection's, is left alone too).
    const float shape = ldf(base, camera + kAspect);
    if (!near(shape, 16.0f / 9.0f) || !near(made[1] / made[0], shape)) return;
    float want[2] = {made[0], made[1]};
    if (std::fabs(picture / shape - 1.0f) > 0.003f) {
        if (picture > shape) want[0] = made[1] / picture; // wider: the same height of the world
        else want[1] = made[0] * picture;                 // higher: the same width
    }
    if (want[0] == p[0] && want[1] == p[1]) return;
    // The view-projection was made from the projection as it is: its x and
    // y columns scale with the projection's x and y scales.
    for (int axis = 0; axis < 2; ++axis) {
        if (want[axis] == p[axis]) continue;
        const float k = want[axis] / p[axis];
        stf(base, camera + kProjection + 20 * axis, want[axis]);
        for (int row = 0; row < 4; ++row) {
            const uint32_t at = camera + kViewProjection + 16 * row + 4 * axis;
            stf(base, at, ldf(base, at) * k);
        }
    }
    w = {camera, {made[0], made[1]}, {want[0], want[1]}};
    static const bool trace = std::getenv("TTT2_TRACE_WIDE") != nullptr;
    static float said[3] = {};
    if (trace && (said[0] != p[0] || said[1] != p[1] || said[2] != picture)) {
        said[0] = p[0], said[1] = p[1], said[2] = picture;
        std::fprintf(stderr, "ttt2: wide view: camera %08X projection %g %g -> %g %g (picture %g, made for %g)\n",
                     camera, static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(want[0]),
                     static_cast<double>(want[1]), static_cast<double>(picture), static_cast<double>(shape));
    }
}

} // namespace

PPC_FUNC(sub_0878CA8C_orig);
PPC_FUNC(sub_0878CA8C) {
    const uint32_t camera = ctx.r[3] - 0x10; // (the camera it makes)
    sub_0878CA8C_orig(ctx, base);
    widen(base, camera);
    const uint32_t render = render_camera(base);
    if (render != camera) widen(base, render);
}
