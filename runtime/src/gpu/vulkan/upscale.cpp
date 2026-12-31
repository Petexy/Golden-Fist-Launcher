// The upscaler's place in the frame (renderer.h's "upscaler"): with one
// chosen (display.ini's upscaler) the game's 3D scene is drawn at the render
// scale and its TV image at the output scale, and the upscaler takes the
// place of the game's own stretch of the one into the other.
//
// A frame of a 3D scene (a fight, the menus' stadium) goes: the fighters'
// velocity pass (256x256, for the title's motion blur), the scene's draws
// into a 720-row target at the title's dynamic width (640 to 1280) with a
// depth buffer of as many rows, the post effects (motion blur, depth of
// field and glow at half, quarter and eighth sizes, exposure), the composite
// into one more 720-row target of the scene's width, then one quad into the
// TV image without a depth buffer, stretching the composite over the whole
// picture (Lumen's plain textured quad, no blending), and the 2D layer over
// it (the HUD: Lumen's draws with the TV image's own depth buffer).
//
// The scene's draws (upscale_scene_draw): depth-tested for real (a test
// other than "always", or a depth write: a stencil-masked post quad that
// "tests" with always is not one), not discarded, into a 720-row colour
// target other than the TV image's with a 720-row depth buffer that is not
// the TV image's. They are jittered (the viewport moved by the jitter, in
// render pixels) when an upscaler runs, and with them the draws into that
// depth buffer alone.
//
// The slot (upscale_slot): in a frame that drew the scene, the first draw
// into the TV image alone without a depth buffer whose pixel shader samples
// a 720-row render target's picture at the render scale (the composite)
// drawn after the scene, without blending, all four components written,
// over the whole picture, 3 to 6 vertices, the texture unswizzled. Once a
// frame, and once in each of its extra frames (below); never in the replay
// for Practice's view from above.
// Not every such quad covers the picture: Combot Tuning's screen shows its
// scene in a monitor, drawn over the lists beside it (Renderer::scene_in_part
// looks where its corners land; its viewport is the whole picture's all the
// same). There FSR and GSR 2 make their picture as ever, and the game's own
// quad shows that in the scene's place, on the monitor; the upscalers of one
// picture and frame generation leave the frame alone.
// There the motion vectors are made and upscale_dispatch() runs; when it
// writes the output, that is copied into the TV image and the stretch left
// out. Otherwise our own bilinear stretch takes the output's place (the
// game's quad samples the nearest texel: blocks of 3 x 3 pixels at 360p
// shown at 1080p) and the upscaler's next frame starts without history.
// Where no slot is recognised the game's quad draws as it is.
//
// Extra frames (interpolate.cpp: 120, 180 and 240 frames/s): the frame's
// draws again with their constants between the last frame's and this one's,
// through the same slot, with vectors of their own. FSR has one history for
// all pictures, in the order they are drawn: a title frame, then its extra
// frames (from it back in time: the camera a part of a frame, the fighters
// not at all, whose pose extra frames share), then the next title frame. A
// history for each phase (every picture then follows one a whole title frame
// older) was tried: in motion both look alike, but in still scenes the title
// frames and the extra ones settled a little differently, a 60 Hz flicker a
// third to a half stronger; each history took its own video memory, and one had
// to start again whenever extra frames had been left out. The price of the
// one: while the camera moves, an extra frame, close to the picture before
// it, comes out a few per cent nearer to the native picture than its title
// frame. With one, leaving extra frames out changes nothing but the length
// of a step. An extra frame shows its title frame's finished picture, not
// upscaled again, where its scene is that frame's: its constants not
// blended, or a cut. The time of their FSR counts with their other work, on
// the GPU and on the processor (want_replays).
//
// The jitter: FSR's sequence, Halton (2, 3) at (index % phases) + 1 minus
// 0.5 for each axis, phases = 8 * (output width / render width)^2, the
// index counting title frames; extra frame n of K - 1 has a place about n / K
// of the sequence further. Only while FSR runs: not in the frame after a scene
// it did not take (the game's stretch or ours would show it shaking).
//
// FSR: through AMD's FFX API (upscale_provider.h) from one implementation:
// upscaler fsr3, the built-in FSR 3.1 (every computer the same); fsr4, AMD's
// DLLs where they are and offer an FSR 4 for the GPU, else the built-in FSR
// 3.1 (one line says why). Its context is made at the start, for the largest
// render size (the title's scene width changes: dynamic resolution, history
// kept) and the output size, its shaders compiled the first time (in the
// boot logos; the cache folder after). Input as the slot has it: the scene's
// colour (LDR, gamma-encoded), its depth (not inverted, infinite far), the
// motion vectors (render pixels, scale 1), the jitter as drawn; every
// resource in the general layout (FFX's UNORDERED_ACCESS). A dispatch that
// fails: our bilinear stretch, the next frame without history.
//
// Snapdragon GSR 2 (upscaler gsr2: upscale_gsr2.cpp) takes FSR's place with
// all that FSR is given; where it cannot be made: GSR 1.
//
// Without them (upscaler gsr1 or bilinear: upscale_spatial) one picture is
// all it takes: Snapdragon GSR 1 (gsr1.h) or a plain bilinear stretch, one
// triangle drawn into the TV image in the slot. No jitter, no motion vectors,
// no history, no image between (a phone's GPU would store and load it), and
// the title's blur pass is not kept on for it; each drawn extra frame is
// upscaled on its own. Generated extra frames (framegen.cpp) take the vectors,
// the blur pass and a copy of the picture before the 2D layer as they do
// without an upscaler, and only while they are made. The scene's width changes with the title's load (640 to 1280 for
// 720 rows): both take the picture's columns and rows as they come, so the
// stretch may be larger across than down. GSR 1 that cannot be made: the
// bilinear stretch, said once.
//
//   TTT2_UPSCALE_TRACE=1        every 10 s: frames with a scene, slots found, scenes without one (and why), the
//                               upscaler's runs and resets, jittered frames, the motion vectors' statistics
//   TTT2_UPSCALE_JITTER_TEST=1  the scene jittered without an upscaler to run (a still scene shakes by less than
//                               a pixel: the jitter seen at work); fight captures log the frame's jitter
//   TTT2_UPSCALE_MV_DEBUG       in the slot, in the upscaler's place: 1 the motion vectors (a colour wheel: the hue
//                               the direction, full colour at 16 pixels; the fighters' pass outlined), 2 the
//                               depth, 3 the picture alone (stretched by us, bilinear), as the output
//   TTT2_UPSCALE_FALLBACK=game  where the upscaler does not run, the game's own stretch (nearest) instead of ours
//   TTT2_UPSCALE_SHARPNESS=0..1 FSR's sharpening (RCAS; 0 none), over display.ini's sharpness
//   TTT2_GSR2=...               GSR 2's (upscale_gsr2.cpp)
//   TTT2_GSR=full,plain,fail    GSR 1 in full floats; without the edges' direction; as if it could not be made

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"
#include "gpu/latte.h"
#include "gpu/vulkan/gsr1.h"
#include "gpu/vulkan/upscale_provider.h"

#include "cafe/runtime.h"
#include "host/display_settings.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace cafe::gpu::vk {
namespace {

using namespace latte;

// The picture in the upscaler's place (TTT2_UPSCALE_MV_DEBUG): for each
// output pixel the picture there (bilinear), or the vectors or the depth of
// the render pixel under it.
constexpr const char* kShowShader = R"(#version 460
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D motion;
layout(set = 0, binding = 2) uniform sampler2D fighters;
layout(set = 0, binding = 3) uniform sampler2D depth_map;
layout(set = 0, binding = 4, rgba8) uniform writeonly image2D shown;
layout(push_constant) uniform Show {
    vec4 size;  // the output's width and height, the render size's
    vec4 rect;  // the picture's part shown: x, y, width, height over its image's size
    uvec4 mode; // 1 the vectors, 2 the depth, 3 the picture; whether there are vectors, a depth
} show;
vec3 wheel(vec2 v) {
    float h = atan(-v.y, v.x) / 6.2831853 + 0.5; // (y down in the picture: the angle as seen)
    vec3 rgb = clamp(abs(fract(h + vec3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
    return mix(vec3(1.0), rgb, clamp(length(v) / 16.0, 0.0, 1.0));
}
void main() {
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= int(show.size.x) || p.y >= int(show.size.y)) return;
    vec2 at = show.rect.xy + (vec2(p) + 0.5) / show.size.xy * show.rect.zw;
    vec4 c = textureLod(picture, at, 0.0);
    vec3 o = c.rgb;
    ivec2 e = ivec2(show.size.zw) - 1;
    ivec2 q = clamp(ivec2(at * show.size.zw), ivec2(0), e);
    if (show.mode.x == 1u && show.mode.y != 0u) {
        float luma = dot(c.rgb, vec3(0.299, 0.587, 0.114));
        o = wheel(texelFetch(motion, q, 0).rg) * (0.45 + 0.55 * luma);
        float f = texelFetch(fighters, q, 0).r;
        float n = texelFetch(fighters, min(q + ivec2(1, 0), e), 0).r + texelFetch(fighters, min(q + ivec2(0, 1), e), 0).r;
        if (f > 0.5 && n < 1.5) o = vec3(0.0);
    } else if (show.mode.x == 2u) {
        float d = show.mode.z != 0u ? texelFetch(depth_map, q, 0).r : 1.0;
        o = vec3(clamp(sqrt(max(1.0 - d, 0.0) * 8.0), 0.0, 1.0));
    }
    imageStore(shown, p, vec4(o, c.a));
}
)";

// An upscaler of one picture: a triangle over the whole picture, its
// coordinates in the scene's image (y down, as the picture's rows).
constexpr const char* kSpatialVertexShader = R"(#version 460
layout(push_constant) uniform Spatial { vec4 rect; } spatial; // x, y, width, height, over the image's size
layout(location = 0) out vec4 at;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    at = vec4(spatial.rect.xy + p * spatial.rect.zw, 0.0, 0.0);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
constexpr const char* kBilinearShader = R"(#version 460
layout(set = 0, binding = 1) uniform sampler2D picture;
layout(location = 0) in vec4 at;
layout(location = 0) out vec4 colour;
void main() { colour = textureLod(picture, at.xy, 0.0); }
)";

struct ShowPush {
    float size[4];
    float rect[4];
    uint32_t mode[4];
};

// Halton's sequence: `index` (from 1) in `base`, 0 to 1.
float halton(uint32_t base, uint32_t index) {
    float f = 1, r = 0;
    while (index > 0) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
        index /= base;
    }
    return r;
}

double now_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool env_is(const char* name, const char* value) {
    const char* v = std::getenv(name);
    return v != nullptr && std::strcmp(v, value) == 0;
}

// FSR's own messages (errors, warnings), the first few.
std::atomic<int> g_ffx_messages{0};
void on_ffx_message(uint32_t type, const wchar_t* message) {
    if (g_ffx_messages.fetch_add(1) >= 20) return;
    std::fprintf(stderr, "ttt2: upscale: FSR %s: %ls\n", type == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "warning",
                 message);
}

// One of the frame's images as FFX's resource: in the general layout
// (UNORDERED_ACCESS), described from what it was made with.
FfxApiResource ffx_image(const Image& im, VkImageUsageFlags usage) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = im.format;
    info.extent = {im.width, im.height, 1};
    info.mipLevels = im.levels;
    info.arrayLayers = im.layers;
    info.usage = usage;
    return ffxApiGetResourceVK(reinterpret_cast<void*>(im.image), ffxApiGetImageResourceDescriptionVK(im.image, info, 0),
                               FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
}

} // namespace

// FSR through AMD's FFX API: the implementation (upscale_provider.h), its
// context and the sizes it was made for.
struct Renderer::Upscale::Ffx {
    upscale::Api api;
    ffxContext context = nullptr;
    uint64_t version_id = 0; // AMD's FSR 4, asked for by its id (0: the implementation's own)
    std::string version;     // the version that runs (ffxQueryGetProviderVersion)
    VkExtent2D render{}, output{}; // the largest render size, the output size
    float sharpness = host::display::active().sharpness; // (RCAS: 0 none, 1 the most)
    // FFX's Vulkan backend makes its image views, descriptor sets and
    // constants again three dispatches later (FFX_MAX_QUEUED_FRAMES 4; the
    // next frame's views destroyed at the end of a dispatch), assuming
    // nothing older is still on the GPU: the submissions of the last three.
    uint64_t in_flight[3] = {};
    uint64_t dispatches = 0;
    // The dispatches' GPU time: timestamps in a ring of pairs.
    static constexpr uint32_t kTimed = 32;
    VkQueryPool queries = VK_NULL_HANDLE;
    bool query_written[kTimed] = {};
    uint32_t query_next = 0;
    double gpu_ms = 0;
    uint64_t timed = 0;
    uint64_t failures = 0;
};

// GSR 1 or the bilinear stretch, chosen: one pipeline into the TV image.
struct Renderer::Upscale::Spatial {
    bool gsr = false; // else bilinear
    VkDescriptorSetLayout set = VK_NULL_HANDLE; // gsr1.h's: a uniform block, the picture
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    // The passes' GPU time: timestamps in a ring of pairs.
    static constexpr uint32_t kTimed = 32;
    VkQueryPool queries = VK_NULL_HANDLE;
    bool query_written[kTimed] = {};
    uint32_t query_next = 0;
    double gpu_ms = 0;
    uint64_t timed = 0;
};

bool Renderer::upscale_create(Upscale::Ffx& x, VkExtent2D render, VkExtent2D output, std::string& why) {
    ffxCreateBackendVKDesc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backend.deviceContext = {ctx_.device, ctx_.physical, vkGetDeviceProcAddr};
    // (AMD's DLLs need the version the game was built with; the built-in
    // ignores it.)
    ffxCreateContextDescUpscaleVersion version{};
    version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
    version.version = FFX_UPSCALER_VERSION;
    backend.header.pNext = &version.header;
    ffxOverrideVersion pick{};
    if (x.version_id != 0) {
        pick.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION;
        pick.versionId = x.version_id;
        version.header.pNext = &pick.header;
    }
    ffxCreateContextDescUpscale create{};
    create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    create.header.pNext = &backend.header;
    // LDR colour as the TV shows it (no HDR flag; gamma-encoded: FSR 4 reads
    // the flag, FSR 3.1 ignores it), depth 0 near to 1 at an infinite far,
    // the scene's width changing.
    create.flags = FFX_UPSCALE_ENABLE_DEPTH_INFINITE | FFX_UPSCALE_ENABLE_DYNAMIC_RESOLUTION |
                   FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
    create.maxRenderSize = {render.width, render.height};
    create.maxUpscaleSize = {output.width, output.height};
    create.fpMessage = on_ffx_message;
    upscale::set_builtin_features(ctx_.upscaler_half, ctx_.upscaler_wave64);
    x.context = nullptr;
    const ffxReturnCode_t made = x.api.create(&x.context, &create.header, nullptr);
    if (made != FFX_API_RETURN_OK || x.context == nullptr) {
        x.context = nullptr;
        why = x.api.source + ": ffxCreateContext returned " + std::to_string(made);
        return false;
    }
    ffxQueryGetProviderVersion used{};
    used.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    x.version = x.api.query(&x.context, &used.header) == FFX_API_RETURN_OK && used.versionName != nullptr
                    ? used.versionName
                    : "(unknown)";
    x.render = render;
    x.output = output;
    return true;
}

void Renderer::upscale_start() {
    if (!upscaler_) return;
    upscale_.busy = 0;
    upscale_.busy_before = busy_ever_;
    const host::display::Upscaler chosen = host::display::active().upscaler;
    const bool gsr2 = upscaling_ && chosen == host::display::Upscaler::kGsr2 && upscale_gsr2_start();
    if (upscaling_ && !gsr2 && !host::display::is_fsr(chosen)) {
        upscale_spatial_start();
        if (!framegen_wanted_) return; // (generated frames take the vectors made below, whatever upscales)
    }
    Upscale& u = upscale_;
    u.jitter_test = env_is("TTT2_UPSCALE_JITTER_TEST", "1");
    u.jitter_on = u.jitter_test;
    if (const char* v = std::getenv("TTT2_UPSCALE_MV_DEBUG")) u.debug = std::clamp(std::atoi(v), 0, 3);
    u.game_fallback = env_is("TTT2_UPSCALE_FALLBACK", "game");
    upscale_mv_.on = true;
    upscale_motion_start();
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    if (u.linear == VK_NULL_HANDLE) VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &u.linear)); // (else upscale_spatial_start's)
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    if (u.nearest == VK_NULL_HANDLE) VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &u.nearest));
    if (u.show_pipeline == VK_NULL_HANDLE) { // (kept from then on, as the vectors' pipelines are)
        VkDescriptorSetLayoutBinding bindings[5]{};
        for (uint32_t i = 0; i < 5; ++i) {
            bindings[i] = {i, i < 4 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                           VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        }
        VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dli.flags = set_layout_flags();
        dli.bindingCount = 5;
        dli.pBindings = bindings;
        VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &u.show_set));
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ShowPush)};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount = 1;
        pli.pSetLayouts = &u.show_set;
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &u.show_layout));
        note_set_layout(u.show_layout, u.show_set);
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result = shaderc_compile_into_spv(
            compiler_, kShowShader, std::strlen(kShowShader), shaderc_compute_shader, "upscale_show", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: the upscaler's debugging shader does not compile: %s", shaderc_result_get_error_message(result));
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
        cpi.layout = u.show_layout;
        VK_CHECK(vkCreateComputePipelines(ctx_.device, pipeline_cache_, 1, &cpi, nullptr, &u.show_pipeline));
        vkDestroyShaderModule(ctx_.device, module, nullptr);
    }
    if (u.jitter_test) {
        std::fprintf(stderr, "ttt2: upscale: TTT2_UPSCALE_JITTER_TEST=1: the scene jittered with no upscaler to run "
                             "(a test)\n");
    }
    if (u.debug != 0) {
        std::fprintf(stderr, "ttt2: upscale: TTT2_UPSCALE_MV_DEBUG=%d: %s in the upscaler's place\n", u.debug,
                     u.debug == 1 ? "the motion vectors" : u.debug == 2 ? "the depth" : "the picture stretched by us");
        gpu::set_upscaling(true);
        return;
    }

    // Frame generation without FSR's upscaler: it takes the picture before the 2D layer, our stretch's or GSR 1's.
    if (!upscaling_ || u.spatial != nullptr) {
        u.dynamic = true;
        gpu::set_upscaling(true); // (the fighters' velocity pass kept)
        return;
    }
    if (gsr2) {
        u.jitter_on = u.next_jitter_on = true;
        u.dynamic = true;
        gpu::set_upscaling(true);
        return;
    }

    // FSR: which implementation, its context (for the largest render size:
    // the picture at the render scale; the TV image's size).
    Upscale::Ffx* x = new Upscale::Ffx;
    if (const char* v = std::getenv("TTT2_UPSCALE_SHARPNESS"); v != nullptr && *v != 0) {
        x->sharpness = std::clamp(static_cast<float>(std::atof(v)), 0.0f, 1.0f);
    }
    const VkExtent2D render{render_w_, render_h_}, output{picture_w_, picture_h_};
    const double begin = now_seconds();
    std::string why;
    bool made = false;
    if (host::display::active().upscaler == host::display::Upscaler::kFsr4) {
        std::string fsr4_why;
        const bool loaded = upscale::load_amd(x->api, fsr4_why);
        if (!loaded) {
        } else if (!ctx_.upscaler_fsr4) {
            fsr4_why = "the Vulkan device lacks FSR 4's features";
        } else {
            // AMD's upscalers for this GPU: FSR 4's version names start with 4.
            VkDeviceContext device{ctx_.device, ctx_.physical, vkGetDeviceProcAddr};
            uint64_t count = 0;
            ffxQueryDescGetVersions versions{};
            versions.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
            versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
            versions.device = &device;
            versions.outputCount = &count;
            std::vector<uint64_t> ids;
            std::vector<const char*> names;
            if (x->api.query(nullptr, &versions.header) == FFX_API_RETURN_OK && count != 0) {
                ids.resize(count);
                names.resize(count);
                versions.versionIds = ids.data();
                versions.versionNames = names.data();
                if (x->api.query(nullptr, &versions.header) != FFX_API_RETURN_OK) count = 0;
            }
            std::string listed;
            for (uint64_t i = 0; i < std::min<uint64_t>(count, ids.size()); ++i) {
                const char* name = names[i] != nullptr ? names[i] : "";
                if (name[0] == '4' && x->version_id == 0) x->version_id = ids[i];
                listed += std::string(listed.empty() ? "" : ", ") + name;
            }
            if (x->version_id == 0) {
                fsr4_why = listed.empty() ? "AMD's FSR lists no upscaler for this GPU"
                                          : "AMD's FSR has no FSR 4 for this GPU (only " + listed + ")";
            } else if (!(made = upscale_create(*x, render, output, why))) {
                fsr4_why = "AMD's FSR 4 did not start (" + why + ")";
            }
        }
        if (!made) {
            std::fprintf(stderr, "ttt2: upscale: FSR 4 cannot run: %s; the built-in FSR 3.1 instead\n",
                         fsr4_why.c_str());
            // (For the game's Options. What the card lacks comes first: with it no files help.)
            const upscale::AmdFiles files = upscale::amd_files();
            fsr4_failed_ = !ctx_.upscaler_fsr4 || files == upscale::AmdFiles::kNone ? Fsr4::kDriver
                           : files == upscale::AmdFiles::kMissing                   ? Fsr4::kMissing
                           : !loaded                                                ? Fsr4::kBroken
                           : x->version_id == 0                                     ? Fsr4::kCard
                                                                                    : Fsr4::kDriver;
            x->version_id = 0;
        }
    }
    if (!made) {
        if (!upscale::load_builtin(x->api)) why = "this build has no built-in FSR 3.1";
        else made = upscale_create(*x, render, output, why);
    }
    if (!made) {
        std::fprintf(stderr, "ttt2: upscale: off: %s (our bilinear stretch in its place)\n", why.c_str());
        delete x;
        if (framegen_wanted_) { // (it needs the slot and the vectors all the same)
            u.dynamic = true;
            gpu::set_upscaling(true);
        }
        return;
    }
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * Upscale::Ffx::kTimed;
    if (vkCreateQueryPool(ctx_.device, &qci, nullptr, &x->queries) != VK_SUCCESS) x->queries = VK_NULL_HANDLE;
    u.ffx = x;
    u.jitter_on = u.next_jitter_on = true;
    u.dynamic = true;
    gpu::set_upscaling(true);
    std::fprintf(stderr, "ttt2: upscale: %s, version %s, %ux%u -> %ux%u (sharpness %.2f; ready in %.0f ms)\n",
                 x->api.source.c_str(), x->version.c_str(), render.width, render.height, output.width, output.height,
                 static_cast<double>(x->sharpness), (now_seconds() - begin) * 1000.0);
}

void Renderer::upscale_spatial_start() {
    Upscale& u = upscale_;
    // (GSR 1 for GSR 2 too, where that cannot be made.)
    const bool gsr = host::display::active().upscaler != host::display::Upscaler::kBilinear;
    // (Made once for each of the two: they know no size.)
    Upscale::Spatial*& kept = u.spatials[gsr ? 1 : 0];
    if (kept != nullptr) {
        u.spatial = kept;
        std::fprintf(stderr, "ttt2: upscale: %s, %ux%u -> %ux%u\n", kept->gsr ? "Snapdragon GSR 1" : "a bilinear stretch",
                     render_w_, render_h_, picture_w_, picture_h_);
        return;
    }
    Upscale::Spatial* s = new Upscale::Spatial;
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    if (u.linear == VK_NULL_HANDLE) VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &u.linear));
    const VkDescriptorSetLayoutBinding bindings[2] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.flags = set_layout_flags();
    dli.bindingCount = 2;
    dli.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &s->set));
    const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT, 0, 4 * sizeof(float)};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &s->set;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &range;
    VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &s->layout));
    note_set_layout(s->layout, s->set);

    const auto compiled = [&](const char* source, shaderc_shader_kind kind) {
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result =
            shaderc_compile_into_spv(compiler_, source, std::strlen(source), kind, "upscale_spatial", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: the upscaler's stretch does not compile: %s", shaderc_result_get_error_message(result));
        }
        const uint32_t* words = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        std::vector<uint32_t> code(words, words + shaderc_result_get_length(result) / 4);
        shaderc_result_release(result);
        return code;
    };
    const auto module = [&](const std::vector<uint32_t>& code, VkShaderModule& made) {
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = code.size() * 4;
        mci.pCode = code.data();
        return vkCreateShaderModule(ctx_.device, &mci, nullptr, &made);
    };
    VkShaderModule vs = VK_NULL_HANDLE;
    VK_CHECK(module(compiled(kSpatialVertexShader, shaderc_vertex_shader), vs));
    const auto pipeline = [&](const std::vector<uint32_t>& code) -> VkResult {
        VkShaderModule fs = VK_NULL_HANDLE;
        if (const VkResult r = module(code, fs); r != VK_SUCCESS) return r;
        const VkPipelineShaderStageCreateInfo stages[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr},
        };
        const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                               VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blend;
        const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamic;
        const VkFormat colour = VK_FORMAT_R8G8B8A8_UNORM; // (the slot's TV image: upscale_slot)
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1;
        ri.pColorAttachmentFormats = &colour;
        VkGraphicsPipelineCreateInfo gpi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gpi.pNext = &ri;
        gpi.stageCount = 2;
        gpi.pStages = stages;
        gpi.pVertexInputState = &vi;
        gpi.pInputAssemblyState = &ia;
        gpi.pViewportState = &vp;
        gpi.pRasterizationState = &rs;
        gpi.pMultisampleState = &ms;
        gpi.pColorBlendState = &cb;
        gpi.pDynamicState = &dyn;
        gpi.layout = s->layout;
        const VkResult r = vkCreateGraphicsPipelines(ctx_.device, pipeline_cache_, 1, &gpi, nullptr, &s->pipeline);
        vkDestroyShaderModule(ctx_.device, fs, nullptr);
        return r;
    };
    gsr1::Options options;
    if (gsr) {
        const char* v = std::getenv("TTT2_GSR");
        const std::string test = v != nullptr ? v : "";
        options.half = test.find("full") == std::string::npos;
        options.edge_direction = test.find("plain") == std::string::npos;
        std::string why;
        const std::vector<uint32_t> code = gsr1::fragment_code(options, why);
        if (!code.empty()) {
            const VkResult r = test.find("fail") != std::string::npos ? VK_ERROR_UNKNOWN : pipeline(code);
            s->gsr = r == VK_SUCCESS;
            if (!s->gsr) why = "the driver refused its pipeline (" + std::to_string(r) + ")";
        }
        if (!s->gsr) {
            std::fprintf(stderr, "ttt2: upscale: Snapdragon GSR 1 cannot run: %s; a bilinear stretch instead\n",
                         why.c_str());
        }
    }
    if (!s->gsr) VK_CHECK(pipeline(compiled(kBilinearShader, shaderc_fragment_shader)));
    vkDestroyShaderModule(ctx_.device, vs, nullptr);
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * Upscale::Spatial::kTimed;
    if (vkCreateQueryPool(ctx_.device, &qci, nullptr, &s->queries) != VK_SUCCESS) s->queries = VK_NULL_HANDLE;
    u.spatial = kept = s;
    std::fprintf(stderr, "ttt2: upscale: %s, %ux%u -> %ux%u%s%s\n", s->gsr ? "Snapdragon GSR 1" : "a bilinear stretch",
                 render_w_, render_h_, picture_w_, picture_h_, s->gsr && !options.half ? ", full floats" : "",
                 s->gsr && !options.edge_direction ? ", without the edges' direction" : "");
}

// The scene over the whole picture in the TV image, in the game's stretch's
// place (the caller has ended the pass that drew the scene).
void Renderer::upscale_spatial(const Image& colour, VkRect2D part, Target& tv, VkExtent2D output) {
    Upscale::Spatial& s = *upscale_.spatial;
    const float width = static_cast<float>(colour.width), height = static_cast<float>(colour.height);
    const float viewport_info[4] = {1.0f / width, 1.0f / height, width, height};
    VkDeviceSize offset = 0;
    std::memcpy(upload(sizeof viewport_info, std::max<VkDeviceSize>(ctx_.properties.limits.minUniformBufferOffsetAlignment, 16),
                       offset),
                viewport_info, sizeof viewport_info); // (may submit what was recorded: before cmd())
    change_target(tv);
    const bool whole = output.width == tv.image.width && output.height == tv.image.height;
    if (whole) tv.clear_aspect &= ~VK_IMAGE_ASPECT_COLOR_BIT; // (every pixel is written)
    else do_clear(tv);
    if (rendering_) end_rendering();
    barrier();
    const VkCommandBuffer c = cmd();
    uint32_t pair = UINT32_MAX;
    if (s.queries != VK_NULL_HANDLE) {
        pair = s.query_next;
        s.query_next = (s.query_next + 1) % Upscale::Spatial::kTimed;
        if (s.query_written[pair]) {
            uint64_t ts[2];
            if (vkGetQueryPoolResults(ctx_.device, s.queries, 2 * pair, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) ==
                    VK_SUCCESS &&
                ts[1] >= ts[0]) {
                s.gpu_ms += static_cast<double>(ts[1] - ts[0]) * ctx_.properties.limits.timestampPeriod * 1e-6;
                ++s.timed;
            }
        }
        vkCmdResetQueryPool(c, s.queries, 2 * pair, 2);
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, s.queries, 2 * pair);
        s.query_written[pair] = true;
    }
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = tv.image.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ca.loadOp = whole ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, output};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &ca;
    vkCmdBeginRendering(c, &info);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipeline);
    const VkViewport viewport{0, 0, static_cast<float>(output.width), static_cast<float>(output.height), 0, 1};
    const VkRect2D scissor{{0, 0}, output};
    vkCmdSetViewport(c, 0, 1, &viewport);
    vkCmdSetScissor(c, 0, 1, &scissor);
    const VkDescriptorBufferInfo buffer{ring_.buffer(), offset, sizeof viewport_info};
    const VkDescriptorImageInfo image{upscale_.linear, colour.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet writes[2]{};
    writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].pBufferInfo = &buffer;
    writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = &image;
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 2, writes);
    const float rect[4] = {static_cast<float>(part.offset.x) / width, static_cast<float>(part.offset.y) / height,
                           static_cast<float>(part.extent.width) / width, static_cast<float>(part.extent.height) / height};
    vkCmdPushConstants(c, s.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof rect, rect);
    vkCmdDraw(c, 3, 1, 0, 0);
    vkCmdEndRendering(c);
    barrier();
    if (pair != UINT32_MAX) vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, s.queries, 2 * pair + 1);
    tv.written = stamp();
    note_target_written(&tv);
    tv_wide_ = true;
    bound_pipeline_ = nullptr; // (ours and its state are bound now)
    dynamic_valid_ = false;
}

// (The game itself ends with std::_Exit, its GPU objects with it: this is for
// a renderer taken down before that.)
void Renderer::upscale_stop() {
    Upscale::Ffx* x = upscale_.ffx;
    if (x == nullptr) return;
    upscale_.ffx = nullptr;
    upscale_.jitter_on = upscale_.next_jitter_on = upscale_.jitter_test;
    gpu::set_upscaling(false);
    wait_value(submitted_); // (what was recorded and not submitted is never submitted)
    if (x->context != nullptr) x->api.destroy(&x->context, nullptr);
    if (x->queries != VK_NULL_HANDLE) vkDestroyQueryPool(ctx_.device, x->queries, nullptr);
    delete x;
}

// Between two frames, all that was recorded submitted and done: nothing of an
// upscaler or of the vectors is left on, as before the first upscale_start(),
// which another may follow. What knows no size and no choice stays made. (The
// scene's depth keeps its marks of moving pictures, Target::marked.)
void Renderer::upscale_end() {
    upscale_stop();
    Upscale& u = upscale_;
    u.spatial = nullptr;
    if (u.gsr2 != nullptr) upscale_gsr2_stop();
    u.wide = false;
    gpu::leave_frames_untimed(false);
    u.history = {};
    u.output_frame = UINT64_MAX;
    u.ran = u.ran_cut = false;
    u.scene_pass = u.slot_pass = u.part_pass = UINT64_MAX;
    u.scene_target = nullptr;
    u.scene_width = 0;
    u.dynamic = u.jittered = u.shown_jittered = false;
    u.jitter_on = u.next_jitter_on = u.jitter_test;
    std::fill(u.next_jitter, u.next_jitter + 2, 0.0f);
    if (u.output.image != VK_NULL_HANDLE) destroy_image(u.output);
    UpscaleMotion& m = upscale_mv_;
    for (Image* i : {&m.image, &m.fighters, &m.changed, &m.network}) {
        if (i->image != VK_NULL_HANDLE) destroy_image(*i);
    }
    m.kept_pass = m.made = m.pass = UINT64_MAX;
    m.kept_made = m.network_made = false;
    m.kept = {};
    m.colour = nullptr;
    m.scene_depth = nullptr;
    m.on = nr_vectors_;
    gpu::set_upscaling(nr_vectors_);
}

host::display::Upscaler Renderer::upscale_kind() const {
    using host::display::Upscaler;
    if (upscale_.ffx != nullptr) return upscale_.ffx->version_id != 0 ? Upscaler::kFsr4 : Upscaler::kFsr3;
    return upscale_.spatial != nullptr || upscale_.gsr2 != nullptr ? host::display::active().upscaler : Upscaler::kOff;
}

void Renderer::upscale_scene_draw(const Target* color, const Target* depth) {
    Upscale& u = upscale_;
    u.scene_pass = u.pass;
    u.scene_stamp = events_; // (the draw's own stamp comes after: what is written later is newer)
    u.scene_target = color;
    u.scene_width = color->image.width;
    scene_depth_address_ = depth->address;
    if (u.jitter_on) u.jittered = true;
}

bool Renderer::upscale_slot(const Registers& regs, const Draw& d, const ShaderModule* ps, const Target& tv,
                            const Texture& picture, bool in_part) {
    Upscale& u = upscale_;
    if (u.slot_pass == u.pass || u.scene_pass != u.pass) return false;
    const auto r = [&](uint32_t address) { return regs[address]; };
    const auto miss = [&](const char* why) {
        u.missed = why;
        if (tracing()) std::fprintf(stderr, "trace: upscale: not the slot: %s\n", why);
        return false;
    };
    const Target* origin = picture.viewed != nullptr ? picture.viewed : picture.source;
    if (origin == nullptr || origin->depth || origin->height != 720 || origin->address == tv.address) {
        return miss("its picture is not a 720-row target's");
    }
    const Scale scale = picture.viewed != nullptr ? origin->scale : picture.scale;
    if (scale != screen_scale_ || origin->scale != screen_scale_) return miss("its picture is not at the render scale");
    if (origin->written <= u.scene_stamp) return miss("its picture was not drawn after the scene");
    if ((r(reg::CB_COLOR_CONTROL) >> 8) & 1) return miss("it blends");
    if ((r(reg::CB_TARGET_MASK) & 0xF) != 0xF) return miss("it does not write all four components");
    if (d.count < 3 || d.count > 6) return miss("not a quad");
    {
        const float xscale = std::bit_cast<float>(r(reg::PA_CL_VPORT_XSCALE_0));
        const float xoffset = std::bit_cast<float>(r(reg::PA_CL_VPORT_XSCALE_0 + 4));
        const float yscale = std::bit_cast<float>(r(reg::PA_CL_VPORT_XSCALE_0 + 8));
        const float yoffset = std::bit_cast<float>(r(reg::PA_CL_VPORT_XSCALE_0 + 12));
        const auto near = [](float a, float b) { return std::fabs(a - b) < 0.5f; };
        if (!near(xoffset - std::fabs(xscale), 0) || !near(xoffset + std::fabs(xscale), 1280) ||
            !near(yoffset - std::fabs(yscale), 0) || !near(yoffset + std::fabs(yscale), 720)) {
            return miss("its viewport is not the whole picture");
        }
    }
    if (tv.image.format != VK_FORMAT_R8G8B8A8_UNORM) return miss("the TV image is not RGBA8");
    if (((picture.words[4] >> 16) & 0xFFF) != 03210) return miss("its texture's components are swizzled");
    if (in_part && u.ffx == nullptr && u.gsr2 == nullptr) return miss("it shows the scene in a part of the screen");
    const Image& image = picture.viewed != nullptr ? origin->image : picture.image;
    const uint32_t width = ((picture.words[0] >> 19) & 0x1FFF) + 1, height = (picture.words[1] & 0x1FFF) + 1;
    u.slot_pass = u.pass;
    u.window_narrow = u.window_wide == 0 ? width : std::min(u.window_narrow, width);
    u.window_wide = std::max(u.window_wide, width);
    if (upscale_trace_ && ps != nullptr && ps->glsl_hash != u.slot_shader) {
        u.slot_shader = ps->glsl_hash;
        std::fprintf(stderr, "ttt2: upscale: the slot's pixel shader %016llx: textures 0x%X, registers %d, blocks 0x%X\n",
                     static_cast<unsigned long long>(ps->glsl_hash), ps->info.texture_mask, ps->info.uses_registers ? 1 : 0,
                     ps->info.constant_bank_mask);
    }

    if (u.spatial != nullptr && !generates_frames()) {
        const VkRect2D part{{0, 0}, {std::min(scaled(width, scale.x), image.width), std::min(scaled(height, scale.y), image.height)}};
        const VkExtent2D output{std::min(picture_w_, tv.image.width), std::min(picture_h_, tv.image.height)};
        do_clear(*origin);
        note_target_read(origin);
        upscale_spatial(image, part, const_cast<Target&>(tv), output);
        if (u.phase != 0) {
            ++u.window_extra;
        } else {
            ++u.dispatched;
            ++u.window_frames;
        }
        profile_mark("upscale", origin->address, part.extent.width << 16 | part.extent.height,
                     output.width << 16 | output.height);
        return true;
    }

    // The output in the TV image, in the stretch's place (as the draw would
    // leave it: written, as wide as the picture).
    const auto show_output = [&](const Image& output, VkExtent2D size) {
        Target& t = const_cast<Target&>(tv);
        change_target(t);
        do_clear(t);
        if (rendering_) end_rendering();
        barrier();
        const VkImageCopy region{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                 {0, 0, 0}, {std::min(size.width, output.width), std::min(size.height, output.height), 1}};
        vkCmdCopyImage(cmd(), output.image, VK_IMAGE_LAYOUT_GENERAL, t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        barrier();
        t.written = stamp();
        note_target_written(&t);
        tv_wide_ = true;
        bound_pipeline_ = nullptr; // (the upscaler's pipelines and state are bound now)
        dynamic_valid_ = false;
    };
    // An extra frame that has no picture of its own: its title frame's (which
    // it repeats), or the game's stretch as in that frame.
    const bool extra = u.phase != 0;
    if (extra) {
        if (u.output_frame != u.frame) return false;
        if (!u.ran || u.ran_cut || !replay_blend_) {
            if (in_part) u.part_pass = u.pass;
            else show_output(u.output, {u.output.width, u.output.height});
            ++u.window_repeated;
            return !in_part;
        }
    }
    UpscaleHistory& h = u.history;

    UpscaleFrame f;
    f.colour = &image;
    f.colour_view = image.view;
    f.colour_rect = {{0, 0}, {std::min(scaled(width, scale.x), image.width), std::min(scaled(height, scale.y), image.height)}};
    f.render_size = f.colour_rect.extent;
    f.output_size = {std::min(picture_w_, tv.image.width), std::min(picture_h_, tv.image.height)};
    if (u.jittered) {
        f.jitter[0] = u.jitter[0];
        f.jitter[1] = u.jitter[1];
    }
    f.jitter_phases = u.jitter_phases;
    f.extra = extra;
    f.frame_ms = static_cast<float>(frame_seconds_ * 1000.0);
    if (extra || h.extra) f.frame_ms /= static_cast<float>(frames_per_frame_); // (as many pictures in it)
    const auto same = [](VkExtent2D a, VkExtent2D b) { return a.width == b.width && a.height == b.height; };
    f.reset = !((h.frame + 1 == u.frame || h.frame == u.frame) &&
                (u.dynamic || same(h.render_size, f.render_size)) && same(h.output_size, f.output_size));
    f.restart = !h.upscaled;
    // (The picture's writes before what reads it.)
    do_clear(*origin);
    if (rendering_) end_rendering();
    else barrier();
    note_target_read(origin);
    const bool motion = upscale_mv_.on && upscale_vectors(image, f, true);
    if (!motion) f.reset = true;
    if (u.output.image == VK_NULL_HANDLE || !same({u.output.width, u.output.height}, f.output_size)) {
        if (u.output.image != VK_NULL_HANDLE) {
            submit(true);
            destroy_image(u.output);
        }
        u.output = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, f.output_size.width,
                                f.output_size.height, 1, 1,
                                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                VK_IMAGE_VIEW_TYPE_2D);
    }
    f.output = &u.output;
    if (tracing()) {
        std::fprintf(stderr, "trace: upscale: the slot: 0x%08X %ux%u (%ux%u image pixels) -> TV 0x%08X %ux%u, jitter "
                             "%.4f %.4f of %u, %s%s, camera near %g far %g fov %.3f\n",
                     origin->address, origin->pitch, origin->height, f.render_size.width, f.render_size.height,
                     tv.address, f.output_size.width, f.output_size.height, static_cast<double>(f.jitter[0]),
                     static_cast<double>(f.jitter[1]), f.jitter_phases, motion ? "motion vectors" : "no motion vectors",
                     f.reset || f.restart ? ", no history" : "", static_cast<double>(f.camera_near),
                     static_cast<double>(f.camera_far), static_cast<double>(f.camera_fov_y));
    }
    const bool ran = upscale_dispatch(f);
    // (Not run: the upscaler's next picture starts again. The vectors still
    // go back to this one, for frame generation.)
    h.frame = u.frame;
    h.extra = extra;
    h.upscaled = ran;
    h.render_size = f.render_size;
    h.output_size = f.output_size;
    if (extra) {
        if (ran) ++u.window_extra;
        else if (!in_part) upscale_show(f, 3); // (bilinear)
    } else {
        u.ran = ran;
        u.ran_cut = ran && (f.reset || f.restart);
        if (ran) {
            ++u.dispatched;
            ++u.window_frames;
            if (u.ran_cut) ++u.resets;
        } else if (u.spatial != nullptr) { // (generated frames, no FSR upscaler: below)
            ++u.dispatched;
            ++u.window_frames;
        } else {
            ++u.window_fallbacks;
            if (u.game_fallback || in_part) return false;
            upscale_show(f, 3); // (bilinear)
            ++u.fallbacks;
        }
        u.output_frame = u.frame;
    }
    if (in_part) {
        if (rendering_) end_rendering();
        barrier(); // (written: the quad reads it)
        if (ran) u.part_pass = u.pass;
        return false;
    }
    if (u.spatial != nullptr) {
        // GSR 1 (or the bilinear stretch) into the TV image as ever, and a copy of it before the 2D layer.
        upscale_spatial(image, f.colour_rect, const_cast<Target&>(tv), f.output_size);
        const VkImageCopy region{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                 {0, 0, 0}, {f.output_size.width, f.output_size.height, 1}};
        vkCmdCopyImage(cmd(), tv.image.image, VK_IMAGE_LAYOUT_GENERAL, u.output.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        barrier();
    } else {
        show_output(u.output, f.output_size);
    }
    framegen_prepare(f);
    profile_mark("upscale", origin->address, f.render_size.width << 16 | f.render_size.height,
                 f.output_size.width << 16 | f.output_size.height);
    return true;
}

float* Renderer::upscale_sharpness() {
    return upscale_.ffx != nullptr && upscale_.ffx->context != nullptr ? &upscale_.ffx->sharpness : nullptr;
}

// FSR: frame.output written whole, true. No upscaler running, no motion
// vectors or depth this frame, or FSR failed: false (our bilinear stretch in
// its place, the next frame without history).
bool Renderer::upscale_dispatch(const UpscaleFrame& f) {
    Upscale& u = upscale_;
    if (u.debug != 0) return upscale_show(f, u.debug);
    if (u.gsr2 != nullptr) return upscale_gsr2(f);
    Upscale::Ffx* x = u.ffx;
    if (x == nullptr || x->context == nullptr || f.motion == nullptr || f.depth == nullptr) return false;
    const auto fail = [&](const char* what, const std::string& why) {
        if (x->failures++ < 5) std::fprintf(stderr, "ttt2: upscale: %s: %s (our bilinear stretch this frame)\n", what, why.c_str());
        return false;
    };
    if (ffxApiGetSurfaceFormatVK(f.colour->format) == FFX_API_SURFACE_FORMAT_UNKNOWN) {
        return fail("not upscaled", "the scene's format " + std::to_string(f.colour->format) + " is not one FSR takes");
    }
    // Sizes it was not made for (the window took another shape): made again,
    // once nothing of the old one is on the GPU.
    if (f.render_size.width > x->render.width || f.render_size.height > x->render.height ||
        f.output_size.width != x->output.width || f.output_size.height != x->output.height) {
        submit(true);
        x->api.destroy(&x->context, nullptr);
        const VkExtent2D render{std::max(f.render_size.width, render_w_), std::max(f.render_size.height, render_h_)};
        std::string why;
        if (!upscale_create(*x, render, f.output_size, why)) {
            gpu::set_upscaling(generates_frames() || nr_vectors_);
            std::fprintf(stderr, "ttt2: upscale: off: %s (our bilinear stretch in its place)\n", why.c_str());
            return false;
        }
        std::fprintf(stderr, "ttt2: upscale: made again for %ux%u -> %ux%u\n", render.width, render.height,
                     f.output_size.width, f.output_size.height);
    }
    // The dispatch three before this one off the GPU (FFX reuses its views,
    // descriptor sets and constants now).
    uint64_t& older = x->in_flight[x->dispatches % 3];
    if (older > submitted_) submit(false);
    wait_value(older);

    end_rendering();
    const VkCommandBuffer c = cmd();
    uint32_t pair = UINT32_MAX;
    if (x->queries != VK_NULL_HANDLE) {
        pair = x->query_next;
        x->query_next = (x->query_next + 1) % Upscale::Ffx::kTimed;
        if (x->query_written[pair]) {
            uint64_t ts[2];
            if (vkGetQueryPoolResults(ctx_.device, x->queries, 2 * pair, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) ==
                    VK_SUCCESS &&
                ts[1] >= ts[0]) {
                x->gpu_ms += static_cast<double>(ts[1] - ts[0]) * ctx_.properties.limits.timestampPeriod * 1e-6;
                ++x->timed;
            }
        }
        vkCmdResetQueryPool(c, x->queries, 2 * pair, 2);
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x->queries, 2 * pair);
        x->query_written[pair] = false;
    }
    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = c;
    d.color = ffx_image(*f.colour, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    d.depth = ffx_image(*f.depth, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    d.motionVectors = ffx_image(*f.motion, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT);
    if (f.reactive != nullptr) d.reactive = ffx_image(*f.reactive, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    d.output = ffx_image(*f.output, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT);
    d.jitterOffset = {f.jitter[0], f.jitter[1]}; // (as drawn: render pixels, +x right, +y down)
    d.motionVectorScale = {1.0f, 1.0f};           // (render pixels already)
    d.renderSize = {f.render_size.width, f.render_size.height};
    d.upscaleSize = {f.output_size.width, f.output_size.height};
    d.enableSharpening = x->sharpness > 0;
    d.sharpness = x->sharpness;
    d.frameTimeDelta = f.frame_ms > 0 ? std::min(f.frame_ms, 100.0f) : 1000.0f / 60;
    d.preExposure = 1.0f;
    d.reset = f.reset || f.restart;
    // (cm: FSR 3.1 takes the nearer of the two as the near plane; the far
    // one only matters to a finite depth.)
    d.cameraNear = f.camera_near > 0 ? f.camera_near : 10.0f;
    d.cameraFar = f.camera_far > d.cameraNear ? f.camera_far : 1.0e7f;
    d.cameraFovAngleVertical = f.camera_fov_y > 0 ? f.camera_fov_y : 0.8f;
    d.viewSpaceToMetersFactor = f.view_space_to_meters;
    d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
    const ffxReturnCode_t done = x->api.dispatch(&x->context, &d.header);
    if (pair != UINT32_MAX) {
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x->queries, 2 * pair + 1);
        x->query_written[pair] = done == FFX_API_RETURN_OK;
    }
    // (FFX's pipelines and descriptors are bound in the command buffer now.)
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
    older = submitted_ + 1; // (the submission this command buffer becomes)
    ++x->dispatches;
    if (done != FFX_API_RETURN_OK) return fail("ffxDispatch failed", "it returned " + std::to_string(done));
    return true;
}

bool Renderer::upscale_show(const UpscaleFrame& f, int mode) {
    Upscale& u = upscale_;
    const UpscaleMotion& m = upscale_mv_;
    const bool motion = f.motion != nullptr;
    ShowPush push{};
    push.size[0] = static_cast<float>(f.output_size.width);
    push.size[1] = static_cast<float>(f.output_size.height);
    push.size[2] = static_cast<float>(f.render_size.width);
    push.size[3] = static_cast<float>(f.render_size.height);
    push.rect[0] = static_cast<float>(f.colour_rect.offset.x) / static_cast<float>(f.colour->width);
    push.rect[1] = static_cast<float>(f.colour_rect.offset.y) / static_cast<float>(f.colour->height);
    push.rect[2] = static_cast<float>(f.colour_rect.extent.width) / static_cast<float>(f.colour->width);
    push.rect[3] = static_cast<float>(f.colour_rect.extent.height) / static_cast<float>(f.colour->height);
    push.mode[0] = static_cast<uint32_t>(mode);
    push.mode[1] = motion ? 1 : 0;
    push.mode[2] = f.depth_view != VK_NULL_HANDLE ? 1 : 0;
    const VkImageView null_view = null_texture().view;
    const VkDescriptorImageInfo images[5] = {
        {u.linear, f.colour_view, VK_IMAGE_LAYOUT_GENERAL},
        {u.nearest, motion ? m.image.view : null_view, VK_IMAGE_LAYOUT_GENERAL},
        {u.nearest, motion ? m.fighters.view : null_view, VK_IMAGE_LAYOUT_GENERAL},
        {u.nearest, f.depth_view != VK_NULL_HANDLE ? f.depth_view : null_view, VK_IMAGE_LAYOUT_GENERAL},
        {VK_NULL_HANDLE, f.output->view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[5]{};
    for (uint32_t i = 0; i < 5; ++i) {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i < 4 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &images[i];
    }
    end_rendering();
    const VkCommandBuffer c = cmd();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, u.show_pipeline);
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, u.show_layout, 5, writes);
    vkCmdPushConstants(c, u.show_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vkCmdDispatch(c, (f.output_size.width + 7) / 8, (f.output_size.height + 7) / 8, 1);
    barrier();
    return true;
}

void Renderer::upscale_swap() {
    Upscale& u = upscale_;
    ++u.frames;
    const bool scene = u.scene_pass == u.pass;
    if (scene) {
        ++u.scenes;
        if (u.slot_pass == u.pass) {
            ++u.slots;
        } else {
            ++u.no_slot;
            u.last_missed = u.missed != nullptr ? u.missed : "no draw into the TV image sampled a picture after it";
        }
    }
    // One picture is all GSR 1 and the stretch have, GSR 2 few, and the title takes columns
    // from it (640 of 1280 are left at the least) where its clock samples say
    // the GPU is slow: a phone's, whose clock is low while it has little to
    // do, always. So only where the GPU really has no time left.
    if (u.spatial != nullptr || u.gsr2 != nullptr) {
        constexpr double kFull = 0.014, kFree = 0.011, kOver = 30; // seconds of a title frame's 16.7 ms; frames
        u.busy += (busy_ever_ - u.busy_before - u.busy) / kOver;
        u.busy_before = busy_ever_;
        u.wide = u.busy < (u.wide ? kFull : kFree);
        gpu::leave_frames_untimed(u.wide);
    }
    if (u.jittered) ++u.jittered_frames;
    u.shown_jittered = u.jittered;
    u.shown_index = u.jitter_index == 0 ? 0 : u.jitter_index - 1;
    // The next frame's jitter: while FSR or GSR 2 runs, but not after a frame whose
    // scene it did not take (the stretch in its place would show the scene
    // shaking); or as a test.
    u.next_jitter_on = u.jitter_test || ((u.gsr2 != nullptr || (u.ffx != nullptr && u.ffx->context != nullptr)) &&
                                         (!scene || (u.output_frame == u.frame && u.ran)));
    if (u.next_jitter_on) {
        const uint32_t render_w = u.scene_width != 0 ? u.scene_width : render_w_;
        const double ratio = static_cast<double>(picture_w_) / static_cast<double>(render_w);
        u.jitter_phases = std::max(1, static_cast<int>(8.0 * ratio * ratio));
        const uint32_t i = u.jitter_index++ % u.jitter_phases + 1;
        u.next_jitter[0] = halton(2, i) - 0.5f;
        u.next_jitter[1] = halton(3, i) - 0.5f;
    }
    upscale_begin(0, frame_number_ + 1, true);
}

void Renderer::upscale_begin(uint32_t phase, uint64_t frame, bool active) {
    Upscale& u = upscale_;
    ++u.pass;
    u.phase = phase;
    u.frame = frame;
    u.active = active;
    u.jittered = false;
    u.missed = nullptr;
    if (phase == 0) {
        std::copy(u.next_jitter, u.next_jitter + 2, u.jitter);
        u.jitter_on = u.next_jitter_on;
        return;
    }
    // (Not where the extra frame shows its title frame's picture anyway: the slot.)
    u.jitter_on = active && u.shown_jittered && replay_blend_ && u.output_frame == frame && u.ran && !u.ran_cut;
    // (Halton's places repeat their half of a pixel every 2, their third
    // every 3: whole twelves of the way, and n more, so that a title frame
    // and its extra frames each have another part of the pixel.)
    const uint32_t way = phase * u.jitter_phases / frames_per_frame_ / 12 * 12 + phase;
    const uint32_t i = (u.shown_index + way) % u.jitter_phases + 1;
    u.jitter[0] = halton(2, i) - 0.5f;
    u.jitter[1] = halton(3, i) - 0.5f;
}

// Every 10 s with an upscaler chosen (with the gpu line): the frames it
// made, its GPU time a frame, the slots where our stretch took FSR's place.
void Renderer::upscale_statistics() {
    Upscale& u = upscale_;
    Upscale::Ffx* x = u.ffx;
    Upscale::Spatial* s = u.spatial;
    const double ms = u.gsr2 != nullptr               ? upscale_gsr2_ms()
                      : x != nullptr && x->timed != 0 ? x->gpu_ms / static_cast<double>(x->timed)
                      : s != nullptr && s->timed != 0 ? s->gpu_ms / static_cast<double>(s->timed)
                                                      : 0.0;
    char extra[128] = "";
    if (frames_per_frame_ > 1) {
        std::snprintf(extra, sizeof extra, "; %llu extra frames as well, %llu that show their title frame's picture",
                      static_cast<unsigned long long>(u.window_extra), static_cast<unsigned long long>(u.window_repeated));
    }
    std::fprintf(stderr, "ttt2: upscale: %llu frames, %.3f ms each on the GPU, %llu fallbacks, the scene %u to %u wide "
                         "for 720 rows%s%s\n",
                 static_cast<unsigned long long>(u.window_frames), ms, static_cast<unsigned long long>(u.window_fallbacks),
                 u.window_narrow, u.window_wide, extra, s != nullptr || u.gsr2 != nullptr || (x != nullptr && x->context != nullptr) ? "" : " (no upscaler running)");
    u.window_narrow = u.window_wide = 0;
    u.window_frames = u.window_fallbacks = u.window_extra = u.window_repeated = 0;
    if (x != nullptr) x->gpu_ms = 0, x->timed = 0;
    if (s != nullptr) s->gpu_ms = 0, s->timed = 0;
}

void Renderer::upscale_report() {
    Upscale& u = upscale_;
    std::fprintf(stderr, "ttt2: upscale: trace: %llu frames, %llu with a 3D scene: the slot in %llu (the upscaler ran "
                         "in %llu, %llu of them without history; our bilinear stretch in %llu), not in %llu%s%s%s; %llu "
                         "jittered; %zu targets at the output scale, %llu draws sampling textures of two scales\n",
                 static_cast<unsigned long long>(u.frames), static_cast<unsigned long long>(u.scenes),
                 static_cast<unsigned long long>(u.slots), static_cast<unsigned long long>(u.dispatched),
                 static_cast<unsigned long long>(u.resets), static_cast<unsigned long long>(u.fallbacks),
                 static_cast<unsigned long long>(u.no_slot),
                 u.no_slot != 0 ? " (the last: " : "", u.no_slot != 0 ? u.last_missed : "", u.no_slot != 0 ? ")" : "",
                 static_cast<unsigned long long>(u.jittered_frames), output_targets_.size(),
                 static_cast<unsigned long long>(mixed_texture_draws_));
    u.frames = u.scenes = u.slots = u.dispatched = u.resets = u.fallbacks = u.no_slot = u.jittered_frames = 0;
    mixed_texture_draws_ = 0;
    upscale_motion_report();
}

} // namespace cafe::gpu::vk
