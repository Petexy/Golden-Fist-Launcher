#pragma once

// Snapdragon GSR 1 (Qualcomm's Game Super Resolution, BSD-3-Clause): one
// fragment shader that makes a larger picture from a smaller one, a bilinear
// stretch whose edges it sharpens along their direction. It needs nothing but
// the picture (no motion vectors, no history) and runs on any GPU. Qualcomm's
// file is in third_party/snapdragon-gsr, unchanged; what its settings ask an
// integrator to edit is edited here, in its text, before it is compiled.

#include <cstdint>
#include <string>
#include <vector>

namespace cafe::gpu::vk::gsr1 {

struct Options {
    // Half floats where the GPU has them (mediump, as Qualcomm ships it): a
    // third less time on an Adreno 740. On faint edges the shader's numbers
    // leave a half float's range, and infinity times 0 is a broken pixel: two
    // of them are held inside it (fragment_source).
    bool half = true;
    // Weights that follow the edge's direction (UseEdgeDirection).
    bool edge_direction = true;
};

// The most a channel of the output differs from the bilinear stretch (the
// shader clamps its change of the luma to it).
inline constexpr float kMostChange = 23.0f / 255.0f;

// The fragment shader for Vulkan: in vec4 0 the picture's coordinates; set
// 0's binding 0 a uniform block of one vec4 (1 / width, 1 / height, width,
// height of the picture's image), binding 1 the picture (linear, clamped to
// its edges); out vec4 0. Empty with `why` when the file is not the one this
// was written for.
std::string fragment_source(const Options& options, std::string& why);

// The same in SPIR-V; empty with `why` when it does not compile.
std::vector<uint32_t> fragment_code(const Options& options, std::string& why);

} // namespace cafe::gpu::vk::gsr1
