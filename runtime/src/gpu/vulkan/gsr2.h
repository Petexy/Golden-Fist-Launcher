#pragma once

// Snapdragon GSR 2 (Qualcomm's Game Super Resolution 2, BSD-3-Clause), the
// version of two fragment passes (upscale_gsr2.cpp runs them): a
// larger picture from jittered smaller ones of several frames, with the
// scene's depth and motion vectors. Qualcomm's files are in
// third_party/snapdragon-gsr, unchanged; what this program needs otherwise is
// edited in their text before it is compiled.

#include <cstdint>
#include <string>
#include <vector>

namespace cafe::gpu::vk::gsr2 {

struct Options {
    bool half = true;    // mediump, as Qualcomm ships the second pass
    bool dilate = true;  // the vectors of the nearest of 3 x 3 pixels, not the pixel's own
};

// Both passes' uniform block (std140; Qualcomm's names).
struct Params {
    float clip_to_prev_clip[16]; // not read: every pixel has a vector
    float render_size[2], output_size[2], render_size_rcp[2], output_size_rcp[2];
    float jitter[2];
    float scale_ratio[2];
    float camera_fov; // tan(vertical / 2) x width / height
    float min_lerp_contribution;
    float reset;
    uint32_t same_camera;
};
static_assert(sizeof(Params) == 128);

enum class Pass { kConvert, kUpscale };

// A pass's fragment shader. In: vec2 0 the picture's coordinates (y down);
// set 0's binding 0 Params. Convert: bindings 1 the depth (nearest, clamped),
// 2 the vectors (render pixels, the last place minus this one, y down), a
// push constant (vec2, offset 0: the picture's size over the depth image's);
// out 0 RGBA16F. Upscale: 1 the last output (linear, clamped), 2 the first
// pass's output, 3 the picture; out 0 the output, 1 the same for the next
// frame. Empty with `why` when the files are not the ones this was written for.
std::string fragment_source(Pass pass, const Options& options, std::string& why);
std::vector<uint32_t> fragment_code(Pass pass, const Options& options, std::string& why);

} // namespace cafe::gpu::vk::gsr2
