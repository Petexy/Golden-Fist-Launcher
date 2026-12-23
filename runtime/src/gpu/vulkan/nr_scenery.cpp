// The stage's own run of the network, after the others: in
// another of its looks (the natural one, style 2) on the title's finished
// picture (nr.h's second place, before an upscaler), and put on the stage
// alone; the fighters stay as the first run and the heads' left them.
//
// The finished picture and not the scene: the scene is what the title drew
// before its exposure and grading, about half as bright as what is shown, and
// this look burns white things out there.
//
//  1. The network's picture is made from the finished one, read where the
//     jitter put it (as the heads', nr_heads.cpp), without the fighters: their
//     pixels (the vectors' mask, upscale_motion.cpp: what the title's velocity
//     pass drew and the scene shows, hair, cloth and hands with it) and a
//     border round them are left out and filled from what is round them, by
//     halving the picture until every hole is closed and going back up. The
//     network lights a white coat against a bright sky with a glow round it:
//     shown the fighters, it leaves that glow on the sky beside them, a pale
//     rim once they themselves are left out of its answer. What it is not
//     shown it does not light. The vectors are filled the same way.
//     The flat people of a crowd get no history where their picture changed,
//     now or in a frame that rested, and there only the broad part of the
//     last change.
//  2. The network runs over that, in an instance with a history of its own;
//     every frame, or every second one (TTT2_NR_STAGE_EVERY). In between, what
//     the last run changed is moved along the vectors since.
//  3. What it changed goes over the finished picture except on the fighters.
//     Where the picture is dark it may darken but hardly brighten (black
//     corners would turn milky).
//
// The first run, which sees the fighters, leaves such a glow too, a fainter
// one: right beside a fighter who stands well in front of the stage its change
// there is replaced with what it changed a little farther out, filled in the
// same way (neural_scenery_edges, at the scene). On the ground at their feet,
// as near as they are, it keeps its own.
//
// Hit effects have no place in the mask: over the stage they are the stage's,
// over a fighter the fighter's. Shadows on the ground are the stage's. A
// frame without the velocity pass (intros) has no mask, and no run.
//
//   TTT2_NR_STAGE=0         without it
//   TTT2_NR_STAGE_ROWS      the network's picture's rows, 240 to 1080 (default 480; never more than the picture's)
//   TTT2_NR_STAGE_EVERY     a run in every so many frames, 1 to 4 (default 2)
//   TTT2_NR_STAGE_STYLE     its look, 0 to 2 (default 2)
//   TTT2_NR_STAGE_STRENGTH  how much of its change is taken, 0 to 2 (default 1)
//   TTT2_NR_STAGE_WEIGHTS   a weights file for it alone
//   TTT2_NR_STAGE_EDGES=0   the first run's glow beside the fighters left as it is
//   TTT2_NR_STAGE_SHOW=1    the fighters' mask over the picture; 2 the change (mid grey: none); 3 what the network is given

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cafe::gpu::vk {
namespace {

#define NR_SCENERY_COMMON R"(#version 460
layout(local_size_x = 8, local_size_y = 8) in;
layout(push_constant) uniform Pass {
    vec4 size;     // the picture's, the network's picture's
    vec2 jitter;   // picture pixels
    vec2 level;    // the coarser level's size
    uint run;      // the network runs this frame
    uint since;    // the vectors go on from the last frame's
    uint show;
    float strength;
    vec4 depth;    // depth -> NDC z: offset, scale; NDC z -> distance: a, b of the projection
} pass;
)"

constexpr const char* kMakeShader = NR_SCENERY_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D fighters;
layout(set = 0, binding = 2) uniform sampler2D motion;
layout(set = 0, binding = 3) uniform sampler2D trusted;  // the network's vectors: out of the picture where its history is no good
layout(set = 0, binding = 4, rgba16f) uniform writeonly image2D colour;  // times its share; the share
layout(set = 0, binding = 5, rgba16f) uniform writeonly image2D vectors; // network pixels; whether there is no history: times the share
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    vec2 p = vec2(q) + 0.5;
    if (p.x > pass.size.z || p.y > pass.size.w) return;
    vec2 ratio = pass.size.xy / pass.size.zw;
    vec2 at = clamp(p * ratio + pass.jitter, vec2(0.5), pass.size.xy - 0.5);
    float near = textureLod(fighters, at / pass.size.xy, 0.0).r;
    for (int i = 0; i < 16; ++i) { // (the border: two network pixels)
        float a = 0.785398 * float(i & 7) + (i < 8 ? 0.0 : 0.392699);
        vec2 s = at + vec2(cos(a), sin(a)) * ratio * (i < 8 ? 1.0 : 2.0);
        near = max(near, textureLod(fighters, s / pass.size.xy, 0.0).r);
    }
    float share = 1.0 - clamp(2.0 * near, 0.0, 1.0);
    vec3 c = vec3(0.0);
    vec2 v = vec2(0.0);
    float fresh = 0.0;
    if (share > 0.0) {
        int n = clamp(int(ceil(max(ratio.x, ratio.y) - 0.01)), 1, 4);
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
            vec2 s = at + ((vec2(x, y) + 0.5) / float(n) - 0.5) * ratio;
            c += textureLod(scene, s / pass.size.xy, 0.0).rgb;
        }
        c /= float(n * n);
        v = texelFetch(motion, ivec2(at), 0).xy / ratio;
        if (any(isnan(v)) || any(isinf(v))) v = vec2(0.0);
        for (int i = 0; i < 5; ++i) {
            vec2 s = at + (i == 4 ? vec2(0.0) : vec2(i & 1, i >> 1) * 0.6 - 0.3) * ratio;
            if (texelFetch(trusted, ivec2(clamp(s, vec2(0.5), pass.size.xy - 0.5)), 0).x < -20000.0) fresh = 1.0;
        }
    }
    imageStore(colour, q, vec4(c * share, share));
    imageStore(vectors, q, vec4(v * share, fresh * share, 0.0));
}
)";

constexpr const char* kDownShader = NR_SCENERY_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D from_colour;
layout(set = 0, binding = 1) uniform sampler2D from_vectors;
layout(set = 0, binding = 2, rgba16f) uniform writeonly image2D colour;
layout(set = 0, binding = 3, rgba16f) uniform writeonly image2D vectors;
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    if (q.x >= int(pass.level.x) || q.y >= int(pass.level.y)) return;
    ivec2 last = textureSize(from_colour, 0) - 1;
    vec4 c = vec4(0.0);
    vec3 v = vec3(0.0);
    for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) {
        ivec2 s = 2 * q + ivec2(x, y);
        if (any(greaterThan(s, last))) continue;
        c += texelFetch(from_colour, s, 0);
        v += texelFetch(from_vectors, s, 0).xyz;
    }
    float k = c.a > 1.0 ? 1.0 / c.a : 1.0;
    imageStore(colour, q, c * k);
    imageStore(vectors, q, vec4(v * k, 0.0));
}
)";

constexpr const char* kUpShader = NR_SCENERY_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D coarse_colour;
layout(set = 0, binding = 1) uniform sampler2D coarse_vectors;
layout(set = 0, binding = 2, rgba16f) uniform image2D colour;
layout(set = 0, binding = 3, rgba16f) uniform image2D vectors;
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(q, imageSize(colour)))) return;
    vec4 c = imageLoad(colour, q);
    if (c.a >= 1.0) return;
    vec2 at = (vec2(q) + 0.5) * 0.5 / pass.level;
    vec4 b = textureLod(coarse_colour, at, 0.0);
    vec3 v = textureLod(coarse_vectors, at, 0.0).xyz;
    float k = b.a > 0.0 ? (1.0 - c.a) / b.a : 0.0;
    imageStore(colour, q, c + b * k);
    imageStore(vectors, q, vec4(imageLoad(vectors, q).xyz + v * k, 0.0));
}
)";

constexpr const char* kGiveShader = NR_SCENERY_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D colour;
layout(set = 0, binding = 1) uniform sampler2D vectors;
layout(set = 0, binding = 2) uniform sampler2D before; // the last frame's, back to the last run's
layout(set = 0, binding = 3, rgba8) uniform writeonly image2D given;
layout(set = 0, binding = 4, rgba8) uniform writeonly image2D picture;
layout(set = 0, binding = 5, rgba16f) uniform writeonly image2D motion;   // and whether there is no history on the way
layout(set = 0, binding = 6, rg16f) uniform writeonly image2D trusted;
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    vec2 p = vec2(q) + 0.5;
    if (p.x > pass.size.z || p.y > pass.size.w) return;
    vec3 v = texelFetch(vectors, q, 0).xyz;
    if (pass.since != 0u) {
        vec3 b = textureLod(before, (p + v.xy) / pass.size.zw, 0.0).xyz;
        v = vec3(v.xy + b.xy, max(v.z, b.z));
    }
    imageStore(motion, q, vec4(v, 0.0));
    if (pass.run == 0u) return;
    imageStore(trusted, q, vec4(v.z > 0.25 ? vec2(-30000.0) : v.xy, 0.0, 0.0));
    vec4 c = vec4(clamp(texelFetch(colour, q, 0).rgb, 0.0, 1.0), 1.0);
    imageStore(given, q, c);
    imageStore(picture, q, c);
}
)";

constexpr const char* kBlendShader = NR_SCENERY_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D fighters;
layout(set = 0, binding = 2) uniform sampler2D given;
layout(set = 0, binding = 3) uniform sampler2D picture;
layout(set = 0, binding = 4) uniform sampler2D motion;
layout(set = 0, binding = 5) uniform sampler2D around; // the picture a few levels down: how bright it is thereabouts
layout(set = 0, binding = 6, rgba8) uniform writeonly image2D result;
const vec3 kLuma = vec3(0.299, 0.587, 0.114);
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    if (q.x >= int(pass.size.x) || q.y >= int(pass.size.y)) return;
    vec4 drawn = texelFetch(scene, q, 0);
    float f = 0.0;
    ivec2 last = ivec2(pass.size.xy) - 1;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x)
        f += texelFetch(fighters, clamp(q + ivec2(x, y), ivec2(0), last), 0).r / 9.0;
    vec2 u = (vec2(q) + 0.5 - pass.jitter) / pass.size.xy, at = u;
    float fresh = 0.0;
    if (pass.run == 0u) {
        at += textureLod(motion, u, 0.0).xy / pass.size.zw;
        for (int i = 0; i < 9; ++i) fresh = max(fresh, textureLod(motion, u + 4.0 * vec2(i % 3 - 1, i / 3 - 1) / pass.size.zw, 0.0).z);
    }
    vec3 change = textureLod(picture, at, 0.0).rgb - textureLod(given, at, 0.0).rgb;
    if (fresh > 0.01) {
        // (A flat person who changed his picture since the run: its change has the old outline. Only its broad part then.)
        vec3 broad = vec3(0.0);
        for (int i = 0; i < 25; ++i) {
            vec2 s = at + 2.0 * vec2(i % 5 - 2, i / 5 - 2) / pass.size.zw;
            broad += textureLod(picture, s, 0.0).rgb - textureLod(given, s, 0.0).rgb;
        }
        change = mix(change, broad / 25.0, min(fresh * 2.0, 1.0));
    }
    float brighter = max(dot(change, kLuma), 0.0), light = dot(textureLod(around, u, 0.0).rgb, kLuma);
    change -= brighter * (1.0 - clamp(light / 0.157, 0.0, 1.0));
    vec3 o = drawn.rgb + pass.strength * (1.0 - f) * change;
    if (pass.show == 1u) o = mix(drawn.rgb, vec3(1.0, 0.1, 0.1), 0.6 * f);
    else if (pass.show == 2u) o = 0.5 + 3.0 * (o - drawn.rgb);
    else if (pass.show == 3u) o = textureLod(given, u, 0.0).rgb;
    imageStore(result, q, vec4(clamp(o, 0.0, 1.0), drawn.a));
}
)";

constexpr const char* kNearShader = NR_SCENERY_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D drawn;
layout(set = 0, binding = 1) uniform sampler2D first;    // the first run's
layout(set = 0, binding = 2) uniform sampler2D fighters;
layout(set = 0, binding = 3) uniform sampler2D depth_map;
layout(set = 0, binding = 4, rgba16f) uniform writeonly image2D colour; // the change, times its share; the share
layout(set = 0, binding = 5, r8) uniform writeonly image2D beside;
float distance_at(vec2 at) {
    float d = texelFetch(depth_map, ivec2(clamp(at, vec2(0.5), pass.size.xy - 0.5)), 0).r;
    return pass.depth.w / ((d - pass.depth.x) / pass.depth.y + pass.depth.z);
}
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    vec2 p = vec2(q) + 0.5;
    if (p.x > pass.size.z || p.y > pass.size.w) return;
    vec2 ratio = pass.size.xy / pass.size.zw;
    vec2 at = clamp(p * ratio + pass.jitter, vec2(0.5), pass.size.xy - 0.5);
    float near = textureLod(fighters, at / pass.size.xy, 0.0).r;
    float before = near > 0.5 ? distance_at(at) : 1e9, reach = near > 0.5 ? 0.0 : 9.0;
    for (int i = 0; i < 36; ++i) { // (rings of 2, 4 and 6 network pixels)
        float r = float(2 + 2 * (i / 12)), a = 0.523599 * (float(i % 12) + 0.5 * float(i / 12));
        vec2 s = at + vec2(cos(a), sin(a)) * ratio * r;
        float f = textureLod(fighters, s / pass.size.xy, 0.0).r;
        near = max(near, f);
        if (f > 0.5) before = min(before, distance_at(s)), reach = min(reach, r);
    }
    float share = 1.0 - clamp(2.0 * near, 0.0, 1.0);
    vec3 c = textureLod(first, at / pass.size.xy, 0.0).rgb - textureLod(drawn, at / pass.size.xy, 0.0).rgb;
    imageStore(colour, q, vec4(c * share, share));
    float d = distance_at(at), w = 1.0 - smoothstep(3.0, 7.0, reach);
    imageStore(beside, q, vec4(d > 0.0 ? w * smoothstep(800.0, 2000.0, d - before) : w));
}
)";

constexpr const char* kMendShader = NR_SCENERY_COMMON R"(
layout(set = 0, binding = 0) uniform sampler2D drawn;
layout(set = 0, binding = 1) uniform sampler2D first;
layout(set = 0, binding = 2) uniform sampler2D fighters;
layout(set = 0, binding = 3) uniform sampler2D colour;
layout(set = 0, binding = 4) uniform sampler2D beside;
layout(set = 0, binding = 5, rgba8) uniform writeonly image2D result;
void main() {
    ivec2 q = ivec2(gl_GlobalInvocationID.xy);
    if (q.x >= int(pass.size.x) || q.y >= int(pass.size.y)) return;
    vec4 o = texelFetch(first, q, 0);
    vec2 u = (vec2(q) + 0.5 - pass.jitter) / pass.size.xy;
    float w = textureLod(beside, u, 0.0).r * (1.0 - texelFetch(fighters, q, 0).r);
    if (w > 0.0) o.rgb = mix(o.rgb, clamp(texelFetch(drawn, q, 0).rgb + textureLod(colour, u, 0.0).rgb, 0.0, 1.0), w);
    imageStore(result, q, o);
}
)";

struct SceneryPush {
    float size[4], jitter[2], level[2];
    uint32_t run, since, show;
    float strength;
    float depth[4];
};
static_assert(sizeof(SceneryPush) == 64);

constexpr uint32_t kAround = 3;   // the level read for how bright it is: 16 network pixels wide (with the filter)
constexpr float kFadeIn = 1 / 15.0f; // a frame, where it starts without a cut

float env_number(const char* name, float lowest, float highest, float otherwise) {
    const char* v = std::getenv(name);
    if (v == nullptr || v[0] == '\0') return otherwise;
    const float f = std::strtof(v, nullptr);
    return std::isfinite(f) ? std::clamp(f, lowest, highest) : otherwise;
}

constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

} // namespace

void Renderer::neural_scenery_start(const ttt2_nr_host& host, bool asked) {
    NeuralScenery& n = nr_scenery_;
    if (!asked && env_number("TTT2_NR_STAGE", 0, 1, 1) == 0) return;
    n.rows = static_cast<uint32_t>(env_number("TTT2_NR_STAGE_ROWS", 240, 1080, 480));
    n.every = static_cast<uint32_t>(env_number("TTT2_NR_STAGE_EVERY", 1, 4, 2));
    n.strength = env_number("TTT2_NR_STAGE_STRENGTH", 0, 2, 1);
    n.show = static_cast<int>(env_number("TTT2_NR_STAGE_SHOW", 0, 3, 0));
    // (The picture as it is shown, whatever width the title draws its scene in.)
    n.height = std::min(n.rows, render_h_);
    n.width = static_cast<uint32_t>(std::lround(static_cast<double>(n.height) * picture_w_ / picture_h_));
    if (!n.stage.start(host, n.width, n.height, VK_FORMAT_R8G8B8A8_UNORM, ctx_.properties.limits.timestampPeriod,
                       nr::Stage::Work::Scenery)) {
        return;
    }
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &n.nearest));
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &n.linear));
    const auto pass = [&](NeuralScenery::Pass& p, const char* source, uint32_t sampled, uint32_t storage) {
        p.sampled = sampled;
        p.storage = storage;
        p.pipeline = neural_pipeline(source, sampled, storage, sizeof(SceneryPush), p.set, p.layout);
    };
    pass(n.make, kMakeShader, 4, 2);
    pass(n.down, kDownShader, 2, 2);
    pass(n.up, kUpShader, 2, 2);
    pass(n.give, kGiveShader, 3, 4);
    pass(n.blend, kBlendShader, 6, 1);
    pass(n.near, kNearShader, 4, 2);
    pass(n.mend, kMendShader, 5, 1);
    n.edges = env_number("TTT2_NR_STAGE_EDGES", 0, 1, 1) != 0;
    const auto image = [&](VkFormat format, uint32_t w, uint32_t h) {
        return create_image(format, VK_IMAGE_ASPECT_COLOR_BIT, w, h, 1, 1, kUsage, VK_IMAGE_VIEW_TYPE_2D);
    };
    for (uint32_t w = n.width, h = n.height; n.levels < NeuralScenery::kLevels; w = (w + 1) / 2, h = (h + 1) / 2) {
        n.colour[n.levels] = image(VK_FORMAT_R16G16B16A16_SFLOAT, w, h);
        n.vectors[n.levels] = image(VK_FORMAT_R16G16B16A16_SFLOAT, w, h);
        ++n.levels;
        if (w <= 2 && h <= 2) break;
    }
    n.given = image(VK_FORMAT_R8G8B8A8_UNORM, n.width, n.height);
    n.beside = image(VK_FORMAT_R8_UNORM, n.width, n.height);
    n.picture = image(VK_FORMAT_R8G8B8A8_UNORM, n.width, n.height);
    for (Image& m : n.motion) m = image(VK_FORMAT_R16G16B16A16_SFLOAT, n.width, n.height);
    n.trusted = image(VK_FORMAT_R16G16_SFLOAT, n.width, n.height);
    n.on = true;
    std::fprintf(stderr, "ttt2: nr: the stage gets a run of its own, in a picture of %ux%u without the fighters, every %s\n",
                 n.width, n.height, n.every == 1 ? "frame" : (std::to_string(n.every) + " frames").c_str());
}

void Renderer::neural_scenery_stop() {
    NeuralScenery& n = nr_scenery_;
    if (!n.on) return;
    n.on = false;
    n.stage.stop([this] { submit(true); });
    for (uint32_t i = 0; i < n.levels; ++i) {
        destroy_image(n.colour[i]);
        destroy_image(n.vectors[i]);
    }
    for (Image* i : {&n.given, &n.picture, &n.motion[0], &n.motion[1], &n.trusted, &n.result, &n.beside, &n.before}) {
        if (i->image != VK_NULL_HANDLE) destroy_image(*i);
    }
    for (NeuralScenery::Pass* p : {&n.make, &n.down, &n.up, &n.give, &n.blend, &n.near, &n.mend}) {
        vkDestroyPipeline(ctx_.device, p->pipeline, nullptr);
        vkDestroyPipelineLayout(ctx_.device, p->layout, nullptr);
        vkDestroyDescriptorSetLayout(ctx_.device, p->set, nullptr);
    }
    vkDestroySampler(ctx_.device, n.linear, nullptr);
    vkDestroySampler(ctx_.device, n.nearest, nullptr);
}

bool Renderer::neural_scenery_result(const Image& like) {
    NeuralScenery& n = nr_scenery_;
    if (n.result.width == like.width && n.result.height == like.height) return false;
    if (n.result.image != VK_NULL_HANDLE) {
        submit(true);
        destroy_image(n.result);
        if (n.before.image != VK_NULL_HANDLE) destroy_image(n.before);
        n.before = Image{};
    }
    n.result = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, like.width, like.height, 1, 1, kUsage,
                            VK_IMAGE_VIEW_TYPE_2D);
    return true;
}

void Renderer::neural_scenery_pass(const NeuralScenery::Pass& p, std::initializer_list<VkDescriptorImageInfo> images,
                                   const void* push, uint32_t bytes, uint32_t across, uint32_t down) {
    VkWriteDescriptorSet writes[8]{};
    uint32_t i = 0;
    for (const VkDescriptorImageInfo& info : images) {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i < p.sampled ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &info;
        ++i;
    }
    const VkCommandBuffer c = cmd();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, i, writes);
    vkCmdPushConstants(c, p.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, bytes, push);
    vkCmdDispatch(c, (across + 7) / 8, (down + 7) / 8, 1);
    barrier();
}

// The holes in n.colour[0] (and n.vectors[0]) from what is round them.
void Renderer::neural_scenery_fill(const void* constants, uint32_t bytes) {
    NeuralScenery& n = nr_scenery_;
    SceneryPush push;
    std::memcpy(&push, constants, bytes);
    const auto in = [&](const Image& i, VkSampler s) { return VkDescriptorImageInfo{s, i.view, VK_IMAGE_LAYOUT_GENERAL}; };
    const auto out = [&](const Image& i) { return VkDescriptorImageInfo{VK_NULL_HANDLE, i.view, VK_IMAGE_LAYOUT_GENERAL}; };
    const auto level = [&](uint32_t i) {
        push.level[0] = static_cast<float>(n.colour[i].width), push.level[1] = static_cast<float>(n.colour[i].height);
    };
    for (uint32_t i = 1; i < n.levels; ++i) {
        level(i);
        neural_scenery_pass(n.down, {in(n.colour[i - 1], n.nearest), in(n.vectors[i - 1], n.nearest), out(n.colour[i]),
                                     out(n.vectors[i])},
                            &push, sizeof push, n.colour[i].width, n.colour[i].height);
    }
    for (uint32_t i = n.levels - 1; i > 0; --i) {
        level(i);
        neural_scenery_pass(n.up, {in(n.colour[i], n.linear), in(n.vectors[i], n.linear), out(n.colour[i - 1]),
                                   out(n.vectors[i - 1])},
                            &push, sizeof push, n.colour[i - 1].width, n.colour[i - 1].height);
    }
}

void Renderer::neural_scenery_edges(const Image& image, const Image& before, const UpscaleFrame& vectors, const float (&jitter)[2]) {
    NeuralScenery& n = nr_scenery_;
    const UpscaleMotion& m = upscale_mv_;
    if (vectors.depth_view == VK_NULL_HANDLE || m.camera_from != 1) return;
    SceneryPush push{};
    push.size[0] = static_cast<float>(image.width), push.size[1] = static_cast<float>(image.height);
    push.size[2] = static_cast<float>(n.width), push.size[3] = static_cast<float>(n.height);
    push.jitter[0] = jitter[0], push.jitter[1] = jitter[1];
    push.depth[0] = m.picture_depth[0], push.depth[1] = m.picture_depth[1];
    push.depth[2] = m.camera.projection[10], push.depth[3] = m.camera.projection[14];
    const auto in = [&](VkImageView v, VkSampler s) { return VkDescriptorImageInfo{s, v, VK_IMAGE_LAYOUT_GENERAL}; };
    const auto out = [&](const Image& i) { return VkDescriptorImageInfo{VK_NULL_HANDLE, i.view, VK_IMAGE_LAYOUT_GENERAL}; };
    neural_scenery_pass(n.near, {in(before.view, n.linear), in(image.view, n.linear), in(m.fighters.view, n.linear),
                                 in(vectors.depth_view, n.nearest), out(n.colour[0]), out(n.beside)},
                        &push, sizeof push, n.width, n.height);
    neural_scenery_fill(&push, sizeof push);
    neural_scenery_pass(n.mend, {in(before.view, n.nearest), in(image.view, n.nearest), in(m.fighters.view, n.nearest),
                                 in(n.colour[0].view, n.linear), in(n.beside.view, n.linear), out(n.result)},
                        &push, sizeof push, image.width, image.height);
    const VkImageCopy copy{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0},
                           {image.width, image.height, 1}};
    vkCmdCopyImage(cmd(), n.result.image, VK_IMAGE_LAYOUT_GENERAL, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    barrier();
}

void Renderer::neural_scenery(const Texture& picture) {
    NeuralScenery& n = nr_scenery_;
    // (The picture neural_stage takes, in a frame the network's first run was in.)
    if (!n.on || !n.wanted || n.done == frame_number_ || nr_scene_frame_ != frame_number_ || nr_frame_ != frame_number_) return;
    const Target* shown = picture.viewed;
    const Target* origin = shown != nullptr ? shown : picture.source;
    if (origin == nullptr || origin->depth || origin->height != 720 || origin->address == tv_address_) return;
    n.done = frame_number_;
    const Image& image = shown != nullptr ? shown->image : picture.image;
    const uint64_t content = shown != nullptr ? shown->written : picture.loaded;
    if (n.processed.size() > 64) n.processed.clear();
    uint64_t& processed = n.processed[image.image];
    if (processed == content) return; // (shown again as it is)
    UpscaleMotion& m = upscale_mv_;
    // Without the velocity pass there is no mask: the fighters would get the stage's look.
    if (image.format != VK_FORMAT_R8G8B8A8_UNORM || m.pass != upscale_.pass || m.camera_from != 1) {
        ++n.skipped;
        return;
    }
    UpscaleFrame vectors;
    if (upscale_.jittered) std::copy(upscale_.jitter, upscale_.jitter + 2, vectors.jitter);
    vectors.reset = false;
    if (!upscale_vectors(image, vectors) || !n.stage.prepare(n.width, n.height, VK_FORMAT_R8G8B8A8_UNORM, [] {})) {
        ++n.skipped;
        return;
    }
    const uint32_t w = image.width, h = image.height;
    neural_scenery_result(image);
    const bool follows = n.frame != UINT64_MAX && n.frame + 1 == frame_number_;
    const bool reset = vectors.reset || !follows;
    if (vectors.reset) n.fade = 1;
    else if (!follows) n.fade = 0;
    n.fade = std::min(1.0f, n.fade + kFadeIn);
    n.frame = frame_number_;
    ++n.since;
    const bool run = reset || n.since >= n.every;
    const bool goes_on = !reset && n.since > 1; // (the last frame did not run: its vectors lead to the one that did)
    n.now ^= 1;

    if (rendering_) end_rendering();
    else barrier();
    SceneryPush push{};
    push.size[0] = static_cast<float>(w), push.size[1] = static_cast<float>(h);
    push.size[2] = static_cast<float>(n.width), push.size[3] = static_cast<float>(n.height);
    push.jitter[0] = vectors.jitter[0], push.jitter[1] = vectors.jitter[1];
    push.run = run;
    push.since = goes_on;
    push.show = static_cast<uint32_t>(n.show);
    push.strength = n.strength * n.fade * n.fade * (3 - 2 * n.fade);
    const VkCommandBuffer c = cmd();
    const auto dispatch = [&](const NeuralScenery::Pass& p, std::initializer_list<VkDescriptorImageInfo> images, uint32_t across,
                              uint32_t down) { neural_scenery_pass(p, images, &push, sizeof push, across, down); };
    const auto in = [&](const Image& i, VkSampler s) { return VkDescriptorImageInfo{s, i.view, VK_IMAGE_LAYOUT_GENERAL}; };
    const auto out = [&](const Image& i) { return VkDescriptorImageInfo{VK_NULL_HANDLE, i.view, VK_IMAGE_LAYOUT_GENERAL}; };
    dispatch(n.make, {in(image, n.linear), in(m.fighters, n.linear), in(*m.kept.motion, n.nearest),
                      in(*vectors.motion, n.nearest), out(n.colour[0]), out(n.vectors[0])},
             n.width, n.height);
    neural_scenery_fill(&push, sizeof push);
    dispatch(n.give, {in(n.colour[0], n.nearest), in(n.vectors[0], n.nearest), in(n.motion[n.now ^ 1], n.linear), out(n.given),
                      out(n.picture), out(n.motion[n.now]), out(n.trusted)},
             n.width, n.height);
    if (run) {
        const auto whole = [&](const Image& i) {
            return ttt2_nr_image{i.image, i.format, i.width, i.height, i.width, i.height, VK_IMAGE_LAYOUT_GENERAL, kUsage};
        };
        ttt2_nr_frame frame{};
        frame.colour = whole(n.picture);
        frame.motion = whole(n.trusted);
        frame.motion_scale_x = 1.0f / static_cast<float>(n.width);
        frame.motion_scale_y = 1.0f / static_cast<float>(n.height);
        frame.feature = 3;
        frame.reset = reset;
        const bool ran = n.stage.record(c, frame, n.sequence++);
        barrier();
        n.since = 0;
        n.resets += reset;
        if (!ran) {
            n.frame = UINT64_MAX;
            bound_pipeline_ = nullptr;
            dynamic_valid_ = false;
            return;
        }
        ++n.runs;
        gpu::leave_untimed(n.stage.seconds());
    }
    ++n.frames;
    dispatch(n.blend, {in(image, n.nearest), in(m.fighters, n.nearest), in(n.given, n.linear), in(n.picture, n.linear),
                       in(n.motion[n.now], n.linear), in(n.colour[std::min(kAround, n.levels - 1)], n.linear), out(n.result)},
             w, h);
    // (TTT2_NR_SPLIT: the left half stays as it was drawn.)
    const bool split = nr_set_[nr_panel::kSplit] != 0;
    const int32_t left = split ? static_cast<int32_t>(w / 2) : 0;
    const VkImageCopy copy{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {left, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {left, 0, 0},
                           {w - static_cast<uint32_t>(left), h, 1}};
    vkCmdCopyImage(c, n.result.image, VK_IMAGE_LAYOUT_GENERAL, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    barrier();
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
    processed = content;
    profile_mark("neural rendering of the stage", origin->address, n.width, n.height);
}

void Renderer::neural_scenery_report() {
    NeuralScenery& n = nr_scenery_;
    if (!n.on) return;
    n.stage.report();
    if (n.frames + n.skipped != 0) {
        std::fprintf(stderr, "ttt2: nr: the stage: its look in %llu frames, %llu runs, %llu frames without (no velocity pass), history "
                             "started %llu times\n",
                     static_cast<unsigned long long>(n.frames), static_cast<unsigned long long>(n.runs),
                     static_cast<unsigned long long>(n.skipped), static_cast<unsigned long long>(n.resets));
    }
    n.frames = n.runs = n.resets = n.skipped = 0;
}

} // namespace cafe::gpu::vk
