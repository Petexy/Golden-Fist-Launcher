// SPDX-License-Identifier: MIT
// libttt2_nr.so (NVIDIA Ada+ backend): implements nr_plugin.h (ABI v5) using OpenDLSS-NR.
#define TTT2_NR_API __attribute__((visibility("default")))
#include <volk.h>
#include "nr_nv_device.h"
#include "nr_plugin.h"

#include "kernels.h"
#include "ttt2_nr_compose_spv.h"
#include "nr_graph.h"
#include "nr_model.h"
#include "ttt2_nr_motion_spv.h"
#include "ttt2_nr_nv_composite_spv.h"
#include "ttt2_nr_nv_preprocess_spv.h"
#include "reference.h"
#include "vk_context.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

void write_why(char* buf, size_t len, const std::string& msg) {
    if (!buf || !len) return;
    std::snprintf(buf, len, "%s", msg.c_str());
}

void log_msg(const ttt2_nr_host* host, const char* fmt, ...) {
    if (!host || !host->log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    host->log(host->user, buf);
}

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

struct PrePush {
    uint32_t fullWidth, fullHeight, validWidth, validHeight;
    float style, localTone, localStructure;
    uint32_t historyValid, hasMotion, seed;
};

struct CompPush {
    uint32_t fullWidth, fullHeight, validWidth, validHeight;
    float intensity, style, localTone;
    uint32_t historyValid, hasMotion;
};

struct MotionPush {
    uint32_t motion_size[2];
    uint32_t depth_size[2];
    uint32_t net_size[2];
    uint32_t flags, pad;
    float to_net[2];
    float offset[2];
};

struct ComposePush {
    uint32_t size[2];
    float inv_size[2];
    float upper;
};

struct Net {
    nr::Geometry geometry{};
    std::unique_ptr<nr::Graph> graph;
    nr::Activation* features = nullptr;
};

// Shared across instances on the same VkDevice to avoid duplicating weights (141 MiB) and graphs.
struct Shared {
    std::mutex mu;
    VkDevice device = VK_NULL_HANDLE;
    uint32_t refs = 0;
    std::unique_ptr<vk::Context> ctx;
    std::unique_ptr<nr::Model> model;
    std::unique_ptr<nr::Kernels> kernels;
    std::map<std::pair<uint32_t, uint32_t>, std::shared_ptr<Net>> nets;

    // Everything below holds references into ctx: it goes first.
    void release() {
        nets.clear();
        kernels.reset();
        model.reset();
        ctx.reset();
        device = VK_NULL_HANDLE;
        refs = 0;
    }
};

Shared& shared() {
    static Shared s;
    return s;
}

uint32_t find_mem(VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags req) {
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & req) == req) return i;
    return UINT32_MAX;
}

Image make_image(VkPhysicalDevice phys, VkDevice dev, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage) {
    Image img;
    img.format = fmt;
    img.width = w;
    img.height = h;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev, &ci, nullptr, &img.image) != VK_SUCCESS) return {};
    VkMemoryRequirements mr{};
    vkGetImageMemoryRequirements(dev, img.image, &mr);
    uint32_t type = find_mem(phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) { vkDestroyImage(dev, img.image, nullptr); return {}; }
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = type;
    if (vkAllocateMemory(dev, &ai, nullptr, &img.memory) != VK_SUCCESS) { vkDestroyImage(dev, img.image, nullptr); return {}; }
    if (vkBindImageMemory(dev, img.image, img.memory, 0) != VK_SUCCESS) {
        vkDestroyImage(dev, img.image, nullptr);
        vkFreeMemory(dev, img.memory, nullptr);
        return {};
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(dev, &vi, nullptr, &img.view) != VK_SUCCESS) {
        vkDestroyImage(dev, img.image, nullptr);
        vkFreeMemory(dev, img.memory, nullptr);
        return {};
    }
    return img;
}

void drop_image(VkDevice dev, Image& img) {
    if (img.view) vkDestroyImageView(dev, img.view, nullptr);
    if (img.image) vkDestroyImage(dev, img.image, nullptr);
    if (img.memory) vkFreeMemory(dev, img.memory, nullptr);
    img = {};
}

void barrier_img(VkCommandBuffer cmd, VkImage img, VkImageLayout oldL, VkImageLayout newL, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = oldL;
    b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = {aspect, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void barrier_buf(VkCommandBuffer cmd) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

VkPipeline make_pipe(VkDevice dev, VkPipelineLayout layout, const uint32_t* words, size_t bytes) {
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = bytes;
    mi.pCode = words;
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(dev, &mi, nullptr, &mod) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = mod;
    ci.stage.pName = "main";
    ci.layout = layout;
    VkPipeline p = VK_NULL_HANDLE;
    vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p);
    vkDestroyShaderModule(dev, mod, nullptr);
    return p;
}

struct ExtView {
    VkImage image = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageView view = VK_NULL_HANDLE;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
};

VkImageView ensure_view(VkDevice dev, ExtView& slot, VkImage img, VkFormat fmt, VkImageAspectFlags aspect) {
    // Always rebuild the ring slot's view so recycled VkImage handles never return a stale view.
    if (slot.view) vkDestroyImageView(dev, slot.view, nullptr);
    slot = {img, fmt, VK_NULL_HANDLE, aspect};
    if (!img) return VK_NULL_HANDLE;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange = {aspect, 0, 1, 0, 1};
    if (vkCreateImageView(dev, &vi, nullptr, &slot.view) != VK_SUCCESS) slot.view = VK_NULL_HANDLE;
    return slot.view;
}

}  // namespace

struct ttt2_nr {
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    uint32_t width = 0, height = 0;
    uint32_t net_w = 0, net_h = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    bool temporal = true;
    bool has_history = false;
    uint32_t parity = 0;
    uint32_t frame_index = 0;
    ttt2_nr_controls controls{1.0f, 0, 1.0f, 1.0f};

    std::shared_ptr<Net> net;

    Image small_in, small_out, full_copy, full_out, history[2], net_motion, net_depth, standin_1x1;
    static constexpr uint32_t kRing = 16;
    uint32_t ring_idx = 0;
    VkDescriptorPool pools[kRing]{};
    ExtView ext_motion[kRing]{};
    ExtView ext_depth[kRing]{};
    VkSampler linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE;

    VkDescriptorSetLayout pre_layout = VK_NULL_HANDLE, comp_layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout motion_layout = VK_NULL_HANDLE, compose_layout = VK_NULL_HANDLE;
    VkPipelineLayout pre_pl = VK_NULL_HANDLE, comp_pl = VK_NULL_HANDLE;
    VkPipelineLayout motion_pl = VK_NULL_HANDLE, compose_pl = VK_NULL_HANDLE;
    VkPipeline pre_pipe = VK_NULL_HANDLE, comp_pipe = VK_NULL_HANDLE;
    VkPipeline motion_pipe = VK_NULL_HANDLE, compose_pipe = VK_NULL_HANDLE;
};

extern "C" {

TTT2_NR_API uint32_t ttt2_nr_abi(void) { return TTT2_NR_ABI_VERSION; }

TTT2_NR_API int ttt2_nr_supported(VkInstance inst, VkPhysicalDevice phys, PFN_vkGetInstanceProcAddr gipa, char* why,
                                  size_t why_len) {
    std::string msg;
    if (ttt2nr_nv::device_supported(inst, phys, gipa, &msg)) return 1;
    write_why(why, why_len, msg);
    return 0;
}

TTT2_NR_API int ttt2_nr_patch_device_create(VkInstance inst, VkPhysicalDevice phys, PFN_vkGetInstanceProcAddr gipa,
                                            VkDeviceCreateInfo* info) {
    std::string msg;
    return ttt2nr_nv::patch_device_create(inst, phys, gipa, info, &msg) ? 1 : 0;
}

TTT2_NR_API ttt2_nr* ttt2_nr_create(const ttt2_nr_host* host, const ttt2_nr_config* cfg, char* why, size_t why_len) {
    if (!host || !cfg || host->abi_version != TTT2_NR_ABI_VERSION) {
        write_why(why, why_len, "bad host/config or ABI mismatch");
        return nullptr;
    }
    if (!cfg->weights_file || !cfg->root) {
        write_why(why, why_len, "missing root or weights_file");
        return nullptr;
    }

    namespace fs = std::filesystem;
    fs::path root(cfg->root);
    fs::path ptx_dir = root / "ptx";
    fs::path shader_dir = root / "shaders";
    fs::path weights_path(cfg->weights_file);
    fs::path model_dir = fs::is_directory(weights_path) ? weights_path : weights_path.parent_path();

    setenv("DLSS5VK_PTX_DIR", ptx_dir.c_str(), 1);
    // Default to the GLSL cooperative-matrix route (overwrite=0 so env overrides still work):
    // VK_NV_cuda_kernel_launch PTX hits Xid 13 inside TTT2's command buffer on RTX 4060 (620.85.02).
    for (const char* var : {"DLSS5VK_PTX_GEMM", "DLSS5VK_PTX_GEMMT", "DLSS5VK_PTX_GEMMV", "DLSS5VK_PTX_BLOCK32",
                            "DLSS5VK_PTX_FFN", "DLSS5VK_PTX_QKV", "DLSS5VK_PTX_ATTN", "DLSS5VK_ATTN_STREAM",
                            "DLSS5VK_CHAIN", "DLSS5VK_VIT_CHAIN"}) {
        setenv(var, "0", 0);
    }
    setenv("DLSS5VK_NO_PTX_MLP", "1", 0);

    auto inst = std::make_unique<ttt2_nr>();
    inst->device = host->device;
    inst->physical = host->physical;
    inst->width = cfg->width;
    inst->height = cfg->height;
    inst->format = cfg->format;
    const float scale = (cfg->model_scale > 0.05f && cfg->model_scale <= 1.0f) ? cfg->model_scale : 1.0f;
    inst->net_h = std::max(64u, static_cast<uint32_t>(std::lround(cfg->height * scale)) & ~15u);
    const float aspect = (cfg->aspect > 0.1f) ? cfg->aspect : (float)cfg->width / (float)cfg->height;
    inst->net_w = std::max(64u, static_cast<uint32_t>(std::lround(inst->net_h * aspect)) & ~15u);
    inst->controls.intensity = cfg->intensity;
    if (cfg->style >= 0 && cfg->style <= 2) {
        inst->controls.style = cfg->style;
    } else if (const char* es = std::getenv("TTT2_NR_STYLE")) {
        inst->controls.style = std::clamp(std::atoi(es), 0, 2);
    }
    const auto envf = [](const char* name, float otherwise) {
        const char* v = std::getenv(name);
        if (!v || !*v) return otherwise;
        const float f = std::strtof(v, nullptr);
        return std::isfinite(f) ? std::clamp(f, 0.0f, 2.0f) : otherwise;
    };
    inst->controls.tone = envf("TTT2_NR_TONE", inst->controls.tone);
    inst->controls.structure = envf("TTT2_NR_STRUCTURE", inst->controls.structure);
    if (const char* et = std::getenv("TTT2_NR_TEMPORAL")) inst->temporal = std::strcmp(et, "off") != 0;

    if (host->queue_lock) host->queue_lock(host->user);
    try {
        auto& s = shared();
        std::lock_guard<std::mutex> lock(s.mu);
        if (!s.ctx || s.device != host->device) {
            s.release();
            s.device = host->device;
            s.ctx = std::make_unique<vk::Context>(host->instance, host->physical, host->device, host->queue_family, 0);
            s.model = std::make_unique<nr::Model>(*s.ctx, model_dir.string(), false);
            s.kernels = std::make_unique<nr::Kernels>(*s.ctx, shader_dir.string());
            s.kernels->setSiluTable(ref::siluTable());
            log_msg(host, "ttt2_nr_nvidia: loaded OpenDLSS-NR model from %s (%ux%u net %ux%u)",
                    model_dir.c_str(), inst->width, inst->height, inst->net_w, inst->net_h);
        }
        const auto key = std::make_pair(inst->net_w, inst->net_h);
        if (auto it = s.nets.find(key); it != s.nets.end()) {
            inst->net = it->second;
            log_msg(host, "ttt2_nr_nvidia: reusing cached graph for %ux%u (net %ux%u)", inst->width, inst->height,
                    inst->net_w, inst->net_h);
        } else {
            auto net = std::make_shared<Net>();
            net->geometry = nr::Geometry::fromValid(inst->net_w, inst->net_h);
            net->graph = std::make_unique<nr::Graph>(*s.ctx, *s.model, *s.kernels, net->geometry,
                                                     nr::Graph::Options{.fusedBlocks = true});
            const uint32_t full_rows = net->geometry.fullWidth * net->geometry.fullHeight;
            net->features = net->graph->allocate("ttt2 input features", full_rows, 16, nr::Format::F32);
            s.ctx->fillZero(net->features->buffer);
            // Warm up lazy weight uploads, PTX modules, pipelines, and sync buffers HERE under queue_lock
            // so ttt2_nr_record() strictly records into the host command buffer with zero submits/waits.
            s.ctx->resetDescriptorPool();
            {
                VkCommandBuffer warm_cmd = s.ctx->beginCommands();
                barrier_buf(warm_cmd);
                net->graph->record(warm_cmd, *net->features);
                s.ctx->endAndSubmit(warm_cmd, true);
            }
            if (auto t = s.kernels->chainTimeouts(); t.waits != 0) {
                log_msg(host, "ttt2_nr_nvidia: warmup chain timeout (%u waits at %s); falling back", t.waits,
                        t.counter.c_str());
                s.kernels->resetChainTimeouts();
            }
            s.nets.emplace(key, net);
            inst->net = std::move(net);
        }
        ++s.refs;
    } catch (const std::exception& e) {
        {
            auto& s = shared();
            std::lock_guard<std::mutex> lock(s.mu);
            if (s.refs == 0) s.release(); // else the next create would find a ctx without a model
        }
        if (host->queue_unlock) host->queue_unlock(host->user);
        write_why(why, why_len, std::string("OpenDLSS-NR init failed: ") + e.what());
        return nullptr;
    }
    if (host->queue_unlock) host->queue_unlock(host->user);

    // Internal images
    const VkImageUsageFlags rw = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    inst->small_in = make_image(host->physical, host->device, inst->net_w, inst->net_h, VK_FORMAT_R8G8B8A8_UNORM, rw);
    inst->small_out = make_image(host->physical, host->device, inst->net_w, inst->net_h, VK_FORMAT_R8G8B8A8_UNORM, rw);
    inst->full_copy = make_image(host->physical, host->device, inst->width, inst->height, cfg->format, rw);
    inst->full_out = make_image(host->physical, host->device, inst->width, inst->height, cfg->format, rw);
    inst->history[0] = make_image(host->physical, host->device, inst->net_w, inst->net_h, VK_FORMAT_R16G16B16A16_SFLOAT, rw);
    inst->history[1] = make_image(host->physical, host->device, inst->net_w, inst->net_h, VK_FORMAT_R16G16B16A16_SFLOAT, rw);
    inst->net_motion = make_image(host->physical, host->device, inst->net_w, inst->net_h, VK_FORMAT_R16G16_SFLOAT, rw);
    inst->net_depth = make_image(host->physical, host->device, inst->net_w, inst->net_h, VK_FORMAT_R32_SFLOAT, rw);
    inst->standin_1x1 = make_image(host->physical, host->device, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    if (!inst->small_in.image || !inst->small_out.image || !inst->full_copy.image || !inst->full_out.image ||
        !inst->history[0].image || !inst->history[1].image || !inst->net_motion.image || !inst->net_depth.image ||
        !inst->standin_1x1.image) {
        write_why(why, why_len, "failed to allocate internal NR images (out of VRAM?)");
        ttt2_nr_destroy(inst.release());
        return nullptr;
    }

    // Samplers
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    bool made = vkCreateSampler(host->device, &si, nullptr, &inst->linear) == VK_SUCCESS;
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    made = made && vkCreateSampler(host->device, &si, nullptr, &inst->nearest) == VK_SUCCESS;

    auto make_layout = [&](std::initializer_list<VkDescriptorSetLayoutBinding> bindings, uint32_t pc_bytes,
                           VkDescriptorSetLayout& dsl, VkPipelineLayout& pl) {
        VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        di.bindingCount = static_cast<uint32_t>(bindings.size());
        di.pBindings = bindings.begin();
        made = made && vkCreateDescriptorSetLayout(host->device, &di, nullptr, &dsl) == VK_SUCCESS;
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, pc_bytes};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = 1;
        li.pSetLayouts = &dsl;
        li.pushConstantRangeCount = 1;
        li.pPushConstantRanges = &pcr;
        made = made && vkCreatePipelineLayout(host->device, &li, nullptr, &pl) == VK_SUCCESS;
    };

    const VkShaderStageFlags cs = VK_SHADER_STAGE_COMPUTE_BIT;
    make_layout({{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, cs}},
                sizeof(PrePush), inst->pre_layout, inst->pre_pl);
    make_layout({{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, cs},
                 {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, cs},
                 {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, cs}},
                sizeof(CompPush), inst->comp_layout, inst->comp_pl);
    make_layout({{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, cs},
                 {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, cs}},
                sizeof(MotionPush), inst->motion_layout, inst->motion_pl);
    make_layout({{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, cs},
                 {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, cs}},
                sizeof(ComposePush), inst->compose_layout, inst->compose_pl);

    if (!made) {
        write_why(why, why_len, "failed to create samplers or layouts");
        ttt2_nr_destroy(inst.release());
        return nullptr;
    }

    inst->pre_pipe = make_pipe(host->device, inst->pre_pl, ttt2_nr_nv_preprocess_spv, sizeof(ttt2_nr_nv_preprocess_spv));
    inst->comp_pipe = make_pipe(host->device, inst->comp_pl, ttt2_nr_nv_composite_spv, sizeof(ttt2_nr_nv_composite_spv));
    inst->motion_pipe = make_pipe(host->device, inst->motion_pl, ttt2_nr_motion_spv, sizeof(ttt2_nr_motion_spv));
    inst->compose_pipe = make_pipe(host->device, inst->compose_pl, ttt2_nr_compose_spv, sizeof(ttt2_nr_compose_spv));

    VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 16},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16},
    };
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pi.maxSets = 16;
    pi.poolSizeCount = 3;
    pi.pPoolSizes = sizes;
    for (uint32_t i = 0; i < ttt2_nr::kRing; ++i)
        made = made && vkCreateDescriptorPool(host->device, &pi, nullptr, &inst->pools[i]) == VK_SUCCESS;

    if (!made || !inst->pre_pipe || !inst->comp_pipe || !inst->motion_pipe || !inst->compose_pipe) {
        write_why(why, why_len, "failed to create descriptor pools or helper compute pipelines");
        ttt2_nr_destroy(inst.release());
        return nullptr;
    }
    return inst.release();
}

TTT2_NR_API void ttt2_nr_set_controls(ttt2_nr* inst, const ttt2_nr_controls* c) {
    if (!inst || !c) return;
    inst->controls.intensity = std::clamp(c->intensity, 0.0f, 2.0f);
    inst->controls.style = std::clamp(c->style, 0, 2);
    inst->controls.tone = std::clamp(c->tone, 0.0f, 2.0f);
    inst->controls.structure = std::clamp(c->structure, 0.0f, 2.0f);
}

static int record_frame(ttt2_nr* inst, VkCommandBuffer cmd, const ttt2_nr_frame* frame) {
    if (!inst || !cmd || !frame || !frame->colour.image) return 0;

    auto& s = shared();
    std::lock_guard<std::mutex> lock(s.mu);
    if (!s.ctx || !inst->net || !inst->net->graph) return 0;

    s.ctx->resetDescriptorPool();
    const uint32_t slot = inst->ring_idx;
    inst->ring_idx = (inst->ring_idx + 1u) % ttt2_nr::kRing;
    VkDescriptorPool cur_pool = inst->pools[slot];
    vkResetDescriptorPool(inst->device, cur_pool, 0);
    // Ensure previous frame's writes to history/internal images are visible before reading them.
    barrier_buf(cmd);

    // Ensure internal images are in GENERAL
    auto init_general = [&](Image& im) {
        if (im.layout != VK_IMAGE_LAYOUT_GENERAL) {
            barrier_img(cmd, im.image, im.layout, VK_IMAGE_LAYOUT_GENERAL);
            im.layout = VK_IMAGE_LAYOUT_GENERAL;
        }
    };
    init_general(inst->small_in);
    init_general(inst->small_out);
    init_general(inst->full_copy);
    init_general(inst->full_out);
    init_general(inst->history[0]);
    init_general(inst->history[1]);
    init_general(inst->net_motion);
    init_general(inst->net_depth);
    init_general(inst->standin_1x1);

    const VkImageLayout col_layout = frame->colour.layout;
    if (col_layout != VK_IMAGE_LAYOUT_GENERAL) barrier_img(cmd, frame->colour.image, col_layout, VK_IMAGE_LAYOUT_GENERAL);

    // Clamp input & output copies to the smaller of instance and frame extent.
    const uint32_t copy_w = std::min(inst->width, frame->colour.width);
    const uint32_t copy_h = std::min(inst->height, frame->colour.height);

    // 1. Copy full colour -> full_copy, and blit full colour -> small_in (net_w x net_h)
    {
        VkImageCopy cp{};
        cp.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        cp.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        cp.extent = {copy_w, copy_h, 1};
        vkCmdCopyImage(cmd, frame->colour.image, VK_IMAGE_LAYOUT_GENERAL, inst->full_copy.image, VK_IMAGE_LAYOUT_GENERAL, 1, &cp);

        VkImageBlit bl{};
        bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bl.srcOffsets[1] = {static_cast<int32_t>(copy_w), static_cast<int32_t>(copy_h), 1};
        bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bl.dstOffsets[1] = {static_cast<int32_t>(inst->net_w), static_cast<int32_t>(inst->net_h), 1};
        vkCmdBlitImage(cmd, frame->colour.image, VK_IMAGE_LAYOUT_GENERAL, inst->small_in.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                       &bl, VK_FILTER_LINEAR);
    }

    auto alloc_set = [&](VkDescriptorSetLayout dsl) {
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = cur_pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &dsl;
        vkAllocateDescriptorSets(inst->device, &ai, &set);
        return set;
    };

    const VkImageView mv_v = frame->motion.image ? ensure_view(inst->device, inst->ext_motion[slot], frame->motion.image,
                                                               frame->motion.format, VK_IMAGE_ASPECT_COLOR_BIT)
                                                 : VK_NULL_HANDLE;
    const bool has_motion = mv_v != VK_NULL_HANDLE;
    if (has_motion) {
        VkImageView dp_v = frame->depth.image ? ensure_view(inst->device, inst->ext_depth[slot], frame->depth.image,
                                                            frame->depth.format, VK_IMAGE_ASPECT_DEPTH_BIT)
                                              : VK_NULL_HANDLE;
        const bool has_depth = dp_v != VK_NULL_HANDLE;
        if (!has_depth) dp_v = inst->standin_1x1.view;
        VkDescriptorSet set = alloc_set(inst->motion_layout);
        VkDescriptorImageInfo imgs[4] = {
            {inst->nearest, mv_v, frame->motion.layout},
            {inst->nearest, dp_v, has_depth ? frame->depth.layout : VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, inst->net_motion.view, VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, inst->net_depth.view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkWriteDescriptorSet w[4]{};
        for (int i = 0; i < 4; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = (i < 2) ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[i].pImageInfo = &imgs[i];
        }
        vkUpdateDescriptorSets(inst->device, 4, w, 0, nullptr);
        MotionPush mp{};
        mp.motion_size[0] = frame->motion.width;
        mp.motion_size[1] = frame->motion.height;
        mp.depth_size[0] = has_depth ? frame->depth.width : 0;
        mp.depth_size[1] = has_depth ? frame->depth.height : 0;
        mp.net_size[0] = inst->net_w;
        mp.net_size[1] = inst->net_h;
        mp.flags = (has_depth ? 1u : 0u) | (frame->depth_inverted ? 2u : 0u);
        mp.to_net[0] = frame->motion_scale_x * inst->net_w;
        mp.to_net[1] = frame->motion_scale_y * inst->net_h;
        mp.offset[0] = frame->motion_offset_x;
        mp.offset[1] = frame->motion_offset_y;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->motion_pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->motion_pl, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, inst->motion_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(mp), &mp);
        vkCmdDispatch(cmd, (inst->net_w + 7) / 8, (inst->net_h + 7) / 8, 1);
    }
    barrier_img(cmd, inst->small_in.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    if (has_motion) barrier_img(cmd, inst->net_motion.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);

    const uint32_t prev_idx = inst->parity ^ 1u;
    const uint32_t curr_idx = inst->parity;
    const bool use_hist = inst->temporal && inst->has_history && !frame->reset && has_motion;

    // 2. Preprocess -> features buffer
    {
        VkDescriptorSet set = alloc_set(inst->pre_layout);
        VkDescriptorImageInfo imgs[3] = {
            {inst->nearest, inst->small_in.view, VK_IMAGE_LAYOUT_GENERAL},
            {inst->linear, inst->history[prev_idx].view, VK_IMAGE_LAYOUT_GENERAL},
            {inst->nearest, inst->net_motion.view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkDescriptorBufferInfo bi{inst->net->features->buffer.buffer, 0, inst->net->features->buffer.size};
        VkWriteDescriptorSet w[4]{};
        for (int i = 0; i < 3; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[i].pImageInfo = &imgs[i];
        }
        w[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[3].dstSet = set;
        w[3].dstBinding = 3;
        w[3].descriptorCount = 1;
        w[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[3].pBufferInfo = &bi;
        vkUpdateDescriptorSets(inst->device, 4, w, 0, nullptr);
        PrePush pp{inst->net->geometry.fullWidth, inst->net->geometry.fullHeight, inst->net_w, inst->net_h,
                   static_cast<float>(inst->controls.style), inst->controls.tone, inst->controls.structure,
                   use_hist ? 1u : 0u, has_motion ? 1u : 0u, inst->frame_index};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->pre_pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->pre_pl, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, inst->pre_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pp), &pp);
        vkCmdDispatch(cmd, (inst->net->geometry.fullWidth + 7) / 8, (inst->net->geometry.fullHeight + 7) / 8, 1);
    }
    barrier_buf(cmd);

    // 3. Run OpenDLSS-NR 71-block network graph (guard against previous graph's counter writes)
    barrier_buf(cmd);
    inst->net->graph->record(cmd, *inst->net->features);
    barrier_buf(cmd);

    // 4. Composite head -> small_out + history[curr_idx]
    {
        VkDescriptorSet set = alloc_set(inst->comp_layout);
        const auto& head = inst->net->graph->head();
        VkDescriptorImageInfo imgs[5] = {
            {inst->nearest, inst->small_in.view, VK_IMAGE_LAYOUT_GENERAL},
            {inst->linear, inst->history[prev_idx].view, VK_IMAGE_LAYOUT_GENERAL},
            {inst->nearest, inst->net_motion.view, VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, inst->small_out.view, VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, inst->history[curr_idx].view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkDescriptorBufferInfo bi{head.buffer.buffer, 0, head.buffer.size};
        VkWriteDescriptorSet w[6]{};
        for (int i = 0; i < 3; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[i].pImageInfo = &imgs[i];
        }
        w[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[3].dstSet = set;
        w[3].dstBinding = 3;
        w[3].descriptorCount = 1;
        w[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[3].pBufferInfo = &bi;
        for (int i = 4; i < 6; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[i].pImageInfo = &imgs[i - 1];
        }
        vkUpdateDescriptorSets(inst->device, 6, w, 0, nullptr);
        CompPush cp{inst->net->geometry.fullWidth, inst->net->geometry.fullHeight, inst->net_w, inst->net_h,
                    inst->controls.intensity, static_cast<float>(inst->controls.style), inst->controls.tone,
                    use_hist ? 1u : 0u, has_motion ? 1u : 0u};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->comp_pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->comp_pl, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, inst->comp_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cp), &cp);
        vkCmdDispatch(cmd, (inst->net_w + 7) / 8, (inst->net_h + 7) / 8, 1);
    }
    barrier_img(cmd, inst->small_out.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);

    // 5. Delta-compose full_copy + (small_out - small_in) into full_out, then copy onto frame->colour.
    {
        barrier_img(cmd, inst->full_copy.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        barrier_img(cmd, inst->small_in.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        VkDescriptorSet set = alloc_set(inst->compose_layout);
        VkDescriptorImageInfo imgs[4] = {
            {inst->nearest, inst->full_copy.view, VK_IMAGE_LAYOUT_GENERAL},
            {inst->linear, inst->small_in.view, VK_IMAGE_LAYOUT_GENERAL},
            {inst->linear, inst->small_out.view, VK_IMAGE_LAYOUT_GENERAL},
            {VK_NULL_HANDLE, inst->full_out.view, VK_IMAGE_LAYOUT_GENERAL},
        };
        VkWriteDescriptorSet w[4]{};
        for (int i = 0; i < 4; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = (i < 3) ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[i].pImageInfo = &imgs[i];
        }
        vkUpdateDescriptorSets(inst->device, 4, w, 0, nullptr);
        ComposePush cp{{copy_w, copy_h}, {1.0f / static_cast<float>(copy_w), 1.0f / static_cast<float>(copy_h)}, 1.0f};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->compose_pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, inst->compose_pl, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, inst->compose_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cp), &cp);
        vkCmdDispatch(cmd, (copy_w + 7) / 8, (copy_h + 7) / 8, 1);

        barrier_img(cmd, inst->full_out.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        VkImageCopy out_cp{};
        out_cp.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        out_cp.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        out_cp.extent = {copy_w, copy_h, 1};
        vkCmdCopyImage(cmd, inst->full_out.image, VK_IMAGE_LAYOUT_GENERAL, frame->colour.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                       &out_cp);
    }

    if (col_layout != VK_IMAGE_LAYOUT_GENERAL) barrier_img(cmd, frame->colour.image, VK_IMAGE_LAYOUT_GENERAL, col_layout);

    inst->parity ^= 1u;
    inst->has_history = has_motion;
    inst->frame_index++;
    return 1;
}

TTT2_NR_API int ttt2_nr_record(ttt2_nr* inst, VkCommandBuffer cmd, const ttt2_nr_frame* frame) {
    try {
        return record_frame(inst, cmd, frame);
    } catch (...) {
        return 0; // the host turns the network off
    }
}

TTT2_NR_API void ttt2_nr_destroy(ttt2_nr* inst) {
    if (!inst) return;
    VkDevice dev = inst->device;
    inst->net.reset();
    for (uint32_t i = 0; i < ttt2_nr::kRing; ++i) {
        if (inst->ext_motion[i].view) vkDestroyImageView(dev, inst->ext_motion[i].view, nullptr);
        if (inst->ext_depth[i].view) vkDestroyImageView(dev, inst->ext_depth[i].view, nullptr);
    }
    drop_image(dev, inst->small_in);
    drop_image(dev, inst->small_out);
    drop_image(dev, inst->full_copy);
    drop_image(dev, inst->full_out);
    drop_image(dev, inst->history[0]);
    drop_image(dev, inst->history[1]);
    drop_image(dev, inst->net_motion);
    drop_image(dev, inst->net_depth);
    drop_image(dev, inst->standin_1x1);
    if (inst->linear) vkDestroySampler(dev, inst->linear, nullptr);
    if (inst->nearest) vkDestroySampler(dev, inst->nearest, nullptr);
    if (inst->pre_pipe) vkDestroyPipeline(dev, inst->pre_pipe, nullptr);
    if (inst->comp_pipe) vkDestroyPipeline(dev, inst->comp_pipe, nullptr);
    if (inst->motion_pipe) vkDestroyPipeline(dev, inst->motion_pipe, nullptr);
    if (inst->compose_pipe) vkDestroyPipeline(dev, inst->compose_pipe, nullptr);
    if (inst->pre_pl) vkDestroyPipelineLayout(dev, inst->pre_pl, nullptr);
    if (inst->comp_pl) vkDestroyPipelineLayout(dev, inst->comp_pl, nullptr);
    if (inst->motion_pl) vkDestroyPipelineLayout(dev, inst->motion_pl, nullptr);
    if (inst->compose_pl) vkDestroyPipelineLayout(dev, inst->compose_pl, nullptr);
    if (inst->pre_layout) vkDestroyDescriptorSetLayout(dev, inst->pre_layout, nullptr);
    if (inst->comp_layout) vkDestroyDescriptorSetLayout(dev, inst->comp_layout, nullptr);
    if (inst->motion_layout) vkDestroyDescriptorSetLayout(dev, inst->motion_layout, nullptr);
    if (inst->compose_layout) vkDestroyDescriptorSetLayout(dev, inst->compose_layout, nullptr);
    for (uint32_t i = 0; i < ttt2_nr::kRing; ++i)
        if (inst->pools[i]) vkDestroyDescriptorPool(dev, inst->pools[i], nullptr);
    delete inst;

    auto& s = shared();
    std::lock_guard<std::mutex> lock(s.mu);
    if (s.refs > 0 && --s.refs == 0) {
        s.release();
    }
}

TTT2_NR_API void ttt2_nr_unload(void) { ttt2nr_nv::free_patch_memory(); }

}  // extern "C"
