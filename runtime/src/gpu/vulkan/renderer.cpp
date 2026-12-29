// Renderer setup, command recording and synchronisation, scan-out and
// presentation.

#include "gpu/vulkan/renderer.h"
#include "gpu/vulkan/memory_watch.h"

#include "gpu/gpu.h"
#include "gpu/overlay.h"
#include "gpu/vulkan/png.h"
#include "host/display_settings.h"
#include "host/window.h"

#include "cafe/runtime.h"

#if defined(__ANDROID__)
#include "android/perf_hint.h"

#include <ctime>
#endif

#include <shaderc/shaderc.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>

namespace cafe::gpu {

std::unique_ptr<Backend> make_vulkan_backend() { return std::make_unique<vk::Renderer>(); }

namespace vk {
namespace {

double now_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr VkDeviceSize kRingSize = 256ull << 20;

// The scale giving exactly `pixels` image pixels for `title` of the title's
// (scaled() rounds up).
float fit(uint32_t pixels, uint32_t title) {
    float f = static_cast<float>(static_cast<double>(pixels) / title);
    while (scaled(title, f) > pixels) f = std::nextafter(f, 0.0f);
    while (scaled(title, f) < pixels) f = std::nextafter(f, 8.0f);
    return f;
}

// A scale fitted to its rows: 720 times it, rounded, exactly (2/3's float is
// a little over 2/3, which gave 481 rows for 480p). The same at the scales
// that are exact already (0.5, 0.75, 1, 1.5, 2, 3, 4).
float fitted(float scale) { return fit(static_cast<uint32_t>(std::lround(720.0 * scale)), 720); }

} // namespace

Renderer::Renderer() {
    if (!take_prepared(ctx_, guest_)) {
        ctx_.offscreen = offscreen_asked();
        ctx_.neural = true;
        ctx_.init(ctx_.offscreen ? std::vector<const char*>{} : host::vulkan_instance_extensions());
    }
    init_formats(ctx_.physical);
    decode_bc_ = !ctx_.bc_textures;
    ab_bc_ = !decode_bc_ && std::getenv("TTT2_GPU_AB") != nullptr; // (decoded as well, for its "bc" frames)
    if (!ctx_.placed_memory) guest_.init(ctx_);
    guest_.keep_in_step(caches_);
    if (caches_.on()) ctx_.ray_query = false; // (rays read guest memory of more than one draw)
    ring_.init(ctx_, kRingSize);
    zeros_ = ctx_.create_buffer(256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    std::memset(zeros_.mapped, 0, 256);
    init_shadows();
    if (const char* e = std::getenv("TTT2_EVICT")) evict_ = *e != '0';
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK_CHECK(vkCreateSemaphore(ctx_.device, &sci, nullptr, &acquired_));

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = ctx_.queue_family;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_CHECK(vkCreateCommandPool(ctx_.device, &pci, nullptr, &pool_));
    for (Slot& slot : slots_) {
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.commandPool = pool_;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(ctx_.device, &cai, &slot.cmd));
    }
    VkSemaphoreTypeCreateInfo tci{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    tci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo tsci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    tsci.pNext = &tci;
    VK_CHECK(vkCreateSemaphore(ctx_.device, &tsci, nullptr, &timeline_));
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * kSlots;
    VK_CHECK(vkCreateQueryPool(ctx_.device, &qci, nullptr, &busy_pool_));

    if (const char* f = std::getenv("TTT2_TRACE_FRAME")) trace_frame_ = std::strtoull(f, nullptr, 10);
    asked_ = host::display::active();
    choose_scales(nr::players() && nr::device_ready());
    picture_aspect_ = host::picture_aspect();
    set_picture(picture_aspect_);
    if (picture_w_ != box_w_ || picture_h_ != box_h_) {
        std::fprintf(stderr, "ttt2: GPU: rendering at %ux%u (scale %g; the 2D layer at %ux%u in its middle)\n",
                     render_w_, render_h_, static_cast<double>(scale_), box_w_, box_h_);
    } else {
        std::fprintf(stderr, "ttt2: GPU: rendering at %ux%u (scale %g)\n", render_w_, render_h_,
                     static_cast<double>(scale_));
    }
    if (upscaling_) {
        std::fprintf(stderr, "ttt2: GPU: upscaling to %ux%u (scale %g)%s\n", picture_w_, picture_h_,
                     static_cast<double>(output_scale_), split_ ? "" : host::display::follows_frames(host::display::active().upscaler) ? ": the same size (the upscaler's own anti-aliasing)" : ": the same size");
    }
    compiler_ = shaderc_compiler_initialize();
    load_pipeline_cache();
    trace_shaders_ = std::getenv("TTT2_TRACE_SHADERS") != nullptr;
    async_shaders_ = host::display::active().async_shaders;
    // Few: the title's own threads and this one need the processor too. (Asleep while nothing is given to them.)
    unsigned workers = std::clamp((std::thread::hardware_concurrency() + 1) / 4, 1u, 4u);
    if (const char* n = std::getenv("TTT2_SHADER_THREADS")) workers = std::clamp(std::atoi(n), 1, 16);
    jobs_.start(workers);
    max_late_pipelines_ = 2 * workers;
    if (const char* n = std::getenv("TTT2_LATE_PIPELINES")) max_frame_late_pipelines_ = static_cast<uint32_t>(std::atoi(n));
    if (async_shaders_) {
        std::fprintf(stderr, "ttt2: GPU: shaders compile in the background (%u threads%s)\n", workers,
                     ctx_.pipeline_cache_control ? "" : "; the device cannot ask the pipeline cache what it has");
    }
    ray_start();
    light_start();
    prepare_recorded_shaders();
    upscale_start();
    init_neural(); // (before the frame rate is chosen, and the presentation thread)
    if (!ctx_.offscreen) surface_ = host::create_vulkan_surface(ctx_.instance);
    init_interpolation();
    framegen_start();
    start_presenter();
    window_start_ = now_seconds();
    thread_cpu_report(); // (the `ttt2: cpu:` line covers the same time as the statistics)
}

// (The game ends with the process: this is for a renderer that is taken
// down before that. The workers stop before anything they use goes.)
Renderer::~Renderer() {
    stop_recorded_shaders();
    jobs_.stop();
    many_.stop();
    framegen_stop();
    upscale_stop();
    light_stop();
    ray_stop();
    drain_cache_writes();
    save_pipeline_cache();
    drain_cache_writes();
    neural_stop();
}

// ------------------------------------------------------------- commands

VkCommandBuffer Renderer::cmd() {
    if (!recording_) {
        Slot& slot = slots_[slot_];
        if (slot.value != 0) {
            wait_value(slot.value);
            if (!slot.descriptors.pools.empty()) reset_descriptor_pools(slot.descriptors);
            // Its GPU execution time, for the statistics.
            uint64_t ts[2];
            if (vkGetQueryPoolResults(ctx_.device, busy_pool_, 2 * slot_, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) ==
                    VK_SUCCESS &&
                ts[1] >= ts[0]) {
                const double seconds = (ts[1] - ts[0]) * ctx_.properties.limits.timestampPeriod * 1e-9;
                busy_seconds_ += seconds;
                busy_ever_ += seconds;
                (slot.replay ? gpu_replay_window_ : gpu_work_window_) += seconds;
                if (!slot.replay) nr_guard_busy_ += seconds;
            }
        }
        slot.replay = generating_ || (replaying_ && !view_replay_); // (the view window's replay is drawn regardless: the frame's work)
        cmd_ = slot.cmd;
        recording_time_ = now_seconds();
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = bench_.on ? VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT : VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_CHECK(vkBeginCommandBuffer(cmd_, &bi));
        recording_ = true;
        vkCmdResetQueryPool(cmd_, busy_pool_, 2 * slot_, 2);
        vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, busy_pool_, 2 * slot_);
    }
    return cmd_;
}

void Renderer::bind_descriptors(VkCommandBuffer c, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t count,
                                const VkWriteDescriptorSet* writes, DescriptorPools* pools, bool sets) {
    if (ctx_.push_descriptors && !sets) {
        ctx_.cmd_push_descriptor_set(c, point, layout, 0, count, writes);
        return;
    }
    VkDescriptorSetLayout set_layout;
    {
        std::lock_guard lock(set_layouts_mutex_);
        const auto it = set_layouts_.find(layout);
        if (it == set_layouts_.end()) fatal("Vulkan: descriptors for a pipeline layout without a noted set layout");
        set_layout = it->second;
    }
    if (pools == nullptr) pools = &slots_[slot_].descriptors; // (c is the command buffer being recorded)
    VkDescriptorSet set = VK_NULL_HANDLE;
    for (;;) {
        if (pools->current == pools->pools.size()) {
            // (A draw has 39 at most; most far fewer.)
            constexpr uint32_t kSets = 256;
            const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kSets * 12},
                                                  {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSets * 8},
                                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kSets},
                                                  {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSets}};
            VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pci.maxSets = kSets;
            pci.poolSizeCount = static_cast<uint32_t>(std::size(sizes));
            pci.pPoolSizes = sizes;
            VkDescriptorPool pool;
            VK_CHECK(vkCreateDescriptorPool(ctx_.device, &pci, nullptr, &pool));
            pools->pools.push_back(pool);
        }
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pools->pools[pools->current];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout;
        const VkResult r = vkAllocateDescriptorSets(ctx_.device, &ai, &set);
        if (r == VK_SUCCESS) break;
        if (r != VK_ERROR_OUT_OF_POOL_MEMORY && r != VK_ERROR_FRAGMENTED_POOL) {
            check_failed("vkAllocateDescriptorSets", r, __FILE__, __LINE__);
        }
        ++pools->current; // full: the next one
    }
    VkWriteDescriptorSet local[64];
    if (count > std::size(local)) fatal("Vulkan: %u descriptors in one set", count);
    for (uint32_t i = 0; i < count; ++i) {
        local[i] = writes[i];
        local[i].dstSet = set;
    }
    vkUpdateDescriptorSets(ctx_.device, count, local, 0, nullptr);
    vkCmdBindDescriptorSets(c, point, layout, 0, 1, &set, 0, nullptr);
}

void Renderer::reset_descriptor_pools(DescriptorPools& pools) {
    for (size_t i = 0; i < pools.pools.size() && i <= pools.current; ++i) {
        VK_CHECK(vkResetDescriptorPool(ctx_.device, pools.pools[i], 0));
    }
    pools.current = 0;
}

void Renderer::note_set_layout(VkPipelineLayout layout, VkDescriptorSetLayout set, bool sets) {
    if (ctx_.push_descriptors && !sets) return;
    std::lock_guard lock(set_layouts_mutex_);
    set_layouts_[layout] = set;
}

void Renderer::wait_value(uint64_t value) {
    uint64_t done = 0;
    VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
    if (done >= value) return;
    const double begin = now_seconds();
    VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    wi.semaphoreCount = 1;
    wi.pSemaphores = &timeline_;
    wi.pValues = &value;
    const VkResult r = vkWaitSemaphores(ctx_.device, &wi, 10'000'000'000ull);
    if (r != VK_SUCCESS) fatal("Vulkan: the GPU did not finish a submission (%d)", static_cast<int>(r));
    wait_seconds_ += now_seconds() - begin;
    ++waits_;
}

uint64_t Renderer::submit(bool wait) {
    if (recording_) {
        end_rendering();
        if (!copy_backs_.empty()) barrier(); // (stream-out draws end in a pass: end_rendering copied them back)
        copy_write_backs();
        vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, busy_pool_, 2 * slot_ + 1);
        VK_CHECK(vkEndCommandBuffer(cmd_));
        if (memory_watched() != 0) check_addresses();
        caches_.written();
        const uint64_t value = ++submitted_;
        // (A copy into a swapchain image: after its acquire, telling the present.)
        const VkSemaphore signals[2] = {timeline_, submit_signal_};
        const VkSemaphore wait = submit_wait_;
        const uint64_t signal_values[2] = {value, 0};
        const uint64_t wait_value = 0;
        const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkTimelineSemaphoreSubmitInfo ti{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        ti.signalSemaphoreValueCount = submit_signal_ != VK_NULL_HANDLE ? 2 : 1;
        ti.pSignalSemaphoreValues = signal_values;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.pNext = &ti;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd_;
        si.signalSemaphoreCount = ti.signalSemaphoreValueCount;
        si.pSignalSemaphores = signals;
        if (submit_wait_ != VK_NULL_HANDLE) {
            ti.waitSemaphoreValueCount = 1;
            ti.pWaitSemaphoreValues = &wait_value;
            si.waitSemaphoreCount = 1;
            si.pWaitSemaphores = &wait;
            si.pWaitDstStageMask = &wait_stage;
        }
        submit_wait_ = submit_signal_ = VK_NULL_HANDLE;
        {
            std::lock_guard lock(queue_mutex_);
            for (uint32_t i = 1; i < bench_.repeat; ++i) {
                VkSubmitInfo again{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                again.commandBufferCount = 1;
                again.pCommandBuffers = &cmd_;
                VK_CHECK(vkQueueSubmit(ctx_.queue, 1, &again, VK_NULL_HANDLE));
            }
            VK_CHECK(vkQueueSubmit(ctx_.queue, 1, &si, VK_NULL_HANDLE));
        }
        slots_[slot_].value = value;
        slot_ = (slot_ + 1) % kSlots;
        for (uint32_t c = 0; c < UploadRing::kChunks; ++c) {
            if (chunks_touched_ & (1u << c)) chunk_value_[c] = value;
        }
        chunks_touched_ = 0;
        for (uint32_t c = 0; c < UploadRing::kChunks; ++c) {
            if (video_chunks_touched_ & (1u << c)) video_chunk_value_[c] = value;
        }
        video_chunks_touched_ = 0;
        recording_ = false;
        bound_pipeline_ = nullptr;
        dynamic_valid_ = false;
    }
    if (wait) wait_value(submitted_);
    return submitted_;
}

uint64_t Renderer::flush() {
    if (!caches_.on()) return submit(false);
    const uint64_t value = submit(caches_.simulated());
    caches_.submitted();
    return value;
}

// ------------------------------------------ the addresses in it (memory_watch.h)

void Renderer::check_addresses() {
    if (rays_ != nullptr) ray_check();
    if (light_ != nullptr) light_check();
}

void Renderer::check_found(const std::string& what) {
    static uint32_t lines = 0;
    if (lines++ < 60) {
        std::fprintf(stderr, "ttt2: GPU: ADDRESS CHECK: frame %llu%s, submission %llu: %s\n", static_cast<unsigned long long>(frame_number_),
                     replaying_ ? " (an extra frame of the one before)" : "", static_cast<unsigned long long>(submitted_ + 1), what.c_str());
    }
    if (memory_watched() < 3) fatal("Vulkan: a submission would read memory that is not there: %s", what.c_str());
}

void Renderer::check_bytes(const char* what, VkDeviceAddress address, VkDeviceSize bytes) {
    std::string why;
    if (bytes == 0 || living_memory().lives(address, bytes, &why)) return;
    char text[160];
    std::snprintf(text, sizeof(text), "%s: %llu bytes at 0x%llX: ", what, static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(address));
    check_found(text + why);
}

void Renderer::check_structure(const char* what, VkDeviceAddress address) {
    if (living_memory().structure_lives(address)) return;
    char text[160];
    std::snprintf(text, sizeof(text), "%s: no structure lives at 0x%llX", what, static_cast<unsigned long long>(address));
    check_found(text);
}

// From the command processor's retirement thread.
void Renderer::wait_for(uint64_t value) {
    VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    wi.semaphoreCount = 1;
    wi.pSemaphores = &timeline_;
    wi.pValues = &value;
    const VkResult r = vkWaitSemaphores(ctx_.device, &wi, 10'000'000'000ull);
    if (r != VK_SUCCESS) fatal("Vulkan: the GPU did not finish a submission (%d)", static_cast<int>(r));
}

void Renderer::sync() { submit(true); }

void Renderer::barrier() {
    stream_out_pending_ = false;
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    mb.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    mb.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    mb.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    mb.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.memoryBarrierCount = 1;
    di.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd(), &di);
    // Copies back recorded at the last barrier are done; stream-out output
    // written in video memory since goes back now.
    unsynced_.clear();
    if (!copy_backs_.empty()) copy_back();
}

uint8_t* Renderer::upload(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize& offset) {
    if (uint8_t* p = ring_.allocate(size, alignment, offset)) {
        chunks_touched_ |= 1u << ring_.chunk();
        return p;
    }
    // Bigger than a chunk (a capture or texture at a high render scale): a
    // run of consecutive chunks, once the GPU finished with all of them.
    if (size > ring_.chunk_size()) {
        const uint32_t count = static_cast<uint32_t>((size + ring_.chunk_size() - 1) / ring_.chunk_size());
        if (count > UploadRing::kChunks) {
            fatal("Vulkan: an upload of %llu bytes does not fit the upload ring", static_cast<unsigned long long>(size));
        }
        uint32_t first = ring_.next_chunk();
        if (first + count > UploadRing::kChunks) first = 0;
        bool touched = false;
        for (uint32_t c = first; c < first + count; ++c) touched |= (chunks_touched_ >> c) & 1;
        if (touched) submit(false);
        for (uint32_t c = first; c < first + count; ++c) {
            wait_value(chunk_value_[c]);
            chunks_touched_ |= 1u << c;
            ++ring_turns_[c];
        }
        return ring_.take_span(first, count, size, offset);
    }
    // The next chunk, once the GPU finished with it (it rarely has not).
    const uint32_t next = ring_.next_chunk();
    if (chunks_touched_ & (1u << next)) submit(false); // the commands being recorded use it
    wait_value(chunk_value_[next]);
    ring_.advance();
    ++ring_turns_[next];
    if (uint8_t* p = ring_.allocate(size, alignment, offset)) {
        chunks_touched_ |= 1u << ring_.chunk();
        return p;
    }
    fatal("Vulkan: an upload of %llu bytes does not fit an upload chunk", static_cast<unsigned long long>(size));
}

void Renderer::end_rendering() {
    if (!rendering_) return;
    vkCmdEndRendering(cmd_);
    rendering_ = false;
    bound_pipeline_ = nullptr;
    barrier();
}

Image Renderer::create_image(VkFormat format, VkImageAspectFlags aspect, uint32_t width, uint32_t height,
                             uint32_t layers, uint32_t levels, VkImageUsageFlags usage, VkImageViewType view_type,
                             bool shared) {
    ++side_work_;
    VkImageMemoryBarrier2 ready;
    const Image img = make_image(format, aspect, width, height, layers, levels, usage, view_type, shared, ready);
    end_rendering();
    VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &ready;
    vkCmdPipelineBarrier2(cmd(), &di);
    return img;
}

Image Renderer::make_image(VkFormat format, VkImageAspectFlags aspect, uint32_t width, uint32_t height, uint32_t layers, uint32_t levels,
                           VkImageUsageFlags usage, VkImageViewType view_type, bool shared, VkImageMemoryBarrier2& ready) {
    Image img;
    img.format = format;
    img.aspect = aspect;
    img.width = std::max(width, 1u);
    img.height = std::max(height, 1u);
    img.layers = std::max(layers, 1u);
    img.levels = std::max(levels, 1u);
    img.view_type = view_type;
    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = view_type == VK_IMAGE_VIEW_TYPE_3D ? VK_IMAGE_TYPE_3D
                    : (view_type == VK_IMAGE_VIEW_TYPE_1D || view_type == VK_IMAGE_VIEW_TYPE_1D_ARRAY) ? VK_IMAGE_TYPE_1D
                                                                                                           : VK_IMAGE_TYPE_2D;
    if (view_type == VK_IMAGE_VIEW_TYPE_CUBE || view_type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) {
        ici.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
    ici.format = format;
    ici.extent = {img.width, ici.imageType == VK_IMAGE_TYPE_1D ? 1 : img.height,
                  ici.imageType == VK_IMAGE_TYPE_3D ? img.layers : 1};
    ici.mipLevels = img.levels;
    ici.arrayLayers = ici.imageType == VK_IMAGE_TYPE_3D ? 1 : img.layers;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    const uint32_t families[2] = {ctx_.queue_family, ctx_.present_family};
    if (shared && ctx_.present_family != UINT32_MAX && ctx_.present_family != ctx_.queue_family) {
        ici.sharingMode = VK_SHARING_MODE_CONCURRENT;
        ici.queueFamilyIndexCount = 2;
        ici.pQueueFamilyIndices = families;
    }
    VK_CHECK(vkCreateImage(ctx_.device, &ici, nullptr, &img.image));
    img.memory = ctx_.allocate_image_memory(img.image);

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = img.image;
    vci.viewType = view_type;
    vci.format = format;
    vci.subresourceRange = {aspect, 0, img.levels, 0, ici.arrayLayers};
    VK_CHECK(vkCreateImageView(ctx_.device, &vci, nullptr, &img.view));

    // Every image lives in the general layout.
    VkImageMemoryBarrier2& ib = ready;
    ib = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    ib.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    ib.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    ib.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    ib.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = img.image;
    ib.subresourceRange = vci.subresourceRange;
    return img;
}

void Renderer::destroy_image(Image& img) {
    // Only for images no recorded command uses.
    if (img.view) vkDestroyImageView(ctx_.device, img.view, nullptr);
    if (img.image) vkDestroyImage(ctx_.device, img.image, nullptr);
    if (img.memory) vkFreeMemory(ctx_.device, img.memory, nullptr);
    img = Image{};
}

// ------------------------------------------------------------- picture

// What the settings (display::active()) make of the picture: its scales and
// whether an upscaler or frame generation takes part.
// Render scale: the player's (display.ini's resolution or TTT2_SCALE), else
// enough to cover the display (2 on 1080p and 1440p, 3 on 4K); with an
// upscaler, half of what it makes, and the TV image at the output scale
// (display::scales).
void Renderer::choose_scales(bool neural) {
    picture_neural_ = neural;
    uint32_t dw = 0, dh = 0;
    host::display_size(dw, dh);
    host::display::Active active = host::display::active();
    if (neural && active.upscaler == host::display::Upscaler::kOff) {
        // Neural rendering leaves the picture's edges as they were drawn: FSR 3 at the same size smooths them.
        active.scale = active.output_scale = host::display::scales(active, dh).render;
        active.upscaler = host::display::Upscaler::kFsr3;
        host::display::set_active(active);
    }
    const host::display::Scales scales = host::display::scales(active, dh);
    upscaling_ = active.upscaler != host::display::Upscaler::kOff;
    framegen_wanted_ = active.extra_frames == host::display::ExtraFrames::kFsr && shown_per_frame() > 1;
    upscaler_ = upscaling_ || framegen_wanted_;
    scale_ = fitted(scales.render);
    // (A size no setting has, to measure at: TTT2_RENDER_SCALE=1.3333 for 960 lines.)
    if (const char* v = std::getenv("TTT2_RENDER_SCALE"); v != nullptr && std::atof(v) >= 0.5 && std::atof(v) <= 4)
        scale_ = fitted(static_cast<float>(std::atof(v)));
    output_scale_ = upscaling_ ? fitted(scales.output) : scale_;
    const char* trace = std::getenv("TTT2_UPSCALE_TRACE");
    upscale_trace_ = upscaler_ && trace != nullptr && trace[0] == '1';
}

// The picture for a screen `aspect` wide over its height (0: 16:9). Wider
// than 16:9: as high as the 16:9 one, wider (the scene's view widened, the
// same height of the world); higher: as wide, higher. Between 4:3 and
// 32:9, a whole number of pixels each way; within 0.3 % of 16:9, 16:9.
// (At the render scale and at the output scale alike: the TV image's.)
void Renderer::set_picture(float aspect) {
    constexpr double k169 = 16.0 / 9.0;
    double a = aspect > 0 ? std::clamp<double>(aspect, 4.0 / 3.0, 32.0 / 9.0) : k169;
    if (std::abs(a / k169 - 1.0) < 0.003) a = k169;
    const auto shape = [&](float scale, Scale& by_axis, uint32_t& w, uint32_t& h) {
        const uint32_t bw = scaled(1280, scale), bh = scaled(720, scale);
        w = bw, h = bh;
        if (a == k169) {
            by_axis = {scale, scale};
            return;
        }
        if (a > k169) w = static_cast<uint32_t>(std::lround(bh * a / 2)) * 2;
        else h = static_cast<uint32_t>(std::lround(bw / a / 2)) * 2;
        by_axis = {fit(w, 1280), fit(h, 720)};
        w = scaled(1280, by_axis.x), h = scaled(720, by_axis.y);
    };
    shape(scale_, screen_scale_, render_w_, render_h_);
    shape(output_scale_, output_screen_scale_, picture_w_, picture_h_);
    split_ = output_screen_scale_ != screen_scale_;
    box_w_ = scaled(1280, output_scale_), box_h_ = scaled(720, output_scale_);
    box_x_ = static_cast<int32_t>(picture_w_ - box_w_) / 2;
    box_y_ = static_cast<int32_t>(picture_h_ - box_h_) / 2;
    gpu::set_picture_aspect(a == k169 ? 16.0f / 9.0f : static_cast<float>(picture_w_) / static_cast<float>(picture_h_));
}

// Between frames (swap, before the frame is shown: its targets keep their
// content, scaled). A shape held for 0.3 s: not every size a window passes
// through while it is dragged.
void Renderer::check_picture() {
    static uint32_t calls = 0;
    if (++calls % 8 != 0) return; // (8 frames apart is soon enough)
    const float aspect = host::picture_aspect();
    if (aspect == picture_aspect_) {
        pending_aspect_ = 0;
        return;
    }
    const double now = now_seconds();
    if (aspect != pending_aspect_) {
        pending_aspect_ = aspect;
        pending_since_ = now;
        return;
    }
    if (now - pending_since_ < 0.3) return;
    pending_aspect_ = 0;
    picture_aspect_ = aspect;
    const Scale before = screen_scale_, output_before = output_screen_scale_;
    const uint32_t w = picture_w_, h = picture_h_;
    {
        std::lock_guard lock(present_mutex_);
        set_picture(aspect);
    }
    if (screen_scale_ == before && output_screen_scale_ == output_before) return;
    std::fprintf(stderr, "ttt2: GPU: the screen's shape changed (%.3f): rendering at %ux%u, was %ux%u\n",
                 static_cast<double>(aspect), picture_w_, picture_h_, w, h);
    rescale_targets(true);
}

void Renderer::rescale_targets(bool all, uint32_t address, bool depth) {
    bool any = false;
    if (all) {
        end_rendering();
        submit(true);
        any = true;
    }
    for (const auto& owned : targets_) {
        Target& t = *owned;
        if (!all && (t.address != address || t.depth != depth)) continue;
        const Scale want = target_scale(t.address, t.depth, t.pitch, t.height);
        if (want == t.scale) continue;
        if (!any) {
            end_rendering();
            submit(true); // nothing recorded uses the old images any more
            any = true;
        }
        rescale_target(t, want);
    }
    if (!any) return;
    // Textures shown from targets are found again at their next use;
    // copies of a target's content are copied again at the new size.
    for (auto& [key, x] : textures_) {
        if (x->viewed) x->viewed = nullptr, x->target_view = VK_NULL_HANDLE;
        if (x->source && x->source->scale != x->scale) {
            x->source = nullptr;
            x->dirty = true;
            x->hash = 0;
        }
    }
    for (ScanSource& source : scan_source_) {
        if (source.target == nullptr) continue;
        source.width = std::min(scaled(source.title_width, source.target->scale.x), source.target->image.width);
        source.height = std::min(scaled(source.title_height, source.target->scale.y), source.target->image.height);
    }
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
}

// A target's image made again `scale` times its size, its colour content
// scaled into it (depth is not kept: the next frame draws it again).
void Renderer::rescale_target(Target& t, Scale scale) {
    const Image old = t.image;
    const Scale from = t.scale;
    const uint32_t width = scaled(t.pitch, scale.x), rows = image_rows(t.height, scale);
    t.scale = scale;
    t.image = create_image(old.format, old.aspect, width, rows, 1, 1,
                           (t.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) |
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           VK_IMAGE_VIEW_TYPE_2D);
    set_write_back(t);
    if (!t.depth && (ctx_.format_features(old.format) & VK_FORMAT_FEATURE_BLIT_SRC_BIT) &&
        (ctx_.format_features(old.format) & VK_FORMAT_FEATURE_BLIT_DST_BIT)) {
        barrier();
        // (The rows the title sees: at its own size an image has those its rounding added too, image_rows.)
        const uint32_t seen = seen_rows(t.height);
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = {old.aspect, 0, 0, 1};
        blit.srcOffsets[1] = {static_cast<int32_t>(old.width),
                              static_cast<int32_t>(std::min(old.height, scaled(seen, from.y))), 1};
        blit.dstOffsets[1] = {static_cast<int32_t>(width), static_cast<int32_t>(std::min(rows, scaled(seen, scale.y))), 1};
        const bool linear = ctx_.format_features(old.format) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        vkCmdBlitImage(cmd(), old.image, VK_IMAGE_LAYOUT_GENERAL, t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                       linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
        barrier();
        submit(true);
    } else if (t.depth) {
        t.clear_aspect |= t.image.aspect;
        t.clear_depth = {1.0f, 0};
    } else {
        t.clear_aspect |= VK_IMAGE_ASPECT_COLOR_BIT;
        t.clear_color = {};
    }
    for (const auto& [key, view] : t.views) {
        picture_gone(view);
        vkDestroyImageView(ctx_.device, view, nullptr);
    }
    t.views.clear();
    Image gone = old;
    destroy_image(gone);
    destroy_image(t.start_copy);
    destroy_image(t.end_copy);
    destroy_image(t.view_copy);
    t.start_copied = false;
    // (Its stamp stays: the content is as old as it was, and guest memory written since is newer.)
}

// ------------------------------------------------------------- scan-out

void Renderer::copy_to_scan_buffer(const gx2::ColorBuffer& buffer, uint32_t scan_target) {
    const int index = scan_target == gx2::kScanDrc ? 1 : 0;
    Target* t = color_target(buffer);
    if (t == nullptr) return;
    // (The GamePad's copy comes first: its picture is its own when it is
    // neither the TV's of the frame before nor of this frame.)
    if (index == 0) {
        tv_target_ = t;
        if (gamepad_target_ == t) gamepad_target_ = nullptr;
    } else {
        gamepad_target_ = t != tv_target_ ? t : nullptr;
    }
    if (index == 1 && !gamepad_view()) {
        scan_source_[1] = {};
        scan_valid_[1] = false;
        return;
    }
    end_rendering(); // (a draw into it from here on begins a pass: change_target)
    if (index == 0 && split_) promote_to_output(*t, "the TV image");
    do_clear(*t);
    if (index == 0) tv_address_ = t->address;
    scan_source_[index] = {t, std::min(scaled(buffer.surface.width, t->scale.x), t->image.width),
                           std::min(scaled(buffer.surface.height, t->scale.y), t->image.height), buffer.surface.width,
                           buffer.surface.height, false};
    scan_valid_[index] = true;
    if (bench_.flags & Bench::kOldWays) scan_image(index);
    if (tracing()) {
        std::fprintf(stderr, "trace: copy to scan %u from 0x%08X fmt 0x%03X %ux%u\n", scan_target, t->address, t->format,
                     scan_source_[index].width, scan_source_[index].height);
    }
}

// The TV's (0) or the GamePad's (1) image, apart from the target it was
// rendered into.
const Image& Renderer::scan_image(int index) {
    Image& scan = scan_[index];
    ScanSource& source = scan_source_[index];
    if (source.target == nullptr) return scan;
    const Image& from = source.target->image;
    if (scan.image == VK_NULL_HANDLE || scan.width != source.width || scan.height != source.height ||
        scan.format != from.format) {
        if (scan.image != VK_NULL_HANDLE) {
            submit(true);
            destroy_image(scan);
        }
        scan = create_image(from.format, VK_IMAGE_ASPECT_COLOR_BIT, source.width, source.height, 1, 1,
                            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_VIEW_TYPE_2D);
    }
    copy_image(from, scan);
    profile_mark("copy to scan buffer", source.target->address, source.width, source.height);
    source.target = nullptr;
    return scan;
}

// (A frame shown already stays on the screen by itself: what the title
// shows next comes with a copy of its own. Without one the display keeps
// the image it has.)
void Renderer::release_scan(const Target& t) {
    for (int i = 0; i < 2; ++i) {
        if (scan_source_[i].target != &t) continue;
        if (scan_source_[i].shown) {
            scan_source_[i].target = nullptr;
            scan_valid_[i] = false;
        } else {
            scan_image(i);
        }
    }
}

// --------------------------------------------------------- presentation

// Saves an 8-bit RGBA/BGRA image as a PNG (debugging); waits for the GPU.
void Renderer::save_image(const Image& img, const std::string& path) {
    const bool bgra = img.format == VK_FORMAT_B8G8R8A8_UNORM || img.format == VK_FORMAT_B8G8R8A8_SRGB;
    const bool rgba = img.format == VK_FORMAT_R8G8B8A8_UNORM || img.format == VK_FORMAT_R8G8B8A8_SRGB;
    const bool depth = img.format == VK_FORMAT_D32_SFLOAT || img.format == VK_FORMAT_D32_SFLOAT_S8_UINT;
    if (!bgra && !rgba && !depth) return;
    const VkDeviceSize bytes = VkDeviceSize{img.width} * img.height * 4;
    VkDeviceSize offset = 0;
    upload(bytes, 16, offset);
    const uint8_t* data = ring_.mapped() + offset;
    end_rendering();
    barrier();
    VkBufferImageCopy region{};
    region.bufferOffset = offset;
    region.imageSubresource = {depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {img.width, img.height, 1};
    vkCmdCopyImageToBuffer(cmd(), img.image, VK_IMAGE_LAYOUT_GENERAL, ring_.buffer(), 1, &region);
    submit(true);
    std::vector<uint8_t> pixels(data, data + bytes);
    for (size_t i = 0; i < pixels.size(); i += 4) {
        if (depth) {
            float d;
            std::memcpy(&d, &pixels[i], 4);
            const uint8_t v = static_cast<uint8_t>(std::clamp(d, 0.0f, 1.0f) * 255.0f);
            pixels[i] = pixels[i + 1] = pixels[i + 2] = v;
        } else if (bgra) {
            std::swap(pixels[i], pixels[i + 2]);
        }
        pixels[i + 3] = 255;
    }
    write_png(path, pixels.data(), img.width, img.height);
}

// TTT2_CAPTURE=<directory>: every TTT2_CAPTURE_INTERVAL seconds (default
// 5) the TV and GamePad images are saved as PNG files, from
// TTT2_CAPTURE_START seconds on (default 0); TTT2_CAPTURE_TV_ONLY=1 saves
// the TV image alone (no GamePad image, no extra frames). The render
// targets of a traced frame (TTT2_TRACE_FRAME/AT) are saved there too.
void Renderer::capture() {
    static const char* dir = [] {
        const char* d = std::getenv("TTT2_CAPTURE");
        return (d != nullptr && *d != '\0') ? d : nullptr;
    }();
    static const double interval = [] {
        const char* v = std::getenv("TTT2_CAPTURE_INTERVAL");
        return v ? std::atof(v) : 5.0;
    }();
    static double last = now_seconds();
    static const double start = [] {
        const char* v = std::getenv("TTT2_CAPTURE_START");
        return now_seconds() + (v ? std::atof(v) : 0.0);
    }();
    static const bool tv_only = std::getenv("TTT2_CAPTURE_TV_ONLY") != nullptr;
    static uint32_t index = 0;
    if (dir != nullptr && tracing()) {
        for (const auto& t : targets_) {
            char name[96];
            std::snprintf(name, sizeof(name), "/frame%llu_%s_%08X_%03X_%ux%u.png",
                          static_cast<unsigned long long>(frame_number_), t->depth ? "depth" : "color", t->address,
                          t->format, t->pitch, t->height);
            do_clear(*t);
            save_image(t->image, std::string(dir) + name);
        }
    }
    // TTT2_CAPTURE_FIGHT=<frame>,<frame>,... (with TTT2_FIGHT_INPUT or
    // TTT2_FIGHT_LOG): instead of the seconds, the TV image of the frame
    // the title showed after each of those battle frames (the swap carries
    // the battle frame it was asked for in, gx2/display.cpp), as
    // f<frame>.png; <frame>+<n>: once that frame or a later one is shown,
    // the n-th image in a row showing the same battle frame (a win pose: the
    // battle's frames stop at the match's end; a KO holds one for about 120
    // images), as f<frame>_<n>.png, taken in their own order, so a match
    // that ends before a plain frame does not hold them up;
    // TTT2_CAPTURE_FIGHT_RUN=<n>: and the next n - 1 images (f<...>+<k>.png),
    // to check two runs show the same.
    static const std::vector<std::pair<uint32_t, uint32_t>> fight_frames = [] {
        std::vector<std::pair<uint32_t, uint32_t>> v;
        for (const char* at = std::getenv("TTT2_CAPTURE_FIGHT"); at != nullptr && *at != '\0';) {
            char* end = nullptr;
            const auto f = static_cast<uint32_t>(std::strtoul(at, &end, 10));
            const auto after = end && *end == '+' ? static_cast<uint32_t>(std::strtoul(end + 1, nullptr, 10)) : 0u;
            v.emplace_back(f, after);
            at = std::strchr(at, ',');
            if (at) ++at;
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    if (dir != nullptr && !fight_frames.empty()) {
        static const uint32_t run = [] {
            const char* v = std::getenv("TTT2_CAPTURE_FIGHT_RUN");
            return v ? std::max(1u, static_cast<uint32_t>(std::atoi(v))) : 1u;
        }();
        static size_t next[2] = {0, 0}; // the next plain target, the next <frame>+<n> one
        static uint32_t left = 0, k = 0, last_shown = ~0u, same = 0;
        static std::pair<uint32_t, uint32_t> at;
        const uint32_t shown = gpu::shown_fight_frame();
        same = shown == last_shown ? same + 1 : 0;
        last_shown = shown;
        const auto reached = [&](const std::pair<uint32_t, uint32_t>& t) {
            return shown >= t.first && same >= t.second;
        };
        for (int q = 0; q < 2 && left == 0; ++q) {
            const auto in_queue = [&](size_t i) { return (fight_frames[i].second != 0) == (q == 1); };
            auto& i = next[q];
            while (i < fight_frames.size() && !in_queue(i)) ++i;
            if (i == fight_frames.size() || !reached(fight_frames[i])) continue;
            at = fight_frames[i];
            while (i < fight_frames.size() && (!in_queue(i) || reached(fight_frames[i]))) ++i;
            left = run;
            k = 0;
        }
        if (left > 0 && scan_valid_[0]) {
            char name[64];
            const int n = at.second ? std::snprintf(name, sizeof(name), "/f%05u_%04u", at.first, at.second)
                                    : std::snprintf(name, sizeof(name), "/f%05u", at.first);
            if (k == 0) std::snprintf(name + n, sizeof(name) - size_t(n), ".png");
            else std::snprintf(name + n, sizeof(name) - size_t(n), "+%u.png", k);
            save_image(scan_image(0), std::string(dir) + name);
            fight_capture_ = std::string(dir) + name; // (its extra frames: show_extra_frame)
            fight_capture_.resize(fight_capture_.size() - 4);
            if (overlay::current().panel_quads) panel_capture_ = fight_capture_ + "p.png";
            fight_captured_frame_ = frame_number_;
            std::fprintf(stderr, "ttt2: capture %s (battle frame %u shown, %u images after its first)\n", name + 1,
                         shown, same);
            if (upscale_trace_) {
                std::fprintf(stderr, "ttt2: upscale: capture %s: jitter %s%.4f %.4f (of %u phases)\n", name + 1,
                             upscale_.jittered ? "" : "none, would be ", static_cast<double>(upscale_.jitter[0]),
                             static_cast<double>(upscale_.jitter[1]), upscale_.jitter_phases);
            }
            if (!upscale_mv_.dump.empty()) { // (its motion vectors, TTT2_UPSCALE_MV_DUMP: upscale_motion.cpp)
                const std::string file(name);
                upscale_motion_dump(upscale_mv_.dump + file.substr(0, file.size() - 4));
            }
            --left;
            ++k;
        }
        return;
    }
    if (dir == nullptr || now_seconds() < start || now_seconds() - last < interval) return;
    last = now_seconds();
    for (int s = 0; s < 2; ++s) {
        if (!scan_valid_[s] || (tv_only && s == 1)) continue;
        char name[64];
        std::snprintf(name, sizeof(name), "/%s_%04u.png", s == 0 ? "tv" : "drc", index);
        save_image(scan_image(s), std::string(dir) + name);
    }
    captured_frame_ = tv_only ? -1 : static_cast<int64_t>(frame_number_);
    captured_index_ = index;
    if (const overlay::State s = overlay::current();
        scan_valid_[0] && (s.quads || s.scene || s.hud_quads || s.pointer_quads || s.pad_quads))
        overlay_capture_ = index;
    ++index;
    // TTT2_CAPTURE_SEQUENCE=<frames>: also every image shown for the next
    // frames, in the order shown, as seq_<index>_<frame>_<n>.png (the real
    // image is the last n of its frame).
    static const uint32_t sequence = [] {
        const char* v = std::getenv("TTT2_CAPTURE_SEQUENCE");
        return v ? static_cast<uint32_t>(std::atoi(v)) : 0u;
    }();
    if (sequence_left_ == 0 && sequence > 0) {
        sequence_left_ = sequence;
        sequence_frame_ = 0;
        sequence_index_ = captured_index_;
    }
}

void Renderer::save_sequence_image(uint32_t n, const Image* instead) {
    char name[64];
    std::snprintf(name, sizeof(name), "/seq_%04u_%03u_%u.png", sequence_index_, sequence_frame_, n);
    save_image(instead != nullptr ? *instead : scan_image(0), std::string(std::getenv("TTT2_CAPTURE")) + name);
}

// ------------------------------------------------------------ profiling

void Renderer::profile_mark(const char* what, uint32_t a, uint32_t b, uint32_t c) {
    if (!profiling_ || profile_marks_.size() >= 8191) return;
    vkCmdWriteTimestamp2(cmd(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, profile_pool_,
                         static_cast<uint32_t>(profile_marks_.size()));
    profile_marks_.push_back({what, a, b, c});
}

void Renderer::profile_report() {
    const uint32_t n = static_cast<uint32_t>(profile_marks_.size());
    std::vector<uint64_t> ts(n);
    if (n < 2 || vkGetQueryPoolResults(ctx_.device, profile_pool_, 0, n, n * 8, ts.data(), 8,
                                       VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) != VK_SUCCESS) {
        return;
    }
    const double ns = ctx_.properties.limits.timestampPeriod;
    struct Item {
        double ms;
        uint32_t index;
    };
    std::vector<Item> items;
    std::map<std::string, std::pair<double, uint32_t>> by_kind;
    double total = 0;
    for (uint32_t i = 1; i < n; ++i) {
        // Marks in different submissions are not comparable when the GPU idled between them.
        const double ms = ts[i] >= ts[i - 1] ? (ts[i] - ts[i - 1]) * ns / 1e6 : 0.0;
        items.push_back({ms, i});
        auto& k = by_kind[profile_marks_[i].what];
        k.first += ms;
        k.second += 1;
        total += ms;
    }
    std::fprintf(stderr, "profile: frame %llu, %u operations, %.2f ms of GPU time\n",
                 static_cast<unsigned long long>(frame_number_), n - 1, total);
    for (const auto& [what, v] : by_kind) {
        std::fprintf(stderr, "profile:   %-28s %5u x  %7.3f ms\n", what.c_str(), v.second, v.first);
    }
    std::sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.ms > y.ms; });
    for (size_t i = 0; i < std::min<size_t>(items.size(), 40); ++i) {
        const ProfileMark& m = profile_marks_[items[i].index];
        std::fprintf(stderr, "profile:   #%-4u %7.3f ms  %s 0x%08X 0x%08X 0x%08X\n", items[i].index, items[i].ms, m.what,
                     m.a, m.b, m.c);
    }
}

#if defined(__ANDROID__)
// A title frame's work for Android's performance hints (android/perf_hint.h):
// this thread's CPU time since the last swap, the GPU's time measured since
// (its command buffers', each read when its slot comes round again) and the
// title's 1/60 s.
void Renderer::hint_frame() {
    timespec cpu{}, now{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu);
    clock_gettime(CLOCK_MONOTONIC, &now);
    const int64_t cpu_ns = int64_t(cpu.tv_sec) * 1000000000 + cpu.tv_nsec;
    const int64_t now_ns = int64_t(now.tv_sec) * 1000000000 + now.tv_nsec;
    const double gpu = std::max(0.0, busy_seconds_ - hint_busy_seconds_);
    hint_busy_seconds_ = busy_seconds_;
    if (hint_cpu_ns_ != 0) {
        cafe::android::frame_done(hint_start_ns_, cpu_ns - hint_cpu_ns_, static_cast<int64_t>(gpu * 1e9),
                                  1000000000 / 60);
    }
    hint_cpu_ns_ = cpu_ns;
    hint_start_ns_ = now_ns;
    cafe::android::sample_gpu_clock();
}
#endif

void Renderer::swap() {
    const auto swapped = std::chrono::steady_clock::now();
    frame_seconds_ = last_swap_ == decltype(last_swap_){} ? 0.0 : std::chrono::duration<double>(swapped - last_swap_).count();
    last_swap_ = swapped;
    frame_idle_seconds_ = take_idle_seconds();
    idle_seconds_ += frame_idle_seconds_;
#if defined(__ANDROID__)
    hint_frame();
#endif
    const bool tried = std::exchange(select_try_, false);
    picture_held_ = finish_together() || tried;
    std::erase_if(select_jobs_, [](const JobPool::Ref& job) { return JobPool::done(job); });
    if (select_jobs_.empty()) gpu::select_ready() = select_token_;
    copy_write_backs(); // the frame's, before its replays render into the same targets
    check_picture();
    neural_apply();
    if (shadow_check_) check_shadows();
    capture();
    if (!picture_held_) show_frame();
    scans_shown();
    if (profiling_) {
        submit(true);
        profile_report();
        profiling_ = false;
    }
    static const double profile_at = [] {
        const char* v = std::getenv("TTT2_PROFILE_AT");
        return v ? std::atof(v) : -1.0;
    }();
    static const double profile_start = now_seconds();
    if (profile_at >= 0 && profile_frame_ == UINT64_MAX && now_seconds() - profile_start >= profile_at) {
        profile_frame_ = frame_number_ + 1;
        if (profile_pool_ == VK_NULL_HANDLE) {
            VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qci.queryCount = 8192;
            VK_CHECK(vkCreateQueryPool(ctx_.device, &qci, nullptr, &profile_pool_));
        }
        vkCmdResetQueryPool(cmd(), profile_pool_, 0, 8192);
        profile_marks_.clear();
        profiling_ = true;
        profile_mark("start");
    }
    if (notes_scene()) upscale_swap();
    if (picture_held_) upscale_.history.upscaled = false; // (the next picture's history is not one that lacks parts)
    if (tracing()) std::fprintf(stderr, "trace: swap (end of frame %llu)\n", static_cast<unsigned long long>(frame_number_));
    // TTT2_TRACE_AT=seconds: trace the first frame after that time.
    static const double trace_at = [] {
        const char* v = std::getenv("TTT2_TRACE_AT");
        return v ? std::atof(v) : -1.0;
    }();
    static const double started = now_seconds();
    if (trace_at >= 0 && trace_frame_ == UINT64_MAX && now_seconds() - started >= trace_at) {
        trace_frame_ = frame_number_ + 1;
    }
    if (trace_shaders_) trace_shader_frame();
    if (rays_ != nullptr) ray_statistics();
    if (light_ != nullptr) light_statistics();
    light_pass(true);
    ahead_swap();
    frame_late_pipelines_ = 0;
    update_shadows();
    evict_unused();
    look_vertices_.clear();
    ++frame_number_;
    ++frames_;
    models_before_background_swap();
    backdrop_begin(0);
    const double t = now_seconds();
    if (t - window_start_ >= 10.0) {
        save_pipeline_cache();
        std::fprintf(stderr, "ttt2: gpu: %.1f frames/s, %.0f draws per frame (%.0f skipped), %zu targets, %zu textures, "
                             "%zu shaders, %zu pipelines (%llu targets, %llu textures evicted); %.1f GPU waits, %.1f ms waiting (%.1f ms GPU busy) per frame; %llu/%llu extra frames blended (%llu skipped: GPU behind, %llu: command processor busy, %llu: GPU too slow for them), %.1f MB recorded; replay %.1f ms (matching %.1f); command processor busy %.0f%%\n",
                     frames_ / (t - window_start_), double(draws_) / std::max<uint64_t>(frames_, 1),
                     double(skipped_draws_) / std::max<uint64_t>(frames_, 1), targets_.size(), textures_.size(),
                     modules_.size(), pipelines_.size(), static_cast<unsigned long long>(evicted_targets_),
                     static_cast<unsigned long long>(evicted_textures_), double(waits_) / std::max<uint64_t>(frames_, 1),
                     wait_seconds_ * 1000.0 / std::max<uint64_t>(frames_, 1), busy_seconds_ * 1000.0 / std::max<uint64_t>(frames_, 1),
                     static_cast<unsigned long long>(blended_replays_),
                     static_cast<unsigned long long>(replays_), static_cast<unsigned long long>(skipped_replays_),
                     static_cast<unsigned long long>(busy_skipped_replays_),
                     static_cast<unsigned long long>(slow_skipped_replays_),
                     frame_records_[current_record_ ^ 1].used / 1e6,
                     replay_seconds_ * 1000.0 / std::max<uint64_t>(frames_, 1), match_seconds_ * 1000.0 / std::max<uint64_t>(frames_, 1),
                     100.0 * std::max(0.0, 1.0 - idle_seconds_ / (t - window_start_)));
        // (CPU-bound or GPU-bound: the threads' CPU over the same time)
        std::fprintf(stderr, "ttt2: cpu: %s\n", thread_cpu_report().c_str());
#if defined(__ANDROID__)
        std::fputs(cafe::android::statistics().c_str(), stderr);
        hint_busy_seconds_ = 0; // (busy_seconds_ starts again below)
#endif
        if (shadows_on_) print_shadow_statistics(frames_);
        if (caches_.on()) std::fprintf(stderr, "ttt2: gpu: %s\n", caches_.statistics(frames_).c_str());
        if (upscaling_) upscale_statistics();
        framegen_statistics();
        neural_report();
        if (upscale_trace_) upscale_report();
        if (gamepad_draws_ != 0) {
            std::fprintf(stderr, "ttt2: gpu: the GamePad's own picture, which nothing shows, left out: %.1f draws per frame\n",
                         double(gamepad_draws_) / std::max<uint64_t>(frames_, 1));
            gamepad_draws_ = 0;
        }
        if (!swap_delays_.empty()) {
            std::sort(swap_delays_.begin(), swap_delays_.end());
            const auto pct = [&](size_t p) { return swap_delays_[std::min(swap_delays_.size() - 1, swap_delays_.size() * p / 100)]; };
            static const bool trace = std::getenv("TTT2_TRACE_PACING") != nullptr;
            if (trace) {
                std::fprintf(stderr, "pacing: swap after its vblank 50%% %.1f, 90%% %.1f, 99%% %.1f, max %.1f ms\n", pct(50),
                             pct(90), pct(99), swap_delays_.back());
            }
            swap_delays_.clear();
        }
        replay_seconds_ = match_seconds_ = 0;
        replays_ = blended_replays_ = skipped_replays_ = busy_skipped_replays_ = slow_skipped_replays_ = 0;
        evicted_targets_ = evicted_textures_ = 0;
        window_start_ = t;
        frames_ = draws_ = skipped_draws_ = waits_ = 0;
        wait_seconds_ = busy_seconds_ = idle_seconds_ = 0;
    }
}

} // namespace vk
} // namespace cafe::gpu
