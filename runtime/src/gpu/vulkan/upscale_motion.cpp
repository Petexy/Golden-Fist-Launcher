// The upscaler's motion vectors (renderer.h's UpscaleFrame::motion): for
// each pixel of the scene's picture, where that point of the scene was in
// the last frame minus where it is now, in the picture's pixels (y down,
// without the jitter), made on the GPU in the upscaler's slot, or before
// neural rendering (nr.h) where that comes first and both take the same:
//  1. the camera's, for every pixel: the scene's depth reprojected with this
//     and the last frame's view-projection (a compute shader), and with the
//     stage's own step (below); a pixel without depth (the sky, the far
//     plane) moves with their turn;
//  2. the fighters' own, over it: the title's velocity pass (its motion
//     blur's, before the scene: the fighters' skinned vertices of this frame
//     and of the last one, both frames' camera in its constant block 7) drawn
//     again at the picture's size with shaders of ours, tested against the
//     scene's depth (a polygon hidden in the scene stays hidden), jittered
//     as the scene was so that it covers the pixels the scene's depth has;
//  3. with them, the people of the stage (a bar's guests, dancers): the title
//     skins those it shows with stream-out draws as it does the fighters, but
//     its velocity pass leaves them out. Their draws are the scene's whose
//     vertex buffer 1 a stream-out draw of this frame wrote and the velocity
//     pass has not drawn (positions first in it, four floats, as there). The
//     last frame's vertices are those its same draw read (UpscaleWorld), still
//     in the title's ring. Of two people of one model the wrong one can be
//     taken in the frame one of them leaves the view: a vertex more than a
//     metre from its last place is taken as not moved. The people farther
//     off are flat pictures turned to the camera, a texture's cells one after
//     the other: no vector leads from one to the next. In a frame in which such a
//     draw changes its cell, its pixels (those whose depth in the scene is
//     its own: the rest of its rectangle is see-through) go into a mask
//     (UpscaleFrame::reactive), and the upscaler takes them from this frame.
// What it needs is noted as the frame draws (draw.cpp): the velocity pass's
// draws (vertex shader kVelocityProgram), and of the scene's (upscale.cpp's
// scene draws): its depth buffer, its viewport, and its camera when no
// velocity pass gave one.
//
// The title's constant block 7, in the velocity pass and the scene's draws
// alike (16 rows of 4 floats, row vectors): rows 0-3 the view (world ->
// view: the skinned vertices are in the world), 4-7 the projection (GL's z:
// -w..w), 12-15 the last frame's view (exactly the last frame's rows 0-3).
// The title's velocity vertex shader: this frame's position (vertex buffer 1,
// offset 0) x view, the last frame's (buffer 2) x last view, both x the
// projection; a vertex that moved more than 1000 units in view space is
// taken as not moved (a fighter put somewhere else); the map gets half the
// difference of their NDC (y up), each polygon stretched along it.
//
// The title's world is the fight's, not the stage's: its camera only moves
// along (its view has no turn in a fight), and where the camera circles, the
// stage turns and slides under the fighters. A draw of the stage has that in
// its world matrix (constant block 2, rows 0-3, object -> world); others,
// the ground of an endless stage with what grows on it, keep theirs. Matched
// with the same draw of the last frame (vertex shader, vertex count, order),
// a matrix gives the draw's step, world(last)^-1 x world(now): the step most
// draws share is the stage's (what moves by itself on it, a sail or a bird,
// has another). Which of the two a pixel took is kept in a bit of the scene's
// stencil (UpscaleMotion::kMark), written by the draws that write its depth:
// the title's scene draws have no stencil test of their own. What else the
// title does with that stencil (it counts surfaces to mask a glow or a beam of
// light: from 0, up to a few) gets the other seven bits.
//
// In an extra frame (interpolate.cpp: the frame's draws again, the camera and
// the stage between the last frame's and this one's) all of it is the extra
// frame's own: the camera and the world matrices come from the blended
// constants the replayed draws read. The upscaler's last picture is then not
// the last title frame's (upscale.cpp: the title frame itself, or an extra
// frame), and the vectors go back to that one, with the camera and matrices
// kept from it (UpscaleHistory). The fighters' skinned vertices are not
// blended: all pictures of a title frame have its pose, so within one they
// move with the camera alone. The velocity pass has no depth test, so its
// camera is not blended: the scene's draw that has the same camera in the
// title's frame gives it.
//
// No history (UpscaleFrame::reset) across a cut: the title's last view is
// not the one the last frame had, or the camera jumped (camera_cut.h: moved
// more than 1.5 m, not as a flight does, turned more than 20 degrees or
// zoomed by more than a fifth). An extra frame's camera is between
// two that were judged so already.
//
//   TTT2_UPSCALE_MV_DUMP  a directory: at each fight capture (TTT2_CAPTURE_FIGHT) the frame's vectors and depth
//                         (f<frame>.pfm: x, y, depth; minus the depth where the fighters' pass wrote) and the
//                         picture they belong to (f<frame>_pic.png), at the render size

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"
#include "gpu/latte.h"
#include "gpu/vulkan/camera_cut.h"

#include "cafe/runtime.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <utility>

namespace cafe::gpu::vk {
namespace {

using namespace latte;

constexpr uint64_t kVelocityProgram = 0xbad849ba2f9e0241ull; // the title's velocity pass (title/roster.cpp too)
constexpr uint32_t kVelocityFormat = 0x810;                    // its map: RG16F (256x256)
constexpr uint32_t kCameraBlock = 7;
constexpr uint32_t kWorldBlock = 2;
constexpr uint32_t kMaterialBlock = 8; // rows 4 and 5: the texture coordinates' offset and scale (x, y)
constexpr float kCellStep = 1.0f / 64; // a flat picture's offset jumps by more than this (water and clouds slide by less)
constexpr uint32_t kStencilViewKey = 0x80000001u;
// The fighters' polygons are tested against the scene's depth of the same
// surfaces: drawn a little nearer, by this fraction of their distance (about
// 2 cm at a fighter's 5 m), the same pixels.
constexpr float kPull = 0.004f;
constexpr uint32_t kMostFlat = 512; // a draw of flat pictures has no more indices
constexpr float kPersonStep = 100.0f; // the most a vertex of the stage's people moves in a frame (cm)

// ------------------------------------------------------------- shaders (ours)

// The camera's vectors: a pixel's NDC (its depth) reprojected.
constexpr const char* kCameraShader = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D depth_map;
layout(set = 0, binding = 1, rg16f) uniform writeonly image2D motion;
layout(set = 0, binding = 2) uniform usampler2D mark_map;
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Reproject { mat4 m; };
layout(push_constant) uniform Camera {
    mat4 reproject; // this frame's NDC (x, y, z, 1) -> the last frame's clip position, for what moved with the stage
    vec4 viewport;  // NDC -> picture pixels: x scale, x offset, y scale, y offset
    vec4 size;      // the picture's width and height; depth-map pixels a picture pixel, x and y
    vec4 depth;     // depth -> NDC z: offset, scale; whether there is a depth map, and marks of what moved with the stage
    vec2 jitter;    // the scene's jitter (picture pixels): a pixel's depth is of the point at its middle minus it
    Reproject still; // `reproject` for what did not
} cam;
void main() {
    uvec2 p = gl_GlobalInvocationID.xy;
    if (p.x >= uint(cam.size.x) || p.y >= uint(cam.size.y)) return;
    vec2 m = vec2(p) + 0.5;
    float d = 1.0;
    if (cam.depth.z != 0.0) d = texelFetch(depth_map, ivec2(m * cam.size.zw), 0).r;
    vec2 c = m - cam.jitter;
    vec4 ndc = vec4((c - cam.viewport.yw) / cam.viewport.xz, (d - cam.depth.x) / cam.depth.y, 1.0);
    bool moved = cam.depth.w == 0.0 || d >= 1.0 || (texelFetch(mark_map, ivec2(m * cam.size.zw), 0).r & 0x80u) != 0u;
    vec4 q = moved ? cam.reproject * ndc : cam.still.m * ndc;
    vec2 v = vec2(0.0);
    if (q.w > 0.0) v = (q.xy / q.w) * cam.viewport.xz + cam.viewport.yw - c;
    imageStore(motion, ivec2(p), vec4(v, 0.0, 0.0));
}
)";

// The fighters' vectors: the velocity pass's polygons, their vertices read
// as the title's vertex shader reads them.
constexpr const char* kFighterVertexShader = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Words { uint w[]; };
struct Draw {
    uvec4 current, last; // vertex buffers: address (low bits: the first byte's misalignment), size, stride
    uvec4 misc;          // base vertices: this frame's, the last one's; the most a vertex moves (float; 0: the title's rule);
                         // 1: vertices of the title's files (three floats, big-endian)
    mat4 view, last_view, projection, last_projection; // (columns: the title's rows)
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Draws { Draw d[]; };
layout(push_constant) uniform Pass { uvec2 draws; uint index; float pull; vec4 viewport; vec4 jitter; vec4 depth; } pass;
layout(location = 0) out vec4 last_clip;
float word(uvec4 b, uint off, bool big_endian) {
    if (off + 4u > b.z) return 0.0;
    uint a = off + (b.x & 3u);
    Words p = Words(uvec2(b.x & ~3u, b.y));
    uint i = a >> 2u, s = (a & 3u) * 8u;
    uint v = p.w[i];
    if (s != 0u) v = (v >> s) | (p.w[i + 1u] << (32u - s));
    if (big_endian) v = (v << 24) | ((v << 8) & 0xFF0000u) | ((v >> 8) & 0xFF00u) | (v >> 24);
    return uintBitsToFloat(v);
}
vec4 position(uvec4 b, uint vertex, bool file) {
    uint off = vertex * b.w;
    return vec4(word(b, off, file), word(b, off + 4u, file), word(b, off + 8u, file), file ? 1.0 : word(b, off + 12u, false));
}
void main() {
    Draws draws = Draws(pass.draws);
    uvec4 misc = draws.d[pass.index].misc;
    vec4 p = position(draws.d[pass.index].current, uint(gl_VertexIndex) + misc.x, misc.w != 0u);
    vec4 q = position(draws.d[pass.index].last, uint(gl_VertexIndex) + misc.y, misc.w != 0u);
    float most = uintBitsToFloat(misc.z);
    if (most > 0.0 && distance(p.xyz, q.xyz) > most) q = p;
    vec4 now = draws.d[pass.index].view * p;
    vec4 before = draws.d[pass.index].last_view * q;
    vec3 moved = now.xyz - before.xyz;
    if (most == 0.0 && dot(moved, moved) > 1e6) before = draws.d[pass.index].last_view * p; // (the title's: put elsewhere)
    last_clip = draws.d[pass.index].last_projection * before;
    gl_Position = draws.d[pass.index].projection * vec4(now.xyz * (1.0 - pass.pull), now.w);
    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;
}
)";

constexpr const char* kFighterFragmentShader = R"(#version 460
layout(push_constant) uniform Pass { uvec2 draws; uint index; float pull; vec4 viewport; vec4 jitter; vec4 depth; } pass;
layout(set = 0, binding = 0) uniform sampler2D scene_depth; // (what this pass is tested against: read only)
layout(location = 0) in vec4 last_clip;
layout(location = 0) out vec2 motion;
layout(location = 1) out float fighter;
void main() {
    // (Rasterised jittered, as the scene: the point at the pixel's middle
    // minus the jitter.)
    vec2 v = vec2(0.0);
    if (last_clip.w > 0.0) v = (last_clip.xy / last_clip.w) * pass.viewport.xz + pass.viewport.yw - (gl_FragCoord.xy - pass.jitter.xy);
    motion = v;
    // The mask: only what the scene shows there. A card of hair is mostly
    // transparent: the title's cut-out left no depth where the stage shows
    // through it, and the depth there is the stage's (more than 1 % farther).
    float d = pass.depth.w / ((texelFetch(scene_depth, ivec2(gl_FragCoord.xy), 0).r - pass.depth.x) / pass.depth.y + pass.depth.z);
    fighter = d * gl_FragCoord.w * (1.0 - pass.pull) < 1.01 ? pass.jitter.z : 0.0; // (0: the stage's people)
}
)";

// The mask of flat pictures that show another cell now: where the scene's
// depth is their own (within 0.2 % of their distance), and no neighbour is
// nearer: the upscaler widens the mask by a pixel, and a fighter's hair before
// them, drawn as a grid of dots, would lose the frames that smooth it.
constexpr const char* kChangedFragmentShader = R"(#version 460
layout(set = 0, binding = 0) uniform sampler2D depth_map;
layout(location = 0) in vec4 last_clip;
layout(push_constant) uniform Pass { uvec2 draws; uint index; float pull; vec4 viewport; vec4 jitter; vec4 depth; } pass;
layout(location = 0) out vec2 changed;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy), last = textureSize(depth_map, 0) - 1;
    float own = 1.0 - gl_FragCoord.z; // (goes with 1 / distance)
    if (1.0 - texelFetch(depth_map, p, 0).r < 0.998 * own) discard;
    for (int i = 0; i < 9; ++i) {
        if (1.0 - texelFetch(depth_map, clamp(p + ivec2(i % 3, i / 3) - 1, ivec2(0), last), 0).r > 1.002 * own) discard;
    }
    changed = vec2(pass.jitter.w);
}
)";

struct CameraPush {
    float reproject[16];
    float viewport[4];
    float size[4];
    float depth[4];
    float jitter[2];
    uint32_t still[2]; // the buffer's address
};
static_assert(sizeof(CameraPush) == 128);

struct FighterPush {
    uint32_t draws[2];
    uint32_t index;
    float pull;
    float viewport[4];
    float jitter[4]; // x, y; whether it is a fighter's (the mask); what a changed flat picture leaves
    float depth[4]; // depth -> NDC z: offset, scale; NDC z -> distance: a, b of the projection
};
static_assert(sizeof(FighterPush) == 64);

struct FighterDraw { // the vertex shader's Draw (std430)
    uint32_t current[4], last[4], misc[4];
    float view[16], last_view[16], projection[16], last_projection[16];
};
static_assert(sizeof(FighterDraw) == 304);

// --------------------------------------------------------------- matrices

// Row vectors: a x b.
void multiply(const double* a, const double* b, double* out) {
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += a[i * 4 + k] * b[k * 4 + j];
            out[i * 4 + j] = s;
        }
    }
}

bool invert(const double* m, double* out) {
    double a[4][8];
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            a[i][j] = m[i * 4 + j];
            a[i][j + 4] = i == j ? 1 : 0;
        }
    }
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r) {
            if (std::fabs(a[r][c]) > std::fabs(a[pivot][c])) pivot = r;
        }
        if (std::fabs(a[pivot][c]) < 1e-30) return false;
        if (pivot != c) std::swap(a[pivot], a[c]);
        const double k = 1.0 / a[c][c];
        for (double& x : a[c]) x *= k;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int j = 0; j < 8; ++j) a[r][j] -= f * a[c][j];
        }
    }
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = a[i][j + 4];
    }
    return true;
}

void widen(const float* f, double* d) {
    for (int i = 0; i < 16; ++i) d[i] = f[i];
}

// `view` for vertices that have a world matrix of their own: world x view.
void in_world(const float* world, float* view) {
    double a[16], b[16], c[16];
    widen(world, a);
    widen(view, b);
    multiply(a, b, c);
    for (int i = 0; i < 16; ++i) view[i] = static_cast<float>(c[i]);
}

bool finite(const float* m, int n) {
    for (int i = 0; i < n; ++i) {
        if (!std::isfinite(m[i])) return false;
    }
    return true;
}

// A view: rotation rows of length 1, its last column 0 0 0 1.
// (One between two frames' is a little shorter: by 0.4 % at 10 degrees apart.)
bool rigid(const float* m, bool blended) {
    if (!finite(m, 16) || m[3] != 0 || m[7] != 0 || m[11] != 0 || m[15] != 1) return false;
    for (int i = 0; i < 3; ++i) {
        const float l = m[i * 4] * m[i * 4] + m[i * 4 + 1] * m[i * 4 + 1] + m[i * 4 + 2] * m[i * 4 + 2];
        if (std::fabs(l - 1.0f) > (blended ? 0.1f : 1e-3f)) return false;
    }
    return true;
}

// A perspective projection (w = -z).
bool perspective(const float* m) {
    return finite(m, 16) && m[0] > 0 && m[5] > 0 && m[3] == 0 && m[7] == 0 && m[11] == -1 && m[15] == 0;
}

// A constant block of the title's vertex shader, `bytes` of it (null: not as large).
const uint8_t* guest_block(const Registers& regs, uint32_t index, uint32_t bytes) {
    const uint32_t address = regs[reg::SQ_ALU_CONST_CACHE_VS_0 + index * 4] << 8;
    const uint32_t size = regs[reg::SQ_ALU_CONST_BUFFER_SIZE_VS_0 + index * 4] << 8;
    if (address == 0 || size < bytes || !guest_memory_committed(address, bytes)) return nullptr;
    return guest_pointer(address); // (uniform blocks are in the GPU's byte order in guest memory)
}

// The camera in a constant block 7 (16 rows of 4 floats).
bool read_camera(const uint8_t* block, bool blended, Renderer::UpscaleCamera& camera) {
    if (block == nullptr) return false;
    std::memcpy(camera.view, block, 64);
    std::memcpy(camera.projection, block + 64, 64);
    std::memcpy(camera.last_view, block + 192, 64);
    return rigid(camera.view, blended) && rigid(camera.last_view, blended) && perspective(camera.projection);
}

// A world matrix in the first rows of constant block 2 (last column 0 0 0 1).
bool read_world(const uint8_t* block, float* m) {
    if (block == nullptr) return false;
    std::memcpy(m, block, 64);
    if (!finite(m, 16) || m[3] != 0 || m[7] != 0 || m[11] != 0 || m[15] != 1) return false;
    for (int i = 0; i < 12; ++i) {
        if (std::fabs(m[i]) > 1e4f) return false;
    }
    return true;
}

bool same_world(const float* a, const float* b) {
    for (int i = 0; i < 15; ++i) {
        if (std::fabs(a[i] - b[i]) > (i < 12 ? 1e-6f : 1e-2f)) return false;
    }
    return true;
}

// Another cell of the texture? (Offsets a whole texture apart are the same.)
bool other_cell(const float* last, const float* now) {
    for (int i = 0; i < 2; ++i) {
        const float step = now[i] - last[i];
        if (!std::isfinite(step)) return false;
        if (std::fabs(step - std::round(step)) > kCellStep) return true;
    }
    return false;
}

// The stage's step from the last frame to this one (row vectors: a point of
// the stage at p is at p x step now): the one most of the draws whose world
// matrix moved took. False when they do not agree on one.
bool stage_step(const std::vector<Renderer::UpscaleWorld>& last, const std::vector<Renderer::UpscaleWorld>& now,
                double* step) {
    constexpr size_t kMost = 256, kTried = 32;
    std::vector<std::array<double, 16>> steps;
    for (const auto& n : now) {
        if (!n.moved || n.last < 0) continue;
        double a[16], b[16], inverse[16];
        widen(last[static_cast<size_t>(n.last)].m, a);
        widen(n.m, b);
        if (!invert(a, inverse)) continue;
        multiply(inverse, b, steps.emplace_back().data());
        if (steps.size() == kMost) break;
    }
    const auto same = [](const std::array<double, 16>& a, const std::array<double, 16>& b) {
        for (int i = 0; i < 15; ++i) {
            if (std::fabs(a[i] - b[i]) > (i < 12 ? 2e-4 : 2.0)) return false; // (the translation's row: cm)
        }
        return true;
    };
    size_t best = 0, most = 0;
    const size_t tried = std::min(steps.size(), kTried);
    for (size_t k = 0; k < tried && most * 2 <= steps.size(); ++k) {
        const size_t i = k * steps.size() / tried;
        const size_t agree = static_cast<size_t>(
            std::count_if(steps.begin(), steps.end(), [&](const auto& other) { return same(steps[i], other); }));
        if (agree > most) most = agree, best = i;
    }
    if (most < 3 || most * 4 < steps.size()) return false;
    std::copy(steps[best].begin(), steps[best].end(), step);
    return true;
}

bool same_camera(const Renderer::UpscaleCamera& a, const Renderer::UpscaleCamera& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr ? std::string(v) : std::string();
}

} // namespace

// ------------------------------------------------------------------ start

void Renderer::upscale_motion_start() {
    UpscaleMotion& m = upscale_mv_;
    if (m.camera_pipeline != VK_NULL_HANDLE) return; // (by the upscaler already)
    m.dump = env("TTT2_UPSCALE_MV_DUMP");
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &m.sampler));
    const auto layout = [&](std::initializer_list<VkDescriptorType> types, VkShaderStageFlags stages, uint32_t push,
                            VkShaderStageFlags push_stages, VkDescriptorSetLayout& set) {
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        for (VkDescriptorType t : types) {
            bindings.push_back({static_cast<uint32_t>(bindings.size()), t, 1, stages, nullptr});
        }
        VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dli.flags = set_layout_flags();
        dli.bindingCount = static_cast<uint32_t>(bindings.size());
        dli.pBindings = bindings.data();
        if (!bindings.empty()) VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &set));
        const VkPushConstantRange range{push_stages, 0, push};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount = set != VK_NULL_HANDLE ? 1 : 0;
        pli.pSetLayouts = &set;
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VkPipelineLayout l;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &l));
        if (set != VK_NULL_HANDLE) note_set_layout(l, set);
        return l;
    };
    const VkDescriptorType sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, storage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    m.camera_layout = layout({sampled, storage, sampled}, VK_SHADER_STAGE_COMPUTE_BIT, sizeof(CameraPush),
                             VK_SHADER_STAGE_COMPUTE_BIT, m.camera_set);
    m.fighter_layout = layout({sampled}, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(FighterPush),
                              VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, m.fighter_set);
    m.camera_pipeline = upscale_motion_pipeline(0);
    upscale_motion_pipeline(2, VK_FORMAT_D32_SFLOAT_S8_UINT); // (the fighters', for the title's depth buffers)
    upscale_motion_pipeline(2);
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * UpscaleMotion::kTimed;
    if (vkCreateQueryPool(ctx_.device, &qci, nullptr, &m.queries) != VK_SUCCESS) m.queries = VK_NULL_HANDLE;
    m.on = true;
    if (!m.dump.empty()) std::fprintf(stderr, "ttt2: upscale: motion vectors dumped at fight captures into %s\n", m.dump.c_str());
}

// 0 the camera's compute, 2 the fighters' (for the depth buffer's format:
// upscale_mv_.fighter_pipelines; without one: the changed flat pictures').
VkPipeline Renderer::upscale_motion_pipeline(int which, VkFormat depth_format) {
    UpscaleMotion& m = upscale_mv_;
    const auto module = [&](const char* source, shaderc_shader_kind kind) {
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result =
            shaderc_compile_into_spv(compiler_, source, std::strlen(source), kind, "upscale_motion", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: a motion-vector shader does not compile: %s", shaderc_result_get_error_message(result));
        }
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = shaderc_result_get_length(result);
        mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        VkShaderModule mod;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &mod));
        shaderc_result_release(result);
        return mod;
    };
    if (which < 2) {
        const VkShaderModule cs = module(kCameraShader, shaderc_compute_shader);
        VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, cs,
                     "main", nullptr};
        cpi.layout = m.camera_layout;
        VkPipeline pipeline;
        VK_CHECK(vkCreateComputePipelines(ctx_.device, pipeline_cache_, 1, &cpi, nullptr, &pipeline));
        vkDestroyShaderModule(ctx_.device, cs, nullptr);
        return pipeline;
    }
    for (const auto& [f, p] : m.fighter_pipelines) {
        if (f == depth_format) return p;
    }
    const bool masks = depth_format == VK_FORMAT_UNDEFINED || depth_format == VK_FORMAT_R16G16_SFLOAT; // (the latter: into vectors)
    const VkShaderModule vs = module(kFighterVertexShader, shaderc_vertex_shader),
                         fs = module(!masks ? kFighterFragmentShader : kChangedFragmentShader,
                                     shaderc_fragment_shader);
    const VkPipelineShaderStageCreateInfo stages[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr},
    };
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; // (dynamic: of the same class)
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = !masks;
    ds.depthWriteEnable = VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blend[2]{};
    blend[0].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
    blend[1].colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 2;
    cb.pAttachments = blend;
    const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT,           VK_DYNAMIC_STATE_SCISSOR,
                                      VK_DYNAMIC_STATE_CULL_MODE,          VK_DYNAMIC_STATE_FRONT_FACE,
                                      VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = static_cast<uint32_t>(std::size(dynamic));
    dyn.pDynamicStates = dynamic;
    VkFormat colours[2] = {VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R8_UNORM};
    if (masks) { // (into the mask alone, or the network's vectors)
        cb.attachmentCount = 1;
        if (depth_format == VK_FORMAT_UNDEFINED) colours[0] = VK_FORMAT_R8_UNORM;
    }
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = cb.attachmentCount;
    ri.pColorAttachmentFormats = colours;
    ri.depthAttachmentFormat = masks ? VK_FORMAT_UNDEFINED : depth_format;
    VkGraphicsPipelineCreateInfo gpi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpi.pNext = &ri;
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &vi;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pDepthStencilState = &ds;
    gpi.pColorBlendState = &cb;
    gpi.pDynamicState = &dyn;
    gpi.layout = m.fighter_layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, pipeline_cache_, 1, &gpi, nullptr, &pipeline));
    vkDestroyShaderModule(ctx_.device, vs, nullptr);
    vkDestroyShaderModule(ctx_.device, fs, nullptr);
    m.fighter_pipelines.emplace_back(depth_format, pipeline);
    return pipeline;
}

// ------------------------------------------------------- the frame's draws

// (The record's copies, or blended ones in the upload ring: replace_constants.)
const uint8_t* Renderer::replayed_constants(const latte::abi::Buffer& buffer, uint32_t size) const {
    if (buffer.size < size) return nullptr;
    const VkDeviceAddress a = (VkDeviceAddress{buffer.address_hi} << 32) | buffer.address_lo;
    const auto in = [&](VkDeviceAddress base, VkDeviceSize bytes) { return a >= base && a + size <= base + bytes; };
    if (in(ring_.address(), ring_.chunk_size() * UploadRing::kChunks)) return ring_.mapped() + (a - ring_.address());
    const Buffer& record = frame_records_[current_record_].data;
    if (record.mapped != nullptr && in(record.address, record.size)) return record.mapped + (a - record.address);
    return nullptr;
}

void Renderer::upscale_motion_skinned(uint32_t address) {
    UpscaleMotion& m = upscale_mv_;
    if (m.skinned_frame != frame_number_) {
        m.skinned_frame = frame_number_;
        m.skinned.clear();
        m.fighter_vertices.clear();
    }
    m.skinned.push_back(address);
    m.skinned_sorted = false;
}

// From Renderer::draw (its final constants, its indices in the upload ring):
// a draw of the scene, or one into an RG16F target (the velocity pass's?).
bool Renderer::upscale_motion_draw(const Registers& regs, const ShaderModule* vs, const latte::abi::DrawConstants& dc,
                                   uint32_t vertices, const Target* color, const Target* depth, bool scene,
                                   Scale pass_scale, bool indexed,
                                   VkDeviceSize index_offset, uint32_t count, VkPrimitiveTopology topology,
                                   bool restart, uint32_t draw_index) {
    UpscaleMotion& m = upscale_mv_;
    const Upscale& u = upscale_;
    const UpscaleHistory& h = u.history;
    const bool extra = u.phase != 0;
    if (m.pass != u.pass) {
        m.pass = u.pass;
        m.draws.clear();
        m.cameras.clear();
        m.worlds.clear();
        m.world_used.assign(h.worlds.size(), false);
        m.world_next = 0;
        m.camera_from = 0;
        m.scene_depth = nullptr;
        if (!extra && m.skinned_frame != u.frame) m.skinned.clear();
        if (!extra) m.camera_draw = UINT32_MAX;
    }
    const auto block = [&](uint32_t index, uint32_t bytes) {
        return extra ? replayed_constants(dc.vs_cb[index], bytes) : guest_block(regs, index, bytes);
    };
    // This draw, to draw again (its last vertices still to be filled in).
    const auto noted = [&] {
        UpscaleMotionDraw d;
        std::memcpy(d.current, &dc.vb[1], 16);
        d.base_vertex = d.last_base_vertex = dc.base_vertex;
        d.indexed = indexed;
        d.count = count;
        d.restart = restart;
        d.topology = topology;
        const uint32_t mode = regs[reg::PA_SU_SC_MODE_CNTL];
        d.cull = (mode & 1 ? VK_CULL_MODE_FRONT_BIT : 0) | (mode & 2 ? VK_CULL_MODE_BACK_BIT : 0);
        d.front = (mode >> 2) & 1 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
        if (indexed) {
            // (32-bit, as drawn. Not copied: reading the ring, uncached memory,
            // took the command processor 1.5 ms a picture.)
            d.first = index_offset;
            d.turn = ring_turns_[index_offset / ring_.chunk_size()];
        }
        return d;
    };
    if (scene) {
        if (m.scene_depth == nullptr) {
            // Its viewport, as Renderer::draw sets it: NDC -> the depth image's pixels.
            m.scene_depth = depth;
            const auto f = [&](uint32_t at) { return std::bit_cast<float>(regs[reg::PA_CL_VPORT_XSCALE_0 + at]); };
            m.viewport[0] = f(0) * pass_scale.x;
            m.viewport[1] = f(4) * pass_scale.x + dc.pixel_offset_x;
            m.viewport[2] = f(8) * pass_scale.y;
            m.viewport[3] = f(12) * pass_scale.y + dc.pixel_offset_y;
            m.depth_range[0] = f(20); // offset
            m.depth_range[1] = f(16); // scale
        }
        if ((vs->info.constant_bank_mask >> kCameraBlock) & 1) {
            UpscaleCamera camera;
            if (extra) {
                const bool wanted = m.camera_draw == UINT32_MAX ? m.camera_from != 2 : draw_index == m.camera_draw;
                if (wanted && read_camera(block(kCameraBlock, 256), true, camera)) m.camera = camera, m.camera_from = 2;
            } else if (m.camera_from == 0 || (logging_ && m.camera_draw == UINT32_MAX)) {
                if (read_camera(block(kCameraBlock, 256), false, camera)) {
                    if (m.camera_from == 0) m.camera = camera, m.camera_from = 2;
                    if (same_camera(camera, m.camera)) m.camera_draw = draw_index;
                }
            }
        }
        if ((vs->info.constant_bank_mask >> kWorldBlock) & 1) {
            UpscaleWorld world{vs, count, {}, -1, false};
            if (read_world(block(kWorldBlock, 64), world.m)) {
                // The same draw of the last frame: the next one like it after the last found.
                const auto& last = h.worlds;
                if (h.worlds_frame + 1 == u.frame || h.worlds_frame == u.frame) {
                    for (size_t i = 0; i < last.size(); ++i) {
                        const size_t k = (m.world_next + i) % last.size();
                        if (last[k].count != count || last[k].shader != vs || m.world_used[k]) continue;
                        world.last = static_cast<int32_t>(k);
                        m.world_used[k] = true;
                        m.world_next = k + 1;
                        break;
                    }
                }
                // (One not drawn before: with the stage if it is turned.)
                world.moved = world.last >= 0 ? !same_world(last[static_cast<size_t>(world.last)].m, world.m)
                                              : world.m[2] != 0 || world.m[8] != 0;
                // (Its vertices skinned this frame, and no fighter's: a person of the stage.)
                if (vertices != 0 && vs->info.vb_extent[1] >= 12 && dc.vb[1].size != 0 && dc.vb[1].stride >= 16 &&
                    count != 0 && !m.skinned.empty() && (regs[reg::DB_DEPTH_CONTROL] & 4)) {
                    if (!m.skinned_sorted) {
                        std::sort(m.skinned.begin(), m.skinned.end());
                        std::sort(m.fighter_vertices.begin(), m.fighter_vertices.end());
                        m.skinned_sorted = true;
                    }
                    world.skinned = std::binary_search(m.skinned.begin(), m.skinned.end(), vertices) &&
                                    !std::binary_search(m.fighter_vertices.begin(), m.fighter_vertices.end(), vertices);
                }
                if (world.skinned) {
                    std::memcpy(world.vertices, &dc.vb[1], 16);
                    world.base_vertex = dc.base_vertex;
                    if (world.last >= 0 && h.worlds[static_cast<size_t>(world.last)].skinned) {
                        const UpscaleWorld& before = h.worlds[static_cast<size_t>(world.last)];
                        UpscaleMotionDraw d = noted();
                        d.stage = true;
                        std::memcpy(d.last, before.vertices, 16);
                        d.last_base_vertex = before.base_vertex;
                        std::memcpy(d.world, world.m, 64);
                        std::memcpy(d.last_world, before.m, 64);
                        m.draws.push_back(d);
                    }
                }
                // (A flat picture that shows another cell now.)
                else if (dc.vb[0].size != 0 && dc.vb[0].stride >= 20 && vs->info.vb_extent[0] >= 12 && count != 0 &&
                         count <= kMostFlat && ((vs->info.constant_bank_mask >> kMaterialBlock) & 1) &&
                         (regs[reg::DB_DEPTH_CONTROL] & 4)) {
                    if (const uint8_t* material = block(kMaterialBlock, 96)) {
                        std::memcpy(world.cell, material + 64, 8);
                        std::memcpy(world.cell + 2, material + 80, 8);
                    }
                    if (world.last >= 0 && other_cell(h.worlds[static_cast<size_t>(world.last)].cell, world.cell)) {
                        UpscaleMotionDraw d = noted();
                        d.stage = d.changed = true;
                        std::memcpy(d.current, &dc.vb[0], 16);
                        std::memcpy(d.last, &dc.vb[0], 16);
                        std::memcpy(d.world, world.m, 64);
                        std::memcpy(d.last_world, world.m, 64);
                        m.draws.push_back(d);
                    }
                }
                m.worlds.push_back(world);
                m.mark = world.moved ? static_cast<int>(UpscaleMotion::kMark) : 0;
            }
        }
        return false;
    }
    if (color == nullptr || color->format != kVelocityFormat || count == 0) return false;
    uint64_t hash = 0;
    program(regs[reg::SQ_PGM_START_VS] << 8, regs[reg::SQ_PGM_START_VS + 4] << 3, hash);
    if (hash != kVelocityProgram) return false;
    UpscaleCamera camera;
    if (dc.vb[1].size == 0 || dc.vb[2].size == 0 || dc.vb[1].stride < 16 || dc.vb[2].stride < 16 ||
        !read_camera(block(kCameraBlock, 256), extra, camera)) {
        return false;
    }
    if (m.cameras.empty() || !same_camera(m.cameras.back(), camera)) m.cameras.push_back(camera);
    if (m.camera_from != 1) {
        m.camera = camera;
        m.camera_from = 1;
    }
    UpscaleMotionDraw d = noted();
    std::memcpy(d.last, &dc.vb[2], 16);
    d.camera = static_cast<uint32_t>(m.cameras.size() - 1);
    m.draws.push_back(d);
    if (!extra) m.fighter_vertices.push_back(vertices), m.skinned_sorted = false;
    return true;
}

// The title's motion blur smears a fighter along his way over the screen
// since the last frame, the camera's part of it too. When its camera jumps
// (a hit's: near the fighters from one frame to the next) without its own
// word for a cut, that way is half the screen, and for one frame the fighter
// is drawn out over it. A jump (camera_cut.h, as the upscaler forgets its
// history by) is no way anything went: the velocity pass is left out then,
// and its map holds no motion.
bool Renderer::blurs_a_jump(const Registers& regs, const Target& color) {
    if (color.format != kVelocityFormat) return false;
    uint64_t hash = 0;
    program(regs[reg::SQ_PGM_START_VS] << 8, regs[reg::SQ_PGM_START_VS + 4] << 3, hash);
    if (hash != kVelocityProgram) return false;
    BlurCamera& b = blur_camera_;
    if (replaying_ || b.frame == frame_number_) return b.jump; // (an extra frame: as its frame)
    const CameraStep before = b.frame + 1 == frame_number_ ? b.step : CameraStep{};
    b = BlurCamera{frame_number_, {}, false};
    UpscaleCamera camera;
    if (!read_camera(guest_block(regs, kCameraBlock, 256), false, camera)) return false;
    double turn = 0;
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) turn += double{camera.view[i * 4 + k]} * camera.last_view[i * 4 + k];
    }
    // (A view's rows: x R + t; the camera at -t R^T.)
    const auto at = [](const float* v, int j) {
        return -(double{v[12]} * v[j * 4] + double{v[13]} * v[j * 4 + 1] + double{v[14]} * v[j * 4 + 2]);
    };
    for (int j = 0; j < 3; ++j) b.step.move[j] = at(camera.view, j) - at(camera.last_view, j);
    b.step.turn = std::acos(std::clamp((turn - 1.0) / 2.0, -1.0, 1.0)) * 57.29577951308232;
    b.step.known = true;
    b.jump = camera_cut(before, b.step);
    if (stretch_ != nullptr && (b.jump || b.step.distance() > 100)) {
        std::fprintf(stderr, "ttt2: stretch check: frame %llu, battle %u: the title blurs over a step of its camera of %.0f, turned %.1f%s\n",
                     static_cast<unsigned long long>(frame_number_), gpu::shown_fight_frame(), b.step.distance(), b.step.turn,
                     b.jump ? ": a jump, left out" : "");
    }
    static const bool shown = std::getenv("TTT2_STRETCH_BLUR") != nullptr; // (a test's: blurred all the same)
    if (shown) b.jump = false;
    return b.jump;
}

// ------------------------------------------------------------ the vectors

bool Renderer::upscale_vectors(const Image& colour, UpscaleFrame& frame, bool upscaler) {
    UpscaleMotion& m = upscale_mv_;
    if (m.kept_pass != upscale_.pass) {
        m.kept_pass = upscale_.pass;
        m.kept = UpscaleFrame{};
        std::copy(frame.jitter, frame.jitter + 2, m.kept.jitter);
        m.kept.reset = false;
        m.kept_made = upscale_motion_make(colour, m.kept);
    } else if (m.kept_made && m.width == colour.width && m.height == colour.height) {
        m.colour = &colour; // (dumped: the last picture they were asked for)
    }
    if (!m.kept_made || m.width != colour.width || m.height != colour.height) return false;
    frame.motion = m.network_made && !upscaler ? &m.network : m.kept.motion;
    frame.reactive = m.kept.reactive;
    frame.depth = m.kept.depth;
    frame.depth_view = m.kept.depth_view;
    frame.camera_near = m.kept.camera_near;
    frame.camera_far = m.kept.camera_far;
    frame.camera_fov_y = m.kept.camera_fov_y;
    frame.camera_still = m.kept.camera_still;
    frame.reset = frame.reset || m.kept.reset;
    return true;
}

bool Renderer::upscale_motion_make(const Image& colour, UpscaleFrame& frame) {
    UpscaleMotion& m = upscale_mv_;
    Upscale& u = upscale_;
    UpscaleHistory& history = u.history;
    const bool extra = u.phase != 0;
    const bool now = m.pass == u.pass;
    m.network_made = false;
    const int from = now ? m.camera_from : 0;
    // The last picture: of this title frame (its fighters in the same pose) or the one before.
    const bool pose_same = history.camera_frame == u.frame;
    const bool follows = history.camera_frame + 1 == u.frame || pose_same;
    const UpscaleCamera last = history.camera;
    double stage[16];
    const bool stage_moves = now && (history.worlds_frame + 1 == u.frame || history.worlds_frame == u.frame) &&
                             stage_step(history.worlds, m.worlds, stage);
    if (now) {
        std::swap(history.worlds, m.worlds);
        history.worlds_frame = u.frame;
    }
    // The view of the last picture: the title's own word for its last
    // frame's, or the one kept where either is an extra frame's.
    const bool own_view = follows && (extra || history.extra);
    const bool title_follows = !extra && history.title_frame + 1 == u.frame;
    const UpscaleCamera title = history.title;
    if (from != 0) {
        history.camera = m.camera;
        history.camera_frame = u.frame;
        if (!extra) {
            history.title = m.camera;
            history.title_frame = u.frame;
        }
    }
    if (from == 0) {
        ++m.none;
        return false;
    }
    if (from == 2) ++m.scene_cameras;
    const UpscaleCamera& cam = m.camera;
    const uint32_t w = colour.width, h = colour.height;
    // Its images, the picture's size (made again when the title's scene
    // width changes, after what was recorded is done).
    if (m.image.image == VK_NULL_HANDLE || m.image.width != w || m.image.height != h) {
        if (m.image.image != VK_NULL_HANDLE) {
            submit(true);
            destroy_image(m.image);
            destroy_image(m.fighters);
            destroy_image(m.changed);
            if (m.network.image != VK_NULL_HANDLE) destroy_image(m.network);
            m.network = Image{};
        }
        const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        m.image = create_image(VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, w, h, 1, 1, usage,
                               VK_IMAGE_VIEW_TYPE_2D);
        m.fighters = create_image(VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, w, h, 1, 1,
                                  usage & ~VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_VIEW_TYPE_2D);
        m.changed = create_image(VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, w, h, 1, 1,
                                 usage & ~VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_VIEW_TYPE_2D);
    }
    // The scene's depth, as its draws left it (nothing writes it after them,
    // up to here); a depth view of it, kept with the target.
    Target* depth = const_cast<Target*>(m.scene_depth);
    if (depth != nullptr && (depth->clear_aspect & VK_IMAGE_ASPECT_DEPTH_BIT)) depth = nullptr;
    VkImageView depth_view = VK_NULL_HANDLE, stencil_view = VK_NULL_HANDLE;
    const auto aspect_view = [&](uint32_t key, VkImageAspectFlags aspect) {
        for (const auto& [k, v] : depth->views) {
            if (k == key) return v;
        }
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = depth->image.image;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = depth->image.format;
        vci.subresourceRange = {aspect, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        VK_CHECK(vkCreateImageView(ctx_.device, &vci, nullptr, &view));
        depth->views.emplace_back(key, view);
        return view;
    };
    if (depth != nullptr) {
        depth_view = aspect_view(kDepthViewKey, VK_IMAGE_ASPECT_DEPTH_BIT);
        if (stage_moves && (depth->image.aspect & VK_IMAGE_ASPECT_STENCIL_BIT)) {
            stencil_view = aspect_view(kStencilViewKey, VK_IMAGE_ASPECT_STENCIL_BIT);
        }
    }
    // The scene's viewport in the picture's pixels (the picture: the scene
    // composed, as wide as its depth image or stretched from it; or the
    // depth image is wider than the scene, its rows being multiples of 32 of
    // the title's pixels: 736 for its width of 720).
    const auto stretch = [](uint32_t picture, uint32_t image, float half_viewport) {
        if (image > picture && std::fabs(2.0f * std::fabs(half_viewport) - static_cast<float>(picture)) < 0.51f) return 1.0f;
        return static_cast<float>(picture) / static_cast<float>(image);
    };
    const float kx = depth != nullptr ? stretch(w, depth->image.width, m.viewport[0]) : 1.0f;
    const float ky = depth != nullptr ? stretch(h, depth->image.height, m.viewport[2]) : 1.0f;
    float viewport[4] = {m.viewport[0] * kx, m.viewport[1] * kx, m.viewport[2] * ky, m.viewport[3] * ky};
    float depth_range[2] = {m.depth_range[0], m.depth_range[1]};
    if (m.scene_depth == nullptr || viewport[0] == 0 || viewport[2] == 0 || depth_range[1] == 0) {
        // (No scene draw noted: the title's whole picture, y up.)
        viewport[0] = 0.5f * w, viewport[1] = 0.5f * w, viewport[2] = -0.5f * h, viewport[3] = 0.5f * h;
        depth_range[0] = depth_range[1] = 0.5f;
    }
    std::copy(viewport, viewport + 4, m.picture_viewport);
    std::copy(depth_range, depth_range + 2, m.picture_depth);
    // This frame's view-projection and the last frame's (its projection, if
    // it was the frame before, else this one's).
    double view[16], projection[16], last_view[16], last_projection[16], now_vp[16], last_vp[16], inverse[16],
        reproject[16], still[16];
    widen(cam.view, view);
    widen(cam.projection, projection);
    widen(own_view ? last.view : cam.last_view, last_view);
    widen(follows ? last.projection : cam.projection, last_projection);
    multiply(view, projection, now_vp);
    multiply(last_view, last_projection, last_vp);
    if (!invert(now_vp, inverse)) {
        ++m.none;
        return false;
    }
    // (A point of the picture is one of the stage's: back by the stage's step, then the last frame's camera.)
    double back[16], stage_turned = 0;
    if (stage_moves && invert(stage, back)) {
        double was[16];
        multiply(inverse, back, was);
        multiply(was, last_vp, reproject);
        multiply(inverse, last_vp, still);
        stage_turned = std::acos(std::clamp((stage[0] + stage[5] + stage[10] - 1.0) / 2.0, -1.0, 1.0)) * 57.29577951308232;
    } else {
        multiply(inverse, last_vp, reproject);
        std::copy(reproject, reproject + 16, still);
    }
    // A cut: the title's last view is not the view the last frame had (the
    // title starts its motion blur again), or the camera jumped (camera_cut).
    bool title_cut = false;
    if (title_follows) {
        for (int i = 0; i < 16 && !title_cut; ++i) {
            const float tolerance = i >= 12 ? 1.0f : 1e-3f; // (the translation's row: world units)
            title_cut = std::fabs(cam.last_view[i] - title.view[i]) > tolerance;
        }
    }
    // (A view's rows: x R + t; the camera at -t R^T.)
    const auto position = [](const double* v, double* c) {
        for (int j = 0; j < 3; ++j) c[j] = -(v[12] * v[j * 4] + v[13] * v[j * 4 + 1] + v[14] * v[j * 4 + 2]);
    };
    double c_now[3], c_last[3], trace = 0;
    position(view, c_now);
    // (A title frame: over the title's own last step, whatever picture was last.)
    double before[16];
    widen(extra ? last.view : cam.last_view, before);
    position(before, c_last);
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) trace += view[i * 4 + k] * before[i * 4 + k];
    }
    CameraStep step;
    for (int i = 0; i < 3; ++i) step.move[i] = c_now[i] - c_last[i];
    const double moved = step.distance();
    const double turned = std::acos(std::clamp((trace - 1.0) / 2.0, -1.0, 1.0)) * 57.29577951308232;
    const double zoomed = std::fabs(projection[5] / (title_follows ? title.projection[5] : last_projection[5]) - 1.0);
    step.turn = std::max(turned, stage_turned);
    step.zoom = zoomed;
    step.known = true;
    bool jump = false;
    if (!extra) {
        jump = camera_cut(history.step_frame + 1 == u.frame ? history.step : CameraStep{}, step);
        history.step = step;
        history.step_frame = u.frame;
    }
    const bool cut = title_cut || jump;
    if (!cut) { // (the statistics: the most the camera moved, turned)
        if (moved > m.moved_max) m.moved_max = moved, m.moved_at = gpu::shown_fight_frame();
        if (turned > m.turned_max) m.turned_max = turned, m.turned_at = gpu::shown_fight_frame();
        m.stage_turned_max = std::max(m.stage_turned_max, stage_turned);
    }
    m.cuts_title += title_cut;
    m.cuts_jump += jump && !title_cut;
    m.cut = cut;

    // The fighters' draws' vertex buffers and cameras (read by the vertex
    // shader by address), uploaded first (an upload may send what was
    // recorded: not within the pass).
    const bool fighters = now && !m.draws.empty() && depth != nullptr && kx == 1.0f && ky == 1.0f;
    VkDeviceSize records = 0;
    VkPipeline fighter_pipeline = VK_NULL_HANDLE, changed_pipeline = VK_NULL_HANDLE, network_pipeline = VK_NULL_HANDLE;
    if (fighters) {
        fighter_pipeline = upscale_motion_pipeline(2, depth->image.format);
        if (std::any_of(m.draws.begin(), m.draws.end(), [](const UpscaleMotionDraw& d) { return d.changed; })) {
            changed_pipeline = upscale_motion_pipeline(2);
            if (nr_vectors_) network_pipeline = upscale_motion_pipeline(2, VK_FORMAT_R16G16_SFLOAT);
        }
        FighterDraw* out = reinterpret_cast<FighterDraw*>(upload(sizeof(FighterDraw) * m.draws.size(), 16, records));
        for (size_t i = 0; i < m.draws.size(); ++i) {
            const UpscaleMotionDraw& d = m.draws[i];
            const UpscaleCamera& k = extra || d.stage ? cam : m.cameras[d.camera]; // (theirs is not blended)
            FighterDraw& f = out[i];
            std::memcpy(f.current, d.current, 16);
            std::memcpy(f.last, pose_same ? d.current : d.last, 16);
            f.misc[0] = d.base_vertex;
            f.misc[1] = d.last_base_vertex;
            f.misc[2] = f.misc[3] = 0;
            std::memcpy(f.view, k.view, 64);
            std::memcpy(f.last_view, own_view ? last.view : k.last_view, 64);
            if (d.stage) { // (the last picture's own vertices, of the same pose or not)
                std::memcpy(f.last, d.last, 16);
                f.misc[2] = std::bit_cast<uint32_t>(kPersonStep);
                f.misc[3] = d.changed ? 1 : 0;
                in_world(d.world, f.view);
                in_world(d.last_world, f.last_view);
            }
            std::memcpy(f.projection, k.projection, 64);
            std::memcpy(f.last_projection, follows ? last.projection : k.projection, 64);
        }
    }

    if (!extra) stretch_check(w, h, depth, kx, ky, fighters, frame, cut);

    VkDeviceSize still_at = 0;
    {
        float f[16];
        for (int i = 0; i < 16; ++i) f[i] = static_cast<float>(still[i]);
        std::memcpy(upload(sizeof f, 16, still_at), f, sizeof f);
        chunks_touched_ |= 1u << (still_at / ring_.chunk_size());
        // (Also in the commands recorded next, though this upload may have
        // sent those before; and the indices, where the draws left them:
        // nothing is uploaded from here to the end of the pass.)
        if (fighters) {
            chunks_touched_ |= 1u << (records / ring_.chunk_size());
            for (const UpscaleMotionDraw& d : m.draws) {
                const size_t chunk = d.first / ring_.chunk_size();
                if (d.indexed && ring_turns_[chunk] == d.turn) chunks_touched_ |= 1u << chunk;
            }
        }
    }

    end_rendering();
    if (fighters && !extra) stretch_check_draws(records);
    if (m.no_marks.image == VK_NULL_HANDLE) { // (bound where the scene has no stencil: not read)
        m.no_marks = create_image(VK_FORMAT_R8_UINT, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, 1, 1,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_VIEW_TYPE_2D);
    }
    const VkCommandBuffer c = cmd();
    uint32_t pair = UINT32_MAX;
    if (m.queries != VK_NULL_HANDLE) {
        pair = m.query_next;
        m.query_next = (m.query_next + 1) % UpscaleMotion::kTimed;
        if (m.query_written[pair]) {
            uint64_t ts[2];
            if (vkGetQueryPoolResults(ctx_.device, m.queries, 2 * pair, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) ==
                    VK_SUCCESS &&
                ts[1] >= ts[0]) {
                const double ms = static_cast<double>(ts[1] - ts[0]) * ctx_.properties.limits.timestampPeriod * 1e-6;
                m.gpu_ms += ms;
                m.gpu_max_ms = std::max(m.gpu_max_ms, ms);
                ++m.timed;
            }
        }
        vkCmdResetQueryPool(c, m.queries, 2 * pair, 2);
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m.queries, 2 * pair);
    }

    // 1. The camera's, every pixel.
    {
        CameraPush push{};
        for (int i = 0; i < 16; ++i) push.reproject[i] = static_cast<float>(reproject[i]);
        std::memcpy(push.viewport, viewport, sizeof viewport);
        push.size[0] = static_cast<float>(w);
        push.size[1] = static_cast<float>(h);
        push.size[2] = 1.0f / kx;
        push.size[3] = 1.0f / ky;
        push.depth[0] = depth_range[0];
        push.depth[1] = depth_range[1];
        push.depth[2] = depth_view != VK_NULL_HANDLE ? 1.0f : 0.0f;
        push.jitter[0] = frame.jitter[0];
        push.jitter[1] = frame.jitter[1];
        push.depth[3] = stencil_view != VK_NULL_HANDLE ? 1.0f : 0.0f;
        const VkDeviceAddress still_address = ring_.address() + still_at;
        std::memcpy(push.still, &still_address, sizeof still_address);
        const VkDescriptorImageInfo images[3] = {
            {m.sampler, depth_view != VK_NULL_HANDLE ? depth_view : null_texture().view, VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, m.image.view, VK_IMAGE_LAYOUT_GENERAL},
            {m.sampler, stencil_view != VK_NULL_HANDLE ? stencil_view : m.no_marks.view, VK_IMAGE_LAYOUT_GENERAL}};
        VkWriteDescriptorSet writes[3]{};
        for (uint32_t i = 0; i < 3; ++i) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = i != 1 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writes[i].pImageInfo = &images[i];
        }
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, m.camera_pipeline);
        bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, m.camera_layout, 3, writes);
        vkCmdPushConstants(c, m.camera_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
        vkCmdDispatch(c, (w + 7) / 8, (h + 7) / 8, 1);
        barrier();
    }

    // 2. The fighters' own, over it, where the scene shows them.
    uint32_t drawn = 0, people = 0;
    {
        VkRenderingAttachmentInfo ca[2]{};
        for (int i = 0; i < 2; ++i) {
            ca[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            ca[i].imageView = i == 0 ? m.image.view : m.fighters.view;
            ca[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            ca[i].loadOp = i == 0 ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
            ca[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
        VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        if (fighters) {
            da.imageView = depth->image.view;
            da.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            da.storeOp = VK_ATTACHMENT_STORE_OP_STORE; // (not written: as it was)
        }
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        info.renderArea = {{0, 0}, {w, h}};
        info.layerCount = 1;
        info.colorAttachmentCount = 2;
        info.pColorAttachments = ca;
        info.pDepthAttachment = fighters ? &da : nullptr;
        const auto draw = [&](bool changed, float value = 1.0f) {
            vkCmdBindIndexBuffer(c, ring_.buffer(), 0, VK_INDEX_TYPE_UINT32);
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, changed ? changed_pipeline : fighter_pipeline);
            // The scene's viewport (in the depth image's pixels: the same as
            // the picture's here), jittered as the scene's draws were, and
            // its depth range.
            VkViewport v{};
            v.x = viewport[1] - viewport[0] + frame.jitter[0];
            v.width = 2.0f * viewport[0];
            v.y = viewport[3] - viewport[2] + frame.jitter[1];
            v.height = 2.0f * viewport[2];
            v.minDepth = std::clamp(depth_range[0] - depth_range[1], 0.0f, 1.0f);
            v.maxDepth = std::clamp(depth_range[0] + depth_range[1], 0.0f, 1.0f);
            const VkRect2D scissor{{0, 0}, {w, h}};
            vkCmdSetViewport(c, 0, 1, &v);
            vkCmdSetScissor(c, 0, 1, &scissor);
            FighterPush push{};
            const VkDeviceAddress address = ring_.address() + records;
            push.draws[0] = static_cast<uint32_t>(address);
            push.draws[1] = static_cast<uint32_t>(address >> 32);
            push.pull = changed ? 0.0f : kPull;
            std::memcpy(push.viewport, viewport, sizeof viewport);
            push.jitter[0] = frame.jitter[0];
            push.jitter[1] = frame.jitter[1];
            push.depth[0] = depth_range[0], push.depth[1] = depth_range[1];
            push.depth[2] = cam.projection[10], push.depth[3] = cam.projection[14];
            const VkDescriptorImageInfo scene_depth{m.sampler, depth_view, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &scene_depth;
            bind_descriptors(c, VK_PIPELINE_BIND_POINT_GRAPHICS, m.fighter_layout, 1, &write);
            push.jitter[3] = value;
            for (size_t i = 0; i < m.draws.size(); ++i) {
                const UpscaleMotionDraw& d = m.draws[i];
                if (d.changed != changed) continue;
                // (Its chunk written again since: a frame with uploads of the whole ring's size.)
                if (d.indexed && ring_turns_[d.first / ring_.chunk_size()] != d.turn) continue;
                // (Both sides: the scene draws hair's, this pass of the title's
                // culls one. What is hidden fails the depth test all the same.)
                vkCmdSetCullMode(c, VK_CULL_MODE_NONE);
                vkCmdSetFrontFace(c, d.front);
                vkCmdSetPrimitiveTopology(c, d.topology);
                vkCmdSetPrimitiveRestartEnable(c, d.restart);
                push.index = static_cast<uint32_t>(i);
                push.jitter[2] = d.stage ? 0.0f : 1.0f;
                people += d.stage;
                vkCmdPushConstants(c, m.fighter_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                   sizeof push, &push);
                if (d.indexed) vkCmdDrawIndexed(c, d.count, 1, static_cast<uint32_t>(d.first / 4), 0, 0);
                else vkCmdDraw(c, d.count, 1, 0, 0);
                ++drawn;
            }
        };
        // (Without the fighters the pass only clears their mask.)
        vkCmdBeginRendering(c, &info);
        if (fighters) draw(false);
        vkCmdEndRendering(c);
        barrier();
        // 3. The flat pictures that changed (they read the scene's depth: not attached).
        if (changed_pipeline != VK_NULL_HANDLE) {
            ca[1].imageView = m.changed.view; // (cleared)
            info.colorAttachmentCount = 1;
            info.pColorAttachments = &ca[1];
            info.pDepthAttachment = nullptr;
            frame.reactive = &m.changed;
            const VkDescriptorImageInfo scene{m.sampler, depth_view, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &scene;
            bind_descriptors(c, VK_PIPELINE_BIND_POINT_GRAPHICS, m.fighter_layout, 1, &write);
            vkCmdBeginRendering(c, &info);
            draw(true);
            vkCmdEndRendering(c);
            barrier();
            if (nr_vectors_) {
                if (m.network.image == VK_NULL_HANDLE || m.network.width != w || m.network.height != h) {
                    m.network = create_image(VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, w, h, 1, 1,
                                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                             VK_IMAGE_VIEW_TYPE_2D);
                }
                const VkImageCopy all{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0},
                                      {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
                vkCmdCopyImage(c, m.image.image, VK_IMAGE_LAYOUT_GENERAL, m.network.image, VK_IMAGE_LAYOUT_GENERAL, 1, &all);
                barrier();
                ca[1].imageView = m.network.view;
                ca[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                changed_pipeline = network_pipeline;
                bind_descriptors(c, VK_PIPELINE_BIND_POINT_GRAPHICS, m.fighter_layout, 1, &write);
                vkCmdBeginRendering(c, &info);
                draw(true, -30000.0f);
                vkCmdEndRendering(c);
                barrier();
                m.network_made = true;
            }
        }
    }
    if (pair != UINT32_MAX) {
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m.queries, 2 * pair + 1);
        m.query_written[pair] = true;
    }
    // (Our pipelines are bound in the command buffer now.)
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
    ++m.frames;
    m.draws_drawn += drawn - people;
    m.stage_drawn += people;
    m.made = extra ? UINT64_MAX : frame_number_; // (dumped: the title frames')
    m.colour = &colour;
    m.width = w;
    m.height = h;

    frame.motion = &m.image;
    if (depth_view != VK_NULL_HANDLE && depth->image.width >= w && depth->image.height >= h) {
        frame.depth = &depth->image;
        frame.depth_view = depth_view;
    }
    // The camera, for the upscaler: GL's projection (z -w..w, w = -z, row
    // vectors): near and far where z' is -w and w (far infinite: 0), the
    // vertical field of view from the y scale.
    {
        const float a = cam.projection[10], b = cam.projection[14];
        frame.camera_near = std::fabs(a - 1.0f) > 1e-6f ? b / (a - 1.0f) : 0.0f;
        frame.camera_far = std::fabs(a + 1.0f) > 1e-6f ? b / (a + 1.0f) : 0.0f;
        if (!(frame.camera_far > frame.camera_near) || frame.camera_far > 1e7f) frame.camera_far = 0;
        frame.camera_fov_y = 2.0f * std::atan(1.0f / cam.projection[5]);
    }
    frame.camera_still = title_follows && !stage_moves && std::memcmp(cam.view, title.view, sizeof cam.view) == 0 &&
                         std::memcmp(cam.projection, title.projection, sizeof cam.projection) == 0;
    // No history across a cut.
    frame.reset = frame.reset || cut;
    if (tracing()) {
        std::fprintf(stderr, "trace: upscale: motion vectors %ux%u: camera from the %s, %u fighter draws%s%s\n", w, h,
                     from == 1 ? "velocity pass" : "scene", drawn, depth_view != VK_NULL_HANDLE ? ", depth" : ", no depth",
                     cut ? ", a cut" : "");
    }
    return true;
}

// ------------------------------------------------------------ debugging

// At a fight capture (renderer.cpp): the frame's vectors, the fighters' mask
// and the depth as <stem>.pfm (three floats a pixel: x, y, depth; the depth
// negative where the fighters' pass wrote; PFM's rows bottom to top) and the
// picture they belong to as <stem>_pic.png, in TTT2_UPSCALE_MV_DUMP; waits for
// the GPU.
void Renderer::upscale_motion_dump(const std::string& stem) {
    UpscaleMotion& m = upscale_mv_;
    if (m.dump.empty() || m.made != frame_number_ || m.colour == nullptr) return;
    const uint32_t w = m.width, h = m.height;
    const Target* depth = m.scene_depth;
    const bool has_depth = depth != nullptr && depth->image.width >= w && depth->image.height >= h &&
                           !(depth->clear_aspect & VK_IMAGE_ASPECT_DEPTH_BIT);
    const auto read = [&](const Image& img, VkImageAspectFlags aspect, uint32_t texel) {
        const VkDeviceSize bytes = VkDeviceSize{w} * h * texel;
        VkDeviceSize offset = 0;
        upload(bytes, 16, offset);
        end_rendering();
        barrier();
        VkBufferImageCopy region{};
        region.bufferOffset = offset;
        region.imageSubresource = {aspect, 0, 0, 1};
        region.imageExtent = {w, h, 1};
        vkCmdCopyImageToBuffer(cmd(), img.image, VK_IMAGE_LAYOUT_GENERAL, ring_.buffer(), 1, &region);
        submit(true);
        return std::vector<uint8_t>(ring_.mapped() + offset, ring_.mapped() + offset + bytes);
    };
    const std::vector<uint8_t> motion = read(m.image, VK_IMAGE_ASPECT_COLOR_BIT, 4);
    const std::vector<uint8_t> mask = read(m.fighters, VK_IMAGE_ASPECT_COLOR_BIT, 1);
    const std::vector<uint8_t> depths = has_depth ? read(depth->image, VK_IMAGE_ASPECT_DEPTH_BIT, 4) : std::vector<uint8_t>();
    const auto half = [](uint16_t hv) {
        const uint32_t sign = (hv >> 15) & 1, exponent = (hv >> 10) & 0x1F, mantissa = hv & 0x3FF;
        float f;
        if (exponent == 0) f = std::ldexp(static_cast<float>(mantissa), -24);
        else if (exponent == 31) f = mantissa ? NAN : INFINITY;
        else f = std::ldexp(static_cast<float>(mantissa | 0x400), static_cast<int>(exponent) - 25);
        return sign ? -f : f;
    };
    std::vector<float> out(size_t{w} * h * 3);
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t row = h - 1 - y; // (PFM: bottom row first)
        for (uint32_t x = 0; x < w; ++x) {
            const size_t i = size_t{row} * w + x, o = (size_t{y} * w + x) * 3;
            uint16_t v[2];
            std::memcpy(v, &motion[i * 4], 4);
            float d = 1.0f;
            if (has_depth) std::memcpy(&d, &depths[i * 4], 4);
            out[o] = half(v[0]);
            out[o + 1] = half(v[1]);
            out[o + 2] = mask[i] > 127 ? -d : d;
        }
    }
    std::ofstream f(stem + ".pfm", std::ios::binary);
    char header[64];
    const int n = std::snprintf(header, sizeof header, "PF\n%u %u\n-1.0\n", w, h);
    f.write(header, n);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size() * sizeof(float)));
    f.close();
    save_image(*m.colour, stem + "_pic.png");
    std::FILE* t = std::fopen((stem + ".txt").c_str(), "w");
    if (t != nullptr) {
        std::fprintf(t, "frame %llu size %u %u camera %s draws %zu cut %d depth %d viewport %g %g %g %g\n",
                     static_cast<unsigned long long>(frame_number_), w, h, m.camera_from == 1 ? "velocity" : "scene",
                     m.draws.size(), m.cut ? 1 : 0, has_depth ? 1 : 0, static_cast<double>(m.viewport[0]),
                     static_cast<double>(m.viewport[1]), static_cast<double>(m.viewport[2]),
                     static_cast<double>(m.viewport[3]));
        std::fclose(t);
    }
}

void Renderer::upscale_motion_report() {
    UpscaleMotion& m = upscale_mv_;
    stretch_check_report();
    if (!m.on || (m.frames == 0 && m.none == 0)) return;
    std::fprintf(stderr, "ttt2: upscale: motion vectors in %llu frames (%llu with the scene's camera, %llu without a camera), "
                         "%.1f fighter draws a frame and %.1f of the stage's people; cuts: %llu by the title, %llu jumps; the camera moved at most %.1f "
                         "(battle frame %u), turned %.2f degrees (%u), the stage turned %.2f; %.3f ms a frame on the GPU (%.3f max, %llu timed)\n",
                 static_cast<unsigned long long>(m.frames), static_cast<unsigned long long>(m.scene_cameras),
                 static_cast<unsigned long long>(m.none),
                 m.frames ? static_cast<double>(m.draws_drawn) / static_cast<double>(m.frames) : 0.0,
                 m.frames ? static_cast<double>(m.stage_drawn) / static_cast<double>(m.frames) : 0.0,
                 static_cast<unsigned long long>(m.cuts_title), static_cast<unsigned long long>(m.cuts_jump), m.moved_max,
                 m.moved_at, m.turned_max, m.turned_at, m.stage_turned_max, m.timed ? m.gpu_ms / static_cast<double>(m.timed) : 0.0,
                 m.gpu_max_ms, static_cast<unsigned long long>(m.timed));
    m.frames = m.none = m.scene_cameras = m.draws_drawn = m.stage_drawn = m.cuts_title = m.cuts_jump = m.timed = 0;
    m.gpu_ms = m.gpu_max_ms = m.moved_max = m.turned_max = m.stage_turned_max = 0;
    m.moved_at = m.turned_at = 0;
}

} // namespace cafe::gpu::vk
