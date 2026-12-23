// SPDX-License-Identifier: MIT
// The plugin's interface (runtime/src/gpu/vulkan/nr_plugin.h) on top of DLSSNR-AMD's nr::Runtime, built from the source
// given to CMake as TTT2_NR_SOURCE; nothing of it is in this repository.
//
// ttt2_nr_create makes a session folder in the host's cache folder, the layout the engine expects of an installed tree:
// dlssnr-amd/shaders/ (the engine root's SPIR-V, linked file by file: the engine refuses shader folders outside its
// root), dlssnr-amd/<MODEL>.bin (the model file, linked) and the engine's own pipeline.cache; and builds the network
// there. ttt2_nr_record records it into the host's command buffer. Below the picture's size the network runs on a
// smaller copy of the frame and its change is enlarged onto the frame (nr_compose.comp).
//
// A frame with motion vectors runs the engine's temporal path (nr::Runtime::record_engine): the network reads its own
// previous answer moved by the vectors, and blends it in. The host's vectors (backward: where the surface was last
// frame minus here, in colour pixels, motion_scale 1 / size) are the engine's convention already; on the smaller grid
// they and the depth are resampled by nr_motion.comp. Without motion vectors: the single-frame path.
//
// The network is shown the title's display-encoded picture as it is.
//
// Every path of the interface is UTF-8, on Windows too.
#ifdef _WIN32
#define TTT2_NR_API __declspec(dllexport)
#else
#define TTT2_NR_API __attribute__((visibility("default")))
#endif
#include "nr_plugin.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "nr_compose_spv.h"
#include "nr_motion_spv.h"
#include "nr_device.h"
#include "nr_log.hpp"
#include "nr_paths_win.h"
#include "nr_runtime.hpp"

namespace fs = std::filesystem;

namespace {

// ---- log ------------------------------------------------------------------------------------------------------
// The engine logs through one process-wide sink; it goes to the host of the newest plugin state.
std::mutex g_log_lock;
void (*g_log_fn)(void*, const char*) = nullptr;
void* g_log_user = nullptr;

void log_line(const char* line) {
    std::lock_guard<std::mutex> l(g_log_lock);
    if (g_log_fn) g_log_fn(g_log_user, line);
    else std::fprintf(stderr, "%s\n", line);
}
void plog(const char* format, ...) __attribute__((format(printf, 1, 2)));
void plog(const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    char prefixed[1100];
    std::snprintf(prefixed, sizeof prefixed, "[nr-plugin] %s", line);
    log_line(prefixed);
}

void set_why(char* why, size_t len, const std::string& text) {
    if (why && len) std::snprintf(why, len, "%s", text.c_str());
}

fs::path path_of(const std::string& utf8) { return fs::u8path(utf8); }
std::string text_of(const fs::path& path) { return path.u8string(); }

bool format_unorm8(VkFormat f) {
    return f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
           f == VK_FORMAT_R16G16B16A16_UNORM;
}
bool format_float(VkFormat f) {
    return f == VK_FORMAT_R16G16B16A16_SFLOAT || f == VK_FORMAT_R32G32B32A32_SFLOAT ||
           f == VK_FORMAT_B10G11R11_UFLOAT_PACK32;
}

// ---- the session folder ------------------------------------------------------------------------------------------
// `to` is `from`: a link where the system gives one (Windows: symbolic links need a right most accounts lack, hard links
// need the same drive), else a copy.
bool give(const fs::path& from, const fs::path& to, std::string* why) {
    std::error_code ec;
    fs::remove(to, ec);
    if (ec && fs::file_size(to, ec) == fs::file_size(from, ec) && !ec) return true; // (Windows: in use, by an instance made before)
#ifndef _WIN32
    fs::create_symlink(fs::absolute(from), to, ec);
    if (!ec) return true;
#endif
    ec.clear();
    fs::create_hard_link(from, to, ec);
    if (!ec) return true;
    ec.clear();
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec) *why = "cannot write " + text_of(to) + ": " + ec.message();
    return !ec;
}

bool mirror(const fs::path& from, const fs::path& to, std::string* why) {
    std::error_code ec;
    fs::remove_all(to, ec);
    fs::create_directories(to, ec);
    if (ec) { *why = "cannot create " + text_of(to) + ": " + ec.message(); return false; }
    for (const auto& e : fs::directory_iterator(from, ec)) {
        const fs::path target = to / e.path().filename();
        if (e.is_directory() ? !mirror(e.path(), target, why) : e.is_regular_file() && !give(e.path(), target, why))
            return false;
    }
    if (ec) { *why = "cannot read " + text_of(from) + ": " + ec.message(); return false; }
    return true;
}

// ---- our images ------------------------------------------------------------------------------------------------
struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    uint32_t w = 0, h = 0;
};

// ---- the temporal path ------------------------------------------------------------------------------------------
// TTT2_NR_TEMPORAL=off: every frame alone, without the network's history (else that is read and blended along the
// host's vectors).
bool temporal_wanted() {
    const char* e = std::getenv("TTT2_NR_TEMPORAL");
    return !e || (std::strcmp(e, "off") && std::strcmp(e, "0"));
}

VkImageAspectFlags depth_aspects(VkFormat f) {
    switch (f) {
        case VK_FORMAT_D16_UNORM: case VK_FORMAT_X8_D24_UNORM_PACK32: case VK_FORMAT_D32_SFLOAT: return VK_IMAGE_ASPECT_DEPTH_BIT;
        case VK_FORMAT_D16_UNORM_S8_UINT: case VK_FORMAT_D24_UNORM_S8_UINT: case VK_FORMAT_D32_SFLOAT_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        default: return 0;
    }
}

}  // namespace

struct ttt2_nr {
    ttt2_nr_host host{};
    ttt2_nr_config config{};
    std::string root, cache, weights, session;
    std::unique_ptr<nr::Runtime> runtime;
    nr::Controls controls;
    uint32_t net_w = 0, net_h = 0;
    bool scaled = false;          // the network's picture is not the frame: our images and pass
    bool images_ready = false;    // our images moved out of UNDEFINED
    uint64_t recordings = 0;
    uint32_t stats_every = 0;
    bool said_bad_frame = false;
    // on a smaller picture
    Image full_in, full_out, small_in, small_answer;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory{};
    // the temporal path
    bool temporal = true;
    // Every ttt2_nr_record of this instance, and its last temporal one: a history is only carried over when that was the
    // recording before. (Frames the host left it out of are the host's to say: its reset.)
    uint64_t serial = 0, last_temporal_serial = 0;
    uint64_t temporal_frames = 0, history_used = 0, host_resets = 0, forced_resets = 0;
    bool said_motion = false, said_bad_motion = false, motion_failed = false;
    // the host's vectors + depth on the network's grid (scaled path), made at the first frame with vectors
    Image net_motion, net_depth, depth_standin;
    bool motion_ready = false;    // made and out of UNDEFINED
    bool grid_depth = false;      // net_depth holds this frame's depth (the host gave one)
    VkSampler point = VK_NULL_HANDLE;
    VkDescriptorSetLayout mv_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool mv_pool = VK_NULL_HANDLE;
    VkPipelineLayout mv_pipeline_layout = VK_NULL_HANDLE;
    VkPipeline mv_pipeline = VK_NULL_HANDLE;
    // Views of the host's images, made every frame (a host may destroy an image and get the same handle back for a new
    // one) in a ring: a slot is used again only after kRing recordings, long after the GPU is done with it (the engine
    // retires its own views of the host's images after 64 recordings the same way).
    static constexpr uint32_t kRing = 66;
    struct MvSlot { VkImageView motion = VK_NULL_HANDLE, depth = VK_NULL_HANDLE; VkDescriptorSet set = VK_NULL_HANDLE; };
    MvSlot ring[kRing];
    uint64_t mv_recordings = 0;

    ~ttt2_nr();
    bool make_image(Image& im, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, std::string* why);
    bool make_scaled_pass(std::string* why);
    bool make_motion_pass(std::string* why);
    // The host's vectors (and depth) onto net_motion / net_depth; false (nothing recorded): run without them.
    bool record_motion(VkCommandBuffer cmd, const ttt2_nr_frame& frame);
    void destroy_image(Image& im);
};

namespace {

void barrier(VkCommandBuffer cmd, VkPipelineStageFlags src, VkAccessFlags src_access, VkPipelineStageFlags dst,
             VkAccessFlags dst_access) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    vkCmdPipelineBarrier(cmd, src, dst, 0, 1, &b, 0, nullptr, 0, nullptr);
}

nr::ColourFrame colour_frame(const ttt2_nr_image& im) {
    nr::ColourFrame f;
    f.image = im.image;
    f.format = im.format;
    f.width = im.width;
    f.height = im.height;
    f.before = f.after = im.layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_GENERAL : im.layout;
    f.usage = im.usage;
    f.image_width = im.image_width;
    f.image_height = im.image_height;
    return f;
}

}  // namespace

bool ttt2_nr::make_image(Image& im, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage,
                         std::string* why) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(host.device, &ci, nullptr, &im.image) != VK_SUCCESS) { *why = "vkCreateImage failed"; return false; }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(host.device, im.image, &req);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < memory.memoryTypeCount && type == UINT32_MAX; ++i)
        if ((req.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            type = i;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (type == UINT32_MAX || vkAllocateMemory(host.device, &ai, nullptr, &im.memory) != VK_SUCCESS ||
        vkBindImageMemory(host.device, im.image, im.memory, 0) != VK_SUCCESS) {
        *why = "out of video memory for the plugin's images";
        return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(host.device, &vi, nullptr, &im.view) != VK_SUCCESS) { *why = "vkCreateImageView failed"; return false; }
    im.w = w;
    im.h = h;
    return true;
}

void ttt2_nr::destroy_image(Image& im) {
    if (im.view) vkDestroyImageView(host.device, im.view, nullptr);
    if (im.image) vkDestroyImage(host.device, im.image, nullptr);
    if (im.memory) vkFreeMemory(host.device, im.memory, nullptr);
    im = Image{};
}

bool ttt2_nr::make_scaled_pass(std::string* why) {
    vkGetPhysicalDeviceMemoryProperties(host.physical, &memory);
    const VkImageUsageFlags copy = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const VkFormat f = config.format;
    if (!make_image(full_in, config.width, config.height, f, copy | VK_IMAGE_USAGE_SAMPLED_BIT, why) ||
        !make_image(full_out, config.width, config.height, f, copy | VK_IMAGE_USAGE_STORAGE_BIT, why) ||
        !make_image(small_in, net_w, net_h, f, copy | VK_IMAGE_USAGE_SAMPLED_BIT, why) ||
        !make_image(small_answer, net_w, net_h, f, copy | VK_IMAGE_USAGE_SAMPLED_BIT, why))
        return false;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(host.device, &si, nullptr, &sampler) != VK_SUCCESS) { *why = "vkCreateSampler failed"; return false; }
    // 0 frame, 1 shown, 2 answer (samplers), 3 result (storage)
    VkDescriptorSetLayoutBinding b[4] = {};
    for (uint32_t i = 0; i < 4; ++i) {
        b[i].binding = i;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[i].descriptorType = i != 3 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 4;
    li.pBindings = b;
    VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1;
    pi.poolSizeCount = 2;
    pi.pPoolSizes = sizes;
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 20};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &set_layout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &range;
    if (vkCreateDescriptorSetLayout(host.device, &li, nullptr, &set_layout) != VK_SUCCESS ||
        vkCreateDescriptorPool(host.device, &pi, nullptr, &pool) != VK_SUCCESS ||
        vkCreatePipelineLayout(host.device, &pli, nullptr, &pipeline_layout) != VK_SUCCESS) {
        *why = "cannot create the composition pass";
        return false;
    }
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &set_layout;
    if (vkAllocateDescriptorSets(host.device, &ai, &set) != VK_SUCCESS) { *why = "cannot allocate a descriptor set"; return false; }
    VkDescriptorImageInfo ii[4] = {{sampler, full_in.view, VK_IMAGE_LAYOUT_GENERAL},
                                   {sampler, small_in.view, VK_IMAGE_LAYOUT_GENERAL},
                                   {sampler, small_answer.view, VK_IMAGE_LAYOUT_GENERAL},
                                   {VK_NULL_HANDLE, full_out.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet w[4] = {};
    for (uint32_t i = 0; i < 4; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = b[i].descriptorType;
        w[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(host.device, 4, w, 0, nullptr);
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = sizeof ttt2_nr_compose_spv;
    mi.pCode = ttt2_nr_compose_spv;
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(host.device, &mi, nullptr, &module) != VK_SUCCESS) { *why = "vkCreateShaderModule failed"; return false; }
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    ci.layout = pipeline_layout;
    const VkResult r = vkCreateComputePipelines(host.device, VK_NULL_HANDLE, 1, &ci, nullptr, &pipeline);
    vkDestroyShaderModule(host.device, module, nullptr);
    if (r != VK_SUCCESS) { *why = "cannot create the composition pipeline"; return false; }
    return true;
}

bool ttt2_nr::make_motion_pass(std::string* why) {
    vkGetPhysicalDeviceMemoryProperties(host.physical, &memory);
    const VkImageUsageFlags use = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!make_image(net_motion, net_w, net_h, VK_FORMAT_R16G16_SFLOAT, use, why) ||
        !make_image(net_depth, net_w, net_h, VK_FORMAT_R32_SFLOAT, use, why) ||
        !make_image(depth_standin, 1, 1, VK_FORMAT_R32_SFLOAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    why))
        return false;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(host.device, &si, nullptr, &point) != VK_SUCCESS) { *why = "vkCreateSampler failed"; return false; }
    VkDescriptorSetLayoutBinding b[4] = {};
    for (uint32_t i = 0; i < 4; ++i) {
        b[i].binding = i;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        b[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 4;
    li.pBindings = b;
    VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kRing},
                                     {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * kRing}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = kRing;
    pi.poolSizeCount = 2;
    pi.pPoolSizes = sizes;
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 48};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &mv_set_layout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &range;
    if (vkCreateDescriptorSetLayout(host.device, &li, nullptr, &mv_set_layout) != VK_SUCCESS ||
        vkCreateDescriptorPool(host.device, &pi, nullptr, &mv_pool) != VK_SUCCESS ||
        vkCreatePipelineLayout(host.device, &pli, nullptr, &mv_pipeline_layout) != VK_SUCCESS) {
        *why = "cannot create the motion pass";
        return false;
    }
    std::vector<VkDescriptorSetLayout> layouts(kRing, mv_set_layout);
    std::vector<VkDescriptorSet> sets(kRing);
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = mv_pool;
    ai.descriptorSetCount = kRing;
    ai.pSetLayouts = layouts.data();
    if (vkAllocateDescriptorSets(host.device, &ai, sets.data()) != VK_SUCCESS) { *why = "cannot allocate descriptor sets"; return false; }
    // Our two outputs never change: written once into every slot's set.
    const VkDescriptorImageInfo out[2] = {{VK_NULL_HANDLE, net_motion.view, VK_IMAGE_LAYOUT_GENERAL},
                                          {VK_NULL_HANDLE, net_depth.view, VK_IMAGE_LAYOUT_GENERAL}};
    for (uint32_t k = 0; k < kRing; ++k) {
        ring[k].set = sets[k];
        VkWriteDescriptorSet w[2] = {};
        for (uint32_t i = 0; i < 2; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = sets[k];
            w[i].dstBinding = 2 + i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[i].pImageInfo = &out[i];
        }
        vkUpdateDescriptorSets(host.device, 2, w, 0, nullptr);
    }
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = sizeof ttt2_nr_motion_spv;
    mi.pCode = ttt2_nr_motion_spv;
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(host.device, &mi, nullptr, &module) != VK_SUCCESS) { *why = "vkCreateShaderModule failed"; return false; }
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    ci.layout = mv_pipeline_layout;
    const VkResult r = vkCreateComputePipelines(host.device, VK_NULL_HANDLE, 1, &ci, nullptr, &mv_pipeline);
    vkDestroyShaderModule(host.device, module, nullptr);
    if (r != VK_SUCCESS) { *why = "cannot create the motion pipeline"; return false; }
    return true;
}

bool ttt2_nr::record_motion(VkCommandBuffer cmd, const ttt2_nr_frame& frame) {
    const ttt2_nr_image& m = frame.motion;
    const ttt2_nr_image& d = frame.depth;
    if (motion_failed) return false;
    if (!mv_pipeline) {
        std::string why;
        if (!make_motion_pass(&why)) {
            plog("motion vectors unused (single-frame path from now on): %s", why.c_str());
            motion_failed = true;
            return false;
        }
    }
    MvSlot& slot = ring[mv_recordings % kRing];
    if (slot.motion) vkDestroyImageView(host.device, slot.motion, nullptr);
    if (slot.depth) vkDestroyImageView(host.device, slot.depth, nullptr);
    slot.motion = slot.depth = VK_NULL_HANDLE;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = m.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = m.format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(host.device, &vi, nullptr, &slot.motion) != VK_SUCCESS) {
        slot.motion = VK_NULL_HANDLE;
        if (!said_bad_motion) plog("motion vectors unused: no view of VkFormat %d", int(m.format));
        said_bad_motion = true;
        return false;
    }
    // The depth, when the host has one this frame and it can be sampled: its depth aspect (a depth/stencil image), else
    // the image as a colour one (R32F and the like).
    const bool depth = d.image && d.width && d.height && (!d.usage || (d.usage & VK_IMAGE_USAGE_SAMPLED_BIT));
    if (depth) {
        vi.image = d.image;
        vi.format = d.format;
        vi.subresourceRange = {depth_aspects(d.format) ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT)
                                                       : VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT), 0, 1, 0, 1};
        if (vkCreateImageView(host.device, &vi, nullptr, &slot.depth) != VK_SUCCESS) slot.depth = VK_NULL_HANDLE;
    }
    const VkImageLayout ml = m.layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_GENERAL : m.layout;
    const VkImageLayout dl = d.layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_GENERAL : d.layout;
    const VkDescriptorImageInfo in[2] = {{point, slot.motion, ml},
                                         {point, slot.depth ? slot.depth : depth_standin.view,
                                          slot.depth ? dl : VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet w[2] = {};
    for (uint32_t i = 0; i < 2; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = slot.set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &in[i];
    }
    vkUpdateDescriptorSets(host.device, 2, w, 0, nullptr);
    if (!motion_ready) {
        VkImageMemoryBarrier b[3] = {};
        const VkImage ims[3] = {net_motion.image, net_depth.image, depth_standin.image};
        for (int i = 0; i < 3; ++i) {
            b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b[i].image = ims[i];
            b[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            b[i].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        }
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT |
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 3, b);
        VkClearColorValue far{};
        far.float32[0] = 1.0f;
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, depth_standin.image, VK_IMAGE_LAYOUT_GENERAL, &far, 1, &all);
        motion_ready = true;
    }
    // The host's writes (and our clear; the engine's reads of our two images last frame) before the pass.
    barrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    // The host's units to network pixels, per axis: its scale (colour UV per unit) times the network's size.
    // The host's constant offset (its jitter's step) goes in before them.
    struct { uint32_t mw, mh, dw, dh, nw, nh, flags, pad; float to_net[2], offset[2]; } push{
        m.width, m.height, slot.depth ? d.width : 0u, slot.depth ? d.height : 0u, net_w, net_h,
        1u | (frame.depth_inverted ? 2u : 0u), 0u,
        {frame.motion_scale_x * float(net_w), frame.motion_scale_y * float(net_h)},
        {frame.motion_offset_x, frame.motion_offset_y}};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, mv_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, mv_pipeline_layout, 0, 1, &slot.set, 0, nullptr);
    vkCmdPushConstants(cmd, mv_pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vkCmdDispatch(cmd, (net_w + 7) / 8, (net_h + 7) / 8, 1);
    barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_ACCESS_MEMORY_READ_BIT);
    ++mv_recordings;
    grid_depth = slot.depth != VK_NULL_HANDLE;
    if (!said_motion) {
        said_motion = true;
        plog("motion vectors: %ux%u VkFormat %d -> %ux%u on the network's grid (to network pixels: x %.4f, y %.4f), "
             "depth %s%s", m.width, m.height, int(m.format), net_w, net_h, double(push.to_net[0]),
             double(push.to_net[1]),
             slot.depth ? (std::to_string(d.width) + "x" + std::to_string(d.height) + " VkFormat " +
                           std::to_string(int(d.format))).c_str()
                        : "none",
             slot.depth ? ", each network pixel the vector of its footprint's nearest surface" : "");
    }
    return true;
}

ttt2_nr::~ttt2_nr() {
    runtime.reset();
    if (host.device) {
        for (MvSlot& k : ring) {
            if (k.motion) vkDestroyImageView(host.device, k.motion, nullptr);
            if (k.depth) vkDestroyImageView(host.device, k.depth, nullptr);
        }
        if (mv_pipeline) vkDestroyPipeline(host.device, mv_pipeline, nullptr);
        if (mv_pipeline_layout) vkDestroyPipelineLayout(host.device, mv_pipeline_layout, nullptr);
        if (mv_pool) vkDestroyDescriptorPool(host.device, mv_pool, nullptr);
        if (mv_set_layout) vkDestroyDescriptorSetLayout(host.device, mv_set_layout, nullptr);
        if (point) vkDestroySampler(host.device, point, nullptr);
        destroy_image(net_motion);
        destroy_image(net_depth);
        destroy_image(depth_standin);
        if (pipeline) vkDestroyPipeline(host.device, pipeline, nullptr);
        if (pipeline_layout) vkDestroyPipelineLayout(host.device, pipeline_layout, nullptr);
        if (pool) vkDestroyDescriptorPool(host.device, pool, nullptr);
        if (set_layout) vkDestroyDescriptorSetLayout(host.device, set_layout, nullptr);
        if (sampler) vkDestroySampler(host.device, sampler, nullptr);
        destroy_image(full_in);
        destroy_image(full_out);
        destroy_image(small_in);
        destroy_image(small_answer);
    }
}

extern "C" {

TTT2_NR_API uint32_t ttt2_nr_abi(void) { return TTT2_NR_ABI_VERSION; }

TTT2_NR_API int ttt2_nr_supported(VkInstance instance, VkPhysicalDevice physical,
                                                             PFN_vkGetInstanceProcAddr gipa, char* why, size_t why_len) {
    try {
        std::string reason;
        if (ttt2nr::device_supported(instance, physical, gipa, &reason)) return 1;
        set_why(why, why_len, reason);
    } catch (const std::exception& e) {
        set_why(why, why_len, e.what());
    }
    return 0;
}

TTT2_NR_API int ttt2_nr_patch_device_create(VkInstance instance, VkPhysicalDevice physical,
                                                                       PFN_vkGetInstanceProcAddr gipa,
                                                                       VkDeviceCreateInfo* info) {
    try {
        std::string reason;
        if (ttt2nr::patch_device_create(instance, physical, gipa, info, &reason)) return 1;
        plog("device not patched: %s", reason.c_str());
    } catch (const std::exception& e) {
        plog("device not patched: %s", e.what());
    }
    return 0;
}

TTT2_NR_API ttt2_nr* ttt2_nr_create(const ttt2_nr_host* host, const ttt2_nr_config* config,
                                                               char* why, size_t why_len) {
    if (!host || !config) { set_why(why, why_len, "no host or config"); return nullptr; }
    if (host->abi_version != TTT2_NR_ABI_VERSION) {
        set_why(why, why_len, "plugin ABI " + std::to_string(TTT2_NR_ABI_VERSION) + ", host ABI " +
                                  std::to_string(host->abi_version));
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> l(g_log_lock);
        g_log_fn = host->log;
        g_log_user = host->user;
    }
    nr::set_log_sink(log_line);
    auto s = std::make_unique<ttt2_nr>();
    s->host = *host;
    s->config = *config;
    try {
        std::string reason;
        if (!host->instance || !host->physical || !host->device || !host->queue) {
            set_why(why, why_len, "incomplete Vulkan device");
            return nullptr;
        }
        if (!ttt2nr::narrow_paths_are_utf8()) {
            set_why(why, why_len, "the plugin was built with a compiler whose library does not take paths for UTF-8");
            return nullptr;
        }
        if (!config->width || !config->height) { set_why(why, why_len, "no frame extent"); return nullptr; }
        if (!config->root || !fs::is_regular_file(path_of(config->root) / "dlssnr-amd/shaders/shader-constants.txt")) {
            set_why(why, why_len, std::string("engine root not built (dlssnr-amd/shaders/shader-constants.txt missing in ") +
                                      (config->root ? config->root : "(null)") + ")");
            return nullptr;
        }
        if (!config->cache_dir || !*config->cache_dir) { set_why(why, why_len, "no cache folder given"); return nullptr; }
        s->root = text_of(fs::canonical(path_of(config->root)));
        s->cache = config->cache_dir;
        std::error_code ec;
        fs::create_directories(path_of(s->cache), ec);
        if (!ttt2nr::device_supported(host->instance, host->physical, host->get_instance_proc_addr, &reason)) {
            set_why(why, why_len, reason);
            return nullptr;
        }
        if (!config->weights_file || !fs::is_regular_file(path_of(config->weights_file))) {
            set_why(why, why_len, std::string("model file not found: ") + (config->weights_file ? config->weights_file : "(null)"));
            return nullptr;
        }
        s->weights = config->weights_file;
        // (Which network it is, its name says: the extractor's, and the launcher has compared the file with its pin.)
        const std::string model = text_of(path_of(s->weights).stem());
        if (model != "CC_SMALL_FP8" && model != "CC_SILVER_AARDWOLD") {
            set_why(why, why_len, "the model file is neither CC_SMALL_FP8.bin nor CC_SILVER_AARDWOLD.bin: " + s->weights);
            return nullptr;
        }
        // The session folder.
        s->session = s->cache + "/engine";
        if (!mirror(path_of(s->root) / "dlssnr-amd/shaders", path_of(s->session) / "dlssnr-amd/shaders", &reason) ||
            !give(path_of(s->weights), path_of(s->session) / "dlssnr-amd" / (model + ".bin"), &reason)) {
            set_why(why, why_len, reason);
            return nullptr;
        }
        // Model resolution.
        float scale = config->model_scale > 0.0f && config->model_scale < 1.0f ? config->model_scale : 1.0f;
        s->net_w = std::max(64u, uint32_t(std::lround(config->width * scale)));
        s->net_h = std::max(64u, uint32_t(std::lround(config->height * scale)));
        if (s->net_w >= config->width || s->net_h >= config->height) {
            s->net_w = config->width;
            s->net_h = config->height;
        }
        auto envf = [](const char* n, float lo, float hi, float def) {
            const char* e = std::getenv(n);
            return e && *e ? std::clamp(std::strtof(e, nullptr), lo, hi) : def;
        };
        // The picture's shape on screen: the title draws its fight scene narrower (1024 of 1280 title pixels) and stretches
        // it into the 16:9 picture, so the network would see every face and body squeezed. It is shown the picture at the
        // host's aspect instead (its change is mapped back by nr_compose.comp).
        if (const float aspect = config->aspect > 0 ? config->aspect : 16.0f / 9.0f; aspect > 0.0f) {
            const uint32_t w = std::max(64u, uint32_t(std::lround(float(s->net_h) * aspect)));
            if (w != s->net_w) plog("network shown the picture at %.3f:1: %ux%u instead of %ux%u", aspect, w, s->net_h,
                                    s->net_w, s->net_h);
            s->net_w = w;
        }
        s->scaled = s->net_w != config->width || s->net_h != config->height;
        if (s->scaled && !format_unorm8(config->format) && !format_float(config->format)) {
            plog("a smaller picture for the network needs a UNORM or float colour format: the picture as it is");
            s->scaled = false;
            s->net_w = config->width;
            s->net_h = config->height;
        }
        plog("network %s at %ux%u for a %ux%u frame (format %d), weights %s", model.c_str(), s->net_w, s->net_h,
             config->width, config->height, int(config->format), s->weights.c_str());

        nr::HostDevice hd;
        hd.instance = host->instance;
        hd.physical = host->physical;
        hd.device = host->device;
        hd.queue = host->queue;
        hd.queue_family = host->queue_family;
#ifdef _WIN32
        // (Only an RDNA 4 card gets here: the host's own check, and the matrices device_supported asks for.)
        hd.arch = nr::arch::GpuArch::rdna4;
        const ttt2nr::Extras extras = ttt2nr::patched_extras();
        hd.pipeline_robustness = extras.robustness;
        hd.buffer_device_address = extras.buffer_device_address;
#endif
        if (host->queue_lock) hd.queue_lock = [h = *host] { h.queue_lock(h.user); };
        if (host->queue_unlock) hd.queue_unlock = [h = *host] { h.queue_unlock(h.user); };
        nr::RuntimeConfig rc;
        rc.root = s->session;
        rc.width = s->net_w;
        rc.height = s->net_h;
        rc.colour_format = config->format;
        rc.network = model == "CC_SMALL_FP8" ? 1 : 0;
        nr::ControlMaskConfig mask{};
        nr::TemporalConfig temporal;
        temporal.enable = true;
        s->runtime = std::make_unique<nr::Runtime>(hd, rc, mask, temporal);
        if (!s->runtime->network_note().empty()) plog("engine note: %s", s->runtime->network_note().c_str());
        if (s->scaled && !s->make_scaled_pass(&reason)) { set_why(why, why_len, reason); return nullptr; }
        s->controls.intensity = std::clamp(config->intensity, 0.0f, 2.0f);
        // The network's own controls (engine ranges): style 0..2, local tone / structure 0..2.
        if (const char* e = std::getenv("TTT2_NR_STYLE")) s->controls.style = std::clamp(std::atoi(e), 0, 2);
        if (config->style >= 0) s->controls.style = std::clamp(config->style, 0, 2);
        s->controls.local_tone = envf("TTT2_NR_TONE", 0, 2, s->controls.local_tone);
        s->controls.local_structure = envf("TTT2_NR_STRUCTURE", 0, 2, s->controls.local_structure);
        plog("controls: intensity %.2f, style %d, tone %.2f, structure %.2f", s->controls.intensity, s->controls.style,
             s->controls.local_tone, s->controls.local_structure);
        if (const char* e = std::getenv("TTT2_NR_STATS")) s->stats_every = uint32_t(std::max(0, std::atoi(e)));
        // The temporal path.
        s->temporal = temporal_wanted();
        return s.release();
    } catch (const std::exception& e) {
        set_why(why, why_len, std::string("engine: ") + e.what());
    } catch (...) {
        set_why(why, why_len, "engine: unknown failure");
    }
    return nullptr;
}

TTT2_NR_API int ttt2_nr_record(ttt2_nr* s, VkCommandBuffer cmd, const ttt2_nr_frame* frame) {
    if (!s || !cmd || !frame || !s->runtime) return 0;
    const ttt2_nr_image& c = frame->colour;
    if (!c.image || c.format != s->config.format || c.width != s->config.width || c.height != s->config.height) {
        if (!s->said_bad_frame)
            plog("frame skipped: colour %ux%u format %d, the network was built for %ux%u format %d", c.width, c.height,
                 int(c.format), s->config.width, s->config.height, int(s->config.format));
        s->said_bad_frame = true;
        return 0;
    }
    const VkImageUsageFlags copy = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (c.usage && (c.usage & copy) != copy) {
        if (!s->said_bad_frame) plog("frame skipped: the colour image needs TRANSFER_SRC and TRANSFER_DST usage");
        s->said_bad_frame = true;
        return 0;
    }
    try {
        nr::ColourFrame colour = colour_frame(c);
        const uint64_t serial = ++s->serial;
        const ttt2_nr_image& m = frame->motion;
        bool motion = m.image != VK_NULL_HANDLE && s->temporal;
        if (motion && (m.width != c.width || m.height != c.height || !m.format ||
                       (m.usage && !(m.usage & VK_IMAGE_USAGE_SAMPLED_BIT)))) {
            if (!s->said_bad_motion)
                plog("motion vectors unused: %ux%u VkFormat %d usage 0x%x, the contract wants the colour's %ux%u, sampled",
                     m.width, m.height, int(m.format), unsigned(m.usage), c.width, c.height);
            s->said_bad_motion = true;
            motion = false;
        }
        // The history is carried over only from this instance's recording before: a frame without vectors or a skipped one
        // in between starts it afresh, as the host's reset does. Several instances may each record in every frame (the
        // game's heads, nr_heads.h: a picture and a history of their own).
        bool reset = frame->reset != 0;
        auto chain = [&] {
            if (reset) ++s->host_resets;
            else if (s->last_temporal_serial + 1 != serial) { reset = true; ++s->forced_resets; }
            s->last_temporal_serial = serial;
            ++s->temporal_frames;
        };
        // `grid`: the frame is the network's smaller picture (net_motion / net_depth hold this frame's guides).
        auto run = [&](const nr::ColourFrame& on, bool grid) -> uint32_t {
            nr::Controls ctl = s->controls;
            ctl.feature = frame->feature;
            if (motion) {
                nr::EngineFrame ef;
                ef.colour = on;
                if (grid) {
                    auto ours = [&](const Image& im, VkFormat f) {
                        nr::ColourFrame g;
                        g.image = im.image;
                        g.format = f;
                        g.width = im.w;
                        g.height = im.h;
                        g.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
                        return g;
                    };
                    ef.motion = ours(s->net_motion, VK_FORMAT_R16G16_SFLOAT);
                    ef.motion_scale_x = 1.0f / float(s->net_w);   // (nr_motion.comp wrote network pixels)
                    ef.motion_scale_y = 1.0f / float(s->net_h);
                    if (s->grid_depth) ef.depth = ours(s->net_depth, VK_FORMAT_R32_SFLOAT);
                } else {
                    ef.motion = colour_frame(m);
                    ef.motion_scale_x = frame->motion_scale_x;
                    ef.motion_scale_y = frame->motion_scale_y;
                    ef.motion_texture_width = m.image_width;
                    ef.motion_texture_height = m.image_height;
                    if (frame->depth.image) ef.depth = colour_frame(frame->depth);
                }
                ef.depth_inverted = frame->depth_inverted != 0;
                ef.reset = reset;
                ef.feature = frame->feature;
                const nr::EngineResult r = s->runtime->record_engine(cmd, ef, ctl);
                if (r.history_consumed) ++s->history_used;
                return r.frame.network_dispatches;
            }
            return s->runtime->record(cmd, on, ctl, frame->reset != 0).network_dispatches;
        };
        uint32_t dispatches = 0;
        if (!s->scaled) {
            // (An offset to every vector: they go through our own pass too, at the same size.)
            const bool grid = motion && (frame->motion_offset_x != 0 || frame->motion_offset_y != 0);
            if (grid && !s->record_motion(cmd, *frame)) motion = false;
            if (motion) chain();
            dispatches = run(colour, grid);
        } else {
            const VkImageLayout L = VK_IMAGE_LAYOUT_GENERAL;
            const VkImageLayout cl = colour.before;
            if (!s->images_ready) {
                VkImageMemoryBarrier b[4] = {};
                const VkImage ims[4] = {s->full_in.image, s->full_out.image, s->small_in.image, s->small_answer.image};
                for (uint32_t i = 0; i < 4; ++i) {
                    b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                    b[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                    b[i].newLayout = L;
                    b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b[i].image = ims[i];
                    b[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                    b[i].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                }
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,
                                     nullptr, 0, nullptr, 4, b);
                s->images_ready = true;
            }
            barrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            VkImageCopy copy{};
            copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.extent = {c.width, c.height, 1};
            // The picture as it is: blits onto the network's grid (what it is shown, and the image it runs on).
            VkImageBlit blit{};
            blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.srcOffsets[1] = {int32_t(c.width), int32_t(c.height), 1};
            blit.dstOffsets[1] = {int32_t(s->net_w), int32_t(s->net_h), 1};
            vkCmdBlitImage(cmd, c.image, cl, s->small_in.image, L, 1, &blit, VK_FILTER_LINEAR);
            vkCmdBlitImage(cmd, c.image, cl, s->small_answer.image, L, 1, &blit, VK_FILTER_LINEAR);
            vkCmdCopyImage(cmd, c.image, cl, s->full_in.image, L, 1, &copy);
            barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                    VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            nr::ColourFrame small;
            small.image = s->small_answer.image;
            small.format = s->config.format;
            small.width = s->net_w;
            small.height = s->net_h;
            small.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            if (motion && !s->record_motion(cmd, *frame)) motion = false;
            if (motion) chain();
            dispatches = run(small, true);
            barrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            struct { uint32_t w, h; float iw, ih, upper; } push{
                c.width, c.height, 1.0f / float(c.width), 1.0f / float(c.height), format_float(s->config.format) ? 65504.0f : 1.0f};
            static_assert(sizeof push == 20, "nr_compose.comp's push constants");
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s->pipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s->pipeline_layout, 0, 1, &s->set, 0, nullptr);
            vkCmdPushConstants(cmd, s->pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
            vkCmdDispatch(cmd, (c.width + 7) / 8, (c.height + 7) / 8, 1);
            barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            vkCmdCopyImage(cmd, s->full_out.image, L, c.image, cl, 1, &copy);
            barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                    VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        }
        ++s->recordings;
        if (s->stats_every && s->recordings % s->stats_every == 0)
            plog("engine timers: network %.2f ms, whole pass %.2f ms (averages); temporal %llu of %llu frames, history "
                 "read %llu, resets %llu by the host + %llu here (a recording without them in between)",
                 s->runtime->average_network_ms(), s->runtime->average_gpu_ms(),
                 (unsigned long long)s->temporal_frames, (unsigned long long)s->recordings,
                 (unsigned long long)s->history_used, (unsigned long long)s->host_resets,
                 (unsigned long long)s->forced_resets);
        return dispatches ? 1 : 0;
    } catch (const std::exception& e) {
        plog("record failed: %s", e.what());
    } catch (...) {
        plog("record failed");
    }
    return 0;
}

TTT2_NR_API void ttt2_nr_set_controls(ttt2_nr* s, const ttt2_nr_controls* c) {
    if (!s || !c) return;
    s->controls.intensity = std::clamp(c->intensity, 0.0f, 2.0f);
    s->controls.style = std::clamp(c->style, 0, 2);
    s->controls.local_tone = std::clamp(c->tone, 0.0f, 2.0f);
    s->controls.local_structure = std::clamp(c->structure, 0.0f, 2.0f);
}

TTT2_NR_API void ttt2_nr_destroy(ttt2_nr* s) {
    try {
        delete s;
    } catch (...) {
    }
}

TTT2_NR_API void ttt2_nr_unload(void) {
    ttt2nr::free_patch_memory();
    nr::set_log_sink(nullptr);
    std::lock_guard<std::mutex> l(g_log_lock);
    g_log_fn = nullptr;
    g_log_user = nullptr;
}

}  // extern "C"
