#include <pthread.h>
// Presentation: finished frames go to the window from a thread of their own.
//
// The command processor copies the TV scan buffer into one of a few
// presentation images and queues it with the time it should appear; the
// presentation thread waits until the GPU has finished it and the time has
// come, then scales it, letterboxed, into the swapchain and presents. So
// the command processor never waits for the display, and with frame
// interpolation the extra frames appear between the real ones at even
// intervals: the extra frames of a frame first, its real image last,
// 1/(59.94 * frames_per_frame_) s apart.
//
// When the display refreshes at a multiple of 60 Hz (and the driver tells
// when presents reach the screen: present waits), presentation follows the
// display instead: the thread presents at every refresh in FIFO order, the
// title's vblanks come from every 60th of a second of those refreshes, and
// each frame's images are due at fixed refreshes after the vblank its frame
// started from (present_every_refresh). So on a fixed-rate display every
// image stays on screen for the same number of refreshes, with nothing
// drifting against the display. Otherwise frames are shown at times
// (present_timed).
//
// Presentation runs on a queue of its own, a compute queue (AMD's
// asynchronous compute), with a small compute shader doing the scaling: on
// the rendering queue a present waits for everything submitted before it,
// which by then includes the next frame. Without such a queue it falls back
// to a blit on the rendering queue (queue_mutex_ serialises its use).

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"
#include "host/timed_wait.h"
#include "host/touch_screen.h"
#include "host/window.h"
#if defined(__ANDROID__)
#include "host/fast_cores.h"
#endif

#include "cafe/runtime.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <shaderc/shaderc.h>
#include <thread>
#include <vector>

namespace cafe::gpu::vk {
namespace {

// Enough for every image waiting for its refresh (up to a frame's lead
// ahead), the one showing and the one being copied.
constexpr uint32_t kPresentImages = 12;
// One frame of the title: the console's 59.94 Hz.
constexpr double kFramePeriod = 1001.0 / 60000.0;

double now_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}


} // namespace

// The compute shader that scales a presentation image into the swapchain.
constexpr const char* kScaleShader = R"(#version 460
layout(local_size_x = 16, local_size_y = 16) in;
layout(set = 0, binding = 0) uniform sampler2D source;
layout(set = 0, binding = 1) writeonly uniform image2D target;
layout(push_constant) uniform Rect { ivec2 offset; ivec2 size; ivec2 extent; } rect;
void main() {
    const ivec2 xy = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(xy, rect.extent))) return;
    const ivec2 p = xy - rect.offset;
    vec4 c = vec4(0.0, 0.0, 0.0, 1.0);
    if (all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, rect.size))) {
        c = vec4(textureLod(source, (vec2(p) + 0.5) / vec2(rect.size), 0.0).rgb, 1.0);
    }
    imageStore(target, xy, c);
}
)";

#if defined(__ANDROID__)
// The compute shader that writes a presentation image into a swapchain image
// turned for the screen (pre-rotation, create_swapchain): for each texel of
// the swapchain image, the place it shows in the window's own orientation
// (`logical` wide and high) is found by turning back by `turn` degrees
// (clockwise: the image's content turned so, as VK_SURFACE_TRANSFORM_ROTATE_*
// say), and the picture sampled there where it is shown (offset, size; black
// around it). At texel centres: a picture shown 1:1 is copied exactly.
constexpr const char* kTurnShader = R"(#version 460
layout(local_size_x = 16, local_size_y = 16) in;
layout(set = 0, binding = 0) uniform sampler2D source;
layout(set = 0, binding = 1) writeonly uniform image2D target;
layout(push_constant) uniform Turn { ivec2 offset; ivec2 size; ivec2 logical; int turn; } t;
void main() {
    const ivec2 xy = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(xy, imageSize(target)))) return;
    const vec2 c = vec2(xy) + 0.5;
    vec2 l = c;
    if (t.turn == 90) l = vec2(c.y, float(t.logical.y) - c.x);
    else if (t.turn == 180) l = vec2(t.logical) - c;
    else if (t.turn == 270) l = vec2(float(t.logical.x) - c.y, c.x);
    const vec2 p = l - vec2(t.offset);
    vec4 color = vec4(0.0, 0.0, 0.0, 1.0);
    if (all(greaterThanEqual(p, vec2(0.0))) && all(lessThan(p, vec2(t.size)))) {
        color = vec4(textureLod(source, p / vec2(t.size), 0.0).rgb, 1.0);
    }
    imageStore(target, xy, color);
}
)";

// The turning shader's pipeline, made the first time a swapchain is turned.
void Renderer::make_turn_pipeline() {
    if (turn_pipeline_ != VK_NULL_HANDLE) return;
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compilation_result_t result =
        shaderc_compile_into_spv(compiler_, kTurnShader, std::strlen(kTurnShader), shaderc_compute_shader, "turn", "main", options);
    shaderc_compile_options_release(options);
    if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
        fatal("Vulkan: the turning shader does not compile: %s", shaderc_result_get_error_message(result));
    }
    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mci.codeSize = shaderc_result_get_length(result);
    mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &module));
    shaderc_result_release(result);
    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.flags = set_layout_flags();
    dli.bindingCount = 2;
    dli.pBindings = bindings;
    VkDescriptorSetLayout set_layout;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &set_layout));
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 28};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &set_layout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &range;
    VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &turn_layout_));
    note_set_layout(turn_layout_, set_layout);
    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main",
                 nullptr};
    cpi.layout = turn_layout_;
    VK_CHECK(vkCreateComputePipelines(ctx_.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &turn_pipeline_));
    vkDestroyShaderModule(ctx_.device, module, nullptr);
    if (scale_sampler_ == VK_NULL_HANDLE) {
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &scale_sampler_));
    }
}

// The presentation image `src` written turned into swapchain image `index`
// (a compute dispatch in `cb`, on the queue that presents). `pools`: the
// descriptor sets' (the presentation thread's; null: the frame's).
void Renderer::record_present_turned(VkCommandBuffer cb, const Image& src, uint32_t index, DescriptorPools* pools) {
    const VkImage image = swapchain_images_[index];
    const auto barrier = [&](VkImageLayout from, VkImageLayout to) {
        VkImageMemoryBarrier2 ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        ib.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        ib.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        ib.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        ib.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        ib.oldLayout = from;
        ib.newLayout = to;
        ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        ib.image = image;
        ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        // (And the presentation image's writes, earlier in the queue.)
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        mb.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        di.memoryBarrierCount = 1;
        di.pMemoryBarriers = &mb;
        di.imageMemoryBarrierCount = 1;
        di.pImageMemoryBarriers = &ib;
        vkCmdPipelineBarrier2(cb, &di);
    };
    const int32_t logical_w = static_cast<int32_t>(swapchain_logical_.width);
    const int32_t logical_h = static_cast<int32_t>(swapchain_logical_.height);
    bool one_to_one = false;
    const host::touch::Rect shown = shown_picture(logical_w, logical_h, src, &one_to_one);
    barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, turn_pipeline_);
    VkDescriptorImageInfo source{scale_sampler_, src.view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo target{VK_NULL_HANDLE, swapchain_views_[index], VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &source;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[1].pImageInfo = &target;
    bind_descriptors(cb, VK_PIPELINE_BIND_POINT_COMPUTE, turn_layout_, 2, writes, pools);
    const int32_t degrees = turn_ == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR    ? 90
                            : turn_ == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 180
                            : turn_ == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 270
                                                                               : 0;
    const int32_t constants[7] = {shown.x, shown.y, shown.w, shown.h, logical_w, logical_h, degrees};
    vkCmdPushConstants(cb, turn_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof constants, constants);
    vkCmdDispatch(cb, (swapchain_extent_.width + 15) / 16, (swapchain_extent_.height + 15) / 16, 1);
    barrier(VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}
#endif

void Renderer::start_presenter() {
    // The compute path needs a presenting compute queue and storage writes
    // to the swapchain.
    VkBool32 supported = VK_FALSE;
    VkSurfaceCapabilitiesKHR caps{};
    if (ctx_.offscreen) {
        // Nothing to present to: frames are only paced (present_image).
        std::fprintf(stderr, "ttt2: GPU: offscreen, no window: frames are rendered, not shown\n");
    } else {
        if (ctx_.present_queue != VK_NULL_HANDLE) {
            vkGetPhysicalDeviceSurfaceSupportKHR(ctx_.physical, ctx_.present_family, surface_, &supported);
        }
        VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.physical, surface_, &caps));
    }
    compute_present_ = supported && ctx_.storage_without_format && (caps.supportedUsageFlags & VK_IMAGE_USAGE_STORAGE_BIT) &&
                       !std::getenv("TTT2_PRESENT_BLIT");
#if defined(__ANDROID__)
    // The emulator's gfxstream says its swapchain takes storage writes, but
    // its host cannot make such images: the whole emulator ends (seen on
    // RADV's, 2026-12-13). Phones' drivers keep the compute queue.
    if (compute_present_ && std::strstr(ctx_.properties.deviceName, "GFXStream") != nullptr) {
        compute_present_ = false;
        std::fprintf(stderr, "ttt2: GPU: not presenting from a compute queue: gfxstream's host cannot make swapchain "
                             "images for storage writes\n");
    } else
#endif
    if (!compute_present_ && !ctx_.offscreen) {
        const char* why = std::getenv("TTT2_PRESENT_BLIT")      ? "TTT2_PRESENT_BLIT"
                          : ctx_.present_queue == VK_NULL_HANDLE ? "no compute-only queue"
                          : !supported                           ? "the compute queue cannot present to the window"
                          : !ctx_.storage_without_format         ? "no storage writes without a format"
                                                                 : "the swapchain takes no storage writes";
        std::fprintf(stderr, "ttt2: GPU: not presenting from a compute queue: %s\n", why);
    }
    // Whether the surface tells when presents reach the screen (needed to
    // present every refresh; the mode itself is chosen by the presentation
    // thread, for the display the window is on).
    if (ctx_.present_wait && !ctx_.offscreen) {
        const auto get_caps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR>(
            vkGetInstanceProcAddr(ctx_.instance, "vkGetPhysicalDeviceSurfaceCapabilities2KHR"));
        VkSurfaceCapabilitiesPresentWait2KHR wait2{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_WAIT_2_KHR};
        VkSurfaceCapabilitiesPresentId2KHR id2{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR};
        id2.pNext = &wait2;
        VkSurfaceCapabilities2KHR caps2{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR};
        caps2.pNext = &id2;
        VkPhysicalDeviceSurfaceInfo2KHR info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR};
        info.surface = surface_;
        present_waits_ = get_caps2 != nullptr && get_caps2(ctx_.physical, &info, &caps2) == VK_SUCCESS &&
                         id2.presentId2Supported && wait2.presentWait2Supported;
    }
    early_copy_ = !compute_present_ && !ctx_.offscreen && !std::getenv("TTT2_PRESENT_LATE_COPY");
    screen_trace_ = present_waits_ && std::getenv("TTT2_TRACE_SCREEN") != nullptr;
    if (screen_trace_) std::thread([this] { watch_screen(); }).detach();
    if (early_copy_) std::fprintf(stderr, "ttt2: GPU: images copied for the screen right after their frame's work\n");
    present_family_ = compute_present_ ? ctx_.present_family : ctx_.queue_family;
    present_queue_handle_ = compute_present_ ? ctx_.present_queue : ctx_.queue;
    choose_presentation(host::window_refresh_rate(), frames_per_frame_);
    if (compute_present_) {
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler_, kScaleShader, std::strlen(kScaleShader),
                                                                       shaderc_compute_shader, "scale", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: the presentation shader does not compile: %s", shaderc_result_get_error_message(result));
        }
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = shaderc_result_get_length(result);
        mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        VkShaderModule module;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &module));
        shaderc_result_release(result);
        VkDescriptorSetLayoutBinding bindings[2]{};
        bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dli.flags = set_layout_flags();
        dli.bindingCount = 2;
        dli.pBindings = bindings;
        VkDescriptorSetLayout set_layout;
        VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &set_layout));
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 24};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount = 1;
        pli.pSetLayouts = &set_layout;
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &scale_layout_));
        note_set_layout(scale_layout_, set_layout);
        VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main",
                     nullptr};
        cpi.layout = scale_layout_;
        VK_CHECK(vkCreateComputePipelines(ctx_.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &scale_pipeline_));
        vkDestroyShaderModule(ctx_.device, module, nullptr);
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &scale_sampler_));
    }
    make_present_commands();
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(ctx_.device, &fci, nullptr, &present_fence_));
    std::thread([this] { presenter_main(); }).detach();
}

// The presentation thread's command buffer, for the queue it presents from.
void Renderer::make_present_commands() {
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = present_family_;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    VK_CHECK(vkCreateCommandPool(ctx_.device, &pci, nullptr, &present_pool_));
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = present_pool_;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(ctx_.device, &cai, &present_cmd_));
}

// No swapchain a shader may write (create_swapchain): from now on the
// rendering queue copies the images and presents them, each at its time.
// (Presentation thread, which has nothing on its way: present_image waits
// for each.)
void Renderer::present_from_rendering_queue() {
    vkQueueWaitIdle(present_queue_handle_);
    vkDestroyCommandPool(ctx_.device, present_pool_, nullptr);
    compute_present_ = false;
    present_family_ = ctx_.queue_family;
    present_queue_handle_ = ctx_.queue;
    make_present_commands();
    std::fprintf(stderr, "ttt2: GPU: presenting from the rendering queue from now on\n");
}

// Where the TV image `src` is shown in a swapchain of extent_w x extent_h:
// letterboxed to its shape, as always for a 16:9 picture; one of another
// shape fills a swapchain of nearly its shape (host/touch_screen.h). The
// window's mouse finds the GamePad's touch screen, the picture's 16:9 box,
// where it was shown last (host::note_picture).
host::touch::Rect Renderer::shown_picture(int32_t extent_w, int32_t extent_h, const Image& src, bool* one_to_one) {
    const int32_t iw = static_cast<int32_t>(src.width), ih = static_cast<int32_t>(src.height);
    if (box_x_ == 0 && box_y_ == 0) {
        const host::touch::Rect shown = host::touch::letterbox(extent_w, extent_h, iw, ih, one_to_one);
        host::note_picture(shown, extent_w, extent_h, shown);
        return shown;
    }
    const host::touch::Rect shown = host::touch::fill(extent_w, extent_h, iw, ih, one_to_one);
    const float sx = static_cast<float>(iw) / static_cast<float>(picture_w_);
    const float sy = static_cast<float>(ih) / static_cast<float>(picture_h_);
    host::note_picture(host::touch::box_in(shown, iw, ih, static_cast<int32_t>(std::lround(box_x_ * sx)),
                                           static_cast<int32_t>(std::lround(box_y_ * sy)),
                                           static_cast<int32_t>(std::lround(box_w_ * sx)),
                                           static_cast<int32_t>(std::lround(box_h_ * sy))),
                       extent_w, extent_h, shown);
    return shown;
}

// A free presentation image the size and format of the TV scan buffer.
uint32_t Renderer::take_present_image() {
    const ScanSource& source = scan_source_[0];
    const VkFormat scan_format = source.target ? source.target->image.format : scan_[0].format;
    const uint32_t width = source.target ? source.width : scan_[0].width;
    const uint32_t height = source.target ? source.height : scan_[0].height;
    std::unique_lock lock(present_mutex_);
    // Display-ready values: kept as they are (sRGB data in a UNORM image).
    const VkFormat format = scan_format == VK_FORMAT_R8G8B8A8_SRGB   ? VK_FORMAT_R8G8B8A8_UNORM
                            : scan_format == VK_FORMAT_B8G8R8A8_SRGB ? VK_FORMAT_B8G8R8A8_UNORM
                                                                     : scan_format;
    const bool fits = !present_images_.empty() && present_images_[0].width == width &&
                      present_images_[0].height == height && present_images_[0].format == format;
    if (!fits) {
        // Wait until the presentation thread has let go of the old images
        // (presenting every refresh, it keeps showing one until told).
        present_release_ = true;
        present_cv_.notify_all();
        present_cv_.wait(lock, [&] {
            return present_queue_.empty() && std::all_of(present_free_.begin(), present_free_.end(), [](uint8_t f) { return f; });
        });
        present_release_ = false;
        submit(true);
        for (Image& img : present_images_) destroy_image(img);
        present_images_.clear();
        for (uint32_t i = 0; i < kPresentImages; ++i) {
            present_images_.push_back(create_image(format, VK_IMAGE_ASPECT_COLOR_BIT, width, height, 1, 1,
                                                   VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                                   VK_IMAGE_VIEW_TYPE_2D, compute_present_));
        }
        present_free_.assign(kPresentImages, 1);
        early_copies_.assign(kPresentImages, EarlyCopy{});
    }
    // None free (the display stalled: a hidden window): the oldest image
    // still waiting to be shown, which a newer one supersedes anyway.
    const auto free = [&] { return std::find(present_free_.begin(), present_free_.end(), 1) != present_free_.end(); };
    if (!host::timed_wait(present_cv_, lock, std::chrono::milliseconds(20), free) && !present_queue_.empty()) {
        const uint32_t i = present_queue_.front().image;
        if (present_queue_.front().swap_index != UINT32_MAX) {
            swapchain_stale_ = true; // its swapchain image stays taken
            early_held_.fetch_sub(1);
        } else if (early_copy_) {
            late_copies_.fetch_sub(1);
        }
        present_queue_.pop_front();
        stolen_images_.fetch_add(1, std::memory_order_relaxed);
        return i;
    }
    present_cv_.wait(lock, free);
    const uint32_t i = static_cast<uint32_t>(std::find(present_free_.begin(), present_free_.end(), 1) - present_free_.begin());
    present_free_[i] = 0;
    return i;
}

// Copies the TV image into a presentation image, with the overlay
// over it; `ready` is the timeline value at which the copy has finished.
uint32_t Renderer::copy_scan_to_present_image(uint64_t& ready, const Image* instead) {
    const uint32_t i = take_present_image();
    const Image& scan = instead != nullptr ? *instead : scan_source_[0].target ? scan_source_[0].target->image : scan_[0];
    end_rendering();
    barrier();
    stretch_picture(scan, instead != nullptr);
    VkImageCopy region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {present_images_[i].width, present_images_[i].height, 1};
    vkCmdCopyImage(cmd(), scan.image, VK_IMAGE_LAYOUT_GENERAL, present_images_[i].image, VK_IMAGE_LAYOUT_GENERAL, 1,
                   &region);
    barrier(); // (an extra frame drawn next may begin by clearing the TV image)
    host::note_image_height(present_images_[i].height);
    draw_overlay(present_images_[i]);
    if (overlay_capture_ >= 0) { // the TV capture again, as shown
        char name[64];
        std::snprintf(name, sizeof(name), "/tv_%04u.png", static_cast<uint32_t>(overlay_capture_));
        save_image(present_images_[i], std::string(std::getenv("TTT2_CAPTURE")) + name);
        overlay_capture_ = -1;
    }
    if (!panel_capture_.empty()) { // (a fight capture again, with neural rendering's panel as shown)
        save_image(present_images_[i], panel_capture_);
        panel_capture_.clear();
    }
    ready = submit(false);
    if (early_copy_ && !copy_into_swapchain(i, ready)) late_copies_.fetch_add(1);
    last_image_ready_ = ready;
    return i;
}

// The copy into a swapchain image, sent right after the image's own (GPU
// thread). Left to the presentation thread when the swapchain is busy
// there, not made yet or not the window's, or no image is free at once.
bool Renderer::copy_into_swapchain(uint32_t i, uint64_t& ready) {
    early_copies_[i] = EarlyCopy{};
    // The presentation thread behind: a newer image may replace this one before it is shown, which an image
    // holding a swapchain image cannot do (present_timed).
    {
        std::lock_guard lock(present_mutex_);
        if (compositor_behind_.load() || presentation_behind(now_seconds())) {
            ++missed_behind_;
            return false;
        }
    }
    // (Held by the presentation thread while it presents: briefly.)
    std::unique_lock swap(swap_mutex_, std::chrono::milliseconds(2));
    if (!swap.owns_lock()) {
        ++missed_busy_;
        return false;
    }
    if (swapchain_ == VK_NULL_HANDLE || swapchain_stale_) {
        ++missed_other_;
        return false;
    }
    if (early_held_.load() + late_copies_.load() + 3 >= swapchain_images_.size()) {
        ++missed_budget_;
        return false;
    }
    const Image& src = present_images_[i];
    uint32_t width, height;
    host::drawable_size(width, height);
    const bool srgb_image = src.format == VK_FORMAT_R8G8B8A8_SRGB || src.format == VK_FORMAT_B8G8R8A8_SRGB;
    const bool srgb_chain = swapchain_format_ == VK_FORMAT_B8G8R8A8_SRGB || swapchain_format_ == VK_FORMAT_R8G8B8A8_SRGB;
#if defined(__ANDROID__)
    if (width != swapchain_window_.width || height != swapchain_window_.height || srgb_image != srgb_chain) {
#else
    if (width != swapchain_extent_.width || height != swapchain_extent_.height || srgb_image != srgb_chain) {
#endif
        ++missed_other_;
        return false;
    }
    if (early_acquired_.empty()) {
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        early_acquired_.resize(8);
        early_acquired_value_.assign(8, 0);
        for (VkSemaphore& s : early_acquired_) VK_CHECK(vkCreateSemaphore(ctx_.device, &semaphore, nullptr, &s));
    }
    const uint32_t k = early_next_;
    uint64_t done = 0;
    VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
    if (done < early_acquired_value_[k]) { // its last wait not done yet
        ++missed_other_;
        return false;
    }
    uint32_t index = 0;
    const VkResult r = vkAcquireNextImageKHR(ctx_.device, swapchain_, 0, early_acquired_[k], VK_NULL_HANDLE, &index);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { // none free at once, or out of date
        ++missed_acquire_;
        return false;
    }
    early_next_ = (k + 1) % static_cast<uint32_t>(early_acquired_.size());
    early_held_.fetch_add(1);
    record_present_blit(cmd(), src, index);
    submit_wait_ = early_acquired_[k];
    submit_signal_ = rendered_[index];
    if (rendered_signalled_.size() < rendered_.size()) rendered_signalled_.resize(rendered_.size());
    rendered_signalled_[index] = 1;
    ready = submit(false);
    early_acquired_value_[k] = ready;
    early_copies_[i] = EarlyCopy{index, swapchain_generation_};
    return true;
}

// TTT2_TRACE_SCREEN: when presents reach the screen. Polled under the
// swapchain's lock (it may be made again meanwhile), a quarter of a
// millisecond apart.
void Renderer::watch_screen() {
    std::vector<double> gaps, after;
    double last = 0, window = 0;
    uint32_t lost = 0;
    for (;;) {
        ScreenTrace t;
        {
            std::unique_lock lock(trace_mutex_);
            trace_cv_.wait(lock, [&] { return !traced_.empty(); });
            t = traced_.front();
            traced_.pop_front();
        }
        double seen = 0;
        for (int tries = 0; tries < 800 && seen == 0; ++tries) {
            {
                std::unique_lock swap(swap_mutex_, std::chrono::milliseconds(5));
                if (!swap.owns_lock()) continue;
                if (t.generation != swapchain_generation_) break;
                VkPresentWait2InfoKHR wi{VK_STRUCTURE_TYPE_PRESENT_WAIT_2_INFO_KHR};
                wi.presentId = t.id;
                wi.timeout = 0;
                const VkResult r = ctx_.wait_for_present(ctx_.device, swapchain_, &wi);
                if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) seen = now_seconds();
                else if (r != VK_TIMEOUT) break;
            }
            if (seen == 0) std::this_thread::sleep_for(std::chrono::microseconds(250));
        }
        if (seen == 0) {
            ++lost;
            last = 0;
            continue;
        }
        if (window == 0) window = seen;
        if (last != 0) gaps.push_back((seen - last) * 1000.0);
        after.push_back((seen - t.time) * 1000.0);
        last = seen;
        if (seen - window < 10.0 || gaps.empty()) continue;
        const double period = 1000.0 / std::max(1.0f, host::window_refresh_rate());
        uint32_t by_refreshes[5] = {};
        for (double g : gaps) by_refreshes[std::min<int>(4, static_cast<int>(g / period + 0.5))]++;
        std::sort(gaps.begin(), gaps.end());
        const double gap5 = gaps[gaps.size() * 5 / 100], gap95 = gaps[std::min(gaps.size() - 1, gaps.size() * 95 / 100)];
        std::sort(after.begin(), after.end());
        const auto pct = [&](double p) { return after[std::min(after.size() - 1, static_cast<size_t>(p * after.size()))]; };
        std::fprintf(stderr,
                     "ttt2: screen: %zu images in %.1f s, %.0f Hz refreshes apart 0:%u 1:%u 2:%u 3:%u 4+:%u (5%% %.1f, 95%% %.1f ms); "
                     "seen after their time 50%% %.1f 95%% %.1f max %.1f ms; %u not seen\n",
                     after.size(), seen - window, 1000.0 / period, by_refreshes[0], by_refreshes[1], by_refreshes[2],
                     by_refreshes[3], by_refreshes[4], gap5, gap95, pct(0.5), pct(0.95), after.back(), lost);
        gaps.clear();
        after.clear();
        lost = 0;
        window = seen;
    }
}

// Presents an image copied early (presentation thread); false when its
// swapchain is gone (copied again at its time).
bool Renderer::present_early_copy(const QueuedFrame& f, uint64_t present_id) {
    std::lock_guard swap(swap_mutex_);
    if (f.swap_generation != swapchain_generation_ || swapchain_stale_) return false;
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered_[f.swap_index];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &f.swap_index;
    VkPresentId2KHR id{VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR};
    if (present_id != 0) {
        id.swapchainCount = 1;
        id.pPresentIds = &present_id;
        pi.pNext = &id;
    }
    VkResult r;
    {
        std::lock_guard lock(queue_mutex_);
        r = vkQueuePresentKHR(present_queue_handle_, &pi);
    }
    rendered_signalled_[f.swap_index] = 0; // (waited on even when the present is refused)
#if defined(__ANDROID__)
    if (r == VK_SUBOPTIMAL_KHR && system_turns_) r = VK_SUCCESS; // (the system turns the image: create_swapchain)
#endif
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
        create_swapchain(present_images_[f.image].format,
                         r == VK_SUBOPTIMAL_KHR ? "suboptimal when presented" : "out of date when presented");
#if defined(__ANDROID__)
    } else if (r == VK_ERROR_SURFACE_LOST_KHR) {
        lose_surface("lost when presented");
#endif
    } else if (r != VK_SUCCESS) {
        check_failed("vkQueuePresentKHR", r, __FILE__, __LINE__);
    }
    return true;
}

void Renderer::queue_present(const QueuedFrame& f) {
    std::lock_guard lock(present_mutex_);
    present_queue_.push_back(f);
    present_cv_.notify_all();
}

void Renderer::queue_present(uint32_t image, double time, uint64_t ready) {
    QueuedFrame f{};
    f.image = image;
    f.time = time;
    f.ready = ready;
    f.reference = slot_reference_;
    if (image < early_copies_.size()) {
        f.swap_index = early_copies_[image].index;
        f.swap_generation = early_copies_[image].generation;
        early_copies_[image] = EarlyCopy{};
    }
    queue_present(f);
}

// Presenting every refresh: image `n` of the frame (its extra frames first,
// its real image last) is due n refresh steps after the frame's first
// image, which is due a lead after the title vblank the frame started from.
int64_t Renderer::frame_due() {
    frame_base_tick_ = tick_refresh_.load();
    if (const double tick_time = tick_time_.load(); tick_time != 0) {
        swap_delays_.push_back(static_cast<float>((now_seconds() - tick_time) * 1000.0));
    }
    return frame_base_tick_ + refresh_lead_.load();
}

void Renderer::queue_frame_image(uint32_t image, uint64_t ready, uint32_t n, bool first) {
    QueuedFrame f{};
    f.image = image;
    f.ready = ready;
    f.offset = static_cast<int32_t>(n * (refreshes_per_frame_.load() / frames_per_frame_));
    f.due = frame_base_due_ + f.offset;
    f.tick = frame_base_tick_;
    f.first = first;
    queue_present(f);
}

// Frame pacing. Every frame the title renders gets a display slot: one
// title frame (1/59.94 s) after the previous slot, or, if the title fell
// behind, a lead time after its swap. Its extra frames show in the slot at
// even steps and its real image last, so the screen gets a frame every
// 1/(59.94 K) s however unevenly the frames finish. The lead time is the
// time a frame needs to finish on the GPU: it grows when the presentation
// thread finds a frame not ready at its time and shrinks slowly while every
// frame is early.
double Renderer::frame_slot() {
    const double now = now_seconds();
    slot_reference_ = now;
    const double lead = present_lead_.load();
    double slot = last_slot_ + kFramePeriod;
    if (slot < now + lead - kFramePeriod / 2 || slot > now + lead + kFramePeriod) slot = now + lead; // behind, or a stall
    slot = std::max(slot, now + lead * 0.5);
    last_slot_ = slot;
    return slot;
}

// The title finished a frame (swap): shown in its slot, or, with
// interpolation, after the extra frames the replays render.
void Renderer::show_frame() {
    previous_frame_ready_ = last_image_ready_;
    if (!scan_valid_[0]) return;
    sequence_saving_ = sequence_left_ > 0;
    if (sequence_saving_) {
        --sequence_left_;
        ++sequence_frame_;
        save_sequence_image(frames_per_frame_);
    }
    uint64_t ready = 0;
    const uint32_t image = copy_scan_to_present_image(ready);
    if (frames_per_frame_ == 1) {
        if (every_refresh_) {
            frame_base_due_ = frame_due();
            queue_frame_image(image, ready, 0, true);
        } else {
            queue_present(image, frame_slot(), ready);
        }
        return;
    }
    if (pending_real_ != UINT32_MAX) { // a frame without replays
        if (every_refresh_) {
            frame_base_due_ = frame_due();
            queue_frame_image(pending_real_, pending_ready_, frames_per_frame_ - 1, true);
        } else {
            queue_present(pending_real_, frame_slot() + (frames_per_frame_ - 1) * kFramePeriod / frames_per_frame_,
                          pending_ready_);
        }
    }
    pending_real_ = image;
    pending_ready_ = ready;
    extra_frames_ = 0;
    if (generates_frames()) show_generated();
    // Not logged (its extra frames left out, the GPU too slow for them): no
    // replays and no frame_shown() follow, it goes out as such frames do.
    if (!logging_) finish_frame_presentation();
}

// A replay finished: the extra frames go out first in the frame's slot,
// 1/K of a frame apart.
void Renderer::show_extra_frame(const Image* generated) {
    if (!scan_valid_[0]) return;
    const uint64_t frame = generated != nullptr ? frame_number_ : frame_number_ - 1; // (replays: after the swap counted it)
    const auto shown = [&]() -> const Image& { return generated != nullptr ? *generated : scan_image(0); };
    // TTT2_CAPTURE: the extra frames of a captured frame as tvx_<index>_<n>.png.
    if (captured_frame_ >= 0 && static_cast<uint64_t>(captured_frame_) == frame) {
        if (const char* dir = std::getenv("TTT2_CAPTURE")) {
            char name[64];
            std::snprintf(name, sizeof(name), "/tvx_%04u_%u.png", captured_index_, extra_frames_ + 1);
            save_image(shown(), std::string(dir) + name);
        }
    }
    // TTT2_CAPTURE_FIGHT with TTT2_CAPTURE_EXTRA=1: those of its captures, as <capture>x<n>.png.
    static const bool fight_extra = std::getenv("TTT2_CAPTURE_EXTRA") != nullptr;
    if (fight_extra && !fight_capture_.empty() && fight_captured_frame_ == frame) {
        save_image(shown(), fight_capture_ + "x" + std::to_string(extra_frames_ + 1) + ".png");
    }
    if (sequence_saving_) save_sequence_image(extra_frames_ + 1, generated);
    uint64_t ready = 0;
    const uint32_t image = copy_scan_to_present_image(ready, generated);
    if (every_refresh_) {
        if (extra_frames_ == 0) frame_base_due_ = frame_due();
        queue_frame_image(image, ready, extra_frames_, extra_frames_ == 0);
    } else {
        if (extra_frames_ == 0) frame_base_time_ = frame_slot();
        queue_present(image, frame_base_time_ + extra_frames_ * kFramePeriod / frames_per_frame_, ready);
    }
    ++extra_frames_;
}

void Renderer::finish_frame_presentation() {
    if (pending_real_ == UINT32_MAX) return;
    if (every_refresh_) {
        if (extra_frames_ == 0) frame_base_due_ = frame_due();
        queue_frame_image(pending_real_, pending_ready_, frames_per_frame_ - 1, extra_frames_ == 0);
    } else {
        // (Without extra frames the real image still comes last in its slot,
        // unless they are left out for a while: then at once, as at 60.)
        const double start = extra_frames_ ? frame_base_time_ : frame_slot();
        const double time = extra_frames_ == 0 && gpu_skipping_ ? start
                                                                 : start + (frames_per_frame_ - 1) * kFramePeriod / frames_per_frame_;
        queue_present(pending_real_, time, pending_ready_);
    }
    pending_real_ = UINT32_MAX;
}

// ---------------------------------------------------------- presentation thread

// Pacing statistics, every ten seconds: the spacing of presents and how late
// they are against their scheduled time (presentation thread only).
void Renderer::note_presentation(double scheduled, double presented) {
    static std::vector<double> intervals;
    static double last = 0, window = presented, late_total = 0;
    static uint32_t late = 0;
    if (last != 0) intervals.push_back((presented - last) * 1000.0);
    last = presented;
    const double lateness = (presented - scheduled) * 1000.0;
    late_total += std::max(lateness, 0.0);
    if (lateness > 2.0) ++late;
    if (presented - window < 10.0 || intervals.empty()) return;
    std::vector<double> sorted = intervals;
    std::sort(sorted.begin(), sorted.end());
    double mean = 0;
    for (double v : sorted) mean += v;
    mean /= sorted.size();
    const auto pct = [&](double p) { return sorted[std::min(sorted.size() - 1, static_cast<size_t>(p * sorted.size()))]; };
    std::fprintf(stderr,
                 "ttt2: present: %.1f/s, interval mean %.2f ms, 5%% %.2f, 50%% %.2f, 95%% %.2f, max %.2f; "
                 "%u more than 2 ms late, %.2f ms late on average; lead %.1f ms",
                 sorted.size() / (presented - window), mean, pct(0.05), pct(0.5), pct(0.95), sorted.back(), late,
                 late_total / (sorted.size() + 1), present_lead_.load() * 1000.0);
    if (early_copy_) {
        std::fprintf(stderr, "; %u copied early, %u at their time (%u no swapchain image left, %u none free, %u busy, %u behind, %u other), %u left out",
                     shown_early_, shown_late_, missed_budget_.exchange(0), missed_acquire_.exchange(0),
                     missed_busy_.exchange(0), missed_behind_.exchange(0), missed_other_.exchange(0), dropped_late_);
        dropped_late_ = 0;
    }
    std::fprintf(stderr, "; %u passed over for a newer one, %u left out for the compositor", passed_over_, dropped_behind_);
    passed_over_ = dropped_behind_ = 0;
    std::fprintf(stderr, "\n");
    shown_early_ = shown_late_ = 0;
    intervals.clear();
    late = 0;
    late_total = 0;
    window = presented;
}

// How to present on a display refreshing `hz` times a second: at every
// refresh when the surface tells when presents reach the screen, the
// display refreshes a whole number of times (two or more) per title frame
// and the frame's `shown` images divide them evenly; else at times. (At 60 Hz
// presenting every refresh would only add its queue's latency.)
void Renderer::choose_presentation(double hz, uint32_t shown) {
    const uint32_t per_frame = static_cast<uint32_t>(std::lround(hz / 60.0));
    const bool every = present_waits_ && compute_present_ && per_frame >= 2 &&
                       std::fabs(hz / 60.0 - per_frame) < 0.01 * per_frame && per_frame % shown == 0 &&
                       !std::getenv("TTT2_PRESENT_TIMED");
    if (every) {
        refreshes_per_frame_.store(per_frame);
        refresh_period_ = 1.0 / hz;
    }
    every_refresh_.store(every);
    static double printed_hz = 0;
    static bool printed_every = false;
    if (hz == printed_hz && every == printed_every) return;
    printed_hz = hz;
    printed_every = every;
    std::fprintf(stderr, "ttt2: GPU: presenting from %s", compute_present_ ? "a compute queue" : "the rendering queue");
    if (every) {
        std::fprintf(stderr, ", every refresh of a %.2f Hz display (%u per title frame)\n", hz, per_frame);
    } else {
        std::fprintf(stderr, " at times (a %.2f Hz display%s)\n", hz, present_waits_ ? "" : ", no present waits");
    }
}

void Renderer::presenter_main() {
    pthread_setname_np(pthread_self(), "present");
#if defined(__ANDROID__)
    host::place_thread(host::Placed::kAside);
#endif
    track_thread_cpu("present");
    // The mode follows the window's display: chosen again when the window
    // moves to another display or its mode changes, or when the display
    // turns out to refresh at another rate than reported; and when the
    // player chooses another frame rate.
    for (;;) {
        const float reported = host::window_refresh_rate();
        const uint32_t shown = frames_per_frame_;
        choose_presentation(measured_hz_ > 0 ? measured_hz_ : reported, shown);
        if (every_refresh_) {
            present_every_refresh(reported, shown);
        } else {
            gpu::host_vsync_stopped(); // the title's timer takes over at once
            present_timed(reported, shown);
        }
        if (host::window_refresh_rate() != reported) measured_hz_ = 0;
    }
}

bool Renderer::presentation_behind(double now) const {
    return !present_queue_.empty() && present_queue_.front().time != 0 &&
           present_queue_.front().time + kFramePeriod < now;
}

// Whether the compositor is behind the title: two presents or more not on screen yet, the oldest more than one
// and a half images' time ago. (Presents not seen for 100 ms, such as a hidden window's, are forgotten: not a
// compositor behind.)
bool Renderer::compositor_backlog(double now) {
    {
        std::lock_guard swap(swap_mutex_);
        while (!pending_presents_.empty()) {
            const PendingPresent& p = pending_presents_.front();
            if (p.generation == swapchain_generation_ && !swapchain_stale_) {
                VkPresentWait2InfoKHR wi{VK_STRUCTURE_TYPE_PRESENT_WAIT_2_INFO_KHR};
                wi.presentId = p.id;
                wi.timeout = 0;
                if (ctx_.wait_for_present(ctx_.device, swapchain_, &wi) == VK_TIMEOUT) break;
            }
            pending_presents_.pop_front(); // on screen (or its swapchain gone)
        }
    }
    if (pending_presents_.empty()) return false;
    const double age = now - pending_presents_.front().time;
    if (age > 0.1) {
        pending_presents_.clear();
        return false;
    }
    return pending_presents_.size() >= 2 && age > 1.5 * kFramePeriod / frames_per_frame_;
}

void Renderer::present_timed(float reported_hz, uint32_t shown) {
    while (host::window_refresh_rate() == reported_hz && frames_per_frame_ == shown) {
        QueuedFrame f;
        {
            std::unique_lock lock(present_mutex_);
            present_cv_.wait(lock, [&] { return !present_queue_.empty(); });
            f = present_queue_.front();
            present_queue_.pop_front();
        }
        // Finished on the GPU first, then shown at its time.
        uint64_t done = 0;
        VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
        const bool waited = done < f.ready;
        if (waited) {
            VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
            wi.semaphoreCount = 1;
            wi.pSemaphores = &timeline_;
            wi.pValues = &f.ready;
            VK_CHECK(vkWaitSemaphores(ctx_.device, &wi, 10'000'000'000ull));
        }
        const double ready_at = now_seconds();
        // The lead is how long frames take from their swap until the GPU has
        // finished them: the 98th percentile of the last 240, plus a
        // millisecond (stalls over 30 ms, such as loading, are not measures).
        static std::vector<double> needs;
        static size_t next_need = 0;
        // (A frame already finished when its turn came needed no more lead.)
        const double need = waited ? ready_at - f.reference : 0.0;
        if (need >= 0 && need < 0.030) {
            if (needs.size() < 240) needs.push_back(need);
            else needs[next_need++ % needs.size()] = need;
            if (needs.size() >= 30 && next_need % 30 == 0) {
                std::vector<double> sorted = needs;
                std::sort(sorted.begin(), sorted.end());
                const double p98 = sorted[sorted.size() * 98 / 100];
                present_lead_.store(std::clamp(p98 + 0.001, 0.001, 0.0167));
                static const bool trace = std::getenv("TTT2_TRACE_PACING") != nullptr;
                if (trace && next_need % 240 == 0) {
                    const auto at = [&](int p) { return sorted[std::min(sorted.size() - 1, sorted.size() * p / 100)] * 1000; };
                    size_t zero = 0;
                    for (double v : sorted) zero += v == 0;
                    std::fprintf(stderr, "pacing: need 50%% %.2f 90%% %.2f 98%% %.2f 99%% %.2f max %.2f ms; %zu/%zu ready in time\n",
                                 at(50), at(90), at(98), at(99), sorted.back() * 1000, zero, sorted.size());
                }
            }
        }
        if (f.time == 0) f.time = now_seconds(); // queued while presenting every refresh: now
        // A newer image complete and due already replaces this one, as a mailbox would on the screen. Shown, it
        // would put every later image back too where the display takes no more images than the title makes (a
        // FIFO swapchain, such as gamescope's under its frame limiter, at 60 per second): the delay from a
        // button to the screen would grow with each one and never shrink. (One copied early holds a swapchain
        // image: shown; early copies stop while the thread is behind.)
        if (f.swap_index == UINT32_MAX) {
            uint64_t done = 0;
            VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
            const double now = now_seconds();
            std::lock_guard lock(present_mutex_);
            if (std::any_of(present_queue_.begin(), present_queue_.end(), [&](const QueuedFrame& g) {
                    return g.time <= now && done >= g.ready;
                })) {
                if (early_copy_) late_copies_.fetch_sub(1);
                present_free_[f.image] = 1;
                ++passed_over_;
                present_cv_.notify_all();
                continue;
            }
        }
        const double wait = f.time - now_seconds();
        if (wait > 0) std::this_thread::sleep_for(std::chrono::duration<double>(std::min(wait, 0.1)));
        // The compositor holding the title's images back (gamescope under Steam's frame limiter shows a FIFO
        // swapchain's images one by one, and takes fewer than the title's 59.94 a second once one waits): early
        // copies stop, and an image is left out (one copied early is shown), so that the screen catches up
        // instead of every later image waiting longer. (Behind at two images in a row: some compositors tell
        // of two presents at once.)
        if (present_waits_) {
            const bool behind = compositor_backlog(now_seconds());
            behind_checks_ = behind ? behind_checks_ + 1 : 0;
            compositor_behind_.store(behind);
            if (behind_checks_ >= 2 && f.swap_index == UINT32_MAX) {
                if (early_copy_) late_copies_.fetch_sub(1);
                std::lock_guard lock(present_mutex_);
                present_free_[f.image] = 1;
                ++dropped_behind_;
                present_cv_.notify_all();
                continue;
            }
        }
        const uint64_t id = present_waits_ ? ++present_id_ : 0;
        const uint64_t generation = swapchain_generation_;
        bool shown;
        if (f.swap_index != UINT32_MAX) early_held_.fetch_sub(1); // shown, or its swapchain gone
        if (f.swap_index != UINT32_MAX && present_early_copy(f, id)) {
            shown = true;
            ++shown_early_;
        } else {
            shown = present_image(f.image, f.ready, id);
            ++shown_late_;
            if (early_copy_ && f.swap_index == UINT32_MAX) late_copies_.fetch_sub(1);
        }
        if (id != 0 && shown && generation == swapchain_generation_) {
            pending_presents_.push_back(PendingPresent{id, generation, now_seconds()});
        }
        if (screen_trace_ && id != 0 && shown) {
            std::lock_guard lock(trace_mutex_);
            traced_.push_back(ScreenTrace{id, swapchain_generation_, f.time});
            trace_cv_.notify_all();
        }
        note_presentation(f.time, now_seconds());
        {
            std::lock_guard lock(present_mutex_);
            present_free_[f.image] = 1;
            present_cv_.notify_all();
        }
    }
}

// Presenting every refresh. FIFO presentation shows one image per refresh
// and drops none; the thread keeps a few presents ahead of the screen and,
// each time the oldest reaches it (a present wait), queues the next: the
// newest complete image due at the refresh it will show at, else the one
// already showing again. Every refreshes_per_frame_-th refresh is a title
// vblank; a frame's images are due a lead after the vblank its frame
// started from, the lead being what frames have needed (all but the
// slowest 1% over the last ten seconds, more at once when frames keep
// coming late). Refreshes are counted one per present, and by time from
// the last present the thread waited for (a refresh the screen showed
// twice because a present came late); the time between such presents also
// checks the display's rate. It returns when the mode should be chosen
// again.
void Renderer::present_every_refresh(float reported_hz, uint32_t shown) {
    const int64_t per_frame = refreshes_per_frame_.load();
    const double period = refresh_period_;
    // Presents kept ahead: enough for about 8 ms, what KWin needs between a
    // commit and the refresh that shows it plus how late it tells (3 at
    // 240 Hz, 2 at 120 Hz).
    static const char* queue_override = std::getenv("TTT2_PRESENT_QUEUE");
    const size_t queued = queue_override ? static_cast<size_t>(std::clamp(std::atoi(queue_override), 1, 4))
                                         : static_cast<size_t>(std::clamp(1 + std::ceil(0.008 / period), 2.0, 4.0));
    const uint64_t stall_ns = static_cast<uint64_t>(std::max(0.025, (queued + 1) * period) * 1e9);
    refresh_lead_.store(static_cast<int32_t>(per_frame + queued - 1));
    {
        // Images queued in the other mode: due at once.
        std::lock_guard lock(present_mutex_);
        for (QueuedFrame& f : present_queue_) {
            f.due = INT64_MIN;
            f.first = false;
        }
    }
    std::deque<uint64_t> in_flight; // presents not yet seen on screen
    uint64_t generation = swapchain_generation_;
    int64_t& refresh = refresh_count_;
    int64_t& last_tick = last_tick_;
    int64_t anchor_refresh = 0;
    double anchor_time = 0; // the last present waited for: its refresh and when it was seen (0: none)
    double last_waited = 0;  // when the last present waited for was seen
    uint32_t since_waited = 0;
    bool behind = false;     // the last present waited for came a refresh late: so far unconfirmed
    bool unanchored = true;  // no count by time since the last title vblank
    std::vector<double> periods; // one refresh, between presents waited for one after the other
    uint32_t faster_windows = 0; // windows in a row measuring a faster display than reported
    uint32_t showing = UINT32_MAX; // the image presented last
    uint64_t showing_ready = 0;
    int64_t showing_from = 0;
    // Statistics, every ten seconds.
    uint32_t refreshes = 0, images = 0, late = 0, missed = 0, dropped = 0, stalls = 0;
    uint32_t lengths[4] = {};
    double window = now_seconds();
    std::vector<int32_t> needs;      // refreshes from a frame's vblank until its first image was complete
    std::deque<int64_t> late_frames; // when frames needed more than the lead
    static const bool trace = std::getenv("TTT2_TRACE_PACING") != nullptr;
    // Shows the newest complete image at once (presents failing or not
    // reaching the screen), so the queue keeps draining. Under present_mutex_.
    const auto drain = [&] {
        uint64_t done = 0;
        VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
        bool first = true;
        while (!present_queue_.empty() && done >= present_queue_.front().ready) {
            if (showing != UINT32_MAX) {
                present_free_[showing] = 1;
                if (first) {
                    ++lengths[std::clamp<int64_t>(refresh + 1 - showing_from, 1, 4) - 1];
                    ++images;
                } else {
                    ++dropped;
                }
            }
            first = false;
            showing = present_queue_.front().image;
            showing_ready = present_queue_.front().ready;
            showing_from = refresh + 1;
            present_queue_.pop_front();
        }
        present_cv_.notify_all();
    };
    while (host::window_refresh_rate() == reported_hz && frames_per_frame_ == shown) {
        {
            std::unique_lock lock(present_mutex_);
            // The GPU thread replaces the images: let go of all of them.
            const auto release = [&] {
                if (showing != UINT32_MAX) present_free_[showing] = 1;
                for (const QueuedFrame& f : present_queue_) present_free_[f.image] = 1;
                present_queue_.clear();
                showing = UINT32_MAX;
                present_cv_.notify_all();
            };
            if (present_release_) release();
            // The first image (it sets the swapchain's format and size).
            if (showing == UINT32_MAX) {
                for (;;) {
                    present_cv_.wait(lock, [&] { return !present_queue_.empty(); });
                    if (!present_release_) break;
                    release();
                }
                const QueuedFrame f = present_queue_.front();
                present_queue_.pop_front();
                showing = f.image;
                showing_ready = f.ready;
                showing_from = refresh + 1;
            }
        }
        if (generation != swapchain_generation_) { // presents to an old swapchain are gone
            generation = swapchain_generation_;
            in_flight.clear();
            anchor_time = 0;
            unanchored = true;
        }
        if (in_flight.size() >= queued) {
            VkPresentWait2InfoKHR wi{VK_STRUCTURE_TYPE_PRESENT_WAIT_2_INFO_KHR};
            wi.presentId = in_flight.front();
            wi.timeout = 0;
            VkResult r = ctx_.wait_for_present(ctx_.device, swapchain_, &wi);
            const bool waited = r == VK_TIMEOUT; // else it was on screen already
            if (waited) {
                wi.timeout = stall_ns;
                r = ctx_.wait_for_present(ctx_.device, swapchain_, &wi);
            }
            if (r == VK_TIMEOUT) {
                // Not reaching the screen (a hidden window): the title's own
                // timer takes over its vblanks; show the newest image.
                // (The count by time goes on from the last present seen:
                // the blanks the timer gives meanwhile count against it.)
                ++stalls;
                std::lock_guard lock(present_mutex_);
                drain();
                continue;
            }
            in_flight.pop_front();
            if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_SURFACE_LOST_KHR) {
                in_flight.clear();
                anchor_time = 0;
                unanchored = true;
            } else if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
                check_failed("vkWaitForPresent2KHR", r, __FILE__, __LINE__);
            } else {
                const double t = now_seconds();
                int64_t shown = refresh + 1; // FIFO: one refresh per present
                ++since_waited;
                bool reanchor = waited;
                if (anchor_time != 0) {
                    const double elapsed = (t - anchor_time) / period;
                    if (waited) {
                        // Refreshes the screen showed an image again (a present
                        // too late for its refresh) are in the time; a single
                        // late wake-up is too, so it counts once the next
                        // present shows it as well (measured from the same
                        // present: a repeat moves every later present).
                        const int64_t by_time = anchor_refresh + static_cast<int64_t>(std::floor(elapsed + 0.3));
                        if (by_time > shown && !behind) {
                            behind = true;
                            reanchor = false;
                        } else if (by_time > shown) {
                            missed += static_cast<uint32_t>(by_time - shown);
                            shown = by_time;
                            behind = false;
                        } else {
                            behind = false;
                            // One refresh apart, waited for one after the other
                            // with presents queued behind: the display's period.
                            if (since_waited == 1 && last_waited != 0 && t - last_waited < 1.5 * period) {
                                periods.push_back(t - last_waited);
                            }
                        }
                    } else {
                        // Already on screen: the thread fell behind and the
                        // screen may have shown an image again meanwhile; at
                        // least the refreshes since the anchor, less those the
                        // presents still queued may take.
                        const int64_t by_time = anchor_refresh + static_cast<int64_t>(std::floor(elapsed)) -
                                                static_cast<int64_t>(in_flight.size());
                        if (by_time > shown) {
                            missed += static_cast<uint32_t>(by_time - shown);
                            shown = by_time;
                        }
                    }
                }
                if (anchor_time == 0) behind = false; // nothing to confirm it against
                if (reanchor) {
                    // A part of a refresh left over (a display slower than
                    // reported by other than a whole factor) carries over;
                    // small ones (drift, jitter) do not.
                    const double carried = anchor_time + static_cast<double>(shown - anchor_refresh) * period;
                    anchor_time = anchor_time != 0 && t - carried > 0.15 * period ? carried : t;
                    anchor_refresh = shown;
                }
                if (waited) {
                    last_waited = t;
                    since_waited = 0;
                }
                refreshes += static_cast<uint32_t>(shown - refresh);
                refresh = shown;
            }
        }
        // The title's vblanks, at every per_frame-th refresh (each one
        // passed, up to a few after a stall).
        if (const int64_t tick = refresh / per_frame * per_frame; tick > last_tick) {
            // (Rounded up: an old tick from another rate need not be a multiple.)
            const int64_t passed =
                last_tick < 0 ? 1 : std::clamp<int64_t>((tick - last_tick + per_frame - 1) / per_frame, 1, 4);
            last_tick = tick;
            if (anchor_time != 0) tick_time_.store(now_seconds());
            tick_refresh_.store(tick);
            // Counted without time since the last vblank (after a stall, a
            // new swapchain, a mode change): blanks the title's timer gave
            // meanwhile are not in `passed`.
            if (unanchored) gpu::forget_timer_vsyncs();
            unanchored = anchor_time == 0;
            gpu::host_vsync(static_cast<uint32_t>(passed));
        }
        // The refresh the next present shows at, and its image.
        const int64_t at = refresh + static_cast<int64_t>(in_flight.size()) + 1;
        {
            uint64_t done = 0;
            VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
            std::lock_guard lock(present_mutex_);
            int32_t chosen = -1;
            for (size_t i = 0; i < present_queue_.size(); ++i) {
                QueuedFrame& f = present_queue_[i];
                if (!f.seen_ready && done >= f.ready) {
                    f.seen_ready = true;
                    if (f.first) {
                        const int32_t need = static_cast<int32_t>(std::max<int64_t>(0, at - f.tick - f.offset));
                        // Stalls (loading) over two frames are not measures.
                        if (need <= 3 * per_frame + static_cast<int32_t>(queued)) {
                            needs.push_back(need);
                            // Late more than once in the last second: more lead
                            // now (a single late frame, such as one compiling a
                            // shader, is not worth the latency).
                            if (need > refresh_lead_.load()) {
                                late_frames.push_back(at);
                                while (!late_frames.empty() && late_frames.front() < at - 60 * per_frame) {
                                    late_frames.pop_front();
                                }
                                if (late_frames.size() >= 2) {
                                    refresh_lead_.store(need);
                                    late_frames.clear();
                                }
                            }
                        }
                    }
                }
                if (f.due <= at && !f.seen_ready && !f.counted_late) {
                    f.counted_late = true;
                    ++late;
                }
                if (f.due <= at && f.seen_ready) chosen = static_cast<int32_t>(i);
            }
            if (chosen >= 0) {
                for (int32_t i = 0; i < chosen; ++i) {
                    present_free_[present_queue_[i].image] = 1;
                    ++dropped;
                }
                if (showing != UINT32_MAX) {
                    present_free_[showing] = 1;
                    ++lengths[std::clamp<int64_t>(at - showing_from, 1, 4) - 1];
                    ++images;
                }
                showing = present_queue_[chosen].image;
                showing_ready = present_queue_[chosen].ready;
                showing_from = at;
                present_queue_.erase(present_queue_.begin(), present_queue_.begin() + chosen + 1);
                present_cv_.notify_all();
            }
        }
        if (present_image(showing, showing_ready, present_id_ + 1)) {
            in_flight.push_back(++present_id_);
        } else {
            // Not presented (a new swapchain, a minimised window): keep the
            // queue moving.
            in_flight.clear();
            anchor_time = 0;
            unanchored = true;
            {
                std::lock_guard lock(present_mutex_);
                drain();
            }
            std::this_thread::sleep_for(std::chrono::duration<double>(period));
        }

        // The display's own rate, from presents waited for one after the
        // other: faster than reported (a plausible rate, two windows in a
        // row) chooses the mode again, else the title's vblanks would come
        // too fast. (A slower display, or a compositor skipping refreshes,
        // is counted by time.)
        if (periods.size() >= 240) {
            std::nth_element(periods.begin(), periods.begin() + periods.size() / 2, periods.end());
            const double measured = periods[periods.size() / 2];
            periods.clear();
            faster_windows = measured > 1.0 / 500 && measured < 0.98 * period ? faster_windows + 1 : 0;
            if (faster_windows >= 2) {
                measured_hz_ = 1.0 / measured;
                std::fprintf(stderr, "ttt2: GPU: the display refreshes at %.2f Hz, not %.2f\n", measured_hz_, 1.0 / period);
                break;
            }
        }

        const double now = now_seconds();
        if (now - window >= 10.0) {
            // The lead: what the last ten seconds' frames needed, all but
            // the slowest 1%.
            std::sort(needs.begin(), needs.end());
            if (needs.size() >= 100) refresh_lead_.store(std::max(needs[needs.size() * 99 / 100], 1));
            const uint32_t stolen = stolen_images_.exchange(0, std::memory_order_relaxed);
            const uint32_t shown = std::max(1u, lengths[0] + lengths[1] + lengths[2] + lengths[3]);
            std::fprintf(stderr,
                         "ttt2: present: %.1f refreshes/s, %.1f images/s shown for 1/2/3/4+ refreshes: "
                         "%.1f/%.1f/%.1f/%.1f%%; %u late, %u missed refreshes, %u dropped%s; lead %d refreshes (%.1f ms)\n",
                         refreshes / (now - window), images / (now - window), 100.0 * lengths[0] / shown,
                         100.0 * lengths[1] / shown, 100.0 * lengths[2] / shown, 100.0 * lengths[3] / shown, late, missed,
                         dropped + stolen, stalls ? ", stalled" : "", refresh_lead_.load(),
                         refresh_lead_.load() * period * 1000.0);
            if (trace && !needs.empty()) {
                const auto at_pct = [&](size_t p) { return needs[std::min(needs.size() - 1, needs.size() * p / 100)]; };
                std::fprintf(stderr, "pacing: need 50%% %d, 90%% %d, 99%% %d, max %d refreshes\n", at_pct(50), at_pct(90),
                             at_pct(99), needs.back());
            }
            needs.clear();
            refreshes = images = late = missed = dropped = stalls = 0;
            std::fill(std::begin(lengths), std::end(lengths), 0u);
            window = now;
        }
    }
    // Leaving the mode: the image showing goes back; queued ones stay.
    std::lock_guard lock(present_mutex_);
    if (showing != UINT32_MAX) present_free_[showing] = 1;
    present_cv_.notify_all();
}

// The swapchain, made anew: as the last one was asked for, and where that is
// refused with plainer choices (swapchain_asks.h). On Android the game goes on
// without a picture when none is made: until the app is back when its surface
// is gone, else for good, which the app tells the player (GameActivity reads
// "ttt2: GPU: no swapchain " in the log: only written then).
void Renderer::create_swapchain(VkFormat image_format, const char* why) {
    const uint32_t before = swapchain_step_;
    const SwapchainAnswer answer = ask_swapchain(swapchain_step_, [&](uint32_t step, bool old_spent) {
        return try_swapchain(image_format, why, step, old_spent);
    });
    if (answer.result == VK_SUCCESS) {
        if (swapchain_step_ != before) std::fprintf(stderr, "ttt2: GPU: later swapchains are asked for like this one\n");
        return;
    }
#if defined(__ANDROID__)
    if (answer.gone) {
        lose_surface("no longer there");
        return;
    }
    std::fprintf(stderr, "ttt2: GPU: no swapchain could be made, each way refused (VkResult %d): the game shows no picture\n",
                 static_cast<int>(answer.result));
    lose_surface("no swapchain for it");
#else
    check_failed("vkCreateSwapchainKHR", answer.result, __FILE__, __LINE__);
#endif
}

// Asks once for a swapchain, at `step` of swapchain_asks.h; `old_spent`: the
// one there is may not be named as the one it replaces any more.
SwapchainAnswer Renderer::try_swapchain(VkFormat image_format, const char* why, uint32_t step, bool old_spent) {
    SwapchainAnswer answer;
    VkSurfaceCapabilitiesKHR caps;
#if defined(__ANDROID__)
    // (The surface may be gone already: the app is going to the background.)
    if (const VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.physical, surface_, &caps); r != VK_SUCCESS) {
        answer.result = r;
        answer.gone = true;
        return answer;
    }
#else
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.physical, surface_, &caps));
#endif
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.physical, surface_, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.physical, surface_, &count, formats.data());
    uint32_t mode_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(ctx_.physical, surface_, &mode_count, nullptr);
    std::vector<VkPresentModeKHR> modes(mode_count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(ctx_.physical, surface_, &mode_count, modes.data());
    // Presenting every refresh: FIFO, one image per refresh. Else frames are
    // presented at chosen times: show each at the next refresh.
    SwapchainAsk& whole = answer.whole;
    swapchain_every_refresh_ = every_refresh_.load();
    if (!swapchain_every_refresh_) {
        for (VkPresentModeKHR m : modes) {
            if (m == VK_PRESENT_MODE_MAILBOX_KHR) whole.mode = m;
        }
        if (whole.mode == VK_PRESENT_MODE_FIFO_KHR) {
            for (VkPresentModeKHR m : modes) {
                if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) whole.mode = m;
            }
        }
    }
    // Every refresh: two queued, one on screen, one being written.
    // Copied early: images wait copied for their time too (two frames'
    // worth at 120 fps, besides the compositor's).
    whole.images = early_copy_ ? 8u : swapchain_every_refresh_ ? 5u : 3u;
    whole.storage = compute_present_;
    answer.fewest = caps.minImageCount;
#if defined(__ANDROID__)
    // A phone held across while its screen's own way is upright: the surface
    // has the window's size and asks for the image turned (currentTransform).
    // Left to the system, SurfaceFlinger turns it with the GPU at every frame
    // (client composition: the display hardware does not turn it), on the GPU
    // the game itself needs: on a Snapdragon 732G that composition missed
    // refreshes and the screen showed ~35 of the game's ~41 frames a second.
    // So the image is turned here (pre-rotation: the swapchain in the screen's
    // own way, preTransform = currentTransform), by the turning shader, which
    // writes the swapchain image as storage; the display hardware then shows
    // the layer as it is. Where storage writes are not offered, or refused
    // (swapchain_asks.h), or with TTT2_SYSTEM_TURNS=1, the system turns it as
    // before.
    const VkSurfaceTransformFlagBitsKHR turn_to = caps.currentTransform;
    const bool turn_wanted = (turn_to == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ||
                              turn_to == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ||
                              turn_to == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) &&
                             (caps.supportedTransforms & turn_to) && (caps.supportedUsageFlags & VK_IMAGE_USAGE_STORAGE_BIT) &&
                             ctx_.storage_without_format && !std::getenv("TTT2_SYSTEM_TURNS");
    whole.storage = compute_present_ || turn_wanted;
#endif
    const SwapchainAsk ask = plainer_ask(whole, step, answer.fewest);
    const VkPresentModeKHR mode = ask.mode;
    if (compute_present_ && !ask.storage) present_from_rendering_queue();
    // The TV image holds display-ready values: present them unconverted
    // (a UNORM swapchain written by a shader, or for the blit one of the
    // image's own kind).
    const bool srgb = !ask.storage && (image_format == VK_FORMAT_R8G8B8A8_SRGB || image_format == VK_FORMAT_B8G8R8A8_SRGB);
    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto& f : formats) {
        const bool f_srgb = f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB;
        const bool f_unorm = f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM;
        const bool storage = !ask.storage || (ctx_.format_features(f.format) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT);
        if (((srgb && f_srgb) || (!srgb && f_unorm)) && storage) {
            chosen = f;
            break;
        }
    }
#if defined(__ANDROID__)
    turn_ = turn_wanted && ask.storage && (ctx_.format_features(chosen.format) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)
                ? turn_to
                : VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    if (turn_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) make_turn_pipeline();
#endif
    uint32_t width, height;
    host::drawable_size(width, height);
    if (caps.currentExtent.width != UINT32_MAX) {
        width = caps.currentExtent.width;
        height = caps.currentExtent.height;
    }
#if defined(__ANDROID__)
    // (The window's size: a later one that differs makes a new swapchain.)
    swapchain_window_ = {width, height};
    // No larger than the picture: the display hardware scales the image to
    // the window (Android's surfaces take any size), which costs the GPU
    // nothing, where our copy to the window's size cost it ~3 ms a frame on
    // a Snapdragon 732G (1200x540 -> 2400x1080). TTT2_FULL_SWAPCHAIN=1: the
    // window's size.
    if (height > picture_h_ && !std::getenv("TTT2_FULL_SWAPCHAIN")) {
        width = std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(double(width) * picture_h_ / height)));
        height = picture_h_;
    }
    // Turned a quarter: the image is the screen's way round.
    if (turn_ == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR || turn_ == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) std::swap(width, height);
#endif
    width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
    height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
#if defined(__ANDROID__)
    swapchain_logical_ = turn_ == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR || turn_ == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR
                             ? VkExtent2D{height, width}
                             : VkExtent2D{width, height};
#endif

    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    if (present_waits_) {
        sci.flags = VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR | VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR;
    }
    sci.surface = surface_;
    sci.minImageCount = std::max(caps.minImageCount, ask.images);
    if (caps.maxImageCount) sci.minImageCount = std::min(sci.minImageCount, caps.maxImageCount);
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = {width, height};
    sci.imageArrayLayers = 1;
    sci.imageUsage = compute_present_ ? VK_IMAGE_USAGE_STORAGE_BIT
                                      : VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
#if defined(__ANDROID__)
    if (turn_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) sci.imageUsage |= VK_IMAGE_USAGE_STORAGE_BIT;
    // Not turned here (see above): the system turns it (the image as the
    // window is: identity); Android then calls each present suboptimal, which
    // needs no new swapchain (system_turns_).
    sci.preTransform = turn_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ? turn_
                       : (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                                                                                            : caps.currentTransform;
    system_turns_ = sci.preTransform != caps.currentTransform;
    static VkSurfaceTransformFlagBitsKHR logged_transform{}, logged_turn{};
    if (caps.currentTransform != logged_transform || turn_ != logged_turn) {
        std::fprintf(stderr, "ttt2: GPU: the surface is %ux%u, turned 0x%X (0x%X possible): %s\n", caps.currentExtent.width,
                     caps.currentExtent.height, caps.currentTransform, caps.supportedTransforms,
                     turn_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ? "the image is turned for it (pre-rotation)"
                     : system_turns_                                ? "the system turns the image"
                                                                    : "as the window is");
        logged_transform = caps.currentTransform;
        logged_turn = turn_;
    }
#else
    sci.preTransform = caps.currentTransform;
#endif
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = mode;
    sci.clipped = VK_TRUE;
    sci.oldSwapchain = old_spent ? VK_NULL_HANDLE : swapchain_;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    // (Refused on a driver that takes them all, for tests: TTT2_GPU_FORCE, context.h.)
    const bool refused = forced("noswap") || (forced("swapstorage") && (sci.imageUsage & VK_IMAGE_USAGE_STORAGE_BIT)) ||
                         (forced("swapimages") && sci.minImageCount > std::max(caps.minImageCount, 3u)) ||
                         (forced("swapmode") && mode != VK_PRESENT_MODE_FIFO_KHR);
    answer.result = refused ? VK_ERROR_SURFACE_LOST_KHR : vkCreateSwapchainKHR(ctx_.device, &sci, nullptr, &swapchain);
    const char* const mode_name = mode == VK_PRESENT_MODE_MAILBOX_KHR     ? "mailbox"
                                  : mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate"
                                                                          : "FIFO";
    if (answer.result != VK_SUCCESS) {
        answer.old_spent = !refused;
#if defined(__ANDROID__)
        answer.gone = host::window_surface() != surface_made_ ||
                      vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.physical, surface_, &caps) != VK_SUCCESS;
#endif
        // (Not the words of the line below, by which the Android app knows that there is a picture.)
        std::fprintf(stderr, "ttt2: GPU: refused (VkResult %d%s%s): a swapchain %ux%u, %s, %u images, format %d, usage 0x%X%s, "
                             "turned 0x%X (%s)\n",
                     static_cast<int>(answer.result), refused ? ", TTT2_GPU_FORCE" : "",
                     answer.gone ? ", the window's surface is gone" : "", width, height, mode_name, sci.minImageCount,
                     static_cast<int>(sci.imageFormat), sci.imageUsage,
                     sci.imageUsage & VK_IMAGE_USAGE_STORAGE_BIT ? " (written by a shader)" : "", sci.preTransform, why);
        return answer;
    }
    if (swapchain_) {
        if (compute_present_) {
            vkQueueWaitIdle(present_queue_handle_);
        } else {
            std::lock_guard lock(queue_mutex_);
            vkQueueWaitIdle(present_queue_handle_);
        }
        for (VkImageView v : swapchain_views_) vkDestroyImageView(ctx_.device, v, nullptr);
        swapchain_views_.clear();
        vkDestroySwapchainKHR(ctx_.device, swapchain_, nullptr);
        // An early copy never presented left its semaphore signalled: a new
        // one (its signal is done now; nothing waits on it).
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (size_t k = 0; k < rendered_signalled_.size(); ++k) {
            if (!rendered_signalled_[k]) continue;
            vkDestroySemaphore(ctx_.device, rendered_[k], nullptr);
            VK_CHECK(vkCreateSemaphore(ctx_.device, &semaphore, nullptr, &rendered_[k]));
            rendered_signalled_[k] = 0;
        }
    }
    swapchain_stale_ = false;
    swapchain_ = swapchain;
    ++swapchain_generation_;
    swapchain_format_ = chosen.format;
    swapchain_extent_ = sci.imageExtent;
    vkGetSwapchainImagesKHR(ctx_.device, swapchain_, &count, nullptr);
    // Logged when its size, mode or image count differs from the last line's;
    // one just like it at most once a second (a driver that calls every
    // present suboptimal re-creates it each time), the ones left out counted.
    static double logged = -1;
    static uint32_t unlogged = 0;
    static uint32_t logged_width = 0, logged_height = 0, logged_count = 0;
    static VkPresentModeKHR logged_mode = VK_PRESENT_MODE_FIFO_KHR;
    const bool repeat = logged >= 0 && width == logged_width && height == logged_height && mode == logged_mode &&
                        count == logged_count;
    if (const double now = now_seconds(); !repeat || now - logged >= 1.0) {
        std::fprintf(stderr, "ttt2: GPU: swapchain %ux%u, %s, %u images, format %d, usage 0x%X (%s", width, height, mode_name,
                     count, static_cast<int>(sci.imageFormat), sci.imageUsage, why);
        if (unlogged) std::fprintf(stderr, "; %u more like the last line", unlogged);
        std::fprintf(stderr, ")\n");
        logged = now;
        unlogged = 0;
        logged_width = width;
        logged_height = height;
        logged_mode = mode;
        logged_count = count;
    } else {
        ++unlogged;
    }
    swapchain_images_.resize(count);
    vkGetSwapchainImagesKHR(ctx_.device, swapchain_, &count, swapchain_images_.data());
#if defined(__ANDROID__)
    if (compute_present_ || turn_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
#else
    if (compute_present_) {
#endif
        for (VkImage image : swapchain_images_) {
            VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vci.image = image;
            vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vci.format = chosen.format;
            vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageView view;
            VK_CHECK(vkCreateImageView(ctx_.device, &vci, nullptr, &view));
            swapchain_views_.push_back(view);
        }
    }
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (acquired_ == VK_NULL_HANDLE) VK_CHECK(vkCreateSemaphore(ctx_.device, &semaphore, nullptr, &acquired_));
    while (rendered_.size() < count) {
        VkSemaphore s;
        VK_CHECK(vkCreateSemaphore(ctx_.device, &semaphore, nullptr, &s));
        rendered_.push_back(s);
    }
    return answer;
}

void Renderer::record_present_blit(VkCommandBuffer cb, const Image& src, uint32_t index) {
#if defined(__ANDROID__)
    if (turn_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        record_present_turned(cb, src, index, cb == present_cmd_ ? &present_descriptors_ : nullptr);
        return;
    }
#endif
    const VkImage image = swapchain_images_[index];
    const auto transition = [&](VkImageLayout from, VkImageLayout to) {
        VkImageMemoryBarrier2 ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        ib.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        ib.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        ib.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        ib.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        ib.oldLayout = from;
        ib.newLayout = to;
        ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        ib.image = image;
        ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        di.imageMemoryBarrierCount = 1;
        di.pImageMemoryBarriers = &ib;
        vkCmdPipelineBarrier2(cb, &di);
    };
    // The presentation image's writes (earlier in the queue: in the same
    // queue, sent right before, an early copy has no semaphore for them).
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    mb.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cb, &di);
    // Letterboxed to the TV image's aspect ratio, as in present_image.
    const int32_t extent_w = static_cast<int32_t>(swapchain_extent_.width);
    const int32_t extent_h = static_cast<int32_t>(swapchain_extent_.height);
    bool one_to_one = false;
    const host::touch::Rect shown = shown_picture(extent_w, extent_h, src, &one_to_one);
    const int32_t x = shown.x, y = shown.y, w = shown.w, h = shown.h;
    transition(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue black{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
    transition(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {static_cast<int32_t>(src.width), static_cast<int32_t>(src.height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[0] = {x, y, 0};
    blit.dstOffsets[1] = {x + w, y + h, 1};
    if (one_to_one) {
        // A blit's offsets must lie inside both images: the part of the
        // image the window shows, to the same size (nothing filtered).
        const int32_t copy_w = std::min(w, extent_w), copy_h = std::min(h, extent_h);
        blit.srcOffsets[0] = {std::max(0, -x), std::max(0, -y), 0};
        blit.srcOffsets[1] = {blit.srcOffsets[0].x + copy_w, blit.srcOffsets[0].y + copy_h, 1};
        blit.dstOffsets[0] = {std::max(0, x), std::max(0, y), 0};
        blit.dstOffsets[1] = {blit.dstOffsets[0].x + copy_w, blit.dstOffsets[0].y + copy_h, 1};
    }
    vkCmdBlitImage(cb, src.image, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   one_to_one ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    transition(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

bool Renderer::present_image(uint32_t i, uint64_t ready, uint64_t present_id) {
    if (ctx_.offscreen) return true; // (finished: present_timed waited for it)
    std::unique_lock swap(swap_mutex_);
#if defined(__ANDROID__)
    if (!android_surface()) return false; // (the app in the background)
#endif
    const Image& src = present_images_[i];
    uint32_t width, height;
    host::drawable_size(width, height);
    if (width == 0 || height == 0) return false; // minimised
    const bool srgb_image = src.format == VK_FORMAT_R8G8B8A8_SRGB || src.format == VK_FORMAT_B8G8R8A8_SRGB;
    const bool srgb_chain = swapchain_format_ == VK_FORMAT_B8G8R8A8_SRGB || swapchain_format_ == VK_FORMAT_R8G8B8A8_SRGB;
    char why[80] = "";
    if (swapchain_ == VK_NULL_HANDLE) {
        std::snprintf(why, sizeof why, "the first");
#if defined(__ANDROID__)
    } else if (width != swapchain_window_.width || height != swapchain_window_.height) {
#else
    } else if (width != swapchain_extent_.width || height != swapchain_extent_.height) {
#endif
        std::snprintf(why, sizeof why, "window %ux%u, swapchain %ux%u", width, height, swapchain_extent_.width,
                      swapchain_extent_.height);
    } else if (!compute_present_ && srgb_image != srgb_chain) {
        std::snprintf(why, sizeof why, "the image's format");
    } else if (swapchain_stale_) {
        std::snprintf(why, sizeof why, "an image copied early left unshown");
    } else if (swapchain_every_refresh_ != every_refresh_.load()) {
        std::snprintf(why, sizeof why, "presenting %s", every_refresh_.load() ? "every refresh" : "at times");
    }
    if (why[0] != '\0') create_swapchain(src.format, why);
#if defined(__ANDROID__)
    if (swapchain_ == VK_NULL_HANDLE) return false; // (none could be made: the surface is gone)
#endif
    uint32_t index = 0;
    // Images copied early behind this one hold swapchain images until it is
    // shown: when the compositor gives none back soon, this image is left
    // out (one refresh) rather than all of them held up.
    const bool behind = early_held_.load() != 0;
    VkResult r = vkAcquireNextImageKHR(ctx_.device, swapchain_, behind ? 4'000'000 : 100'000'000, acquired_,
                                       VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        create_swapchain(src.format, "out of date when acquired");
        return false;
    }
    if (r == VK_TIMEOUT || r == VK_NOT_READY) {
        ++dropped_late_;
        return false;
    }
#if defined(__ANDROID__)
    if (r == VK_ERROR_SURFACE_LOST_KHR) {
        lose_surface("lost when acquiring");
        return false;
    }
#endif
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) check_failed("vkAcquireNextImageKHR", r, __FILE__, __LINE__);
    VkImage image = swapchain_images_[index];
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(present_cmd_, &bi));
    const auto transition = [&](VkImageLayout from, VkImageLayout to) {
        VkImageMemoryBarrier2 ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        ib.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        ib.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        ib.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        ib.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        ib.oldLayout = from;
        ib.newLayout = to;
        ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        ib.image = image;
        ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        di.imageMemoryBarrierCount = 1;
        di.pImageMemoryBarriers = &ib;
        vkCmdPipelineBarrier2(present_cmd_, &di);
    };
    // Letterboxed to the TV image's aspect ratio (host/touch_screen.h: 1:1
    // within 2 pixels of the image). The window's mouse finds the picture
    // where it was shown last (host::note_picture).
#if defined(__ANDROID__)
    const int32_t extent_w = static_cast<int32_t>(swapchain_logical_.width); // (the window's way round)
    const int32_t extent_h = static_cast<int32_t>(swapchain_logical_.height);
#else
    const int32_t extent_w = static_cast<int32_t>(swapchain_extent_.width);
    const int32_t extent_h = static_cast<int32_t>(swapchain_extent_.height);
#endif
    bool one_to_one = false;
    const host::touch::Rect shown = shown_picture(extent_w, extent_h, src, &one_to_one);
    const int32_t x = shown.x, y = shown.y, w = shown.w, h = shown.h; // x, y -1 to 1 when 1:1
#if defined(__ANDROID__)
    if (compute_present_ && turn_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        record_present_turned(present_cmd_, src, index, &present_descriptors_);
    } else
#endif
    if (compute_present_) {
        transition(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        vkCmdBindPipeline(present_cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, scale_pipeline_);
        VkDescriptorImageInfo source{scale_sampler_, src.view, VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorImageInfo target{VK_NULL_HANDLE, swapchain_views_[index], VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet writes[2]{};
        writes[0].sType = writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &source;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].pImageInfo = &target;
        bind_descriptors(present_cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, scale_layout_, 2, writes, &present_descriptors_);
        // Texel centres: 1:1 is an exact copy, whatever the offset.
        const int32_t rect[6] = {x, y, w, h, extent_w, extent_h};
        vkCmdPushConstants(present_cmd_, scale_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof rect, rect);
        vkCmdDispatch(present_cmd_, (swapchain_extent_.width + 15) / 16, (swapchain_extent_.height + 15) / 16, 1);
        transition(VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    } else {
        record_present_blit(present_cmd_, src, index);
    }
    VK_CHECK(vkEndCommandBuffer(present_cmd_));

    // After the swapchain image is free and the frame's copy has finished.
    const VkPipelineStageFlags wait_stages[2] = {VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
    const VkSemaphore waits[2] = {acquired_, timeline_};
    const uint64_t wait_values[2] = {0, ready};
    VkTimelineSemaphoreSubmitInfo ti{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    ti.waitSemaphoreValueCount = 2;
    ti.pWaitSemaphoreValues = wait_values;
#if defined(__ANDROID__)
    // A value for the binary semaphore signalled too (ignored, as the spec
    // allows leaving it out): the emulator's gfxstream host reads one for
    // each semaphore signalled, and the whole emulator ends without it.
    const uint64_t signal_value = 0;
    ti.signalSemaphoreValueCount = 1;
    ti.pSignalSemaphoreValues = &signal_value;
#endif
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.pNext = &ti;
    si.waitSemaphoreCount = 2;
    si.pWaitSemaphores = waits;
    si.pWaitDstStageMask = wait_stages;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &present_cmd_;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &rendered_[index];
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered_[index];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &index;
    VkPresentId2KHR id{VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR};
    if (present_id != 0) {
        id.swapchainCount = 1;
        id.pPresentIds = &present_id;
        pi.pNext = &id;
    }
    if (compute_present_) {
        VK_CHECK(vkQueueSubmit(present_queue_handle_, 1, &si, present_fence_));
        r = vkQueuePresentKHR(present_queue_handle_, &pi);
    } else {
        std::lock_guard lock(queue_mutex_);
        VK_CHECK(vkQueueSubmit(present_queue_handle_, 1, &si, present_fence_));
        r = vkQueuePresentKHR(present_queue_handle_, &pi);
    }
    // (The copy may wait behind work sent since: early copies go on
    // meanwhile. Only this thread makes the swapchain.)
    swap.unlock();
    VK_CHECK(vkWaitForFences(ctx_.device, 1, &present_fence_, VK_TRUE, UINT64_MAX));
    VK_CHECK(vkResetFences(ctx_.device, 1, &present_fence_));
    VK_CHECK(vkResetCommandPool(ctx_.device, present_pool_, 0));
    if (!ctx_.push_descriptors) reset_descriptor_pools(present_descriptors_);
#if defined(__ANDROID__)
    if (r == VK_SUBOPTIMAL_KHR && system_turns_) r = VK_SUCCESS; // (the system turns the image: create_swapchain)
#endif
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
        swap.lock();
        create_swapchain(src.format,
                         r == VK_SUBOPTIMAL_KHR ? "suboptimal when presented" : "out of date when presented");
        return r == VK_SUBOPTIMAL_KHR; // (presented; an id on the old swapchain is gone with it)
    }
#if defined(__ANDROID__)
    if (r == VK_ERROR_SURFACE_LOST_KHR) {
        swap.lock();
        lose_surface("lost when presented");
        return false;
    }
#endif
    if (r != VK_SUCCESS) check_failed("vkQueuePresentKHR", r, __FILE__, __LINE__);
    return true;
}

#if defined(__ANDROID__)
// The surface the window has now; false while there is none (the app in the
// background) or no swapchain could be made for it. When the app came back,
// its new surface, for which present_image makes the swapchain anew. The
// swapchain on the old one goes first: copies into its images may still be
// on their way (both queues waited for).
bool Renderer::android_surface() {
    const uint64_t now = host::window_surface();
    if (now == 0) return false;
    if (now == surface_made_) return !surface_lost_;
    if (swapchain_ != VK_NULL_HANDLE) {
        {
            std::lock_guard lock(queue_mutex_);
            vkQueueWaitIdle(ctx_.queue);
            vkQueueWaitIdle(present_queue_handle_);
        }
        for (VkImageView v : swapchain_views_) vkDestroyImageView(ctx_.device, v, nullptr);
        swapchain_views_.clear();
        vkDestroySwapchainKHR(ctx_.device, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
        ++swapchain_generation_; // (copies queued for its images are copied again)
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (size_t k = 0; k < rendered_signalled_.size(); ++k) {
            if (!rendered_signalled_[k]) continue;
            vkDestroySemaphore(ctx_.device, rendered_[k], nullptr);
            VK_CHECK(vkCreateSemaphore(ctx_.device, &semaphore, nullptr, &rendered_[k]));
            rendered_signalled_[k] = 0;
        }
    }
    vkDestroySurfaceKHR(ctx_.instance, surface_, nullptr);
    surface_ = host::create_vulkan_surface(ctx_.instance);
    surface_made_ = now;
    surface_lost_ = false;
    std::fprintf(stderr, "ttt2: GPU: the window's new surface (the app is back)\n");
    return true;
}

// No swapchain on this surface until the window has another.
void Renderer::lose_surface(const char* why) {
    if (!surface_lost_) std::fprintf(stderr, "ttt2: GPU: the window's surface is %s: nothing shown until it is back\n", why);
    surface_lost_ = true;
}
#endif

} // namespace cafe::gpu::vk
