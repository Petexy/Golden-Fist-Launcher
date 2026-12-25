#pragma once

// Arctic Dream's deep snow (title/snow_field.cpp) as the traced light meets it.
// It is no model of the stage: blocks 3 m square on a grid of the world, made
// by the port and drawn with the plainest of the title's shaders, a strip of 48-byte
// vertices without a list of indices: four of them where nobody stepped, all of
// a block's cells where the snow is pushed down.

#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace cafe::gpu::deep_snow {

constexpr uint32_t kStride = 48, kMost = 4096;
constexpr uint32_t kColour = 338u | 399u << 9 | 440u << 18 | 15u << 27; // its picture's mean (RGB9E5), for mirrors

inline bool strip(uint32_t vertices, uint32_t stride) { return stride == kStride && (vertices == 4 || (vertices >= 64 && vertices <= kMost)); }

// `world`: the block's matrix, its place in the fourth row: no turn, a hand's breadth over the floor, on the grid.
inline bool block(uint32_t vertices, uint32_t stride, const float* world) {
    if (!strip(vertices, stride)) return false;
    for (int i = 0; i < 12; ++i) {
        if (!(std::fabs(world[i] - (i % 5 == 0 ? 1.0f : 0.0f)) < 1e-4f)) return false;
    }
    const auto on_grid = [](float v) { return std::fabs(v / 1500 - std::round(v / 1500)) < 1e-3f; };
    return world[13] > 60 && world[13] < 180 && on_grid(world[12]) && on_grid(world[14]);
}

// The strip's vertices (`at`: rows of three, big-endian floats at each vertex's
// start) as eight floats each: the place, and from the fifth on a normal that is
// even from cell to cell. (Every place stands in the strip more than once.)
inline std::vector<float> shaped(const uint8_t* at, uint32_t count, const std::vector<uint32_t>& triangles) {
    std::vector<float> out(size_t{count} * 8);
    std::vector<uint32_t> of(count);
    std::unordered_map<uint64_t, uint32_t> places; // (by x and z: it has no overhangs)
    places.reserve(count);
    for (uint32_t v = 0; v < count; ++v) {
        uint32_t w[3];
        std::memcpy(w, at + size_t{v} * kStride, 12);
        for (uint32_t& k : w) k = __builtin_bswap32(k);
        std::memcpy(&out[size_t{v} * 8], w, 12);
        of[v] = places.try_emplace(uint64_t{w[0]} << 32 | w[2], v).first->second;
    }
    std::vector<float> sums(size_t{count} * 3);
    for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
        const float *a = &out[size_t{triangles[t]} * 8], *b = &out[size_t{triangles[t + 1]} * 8], *c = &out[size_t{triangles[t + 2]} * 8];
        const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, f[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        float n[3] = {e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
        const float up = n[1] < 0 ? -1.0f : 1.0f;
        for (int k = 0; k < 3; ++k) {
            for (int x = 0; x < 3; ++x) sums[size_t{of[triangles[t + static_cast<size_t>(k)]]} * 3 + static_cast<size_t>(x)] += up * n[x];
        }
    }
    for (uint32_t v = 0; v < count; ++v) {
        const float* n = &sums[size_t{of[v]} * 3];
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (size_t x = 0; x < 3; ++x) out[size_t{v} * 8 + 4 + x] = l > 0 ? n[x] / l : (x == 1 ? 1.0f : 0.0f);
    }
    return out;
}

} // namespace cafe::gpu::deep_snow
