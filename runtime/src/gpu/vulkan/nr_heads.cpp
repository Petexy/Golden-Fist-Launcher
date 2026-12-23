// The heads' own run of the network (nr_heads.h: which heads, their boxes),
// in the frame between the scene and its post effects, round the first run
// (Renderer::neural_run):
//  1. before it, their picture is made from the scene's as it was drawn:
//     each head's cell shows its box, enlarged (Catmull-Rom). In a jittered
//     scene (an upscaler's) the pixels are read where the jitter put them, so
//     a head that holds still does so in its cell, and the network's history
//     gathers what each frame's jitter shows of it. The scene's vectors are
//     put into the cell's pixels and get what the box itself did: where the
//     same point was in the last frame's cell.
//  2. the network runs over the scene as ever, then over the heads' picture,
//     in an instance and with a history of its own.
//  3. what the second run changed is put over what the first did: result =
//     the first run's x (1 - w) + (the picture as drawn + the change) x w.
//     w fades at the box's edge, and with the distance from the head (the
//     scene's depth): the stage behind a head, or a fist well in front of
//     it, stays the first run's, so no box is seen. The change is read at
//     the pixel's jittered place, over less than a pixel: an upscaler then
//     gathers the detail the network added above the scene's own size.
// Whether a head can be seen at all is counted from the depth, on the GPU,
// and read some frames later.
//
//   TTT2_NR_HEADS=0        without it: the first run alone
//   TTT2_NR_HEADS_ROWS     the heads' picture's rows, 256 to 1080 (default 720; 16:9)
//   TTT2_NR_HEADS_WEIGHTS  a weights file for it alone (the smaller network for the picture, the larger for the heads)
//   TTT2_NR_BODY           0 to 1: how much of the first run's darkening the fighters' bodies keep (default 1, all;
//                          a style that darkens bodies a lot then leaves them nearer to the heads, which it does not)
//   TTT2_NR_HEADS_SHOW=1   the boxes' outlines and what each run gave where; 2 the heads' picture over the scene
//   TTT2_NR_HEADS_TRACE=1  a line a frame: each head's place, size, share seen, weight

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"

#include <shaderc/shaderc.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace cafe::gpu::vk {
namespace {

#define NR_HEADS_COMMON R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 8, local_size_y = 8) in;
struct Head {
    vec4 view, cell;           // the part of the picture its cell shows, the cell: x, y, width, height
    vec4 last_view, last_cell; // the last frame's
    vec4 box;                  // what is replaced
    vec4 mix;                  // the weight; the head's distance; from here on (world units from it) fading, to nothing
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Heads { Head h[]; };
layout(push_constant) uniform Pass {
    uvec2 heads;  // the buffer's address
    uint count;
    uint show;
    vec4 size;    // the picture's, the heads' picture's
    vec2 jitter;
    vec2 depth_a; // the scene's depth -> NDC z: offset, scale
    vec2 depth_b; // NDC z -> distance: a, b of the projection
    vec2 other;   // the change's footprint (picture pixels); the bodies' share of the darkening
    uvec4 rect;   // the pixels done: from, to
} pass;
float distance_of(float d) { return pass.depth_b.y / ((d - pass.depth_a.x) / pass.depth_a.y + pass.depth_b.x); }
)"

constexpr const char* kMakeShader = NR_HEADS_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D motion;
layout(set = 0, binding = 2, rgba8) uniform writeonly image2D given;
layout(set = 0, binding = 3, rgba8) uniform writeonly image2D picture;
layout(set = 0, binding = 4, rg16f) uniform writeonly image2D vectors;
// Catmull-Rom from nine reads of a linear sampler, kept within what is round the point (no ringing).
vec3 enlarged(vec2 at) {
    vec2 s = pass.size.xy, c = floor(at - 0.5) + 0.5, f = at - c;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;
    vec2 p0 = (c - 1.0) / s, p3 = (c + 2.0) / s, p12 = (c + w2 / w12) / s;
    vec3 v = (textureLod(scene, vec2(p0.x, p0.y), 0.0).rgb * w0.x + textureLod(scene, vec2(p12.x, p0.y), 0.0).rgb * w12.x +
              textureLod(scene, vec2(p3.x, p0.y), 0.0).rgb * w3.x) * w0.y +
             (textureLod(scene, vec2(p0.x, p12.y), 0.0).rgb * w0.x + textureLod(scene, vec2(p12.x, p12.y), 0.0).rgb * w12.x +
              textureLod(scene, vec2(p3.x, p12.y), 0.0).rgb * w3.x) * w12.y +
             (textureLod(scene, vec2(p0.x, p3.y), 0.0).rgb * w0.x + textureLod(scene, vec2(p12.x, p3.y), 0.0).rgb * w12.x +
              textureLod(scene, vec2(p3.x, p3.y), 0.0).rgb * w3.x) * w3.y;
    vec3 a = textureLod(scene, c / s, 0.0).rgb, b = textureLod(scene, (c + vec2(1, 0)) / s, 0.0).rgb;
    vec3 d = textureLod(scene, (c + vec2(0, 1)) / s, 0.0).rgb, e = textureLod(scene, (c + 1.0) / s, 0.0).rgb;
    return clamp(v, min(min(a, b), min(d, e)), max(max(a, b), max(d, e)));
}
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    vec2 p = vec2(q) + 0.5;
    if (p.x > pass.size.z || p.y > pass.size.w) return;
    vec3 colour = vec3(0.25);
    vec2 v = vec2(0.0);
    Heads heads = Heads(pass.heads);
    for (uint i = 0u; i < pass.count; ++i) {
        vec4 cell = heads.h[i].cell;
        if (any(lessThan(p, cell.xy)) || any(greaterThan(p, cell.xy + cell.zw))) continue;
        vec4 view = heads.h[i].view;
        vec2 at = view.xy + (p - cell.xy) * view.zw / cell.zw; // (the scene's point, without the jitter)
        vec2 seen = clamp(at + pass.jitter, vec2(0.5), pass.size.xy - 0.5);
        colour = enlarged(seen);
        vec4 last_view = heads.h[i].last_view, last_cell = heads.h[i].last_cell;
        if (last_cell.z > 0.0) {
            vec2 was = at + texelFetch(motion, ivec2(seen), 0).xy;
            vec2 there = last_cell.xy + clamp((was - last_view.xy) / last_view.zw * last_cell.zw, vec2(1.0), last_cell.zw - 1.0);
            v = there - p;
        }
        break;
    }
    imageStore(given, q, vec4(colour, 1.0));
    imageStore(picture, q, vec4(colour, 1.0));
    imageStore(vectors, q, vec4(v, 0.0, 0.0));
}
)";

constexpr const char* kBlendShader = NR_HEADS_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D scene;   // as drawn
layout(set = 0, binding = 1) uniform sampler2D first;   // the first run's
layout(set = 0, binding = 2) uniform sampler2D given;   // the heads' picture as made
layout(set = 0, binding = 3) uniform sampler2D picture; // the second run's
layout(set = 0, binding = 4) uniform sampler2D depth_map;
layout(set = 0, binding = 5) uniform sampler2D fighters;
layout(set = 0, binding = 6, rgba8) uniform writeonly image2D result;
const vec3 kLuma = vec3(0.299, 0.587, 0.114);
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy + pass.rect.xy);
    if (q.x >= int(pass.rect.z) || q.y >= int(pass.rect.w)) return;
    vec3 drawn = texelFetch(scene, q, 0).rgb;
    vec4 whole = texelFetch(first, q, 0);
    vec3 o = whole.rgb;
    if (pass.other.y < 1.0) {
        // Where the first run darkened a fighter: part of the way back to the picture as drawn (its brightness alone, with
        // the first run's colour, turned skin orange); softened over their outline.
        float f = 0.0;
        ivec2 last = ivec2(pass.size.xy) - 1;
        for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x)
            f += texelFetch(fighters, clamp(q + ivec2(x, y), ivec2(0), last), 0).r / 9.0;
        float a = dot(drawn, kLuma), b = dot(o, kLuma);
        if (b < a) o = mix(o, drawn, f * (1.0 - pass.other.y) * smoothstep(0.0, 0.02, a - b));
    }
    float d = pass.depth_b.y != 0.0 ? distance_of(texelFetch(depth_map, q, 0).r) : -1.0;
    vec2 u = vec2(q) + 0.5 - pass.jitter;
    vec3 sum = vec3(0.0);
    float weights = 0.0, edge = 0.0;
    Heads heads = Heads(pass.heads);
    for (uint i = 0u; i < pass.count; ++i) {
        vec4 box = heads.h[i].box, mixed = heads.h[i].mix;
        vec2 in_box = (u - box.xy) / box.zw;
        if (any(lessThan(in_box, vec2(0.0))) || any(greaterThan(in_box, vec2(1.0)))) continue;
        vec2 e = smoothstep(vec2(0.0), vec2(0.18), min(in_box, 1.0 - in_box));
        float w = e.x * e.y * mixed.x;
        if (d >= 0.0) w *= 1.0 - smoothstep(mixed.z, mixed.w, abs(d - mixed.y));
        vec2 edges = min(in_box, 1.0 - in_box) * box.zw;
        if (min(edges.x, edges.y) < 1.0) edge = 1.0;
        if (w <= 0.0) continue;
        vec4 view = heads.h[i].view, cell = heads.h[i].cell;
        vec2 to_cell = cell.zw / view.zw;
        vec2 at = cell.xy + (u - view.xy) * to_cell;
        vec3 change = vec3(0.0);
        for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
            vec2 c = at + ((vec2(x, y) - 1.5) * 0.25 * pass.other.x) * to_cell;
            c = clamp(c, cell.xy + 0.5, cell.xy + cell.zw - 0.5) / pass.size.zw;
            change += textureLod(picture, c, 0.0).rgb - textureLod(given, c, 0.0).rgb;
        }
        sum += w * (drawn + change / 16.0);
        weights += w;
    }
    if (weights > 0.0) o = weights > 1.0 ? sum / weights : mix(o, sum / weights, weights);
    if (pass.show == 1u) {
        o = mix(o, vec3(0.1, 1.0, 0.3), 0.25 * min(weights, 1.0));
        if (edge > 0.0) o = vec3(1.0, 0.9, 0.1);
    } else if (pass.show == 2u) {
        o = textureLod(picture, (vec2(q) + 0.5) / pass.size.xy, 0.0).rgb;
    }
    imageStore(result, q, vec4(clamp(o, 0.0, 1.0), whole.a));
}
)";

// How much of a head shows: of the pixels in its disc, those with something at its distance, and all.
constexpr const char* kCountShader = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D depth_map;
layout(buffer_reference, std430, buffer_reference_align = 4) buffer Counts { uint n[]; };
layout(push_constant) uniform Pass {
    uvec2 counts;
    uvec2 size;
    vec4 disc;   // middle, radii
    vec2 depth_a, depth_b;
    float distance, within;
} pass;
void main() {
    vec2 r = (vec2(gl_GlobalInvocationID.xy) + 0.5) / 32.0 * 2.0 - 1.0; // (32 x 32 places of it)
    if (dot(r, r) > 1.0) return;
    vec2 p = pass.disc.xy + r * pass.disc.zw;
    Counts counts = Counts(pass.counts);
    atomicAdd(counts.n[1], 1u);
    if (any(lessThan(p, vec2(0.0))) || any(greaterThanEqual(p, vec2(pass.size)))) return;
    float d = pass.depth_b.y / ((texelFetch(depth_map, ivec2(p), 0).r - pass.depth_a.x) / pass.depth_a.y + pass.depth_b.x);
    if (abs(d - pass.distance) < pass.within) atomicAdd(counts.n[0], 1u);
}
)";

struct HeadRecord {
    float view[4], cell[4], last_view[4], last_cell[4], box[4], mix[4];
};
struct HeadsPush {
    uint32_t heads[2];
    uint32_t count, show;
    float size[4];
    float jitter[2];
    float depth_a[2], depth_b[2];
    float other[2];
    uint32_t rect[4];
};
static_assert(sizeof(HeadsPush) == 80);
struct CountPush {
    uint32_t counts[2], size[2];
    float disc[4];
    float depth_a[2], depth_b[2];
    float distance, within;
};
static_assert(sizeof(CountPush) == 56);

// World units (mm): of a head's middle, what is a head's; from there on fading out, to nothing.
constexpr float kNear = 380, kFar = 560, kCounted = 260;
constexpr float kManRadius = 275; // a man's head's sphere (a giant's, a small fighter's: its box as much larger, smaller)

void put(float (&out)[4], const nr::Rect& r) { out[0] = r.x, out[1] = r.y, out[2] = r.w, out[3] = r.h; }

float env_number(const char* name, float lowest, float highest, float otherwise) {
    const char* v = std::getenv(name);
    if (v == nullptr || v[0] == '\0') return otherwise;
    const float f = std::strtof(v, nullptr);
    return std::isfinite(f) ? std::clamp(f, lowest, highest) : otherwise;
}

} // namespace

// A compute pipeline of the runs' own: `sampled` images, then `storage` ones, `push` bytes of constants.
VkPipeline Renderer::neural_pipeline(const char* source, uint32_t sampled, uint32_t storage, uint32_t push,
                                     VkDescriptorSetLayout& set, VkPipelineLayout& layout) {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (uint32_t i = 0; i < sampled + storage; ++i) {
        bindings.push_back({i, i < sampled ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                            VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    }
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.flags = set_layout_flags();
    dli.bindingCount = static_cast<uint32_t>(bindings.size());
    dli.pBindings = bindings.data();
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &set));
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, push};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &set;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &range;
    VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &layout));
    note_set_layout(layout, set);
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler_, source, std::strlen(source),
                                                                   shaderc_compute_shader, "neural", "main", options);
    shaderc_compile_options_release(options);
    if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
        fatal("Vulkan: a shader of the neural rendering's own runs does not compile: %s", shaderc_result_get_error_message(result));
    }
    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mci.codeSize = shaderc_result_get_length(result);
    mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &module));
    shaderc_result_release(result);
    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module,
                 "main", nullptr};
    cpi.layout = layout;
    VkPipeline p;
    VK_CHECK(vkCreateComputePipelines(ctx_.device, pipeline_cache_, 1, &cpi, nullptr, &p));
    vkDestroyShaderModule(ctx_.device, module, nullptr);
    return p;
}

void Renderer::neural_heads_start(const ttt2_nr_host& host, bool asked) {
    NeuralHeads& n = nr_heads_;
    if (!asked && env_number("TTT2_NR_HEADS", 0, 1, 1) == 0) return;
    n.height = static_cast<uint32_t>(env_number("TTT2_NR_HEADS_ROWS", 256, 1080, 720)) / 8 * 8;
    n.width = n.height * 16 / 9 / 8 * 8;
    n.show = static_cast<int>(env_number("TTT2_NR_HEADS_SHOW", 0, 2, 0));
    n.body = env_number("TTT2_NR_BODY", 0, 1, 1);
    n.trace = env_number("TTT2_NR_HEADS_TRACE", 0, 1, 0) != 0;
    if (!n.stage.start(host, n.width, n.height, VK_FORMAT_R8G8B8A8_UNORM, ctx_.properties.limits.timestampPeriod,
                       nr::Stage::Work::Heads)) {
        return;
    }
    n.boxes.set_size(n.width, n.height);
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &n.nearest));
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &n.linear));
    n.make_pipeline = neural_pipeline(kMakeShader, 2, 3, sizeof(HeadsPush), n.make_set, n.make_layout);
    n.blend_pipeline = neural_pipeline(kBlendShader, 6, 1, sizeof(HeadsPush), n.blend_set, n.blend_layout);
    n.count_pipeline = neural_pipeline(kCountShader, 1, 0, sizeof(CountPush), n.count_set, n.count_layout);
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                    VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const auto image = [&](VkFormat format) {
        return create_image(format, VK_IMAGE_ASPECT_COLOR_BIT, n.width, n.height, 1, 1, usage, VK_IMAGE_VIEW_TYPE_2D);
    };
    n.given = image(VK_FORMAT_R8G8B8A8_UNORM);
    n.picture = image(VK_FORMAT_R8G8B8A8_UNORM);
    n.motion = image(VK_FORMAT_R16G16_SFLOAT);
    n.counts = ctx_.create_buffer(NeuralHeads::kCounts * nr::kHeads * 8, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    std::memset(n.counts.mapped, 0, n.counts.size);
    n.on = true;
    gpu::want_fighter_heads(true);
    std::fprintf(stderr, "ttt2: nr: the fighters' heads get a run of their own, in a picture of %ux%u%s\n", n.width, n.height,
                 n.body < 1 ? "; their bodies keep part of the first run's darkening (TTT2_NR_BODY)" : "");
}

void Renderer::neural_heads_stop() {
    NeuralHeads& n = nr_heads_;
    if (!n.on) return;
    n.on = false;
    gpu::want_fighter_heads(false);
    n.stage.stop([this] { submit(true); });
    for (Image* i : {&n.before, &n.given, &n.picture, &n.motion, &n.result}) {
        if (i->image != VK_NULL_HANDLE) destroy_image(*i);
    }
    for (VkPipeline p : {n.make_pipeline, n.blend_pipeline, n.count_pipeline}) vkDestroyPipeline(ctx_.device, p, nullptr);
    for (VkPipelineLayout l : {n.make_layout, n.blend_layout, n.count_layout}) vkDestroyPipelineLayout(ctx_.device, l, nullptr);
    for (VkDescriptorSetLayout s : {n.make_set, n.blend_set, n.count_set}) vkDestroyDescriptorSetLayout(ctx_.device, s, nullptr);
    vkDestroySampler(ctx_.device, n.linear, nullptr);
    vkDestroySampler(ctx_.device, n.nearest, nullptr);
    vkDestroyBuffer(ctx_.device, n.counts.buffer, nullptr);
    vkFreeMemory(ctx_.device, n.counts.memory, nullptr);
}

bool Renderer::neural_heads_make(const Image& image, const UpscaleFrame& vectors, const float (&jitter)[2], bool cut) {
    NeuralHeads& n = nr_heads_;
    const UpscaleMotion& m = upscale_mv_;
    const uint32_t w = image.width, h = image.height;
    ++n.frames;
    if (image.format != VK_FORMAT_R8G8B8A8_UNORM || m.picture_viewport[0] == 0 || m.picture_depth[1] == 0) {
        n.boxes.none();
        return false;
    }
    // (What the title sent with this frame's commands.)
    const FighterHeads& heads = gpu::fighter_heads();
    const UpscaleCamera& camera = m.camera;
    const float a = camera.projection[10], b = camera.projection[14];
    const uint32_t turn = static_cast<uint32_t>(n.count_frames % NeuralHeads::kCounts);
    uint32_t* counts = reinterpret_cast<uint32_t*>(n.counts.mapped) + turn * nr::kHeads * 2;
    std::array<nr::HeadSeen, nr::kHeads> seen{};
    float radius[nr::kHeads] = {};
    for (int i = 0; i < nr::kHeads; ++i) {
        // Counted kCounts frames ago: long done.
        if ((n.counted[turn] >> i) & 1) n.shown[i] = counts[2 * i + 1] != 0 ? static_cast<float>(counts[2 * i]) / counts[2 * i + 1] : -1;
        const FighterHead& head = heads.head[i];
        if (!n.wanted || !(head.radius > 0)) continue;
        float v[3];
        for (int k = 0; k < 3; ++k) {
            v[k] = head.x * camera.view[k] + head.y * camera.view[4 + k] + head.z * camera.view[8 + k] + camera.view[12 + k];
        }
        const float distance = -v[2];
        if (!(distance > 100)) continue;
        const float px = camera.projection[0] / distance * std::fabs(m.picture_viewport[0]);
        const float py = camera.projection[5] / distance * std::fabs(m.picture_viewport[2]);
        const float x = (v[0] * camera.projection[0] + v[2] * camera.projection[8]) / distance;
        const float y = (v[1] * camera.projection[5] + v[2] * camera.projection[9]) / distance;
        const float size = std::clamp(head.radius / kManRadius, 0.4f, 2.5f);
        nr::HeadSeen& s = seen[static_cast<size_t>(i)];
        s.there = true;
        s.x = x * m.picture_viewport[0] + m.picture_viewport[1];
        s.y = y * m.picture_viewport[2] + m.picture_viewport[3];
        s.wide = nr::kHeadBoxWide * size * px;
        s.high = nr::kHeadBoxHigh * size * py;
        s.shown = vectors.depth_view != VK_NULL_HANDLE ? n.shown[i] : 1.0f;
        n.distance[i] = distance;
        radius[i] = size;
    }
    if (n.wanted) n.boxes.update(seen, static_cast<float>(w), static_cast<float>(h), cut || n.made + 1 != frame_number_);
    else n.boxes.none();
    if (n.boxes.any()) n.made = frame_number_;
    if (n.trace) {
        std::string line;
        for (int i = 0; i < nr::kHeads; ++i) {
            const nr::HeadSeen& s = seen[static_cast<size_t>(i)];
            if (!s.there) continue;
            const nr::HeadTrack& t = n.boxes[i];
            char part[240];
            std::snprintf(part, sizeof part, " | %d: %.1f %.1f size %.0f x %.0f (sphere %.0f, %.0f), %.0f away, shown %.2f, weight %.2f, box %.0f %.0f %.1f",
                          i, s.x, s.y, s.wide, s.high, heads.head[i].high, heads.head[i].radius, n.distance[i], s.shown, t.weight, t.box.x, t.box.y, t.box.h);
            line += part;
        }
        std::fprintf(stderr, "trace: nr heads: frame %llu (battle %u, sent %llu) %ux%u cells %d%s%s%s\n",
                     static_cast<unsigned long long>(frame_number_), gpu::shown_fight_frame(),
                     static_cast<unsigned long long>(heads.count), w, h, n.boxes.any() ? n.boxes.cells() : 0,
                     n.boxes.any() && n.boxes.reset() ? " reset" : "", cut ? " cut" : "", line.c_str());
    }

    // The heads' records, in the upload ring (an upload may send what was recorded: first).
    HeadRecord records[nr::kHeads] = {};
    uint32_t used = 0;
    for (int i = 0; i < nr::kHeads; ++i) {
        const nr::HeadTrack& t = n.boxes[i];
        if (t.weight <= 0) continue;
        HeadRecord& r = records[used++];
        put(r.view, t.view), put(r.cell, t.cell), put(r.last_view, t.last_view), put(r.last_cell, t.last_cell), put(r.box, t.box);
        const float size = radius[i] > 0 ? radius[i] : 1;
        r.mix[0] = t.weight * t.weight * (3 - 2 * t.weight);
        r.mix[1] = n.distance[i];
        r.mix[2] = kNear * size, r.mix[3] = kFar * size;
    }
    ++n.seen[used];
    const bool blends = used != 0 || n.body < 1;
    if (blends && (n.before.width != w || n.before.height != h)) {
        if (n.before.image != VK_NULL_HANDLE) {
            submit(true);
            destroy_image(n.before);
            destroy_image(n.result);
        }
        const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        n.before = create_image(image.format, VK_IMAGE_ASPECT_COLOR_BIT, w, h, 1, 1, usage, VK_IMAGE_VIEW_TYPE_2D);
        n.result = create_image(image.format, VK_IMAGE_ASPECT_COLOR_BIT, w, h, 1, 1, usage, VK_IMAGE_VIEW_TYPE_2D);
    }
    if (blends) {
        std::memcpy(upload(sizeof records, 16, n.records), records, sizeof records);
        chunks_touched_ |= 1u << (n.records / ring_.chunk_size());
    }
    if (rendering_) end_rendering();
    const VkCommandBuffer c = cmd();
    barrier();

    // How much of each shows.
    n.counted[turn] = 0;
    for (int i = 0; i < nr::kHeads; ++i) counts[2 * i] = counts[2 * i + 1] = 0;
    if (vectors.depth_view != VK_NULL_HANDLE) {
        for (int i = 0; i < nr::kHeads; ++i) {
            const nr::HeadSeen& s = seen[static_cast<size_t>(i)];
            if (!s.there || s.x < 0 || s.y < 0 || s.x >= static_cast<float>(w) || s.y >= static_cast<float>(h)) {
                n.shown[i] = -1;
                continue;
            }
            if (n.counted[turn] == 0) vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, n.count_pipeline);
            const VkDescriptorImageInfo depth{n.nearest, vectors.depth_view, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &depth;
            if (n.counted[turn] == 0) bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, n.count_layout, 1, &write);
            n.counted[turn] |= 1u << i;
            CountPush push{};
            const VkDeviceAddress at = n.counts.address + (turn * nr::kHeads + static_cast<uint32_t>(i)) * 8;
            std::memcpy(push.counts, &at, 8);
            push.size[0] = w, push.size[1] = h;
            push.disc[0] = s.x + jitter[0], push.disc[1] = s.y + jitter[1];
            push.disc[2] = 0.14f * s.wide, push.disc[3] = 0.14f * s.high; // (the face: some 9 cm round its middle)
            push.depth_a[0] = m.picture_depth[0], push.depth_a[1] = m.picture_depth[1];
            push.depth_b[0] = a, push.depth_b[1] = b;
            push.distance = n.distance[i];
            push.within = kCounted * radius[i];
            vkCmdPushConstants(c, n.count_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
            vkCmdDispatch(c, 4, 4, 1);
        }
    }
    ++n.count_frames;
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
    if (!blends) return false;

    const VkImageCopy all{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyImage(c, image.image, VK_IMAGE_LAYOUT_GENERAL, n.before.image, VK_IMAGE_LAYOUT_GENERAL, 1, &all);
    barrier();
    if (used == 0) return true;
    HeadsPush push{};
    const VkDeviceAddress at = ring_.address() + n.records;
    std::memcpy(push.heads, &at, 8);
    push.count = used;
    push.size[0] = static_cast<float>(w), push.size[1] = static_cast<float>(h);
    push.size[2] = static_cast<float>(n.width), push.size[3] = static_cast<float>(n.height);
    push.jitter[0] = jitter[0], push.jitter[1] = jitter[1];
    const VkDescriptorImageInfo images[5] = {{n.linear, n.before.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {n.nearest, vectors.motion->view, VK_IMAGE_LAYOUT_GENERAL},
                                             {VK_NULL_HANDLE, n.given.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {VK_NULL_HANDLE, n.picture.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {VK_NULL_HANDLE, n.motion.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &images[i];
    }
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, n.make_pipeline);
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, n.make_layout, 5, writes);
    vkCmdPushConstants(c, n.make_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vkCmdDispatch(c, (n.width + 7) / 8, (n.height + 7) / 8, 1);
    barrier();
    return true;
}

void Renderer::neural_heads_run(const Image& image, const UpscaleFrame& vectors, const float (&jitter)[2]) {
    NeuralHeads& n = nr_heads_;
    const UpscaleMotion& m = upscale_mv_;
    const uint32_t w = image.width, h = image.height;
    uint32_t used = 0;
    if (n.boxes.any() && n.stage.prepare(n.width, n.height, VK_FORMAT_R8G8B8A8_UNORM, [] {})) {
        const auto given = [&](const Image& i) {
            return ttt2_nr_image{i.image, i.format, i.width, i.height, i.width, i.height, VK_IMAGE_LAYOUT_GENERAL,
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT};
        };
        ttt2_nr_frame frame{};
        frame.colour = given(n.picture);
        frame.motion = given(n.motion);
        frame.motion_scale_x = 1.0f / static_cast<float>(n.width);
        frame.motion_scale_y = 1.0f / static_cast<float>(n.height);
        frame.feature = 2;
        frame.reset = n.boxes.reset();
        if (n.stage.record(cmd(), frame, frame_number_)) {
            ++n.runs;
            n.resets += frame.reset != 0;
            for (int i = 0; i < nr::kHeads; ++i) used += n.boxes[i].weight > 0;
        }
        barrier();
    }
    if (used == 0 && n.body >= 1) return;

    HeadsPush push{};
    const VkDeviceAddress at = ring_.address() + n.records;
    std::memcpy(push.heads, &at, 8);
    push.count = used;
    push.show = static_cast<uint32_t>(n.show);
    push.size[0] = static_cast<float>(w), push.size[1] = static_cast<float>(h);
    push.size[2] = static_cast<float>(n.width), push.size[3] = static_cast<float>(n.height);
    push.jitter[0] = jitter[0], push.jitter[1] = jitter[1];
    push.depth_a[0] = m.picture_depth[0], push.depth_a[1] = m.picture_depth[1];
    const bool depth = vectors.depth_view != VK_NULL_HANDLE;
    push.depth_b[0] = m.camera.projection[10];
    push.depth_b[1] = depth ? m.camera.projection[14] : 0.0f;
    push.other[0] = upscale_.jittered ? 0.7f : 1.0f;
    push.other[1] = n.body;
    const VkDescriptorImageInfo images[7] = {{n.nearest, n.before.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {n.nearest, image.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {n.linear, n.given.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {n.linear, n.picture.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {n.nearest, depth ? vectors.depth_view : null_texture().view, VK_IMAGE_LAYOUT_GENERAL},
                                             {n.nearest, m.fighters.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {VK_NULL_HANDLE, n.result.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[7]{};
    for (uint32_t i = 0; i < 7; ++i) {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i < 6 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &images[i];
    }
    const VkCommandBuffer c = cmd();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, n.blend_pipeline);
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, n.blend_layout, 7, writes);
    // The pixels it changes: each head's box, or with the bodies all.
    std::vector<VkImageCopy> copies;
    const auto part = [&](float x0, float y0, float x1, float y1) {
        const uint32_t from[2] = {static_cast<uint32_t>(std::clamp(x0, 0.0f, push.size[0])),
                                  static_cast<uint32_t>(std::clamp(y0, 0.0f, push.size[1]))};
        const uint32_t to[2] = {static_cast<uint32_t>(std::clamp(std::ceil(x1), 0.0f, push.size[0])),
                                static_cast<uint32_t>(std::clamp(std::ceil(y1), 0.0f, push.size[1]))};
        if (to[0] <= from[0] || to[1] <= from[1]) return;
        push.rect[0] = from[0], push.rect[1] = from[1], push.rect[2] = to[0], push.rect[3] = to[1];
        vkCmdPushConstants(c, n.blend_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
        vkCmdDispatch(c, (to[0] - from[0] + 7) / 8, (to[1] - from[1] + 7) / 8, 1);
        const VkOffset3D offset{static_cast<int32_t>(from[0]), static_cast<int32_t>(from[1]), 0};
        copies.push_back({{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, offset, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, offset,
                          {to[0] - from[0], to[1] - from[1], 1}});
    };
    if (n.body < 1 || n.show == 2) {
        part(0, 0, push.size[0], push.size[1]);
    } else {
        for (int i = 0; i < nr::kHeads; ++i) {
            const nr::HeadTrack& t = n.boxes[i];
            if (t.weight > 0) part(t.box.x - 1, t.box.y - 1, t.box.x + t.box.w + 1, t.box.y + t.box.h + 1);
        }
    }
    barrier();
    for (const VkImageCopy& copy : copies) {
        vkCmdCopyImage(c, n.result.image, VK_IMAGE_LAYOUT_GENERAL, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    }
    barrier();
}

void Renderer::neural_heads_report() {
    NeuralHeads& n = nr_heads_;
    if (!n.on) return;
    n.stage.report();
    if (n.frames != 0) {
        std::fprintf(stderr, "ttt2: nr: the heads: in %llu of %llu frames (one %llu, two %llu, three %llu, four %llu), history "
                             "started %llu times\n",
                     static_cast<unsigned long long>(n.runs), static_cast<unsigned long long>(n.frames),
                     static_cast<unsigned long long>(n.seen[1]), static_cast<unsigned long long>(n.seen[2]),
                     static_cast<unsigned long long>(n.seen[3]), static_cast<unsigned long long>(n.seen[4]),
                     static_cast<unsigned long long>(n.resets));
    }
    n.frames = n.runs = n.resets = 0;
    for (uint64_t& s : n.seen) s = 0;
}

} // namespace cafe::gpu::vk
