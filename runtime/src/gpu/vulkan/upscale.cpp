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
// render pixels) when an upscaler runs.
//
// The slot (upscale_slot): in a frame that drew the scene, the first draw
// into the TV image alone without a depth buffer whose pixel shader samples
// a 720-row render target's picture at the render scale (the composite)
// drawn after the scene, without blending, all four components written,
// over the whole picture, 3 to 6 vertices, the texture unswizzled. Never in
// a replay (interpolated frames, Practice's view from above), once a frame.
// There the motion vectors are made and upscale_dispatch() runs; when it
// writes the output, that is copied into the TV image and the stretch left
// out. Otherwise our own bilinear stretch takes the output's place (the
// game's quad samples the nearest texel: blocks of 3 x 3 pixels at 360p
// shown at 1080p) and the upscaler's next frame starts without history.
// Where no slot is recognised the game's quad draws as it is.
//
// The jitter: FSR's sequence, Halton (2, 3) at (index % phases) + 1 minus
// 0.5 for each axis, phases = 8 * (output width / render width)^2, the
// index counting frames.
//
//   TTT2_UPSCALE_TRACE=1        every 10 s: frames with a scene, slots found, scenes without one (and why), the
//                               upscaler's runs and resets, jittered frames, the motion vectors' statistics
//   TTT2_UPSCALE_JITTER_TEST=1  the scene jittered without an upscaler to run (a still scene shakes by less than
//                               a pixel: the jitter seen at work); fight captures log the frame's jitter
//   TTT2_UPSCALE_MV_DEBUG       in the slot, in the upscaler's place: 1 the motion vectors (a colour wheel: the hue
//                               the direction, full colour at 16 pixels; the fighters' pass outlined), 2 the
//                               depth, 3 the picture alone (stretched by us, bilinear), as the output
//   TTT2_UPSCALE_FALLBACK=game  where the upscaler does not run, the game's own stretch (nearest) instead of ours

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"
#include "gpu/latte.h"

#include "cafe/runtime.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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

bool env_is(const char* name, const char* value) {
    const char* v = std::getenv(name);
    return v != nullptr && std::strcmp(v, value) == 0;
}

} // namespace

void Renderer::upscale_start() {
    if (!upscaler_) return;
    Upscale& u = upscale_;
    u.jitter_on = env_is("TTT2_UPSCALE_JITTER_TEST", "1");
    if (const char* v = std::getenv("TTT2_UPSCALE_MV_DEBUG")) u.debug = std::clamp(std::atoi(v), 0, 3);
    u.game_fallback = env_is("TTT2_UPSCALE_FALLBACK", "game");
    upscale_mv_.on = true;
    upscale_motion_start();
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &u.linear));
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &u.nearest));
    {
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
    if (u.jitter_on) {
        std::fprintf(stderr, "ttt2: upscale: TTT2_UPSCALE_JITTER_TEST=1: the scene jittered with no upscaler to run "
                             "(a test)\n");
    }
    if (u.debug != 0) {
        std::fprintf(stderr, "ttt2: upscale: TTT2_UPSCALE_MV_DEBUG=%d: %s in the upscaler's place\n", u.debug,
                     u.debug == 1 ? "the motion vectors" : u.debug == 2 ? "the depth" : "the picture stretched by us");
    }
}

void Renderer::upscale_scene_draw(const Target* color, const Target* depth) {
    Upscale& u = upscale_;
    u.scene_frame = frame_number_;
    u.scene_stamp = events_; // (the draw's own stamp comes after: what is written later is newer)
    u.scene_target = color;
    u.scene_width = color->image.width;
    scene_depth_address_ = depth->address;
    if (u.jitter_on) u.jittered = true;
}

bool Renderer::upscale_slot(const Registers& regs, const Draw& d, const ShaderModule* ps, const Target& tv,
                            const Texture& picture) {
    Upscale& u = upscale_;
    if (u.slot_frame == frame_number_ || u.scene_frame != frame_number_) return false;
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
    const Image& image = picture.viewed != nullptr ? origin->image : picture.image;
    const uint32_t width = ((picture.words[0] >> 19) & 0x1FFF) + 1, height = (picture.words[1] & 0x1FFF) + 1;
    u.slot_frame = frame_number_;
    if (upscale_trace_ && ps != nullptr && ps->glsl_hash != u.slot_shader) {
        u.slot_shader = ps->glsl_hash;
        std::fprintf(stderr, "ttt2: upscale: the slot's pixel shader %016llx: textures 0x%X, registers %d, blocks 0x%X\n",
                     static_cast<unsigned long long>(ps->glsl_hash), ps->info.texture_mask, ps->info.uses_registers ? 1 : 0,
                     ps->info.constant_bank_mask);
    }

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
    f.frame_ms = static_cast<float>(frame_seconds_ * 1000.0);
    const auto same = [](VkExtent2D a, VkExtent2D b) { return a.width == b.width && a.height == b.height; };
    f.reset = !(u.dispatched_frame + 1 == frame_number_ && same(u.render_size, f.render_size) &&
                same(u.output_size, f.output_size));
    // (The picture's writes before what reads it.)
    do_clear(*origin);
    if (rendering_) end_rendering();
    else barrier();
    note_target_read(origin);
    const bool motion = upscale_mv_.on && upscale_motion_make(image, f);
    if (!motion) f.reset = true;
    if (u.output.image == VK_NULL_HANDLE || !same({u.output.width, u.output.height}, f.output_size)) {
        if (u.output.image != VK_NULL_HANDLE) {
            submit(true);
            destroy_image(u.output);
        }
        u.output = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, f.output_size.width,
                                f.output_size.height, 1, 1,
                                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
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
                     f.reset ? ", no history" : "", static_cast<double>(f.camera_near),
                     static_cast<double>(f.camera_far), static_cast<double>(f.camera_fov_y));
    }
    const bool ran = upscale_dispatch(f);
    if (!ran) {
        u.dispatched_frame = UINT64_MAX; // (the next frame it runs in starts again)
        if (u.game_fallback) return false;
        upscale_show(f, 3); // (bilinear)
        ++u.fallbacks;
    }
    // Its output in the TV image, in the stretch's place (as the draw would
    // leave it: written, as wide as the picture).
    Target& t = const_cast<Target&>(tv);
    change_target(t);
    do_clear(t);
    barrier();
    const VkImageCopy region{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                             {0, 0, 0}, {f.output_size.width, f.output_size.height, 1}};
    vkCmdCopyImage(cmd(), u.output.image, VK_IMAGE_LAYOUT_GENERAL, t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    barrier();
    t.written = stamp();
    note_target_written(&t);
    tv_wide_ = true;
    bound_pipeline_ = nullptr; // (the upscaler's pipelines and state are bound now)
    dynamic_valid_ = false;
    if (ran) {
        u.dispatched_frame = frame_number_;
        u.render_size = f.render_size;
        u.output_size = f.output_size;
        ++u.dispatched;
        if (f.reset) ++u.resets;
    }
    profile_mark("upscale", origin->address, f.render_size.width << 16 | f.render_size.height,
                 f.output_size.width << 16 | f.output_size.height);
    return true;
}

// FSR runs here (the integration's): frame.output written whole, true. No
// upscaler (yet): false, our bilinear stretch in its place.
bool Renderer::upscale_dispatch(const UpscaleFrame& frame) {
    if (upscale_.debug != 0) return upscale_show(frame, upscale_.debug);
    return false;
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
    if (u.scene_frame == frame_number_) {
        ++u.scenes;
        if (u.slot_frame == frame_number_) {
            ++u.slots;
        } else {
            ++u.no_slot;
            u.last_missed = u.missed != nullptr ? u.missed : "no draw into the TV image sampled a picture after it";
        }
    }
    if (u.jittered) ++u.jittered_frames;
    u.jittered = false;
    u.missed = nullptr;
    // The next frame's jitter.
    if (u.jitter_on) {
        const uint32_t render_w = u.scene_width != 0 ? u.scene_width : render_w_;
        const double ratio = static_cast<double>(picture_w_) / static_cast<double>(render_w);
        u.jitter_phases = std::max(1, static_cast<int>(8.0 * ratio * ratio));
        const uint32_t i = u.jitter_index++ % u.jitter_phases + 1;
        u.jitter[0] = halton(2, i) - 0.5f;
        u.jitter[1] = halton(3, i) - 0.5f;
    }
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
