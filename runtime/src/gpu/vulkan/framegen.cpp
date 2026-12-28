// Frame generation (TTT2_EXTRA_FRAMES=fsr): the frames shown between the
// frames the title renders made from the finished pictures by AMD's FSR 3
// frame generation (the built-in FidelityFX SDK 1.1.4, upscale_provider.h),
// in place of drawing the frame again (interpolate.cpp).
//
// It takes, of each title frame:
//  - the picture before its 2D layer (upscale.cpp's slot: the upscaler's
//    output, or GSR 1's; without an upscaler the composite, stretched by us as
//    the game does), the picture with it (the TV image at the swap): where the two
//    differ, the HUD is, and there this frame's pixel is taken as it is;
//  - the scene's depth and motion vectors (upscale_motion.cpp), the
//    fighters' own movement in them;
// keeps the last frame's, looks for what moved without vectors (its optical
// flow, over the pictures), and writes the pictures at 1/K .. (K-1)/K of the
// way. AMD's shaders know the halfway one only; ours take the place on the
// way (runtime/third_party/fidelityfx-sdk-1.1.4's README, "Our changes").
//
// A frame without a 3D scene, a slot or vectors has none: it is shown alone,
// as a frame whose extra frames are left out. After a cut, or such a frame,
// they are this frame's own picture. No frame is logged and no draw drawn
// again: the command processor's share is a few dispatches. The GPU's counts
// as extra frames' does (want_replays): too slow for them, they are left out,
// and when a try ten seconds later finds it too slow again (integrated
// graphics: about 14 ms a picture at 1920x1080), drawn ones take their place
// for a minute. Then it is tried again for half a second, and rests twice as
// long after each such try, up to 16 minutes: what kept the card busy (another
// program, shaders compiled, a heavy scene) may be over. Its context and
// images stay meanwhile, so that no try stops the game.
//
// Its images stay between the frames: no frame between is skipped without a
// reset (frame ids that do not follow each other are one).

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"
#include "gpu/vulkan/upscale_provider.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace cafe::gpu::vk {
namespace {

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

double now_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

struct Renderer::FrameGen {
    upscale::Api api;
    ffxContext context = nullptr;
    VkExtent2D render{}, output{};
    Image pictures[3]; // the generated ones
    uint64_t prepared = UINT64_MAX; // the title frame whose depth and vectors it has
    bool reset = true;              // (that frame: a cut, or nothing before it)
    float frame_ms = 0, camera_near = 0, camera_far = 0, camera_fov_y = 0;
    // The backend makes its image views again a few dispatches later: the
    // submissions of the last three frames (compat.h's FFX_MAX_QUEUED_FRAMES).
    uint64_t in_flight[3] = {};
    uint64_t dispatches = 0;
    uint64_t failures = 0;
    // The statistics' ten seconds: frames generated for, left without (no
    // scene), resets; GPU time.
    uint64_t window_frames = 0, window_none = 0, window_resets = 0;
    static constexpr uint32_t kTimed = 16;
    VkQueryPool queries = VK_NULL_HANDLE; // two pairs a frame: the vectors' share in the slot, the rest at the swap
    bool written[kTimed] = {};
    uint32_t next = 0;
    double gpu_ms = 0;
    uint64_t timed = 0;
};

bool Renderer::framegen_create(FrameGen& x, VkExtent2D render, VkExtent2D output, std::string& why) {
    ffxCreateBackendVKDesc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backend.deviceContext = {ctx_.device, ctx_.physical, vkGetDeviceProcAddr};
    ffxCreateContextDescFrameGeneration create{};
    create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    create.header.pNext = &backend.header;
    create.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE;
    create.displaySize = {output.width, output.height};
    create.maxRenderSize = {render.width, render.height};
    create.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    upscale::set_builtin_features(ctx_.upscaler_half, ctx_.upscaler_wave64);
    x.context = nullptr;
    const ffxReturnCode_t made = x.api.create(&x.context, &create.header, nullptr);
    if (made != FFX_API_RETURN_OK || x.context == nullptr) {
        x.context = nullptr;
        why = "ffxCreateContext returned " + std::to_string(made);
        return false;
    }
    x.render = render;
    x.output = output;
    x.prepared = UINT64_MAX;
    for (uint32_t i = 0, shown = frames_per_frame_; i + 1 < shown; ++i) {
        if (x.pictures[i].image != VK_NULL_HANDLE) destroy_image(x.pictures[i]);
        x.pictures[i] = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, output.width, output.height, 1, 1,
                                     VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                     VK_IMAGE_VIEW_TYPE_2D);
    }
    return true;
}

// At the start, after upscale_start() and the frame rate: with generation
// asked for and extra frames to make. Not possible: drawn ones, one line why.
void Renderer::framegen_start() {
    if (!framegen_wanted_) return;
    const double begin = now_seconds();
    std::string why;
    FrameGen* x = new FrameGen;
    bool made = false;
    if (frames_per_frame_ < 2) why = "60 frames a second: no extra frames";
    else if (!ctx_.upscaler_formats) why = "the graphics card's driver lacks storage image formats it needs";
    else if (!upscale::load_builtin(x->api)) why = "this build has no FSR";
    else made = framegen_create(*x, {render_w_, render_h_}, {picture_w_, picture_h_}, why);
    if (!made) {
        delete x;
        framegen_off(why);
        return;
    }
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 4 * FrameGen::kTimed;
    if (vkCreateQueryPool(ctx_.device, &qci, nullptr, &x->queries) != VK_SUCCESS) x->queries = VK_NULL_HANDLE;
    framegen_ = x;
    std::fprintf(stderr, "ttt2: frame generation: %s, %u between two frames, %ux%u with vectors of %ux%u (ready in %.0f ms)\n",
                 x->api.source.c_str(), frames_per_frame_ - 1, x->output.width, x->output.height, x->render.width,
                 x->render.height, (now_seconds() - begin) * 1000.0);
}

// No generation from here on: extra frames are drawn (interpolate.cpp).
void Renderer::framegen_off(const std::string& why) {
    std::fprintf(stderr, "ttt2: frame generation: off: %s; %s\n", why.c_str(), instead_of_generated());
    framegen_stop();
    framegen_unused();
}

// Without an upscaler the slot, our stretch and the vectors were for the
// generation alone; with one that needs none (GSR 1, the bilinear stretch)
// the vectors were.
void Renderer::framegen_unused() {
    if (upscale_.ffx == nullptr && !nr_vectors_) gpu::set_upscaling(false);
    if (upscaling_ && upscale_.spatial == nullptr) return;
    upscaler_ = upscaling_;
    upscale_mv_.on = nr_vectors_;
}

// The extra frames' rule of what the GPU has time for (want_replays) begins
// anew: its figures are of the other kind of extra frames.
void Renderer::forget_extra_frame_times() {
    gpu_work_window_ = gpu_replay_window_ = gpu_work_ = 0;
    gpu_replay_ratio_ = 0.9;
    gpu_window_frames_ = gpu_window_replays_ = gpu_window_behind_ = gpu_trying_ = 0;
    gpu_retry_in_ = gpu_retry_every_ = 600;
    gpu_skipping_ = gpu_logged_skipping_ = gpu_unlogged_ = false;
}

void Renderer::framegen_rest(const std::string& why) {
    framegen_rest_ = framegen_next_rest_;
    framegen_next_rest_ = std::min(2 * framegen_next_rest_, kLongestRest);
    std::fprintf(stderr, "ttt2: frame generation: rests for %u minute%s: %s; %s\n", framegen_rest_ / kRest,
                 framegen_rest_ == kRest ? "" : "s", why.c_str(), instead_of_generated());
    framegen_unused();
}

void Renderer::framegen_wake() {
    if (framegen_rest_ == 0 || --framegen_rest_ != 0) return;
    std::fprintf(stderr, "ttt2: frame generation: tried again\n");
    if (!upscaling_ || upscale_.spatial != nullptr) {
        upscaler_ = true;
        upscale_mv_.on = true;
    }
    gpu::set_upscaling(true);
    forget_extra_frame_times();
    gpu_trying_ = 2; // (the second window decides: want_replays)
}

// No generation and nothing remembered of one: another start follows (or none).
void Renderer::framegen_end() {
    framegen_stop();
    framegen_rest_ = 0;
    framegen_next_rest_ = kRest;
    framegen_failed_.clear();
    framegen_slow_ = false;
}

void Renderer::framegen_stop() {
    FrameGen* x = framegen_;
    if (x == nullptr) return;
    framegen_ = nullptr;
    wait_value(submitted_);
    if (x->context != nullptr) x->api.destroy(&x->context, nullptr);
    for (Image& i : x->pictures) {
        if (i.image != VK_NULL_HANDLE) destroy_image(i);
    }
    if (x->queries != VK_NULL_HANDLE) vkDestroyQueryPool(ctx_.device, x->queries, nullptr);
    delete x;
}

// In the slot, once the frame's picture is made: its depth and vectors
// (their images may be drawn over later in the frame).
void Renderer::framegen_prepare(const UpscaleFrame& f) {
    FrameGen* x = framegen_;
    if (!generates_frames() || x->context == nullptr || upscale_.phase != 0 || f.motion == nullptr || f.depth == nullptr) return;
    if (f.render_size.width > x->render.width || f.render_size.height > x->render.height ||
        f.output_size.width != x->output.width || f.output_size.height != x->output.height) {
        submit(true);
        x->api.destroy(&x->context, nullptr);
        std::string why;
        if (!framegen_create(*x, {std::max(f.render_size.width, render_w_), std::max(f.render_size.height, render_h_)},
                             f.output_size, why)) {
            framegen_failed_ = why; // (off at the swap)
            return;
        }
    }
    uint64_t& older = x->in_flight[x->dispatches % 3];
    if (older > submitted_) submit(false);
    wait_value(older);
    end_rendering();
    const VkCommandBuffer c = cmd();
    if (x->queries != VK_NULL_HANDLE) {
        if (x->written[x->next]) {
            uint64_t ts[4];
            if (vkGetQueryPoolResults(ctx_.device, x->queries, 4 * x->next, 4, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) ==
                    VK_SUCCESS &&
                ts[1] >= ts[0] && ts[3] >= ts[2]) {
                x->gpu_ms += static_cast<double>(ts[1] - ts[0] + ts[3] - ts[2]) * ctx_.properties.limits.timestampPeriod * 1e-6;
                ++x->timed;
            }
            x->written[x->next] = false;
        }
        vkCmdResetQueryPool(c, x->queries, 4 * x->next, 4);
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x->queries, 4 * x->next);
    }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations" // (SDK 1.1.4 knows this one, 2.4.0's headers prefer another)
    ffxDispatchDescFrameGenerationPrepare d{};
#pragma GCC diagnostic pop
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE;
    d.frameID = upscale_.frame;
    d.commandList = c;
    d.renderSize = {f.render_size.width, f.render_size.height};
    d.jitterOffset = {f.jitter[0], f.jitter[1]};
    d.motionVectorScale = {1.0f, 1.0f}; // (render pixels already, to the last frame)
    d.frameTimeDelta = f.frame_ms > 0 ? std::min(f.frame_ms, 100.0f) : 1000.0f / 60;
    d.cameraNear = f.camera_near > 0 ? f.camera_near : 10.0f;
    d.cameraFar = f.camera_far > d.cameraNear ? f.camera_far : 1.0e7f;
    d.cameraFovAngleVertical = f.camera_fov_y > 0 ? f.camera_fov_y : 0.8f;
    d.viewSpaceToMetersFactor = f.view_space_to_meters;
    d.depth = ffx_image(*f.depth, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    d.motionVectors = ffx_image(*f.motion, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT);
    const ffxReturnCode_t done = x->api.dispatch(&x->context, &d.header);
    if (x->queries != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x->queries, 4 * x->next + 1);
    }
    bound_pipeline_ = nullptr; // (its pipelines and descriptors are bound now)
    dynamic_valid_ = false;
    older = submitted_ + 1;
    ++x->dispatches;
    if (done != FFX_API_RETURN_OK) {
        if (x->failures++ < 5) std::fprintf(stderr, "ttt2: frame generation: ffxDispatch (vectors) returned %u\n", done);
        return;
    }
    x->reset = f.reset;
    x->prepared = upscale_.frame;
}

// At the swap, the TV image finished (frame_number_ is this frame still):
// the pictures between the last frame and this one, for show_generated().
// False: none this time.
bool Renderer::framegen_make() {
    FrameGen* x = framegen_;
    if (x == nullptr || x->context == nullptr) return false;
    const Image& tv = scan_source_[0].target ? scan_source_[0].target->image : scan_[0];
    const Image& plain = upscale_.output;
    if (x->prepared != frame_number_ || upscale_.output_frame != frame_number_ || tv.width != x->output.width ||
        tv.height != x->output.height || plain.width != tv.width || plain.height != tv.height ||
        tv.format != VK_FORMAT_R8G8B8A8_UNORM) {
        ++x->window_none;
        return false;
    }
    end_rendering();
    barrier();
    const VkCommandBuffer c = cmd();
    if (x->queries != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x->queries, 4 * x->next + 2);
    }
    const FfxApiRect2D whole{0, 0, static_cast<int32_t>(tv.width), static_cast<int32_t>(tv.height)};
    ffxConfigureDescFrameGeneration g{};
    g.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    g.frameGenerationEnabled = true;
    g.HUDLessColor = ffx_image(plain, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT);
    g.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY; // (into our images: AMD's swapchain is not used)
    static const bool view = std::getenv("TTT2_FRAMEGEN_VIEW") != nullptr; // AMD's debugging view
    if (view) g.flags |= FFX_FRAMEGENERATION_FLAG_DRAW_DEBUG_VIEW;
    g.generationRect = whole;
    g.frameID = frame_number_;
    ffxReturnCode_t done = x->api.configure(&x->context, &g.header);
    if (done == FFX_API_RETURN_OK) {
        ffxDispatchDescFrameGeneration d{};
        d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
        d.commandList = c;
        d.presentColor = ffx_image(tv, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        d.numGeneratedFrames = frames_per_frame_ - 1;
        for (uint32_t i = 0; i < d.numGeneratedFrames; ++i) {
            d.outputs[i] = ffx_image(x->pictures[i], VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT);
        }
        d.reset = x->reset;
        d.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
        d.minMaxLuminance[1] = 200.0f;
        d.generationRect = whole;
        d.frameID = frame_number_;
        done = x->api.dispatch(&x->context, &d.header);
    }
    if (x->queries != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x->queries, 4 * x->next + 3);
        x->written[x->next] = done == FFX_API_RETURN_OK;
        x->next = (x->next + 1) % FrameGen::kTimed;
    }
    barrier();
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
    x->in_flight[(x->dispatches - 1) % 3] = submitted_ + 1;
    if (done != FFX_API_RETURN_OK) {
        if (x->failures++ < 5) std::fprintf(stderr, "ttt2: frame generation: ffxDispatch returned %u\n", done);
        return false;
    }
    ++x->window_frames;
    if (x->reset) ++x->window_resets;
    return true;
}

// The title frame's image waits as pending_real_ (show_frame): the generated
// ones go out before it, or none where there is no time or nothing to make
// them of.
void Renderer::show_generated() {
    const auto started = std::chrono::steady_clock::now();
    const bool wanted = want_replays();
    if (!framegen_failed_.empty()) {
        // Too slow for this GPU, twice (want_replays), or its context was not made again.
        if (framegen_slow_ && framegen_->context != nullptr) framegen_rest(framegen_failed_);
        else framegen_off(framegen_failed_);
        framegen_failed_.clear();
        framegen_slow_ = false;
        forget_extra_frame_times();
        return;
    }
    if (wanted) {
        generating_ = true; // (their command buffers' time is extra frames')
        if (framegen_make()) {
            gpu_window_replays_ += frames_per_frame_ - 1;
            ++replays_;
            for (uint32_t i = 0; i + 1 < frames_per_frame_; ++i) show_extra_frame(&framegen_->pictures[i]);
        }
        generating_ = false;
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    replay_seconds_ += seconds;
    frame_replay_seconds_ += seconds;
}

void Renderer::framegen_statistics() {
    FrameGen* x = framegen_;
    if (!generates_frames()) return;
    std::fprintf(stderr, "ttt2: frame generation: %llu frames, %.3f ms each on the GPU (%u pictures), %llu without (no 3D "
                         "scene), %llu after a cut\n",
                 static_cast<unsigned long long>(x->window_frames), x->timed != 0 ? x->gpu_ms / static_cast<double>(x->timed) : 0.0,
                 frames_per_frame_ - 1, static_cast<unsigned long long>(x->window_none),
                 static_cast<unsigned long long>(x->window_resets));
    x->window_frames = x->window_none = x->window_resets = x->timed = 0;
    x->gpu_ms = 0;
}

} // namespace cafe::gpu::vk
