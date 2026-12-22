// Snapdragon GSR 1 on a real GPU, without the game (not a ctest: it needs a GPU; run it by hand):
//
//   gsr1_smoke [--size WxH] [--to WxH] [--bench N] [--jpg <file>] [--allow-cpu]
//
// Its own small Vulkan device draws a hard picture (flat grounds, faint steps of 1 to 12 in 255, noise, thin lines,
// discs, text-like bars) from --size (960x540) to --to (1920x1080) with the game's shader (half floats), the same
// in full floats, without the edges' direction, and with a bilinear stretch, and reads each back. GSR 1 may change a
// channel by at most 23 of 255 against the stretch: more is a broken pixel, and there must be none (exit 1).
// --bench N: each drawn N times in one submission, its GPU time a draw. --jpg writes a crop of each side by side,
// 3x. Exit 77 without a GPU.
#include "gpu/vulkan/gsr1.h"

#include <shaderc/shaderc.h>
#include <vulkan/vulkan.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace cafe::gpu::vk;

namespace {

#define VK_CHECK(call)                                                                                             \
    do {                                                                                                           \
        if (const VkResult r_ = (call); r_ != VK_SUCCESS) {                                                        \
            std::fprintf(stderr, "gsr1_smoke: %s: VkResult %d\n", #call, static_cast<int>(r_));                    \
            std::exit(1);                                                                                          \
        }                                                                                                          \
    } while (0)

const char* const kVertex = R"(#version 460
layout(location = 0) out vec4 at;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    at = vec4(p, 0.0, 0.0);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
const char* const kStretch = R"(#version 460
layout(set = 0, binding = 1) uniform sampler2D picture;
layout(location = 0) in vec4 at;
layout(location = 0) out vec4 colour;
void main() { colour = textureLod(picture, at.xy, 0.0); }
)";

std::vector<uint32_t> compile(const char* source, shaderc_shader_kind kind) {
    const shaderc_compiler_t compiler = shaderc_compiler_initialize();
    const shaderc_compilation_result_t r =
        shaderc_compile_into_spv(compiler, source, std::strlen(source), kind, "smoke", "main", nullptr);
    if (shaderc_result_get_compilation_status(r) != shaderc_compilation_status_success) {
        std::fprintf(stderr, "gsr1_smoke: %s\n", shaderc_result_get_error_message(r));
        std::exit(1);
    }
    const uint32_t* w = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(r));
    std::vector<uint32_t> code(w, w + shaderc_result_get_length(r) / 4);
    shaderc_result_release(r);
    shaderc_compiler_release(compiler);
    return code;
}

VkPhysicalDevice physical;
VkDevice device;

uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags flags) {
    VkPhysicalDeviceMemoryProperties p;
    vkGetPhysicalDeviceMemoryProperties(physical, &p);
    for (uint32_t i = 0; i < p.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) && (p.memoryTypes[i].propertyFlags & flags) == flags) return i;
    }
    std::fprintf(stderr, "gsr1_smoke: no memory type\n");
    std::exit(1);
}

struct Picture {
    VkImage image;
    VkImageView view;
};
Picture picture(uint32_t w, uint32_t h, VkImageUsageFlags usage) {
    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {w, h, 1};
    ici.mipLevels = ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.usage = usage;
    Picture p;
    VK_CHECK(vkCreateImage(device, &ici, nullptr, &p.image));
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(device, p.image, &need);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = need.size;
    mai.memoryTypeIndex = memory_type(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory memory;
    VK_CHECK(vkAllocateMemory(device, &mai, nullptr, &memory));
    VK_CHECK(vkBindImageMemory(device, p.image, memory, 0));
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = p.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = ici.format;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(device, &vci, nullptr, &p.view));
    return p;
}

struct Bytes {
    VkBuffer buffer;
    uint8_t* mapped;
};
Bytes bytes(VkDeviceSize size) {
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    Bytes b;
    VK_CHECK(vkCreateBuffer(device, &bci, nullptr, &b.buffer));
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(device, b.buffer, &need);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = need.size;
    mai.memoryTypeIndex =
        memory_type(need.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory memory;
    VK_CHECK(vkAllocateMemory(device, &mai, nullptr, &memory));
    VK_CHECK(vkBindBufferMemory(device, b.buffer, memory, 0));
    void* p;
    VK_CHECK(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &p));
    b.mapped = static_cast<uint8_t*>(p);
    return b;
}

// The hard picture.
std::vector<uint8_t> scene(uint32_t w, uint32_t h) {
    std::vector<uint8_t> out(w * h * 4);
    uint32_t random = 12345;
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(w), v = static_cast<float>(y) / static_cast<float>(h);
            const int part = static_cast<int>(u * 4) + 4 * static_cast<int>(v * 2);
            int r = 0, g = 0, b = 0;
            const float cx = std::fmod(static_cast<float>(x), 40.0f) - 20, cy = std::fmod(static_cast<float>(y), 40.0f) - 20;
            switch (part) {
            case 0: r = g = b = 96 + static_cast<int>((x / 7 + y / 7) % 13); break;                         // faint steps
            case 1: random = random * 1664525 + 1013904223, r = random >> 24, g = (random >> 16) & 255, b = r; break;
            case 2: r = g = b = (x + y) % 9 == 0 ? 255 : 0; break;                                          // thin lines
            case 3: r = 220, g = cx * cx + cy * cy < 150 ? 210 : 30, b = 40; break;                         // discs
            case 4: r = g = b = (x / 2 + y / 2) % 2 != 0 ? 255 : 0; break;                                  // a checkerboard
            case 5: r = 10, g = x % 11 < 4 && y % 13 < 9 ? 250 : 12, b = 14; break;                         // bars
            case 6: r = g = b = 128 + (y % 5 == 0 ? 4 : 0); break;                                          // at the threshold
            default: r = static_cast<int>(u * 255), g = r, b = static_cast<int>(v * 255); break;            // a ramp
            }
            uint8_t* p = &out[(y * w + x) * 4];
            p[0] = static_cast<uint8_t>(r), p[1] = static_cast<uint8_t>(g), p[2] = static_cast<uint8_t>(b), p[3] = 255;
        }
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    uint32_t w = 960, h = 540, to_w = 1920, to_h = 1080, repeat = 0;
    const char* jpg = nullptr;
    bool allow_cpu = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* next = i + 1 < argc ? argv[i + 1] : "";
        if (a == "--size" && std::sscanf(next, "%ux%u", &w, &h) == 2) ++i;
        else if (a == "--to" && std::sscanf(next, "%ux%u", &to_w, &to_h) == 2) ++i;
        else if (a == "--bench") repeat = static_cast<uint32_t>(std::atoi(next)), ++i;
        else if (a == "--jpg") jpg = next, ++i;
        else if (a == "--allow-cpu") allow_cpu = true;
        else return std::fprintf(stderr, "gsr1_smoke: %s?\n", a.c_str()), 2;
    }
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ii.pApplicationInfo = &ai;
    VkInstance instance;
    if (vkCreateInstance(&ii, nullptr, &instance) != VK_SUCCESS) return 77;
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> all(count);
    vkEnumeratePhysicalDevices(instance, &count, all.data());
    VkPhysicalDeviceProperties props{};
    physical = VK_NULL_HANDLE;
    for (const VkPhysicalDevice p : all) {
        vkGetPhysicalDeviceProperties(p, &props);
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && !allow_cpu) continue;
        physical = p;
        break;
    }
    if (physical == VK_NULL_HANDLE) return std::fprintf(stderr, "gsr1_smoke: no GPU\n"), 77;
    std::printf("%s, %ux%u -> %ux%u\n", props.deviceName, w, h, to_w, to_h);
    const float priority = 1;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueCount = 1; // (family 0: graphics on every GPU known here)
    qci.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = f13.synchronization2 = VK_TRUE;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &f13;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    VK_CHECK(vkCreateDevice(physical, &dci, nullptr, &device));
    VkQueue queue;
    vkGetDeviceQueue(device, 0, 0, &queue);

    const Picture in = picture(w, h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    const Picture out = picture(to_w, to_h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    const Bytes source = bytes(VkDeviceSize{w} * h * 4), result = bytes(VkDeviceSize{to_w} * to_h * 4), block = bytes(256);
    const std::vector<uint8_t> drawn = scene(w, h);
    std::memcpy(source.mapped, drawn.data(), drawn.size());
    const float info[4] = {1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h), static_cast<float>(w), static_cast<float>(h)};
    std::memcpy(block.mapped, info, sizeof info);

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler;
    VK_CHECK(vkCreateSampler(device, &sci, nullptr, &sampler));
    const VkDescriptorSetLayoutBinding bindings[2] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.bindingCount = 2;
    dli.pBindings = bindings;
    VkDescriptorSetLayout set_layout;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &dli, nullptr, &set_layout));
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &set_layout;
    VkPipelineLayout layout;
    VK_CHECK(vkCreatePipelineLayout(device, &pli, nullptr, &layout));
    const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 1;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = sizes;
    VkDescriptorPool pool;
    VK_CHECK(vkCreateDescriptorPool(device, &dpi, nullptr, &pool));
    VkDescriptorSetAllocateInfo dsi{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsi.descriptorPool = pool;
    dsi.descriptorSetCount = 1;
    dsi.pSetLayouts = &set_layout;
    VkDescriptorSet set;
    VK_CHECK(vkAllocateDescriptorSets(device, &dsi, &set));
    const VkDescriptorBufferInfo buffer{block.buffer, 0, 16};
    const VkDescriptorImageInfo image{sampler, in.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet writes[2]{};
    for (uint32_t i = 0; i < 2; ++i) {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstSet = set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = bindings[i].descriptorType;
        if (i == 0) writes[i].pBufferInfo = &buffer;
        else writes[i].pImageInfo = &image;
    }
    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);

    const auto module = [&](const std::vector<uint32_t>& code) {
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = code.size() * 4;
        mci.pCode = code.data();
        VkShaderModule m;
        VK_CHECK(vkCreateShaderModule(device, &mci, nullptr, &m));
        return m;
    };
    const VkShaderModule vs = module(compile(kVertex, shaderc_vertex_shader));
    const auto pipeline = [&](const std::vector<uint32_t>& code) {
        const VkPipelineShaderStageCreateInfo stages[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, module(code), "main",
             nullptr}};
        const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        const VkViewport viewport{0, 0, static_cast<float>(to_w), static_cast<float>(to_h), 0, 1};
        const VkRect2D scissor{{0, 0}, {to_w, to_h}};
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        vp.pViewports = &viewport;
        vp.pScissors = &scissor;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blend;
        const VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1;
        ri.pColorAttachmentFormats = &format;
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
        gpi.layout = layout;
        VkPipeline p;
        VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpi, nullptr, &p));
        return p;
    };

    VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool commands;
    VK_CHECK(vkCreateCommandPool(device, &cpi, nullptr, &commands));
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = commands;
    cai.commandBufferCount = 1;
    VkCommandBuffer c;
    VK_CHECK(vkAllocateCommandBuffers(device, &cai, &c));
    VkQueryPoolCreateInfo qpi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qpi.queryCount = 2;
    VkQueryPool queries;
    VK_CHECK(vkCreateQueryPool(device, &qpi, nullptr, &queries));
    const auto barrier = [&](VkImageLayout from, VkImage which) {
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.oldLayout = from;
        b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.image = which;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.imageMemoryBarrierCount = 1;
        d.pImageMemoryBarriers = &b;
        vkCmdPipelineBarrier2(c, &d);
    };
    bool first = true;
    double ms = 0;
    const auto draw = [&](VkPipeline p, uint32_t times) {
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK_CHECK(vkBeginCommandBuffer(c, &bi));
        if (first) {
            barrier(VK_IMAGE_LAYOUT_UNDEFINED, in.image);
            barrier(VK_IMAGE_LAYOUT_UNDEFINED, out.image);
            VkBufferImageCopy up{};
            up.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            up.imageExtent = {w, h, 1};
            vkCmdCopyBufferToImage(c, source.buffer, in.image, VK_IMAGE_LAYOUT_GENERAL, 1, &up);
            barrier(VK_IMAGE_LAYOUT_GENERAL, in.image);
            first = false;
        }
        vkCmdResetQueryPool(c, queries, 0, 2);
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries, 0);
        for (uint32_t i = 0; i < times; ++i) {
            VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            ca.imageView = out.view;
            ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo pass{VK_STRUCTURE_TYPE_RENDERING_INFO};
            pass.renderArea = {{0, 0}, {to_w, to_h}};
            pass.layerCount = 1;
            pass.colorAttachmentCount = 1;
            pass.pColorAttachments = &ca;
            vkCmdBeginRendering(c, &pass);
            vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
            vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
            vkCmdDraw(c, 3, 1, 0, 0);
            vkCmdEndRendering(c);
            barrier(VK_IMAGE_LAYOUT_GENERAL, out.image);
        }
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries, 1);
        VkBufferImageCopy down{};
        down.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        down.imageExtent = {to_w, to_h, 1};
        vkCmdCopyImageToBuffer(c, out.image, VK_IMAGE_LAYOUT_GENERAL, result.buffer, 1, &down);
        VK_CHECK(vkEndCommandBuffer(c));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &c;
        VK_CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
        VK_CHECK(vkQueueWaitIdle(queue));
        uint64_t ts[2] = {};
        VK_CHECK(vkGetQueryPoolResults(device, queries, 0, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT));
        ms = static_cast<double>(ts[1] - ts[0]) * props.limits.timestampPeriod * 1e-6 / times;
        return std::vector<uint8_t>(result.mapped, result.mapped + VkDeviceSize{to_w} * to_h * 4);
    };

    struct Way {
        const char* name;
        VkPipeline pipeline;
        std::vector<uint8_t> shown;
    };
    std::vector<Way> ways;
    ways.push_back({"bilinear", pipeline(compile(kStretch, shaderc_fragment_shader)), {}});
    const struct {
        const char* name;
        gsr1::Options options;
    } shaders[] = {{"GSR 1", {true, true}}, {"GSR 1, full floats", {false, true}}, {"GSR 1, plain", {true, false}},
                   {"GSR 1, plain, full floats", {false, false}}};
    for (const auto& s : shaders) {
        std::string why;
        const std::vector<uint32_t> code = gsr1::fragment_code(s.options, why);
        if (code.empty()) return std::fprintf(stderr, "gsr1_smoke: %s: %s\n", s.name, why.c_str()), 1;
        ways.push_back({s.name, pipeline(code), {}});
    }
    int exit_code = 0;
    const int most = static_cast<int>(std::lround(gsr1::kMostChange * 255)) + 1; // (rounding to 8 bits)
    for (Way& way : ways) {
        way.shown = draw(way.pipeline, 1);
        uint64_t broken = 0, changed = 0;
        for (size_t i = 0; i < way.shown.size(); ++i) {
            const int d = std::abs(int{way.shown[i]} - int{ways[0].shown[i]});
            if (i % 4 != 3) broken += d > most, changed += d > 0;
        }
        std::printf("%-26s %8llu channels changed, %llu broken", way.name, static_cast<unsigned long long>(changed),
                    static_cast<unsigned long long>(broken));
        if (broken != 0) exit_code = 1;
        if (&way != &ways[0] && changed == 0) exit_code = 1; // (it did nothing)
        std::printf("\n");
    }
    if (repeat != 0) {
        for (const Way& way : ways) draw(way.pipeline, repeat); // (the clock up)
        for (int round = 0; round < 3; ++round) {
            for (const Way& way : ways) {
                draw(way.pipeline, repeat);
                std::printf("%-26s %.3f ms a draw\n", way.name, ms);
            }
        }
    }
    if (jpg != nullptr) {
        constexpr int kSide = 110, kZoom = 3;
        const int n = static_cast<int>(ways.size()), width = n * kSide * kZoom, height = 2 * kSide * kZoom;
        std::vector<uint8_t> sheet(static_cast<size_t>(width) * height * 3);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const int way = x / (kSide * kZoom), half = y / (kSide * kZoom);
                const int px = (half == 0 ? static_cast<int>(to_w) * 7 / 8 : static_cast<int>(to_w) * 3 / 8) - kSide / 2 +
                               x % (kSide * kZoom) / kZoom;
                const int py = (half == 0 ? static_cast<int>(to_h) / 4 : static_cast<int>(to_h) * 3 / 4) - kSide / 2 +
                               y % (kSide * kZoom) / kZoom;
                std::memcpy(&sheet[(static_cast<size_t>(y) * width + x) * 3],
                            &ways[static_cast<size_t>(way)].shown[(static_cast<size_t>(py) * to_w + px) * 4], 3);
            }
        }
        stbi_write_jpg(jpg, width, height, 3, sheet.data(), 90);
    }
    std::printf(exit_code == 0 ? "gsr1_smoke: passed\n" : "gsr1_smoke: FAILED\n");
    return exit_code;
}
