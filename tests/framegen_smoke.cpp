// The built-in FSR 3 frame generation on a real GPU, without the game (not a ctest: it needs a GPU; by hand):
//
//   framegen_smoke [--size WxH] [--render WxH] [--frames N] [--count 1-3] [--jpg <file>] [--time]
//
// Through load_builtin() and AMD's FFX API only, as the game: a context, then N frames (40) of a scene that moves: a
// patterned background sliding one way, a disc in front of it another way, and a HUD bar that stands still and is in
// the picture shown but not in the one without a HUD. After each frame the pictures between the last one and it are
// generated (--count: one, halfway; three, at a quarter, a half and three quarters). The last ones are compared with
// the same scene drawn at those times: closer than either neighbour and than the mean of the two, the disc in its
// place, the HUD as it was; after a reset the picture is the frame itself. --time: the GPU time of a frame's
// generation, submitted without a pause (no comparison). --jpg: last frame | generated | drawn there | this frame.
// Exit 0 when all holds, 1 when not, 77 without a GPU. The GPU: the first discrete one, or TTT2_SMOKE_GPU (a part
// of its name).
#include "gpu/vulkan/upscale_provider.h"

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

namespace upscale = cafe::gpu::vk::upscale;

namespace {

int failures = 0;
int validation_errors = 0;

#define VK_CHECK(call)                                                                \
    do {                                                                              \
        const VkResult result_ = (call);                                              \
        if (result_ != VK_SUCCESS) {                                                  \
            std::fprintf(stderr, "framegen_smoke: %s: %d\n", #call, int(result_));    \
            std::exit(1);                                                             \
        }                                                                             \
    } while (0)

void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failures;
}

VKAPI_ATTR VkBool32 VKAPI_CALL on_validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++validation_errors;
    if (validation_errors < 12) std::fprintf(stderr, "validation: %s\n", data->pMessage);
    return VK_FALSE;
}

void on_ffx_message(uint32_t type, const wchar_t* message) {
    std::fprintf(stderr, "FSR %s: %ls\n", type == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "warning", message);
}

// The scene at time `time` (frames). Displayed size: the picture (hud: with the bar); render size (motion != 0): the
// vectors, this frame's place to the last one's, in render pixels, and the depth.
constexpr const char* kScene = R"(#version 460
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0, rgba8) uniform writeonly image2D color_out;
layout(set = 0, binding = 1, rg16f) uniform writeonly image2D motion_out;
layout(set = 0, binding = 2, r32f) uniform writeonly image2D depth_out;
layout(push_constant) uniform Frame { ivec2 size; float time; int hud; int motion; float speed; } frame;
float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
void main() {
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= frame.size.x || p.y >= frame.size.y) return;
    vec2 at = (vec2(p) + 0.5) * 1080.0 / float(frame.size.y); // (a picture 1080 high)
    vec2 slide = vec2(6.0, 2.0) * frame.speed, move = vec2(-14.0, 5.0) * frame.speed;
    vec2 centre = vec2(1300.0, 420.0) + move * (frame.time - 40.0);
    bool disc = distance(at, centre) < 170.0;
    if (frame.motion != 0) {
        vec2 v = -(disc ? move : slide) * float(frame.size.y) / 1080.0;
        imageStore(motion_out, p, vec4(v, 0.0, 0.0));
        imageStore(depth_out, p, vec4(1.0 - 10.0 / (disc ? 300.0 : 3000.0)));
        return;
    }
    vec2 q = at - slide * frame.time;
    vec3 c = mix(vec3(0.1, 0.25, 0.45), vec3(0.8, 0.7, 0.5), noise(q / 40.0)) * (0.6 + 0.4 * noise(q / 9.0));
    if (disc) {
        vec2 d = (at - centre) / 30.0;
        c = mix(vec3(0.85, 0.2, 0.1), vec3(1.0, 0.9, 0.3), mod(floor(d.x) + floor(d.y), 2.0));
    }
    if (frame.hud != 0 && at.y > 60.0 && at.y < 110.0 && at.x > 100.0 && at.x < 900.0)
        c = at.x < 640.0 ? vec3(0.95, 0.85, 0.1) : vec3(0.05);
    imageStore(color_out, p, vec4(c, 1.0));
}
)";

struct Push {
    int32_t size[2];
    float time;
    int32_t hud, motion;
    float speed;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageCreateInfo info{};
};

struct Gpu {
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkQueue queue = VK_NULL_HANDLE;
} g;

uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(g.physical, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    std::fprintf(stderr, "framegen_smoke: no memory type\n");
    std::exit(1);
}

constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

Image make_image(uint32_t w, uint32_t h, VkFormat format) {
    Image im;
    im.info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    im.info.imageType = VK_IMAGE_TYPE_2D;
    im.info.format = format;
    im.info.extent = {w, h, 1};
    im.info.mipLevels = im.info.arrayLayers = 1;
    im.info.samples = VK_SAMPLE_COUNT_1_BIT;
    im.info.usage = kUsage;
    VK_CHECK(vkCreateImage(g.device, &im.info, nullptr, &im.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g.device, im.image, &req);
    const VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, req.size,
                                  memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    VkDeviceMemory memory;
    VK_CHECK(vkAllocateMemory(g.device, &ai, nullptr, &memory));
    VK_CHECK(vkBindImageMemory(g.device, im.image, memory, 0));
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(g.device, &vi, nullptr, &im.view));
    return im;
}

FfxApiResource resource(const Image& im) {
    return ffxApiGetResourceVK(reinterpret_cast<void*>(im.image), ffxApiGetImageResourceDescriptionVK(im.image, im.info, 0),
                               FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
}

void everything(VkCommandBuffer c) {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0,
                         nullptr);
}

} // namespace

int main(int argc, char** argv) {
    uint32_t w = 1920, h = 1080, rw = 640, rh = 360;
    int frames = 40, count = 1;
    const char* jpg = nullptr;
    bool timing = false;
    for (int i = 1; i < argc; ++i) {
        const bool more = i + 1 < argc;
        if (!std::strcmp(argv[i], "--size") && more) std::sscanf(argv[++i], "%ux%u", &w, &h);
        else if (!std::strcmp(argv[i], "--render") && more) std::sscanf(argv[++i], "%ux%u", &rw, &rh);
        else if (!std::strcmp(argv[i], "--frames") && more) frames = std::max(14, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--count") && more) count = std::clamp(std::atoi(argv[++i]), 1, 3);
        else if (!std::strcmp(argv[i], "--jpg") && more) jpg = argv[++i];
        else if (!std::strcmp(argv[i], "--time")) timing = true;
        else {
            std::fprintf(stderr, "usage: framegen_smoke [--size WxH] [--render WxH] [--frames N] [--count 1-3] "
                                 "[--jpg file] [--time]\n");
            return 2;
        }
    }

    uint32_t layer_count = 0;
    vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
    std::vector<VkLayerProperties> layers(layer_count);
    vkEnumerateInstanceLayerProperties(&layer_count, layers.data());
    bool validation = false;
    const char* const layer = "VK_LAYER_KHRONOS_validation";
    for (const VkLayerProperties& l : layers) validation |= !std::strcmp(l.layerName, layer);
    if (timing) validation = false;
    const char* const debug_utils = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    if (validation) {
        ici.enabledLayerCount = ici.enabledExtensionCount = 1;
        ici.ppEnabledLayerNames = &layer;
        ici.ppEnabledExtensionNames = &debug_utils;
    }
    VkInstance instance;
    if (vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS) {
        std::printf("framegen_smoke: no Vulkan: skipped\n");
        return 77;
    }
    if (validation) {
        const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        mi.pfnUserCallback = on_validation;
        VkDebugUtilsMessengerEXT messenger;
        VK_CHECK(create(instance, &mi, nullptr, &messenger));
    }
    uint32_t gpus = 0;
    vkEnumeratePhysicalDevices(instance, &gpus, nullptr);
    std::vector<VkPhysicalDevice> list(gpus);
    vkEnumeratePhysicalDevices(instance, &gpus, list.data());
    const char* want = std::getenv("TTT2_SMOKE_GPU");
    VkPhysicalDeviceProperties props{};
    int best = 0;
    for (VkPhysicalDevice d : list) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(d, &p);
        if (p.apiVersion < VK_API_VERSION_1_3 || p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) continue;
        const int rank = want != nullptr && std::strstr(p.deviceName, want) != nullptr ? 3
                         : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU        ? 2
                                                                                       : 1;
        if (rank > best) best = rank, g.physical = d, props = p;
    }
    if (g.physical == VK_NULL_HANDLE) {
        std::printf("framegen_smoke: no GPU: skipped\n");
        return 77;
    }
    // (What the game's device has on with an upscaler.)
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f13, {}};
    vkGetPhysicalDeviceFeatures2(g.physical, &f);
    VkPhysicalDeviceVulkan13Features e13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 e{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &e13, {}};
    e.features.shaderStorageImageExtendedFormats = f.features.shaderStorageImageExtendedFormats;
    e.features.shaderStorageImageReadWithoutFormat = f.features.shaderStorageImageReadWithoutFormat;
    e.features.shaderStorageImageWriteWithoutFormat = f.features.shaderStorageImageWriteWithoutFormat;
    e13.subgroupSizeControl = f13.subgroupSizeControl;
    e13.computeFullSubgroups = f13.computeFullSubgroups;
    uint32_t families = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g.physical, &families, nullptr);
    std::vector<VkQueueFamilyProperties> family(families);
    vkGetPhysicalDeviceQueueFamilyProperties(g.physical, &families, family.data());
    while (g.family < families && !(family[g.family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++g.family;
    const float priority = 1;
    const VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, g.family, 1, &priority};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &e;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    VK_CHECK(vkCreateDevice(g.physical, &dci, nullptr, &g.device));
    vkGetDeviceQueue(g.device, g.family, 0, &g.queue);
    std::printf("framegen_smoke: %s, %ux%u from %ux%u, %d between two frames, validation %s\n", props.deviceName, w, h, rw, rh,
                count, validation ? "on" : "off");

    // The scene's shader.
    VkDescriptorSetLayoutBinding bindings[3]{};
    for (uint32_t i = 0; i < 3; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, bindings};
    VkDescriptorSetLayout set_layout;
    VK_CHECK(vkCreateDescriptorSetLayout(g.device, &dli, nullptr, &set_layout));
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
    const VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &set_layout, 1, &range};
    VkPipelineLayout layout;
    VK_CHECK(vkCreatePipelineLayout(g.device, &pli, nullptr, &layout));
    shaderc_compiler_t compiler = shaderc_compiler_initialize();
    shaderc_compilation_result_t spv =
        shaderc_compile_into_spv(compiler, kScene, std::strlen(kScene), shaderc_compute_shader, "scene", "main", nullptr);
    if (shaderc_result_get_compilation_status(spv) != shaderc_compilation_status_success) {
        std::fprintf(stderr, "%s\n", shaderc_result_get_error_message(spv));
        return 1;
    }
    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mci.codeSize = shaderc_result_get_length(spv);
    mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(spv));
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(g.device, &mci, nullptr, &module));
    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    cpi.layout = layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateComputePipelines(g.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipeline));

    Image present = make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM), hudless = make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM);
    Image last = make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM), motion = make_image(rw, rh, VK_FORMAT_R16G16_SFLOAT);
    Image depth = make_image(rw, rh, VK_FORMAT_R32_SFLOAT);
    std::vector<Image> made, truth;
    for (int i = 0; i < count; ++i) {
        made.push_back(make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM));
        truth.push_back(make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM));
    }
    std::vector<Image*> targets = {&present, &hudless, &last};
    for (Image& t : truth) targets.push_back(&t);
    const uint32_t sets = static_cast<uint32_t>(targets.size());
    const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3 * sets};
    const VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, sets, 1, &pool_size};
    VkDescriptorPool pool;
    VK_CHECK(vkCreateDescriptorPool(g.device, &dpi, nullptr, &pool));
    std::vector<VkDescriptorSet> set(sets);
    for (uint32_t i = 0; i < sets; ++i) {
        const VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &set_layout};
        VK_CHECK(vkAllocateDescriptorSets(g.device, &ai, &set[i]));
        const VkDescriptorImageInfo info[3] = {{VK_NULL_HANDLE, targets[i]->view, VK_IMAGE_LAYOUT_GENERAL},
                                               {VK_NULL_HANDLE, motion.view, VK_IMAGE_LAYOUT_GENERAL},
                                               {VK_NULL_HANDLE, depth.view, VK_IMAGE_LAYOUT_GENERAL}};
        VkWriteDescriptorSet writes[3]{};
        for (uint32_t k = 0; k < 3; ++k) {
            writes[k] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set[i], k, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                         &info[k], nullptr, nullptr};
        }
        vkUpdateDescriptorSets(g.device, 3, writes, 0, nullptr);
    }

    // The context.
    upscale::Api api;
    if (!upscale::load_builtin(api)) {
        std::printf("framegen_smoke: this build has no built-in FSR\n");
        return 1;
    }
    upscale::set_builtin_features(false, false);
    ffxCreateBackendVKDesc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backend.deviceContext = {g.device, g.physical, vkGetDeviceProcAddr};
    ffxCreateContextDescFrameGeneration create{};
    create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    create.header.pNext = &backend.header;
    create.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE | (validation ? FFX_FRAMEGENERATION_ENABLE_DEBUG_CHECKING : 0);
    create.displaySize = {w, h};
    create.maxRenderSize = {rw, rh};
    create.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    ffxContext context = nullptr;
    const ffxReturnCode_t created = api.create(&context, &create.header, nullptr);
    if (created != FFX_API_RETURN_OK) {
        std::printf("FAIL: ffxCreateContext: %u\n", created);
        return 1;
    }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations" // (SDK 1.1.4 knows these; 2.4.0's headers prefer others)
    ffxConfigureDescGlobalDebug1 debug{};
#pragma GCC diagnostic pop
    debug.header.type = FFX_API_CONFIGURE_DESC_TYPE_GLOBALDEBUG1;
    debug.fpMessage = on_ffx_message;
    api.configure(&context, &debug.header);
    FfxApiEffectMemoryUsage memory{};
    ffxQueryDescFrameGenerationGetGPUMemoryUsage usage{};
    usage.header.type = FFX_API_QUERY_DESC_TYPE_FRAMEGENERATION_GPU_MEMORY_USAGE;
    usage.gpuMemoryUsageFrameGeneration = &memory;
    if (api.query(&context, &usage.header) == FFX_API_RETURN_OK)
        std::printf("video memory: %.0f MB\n", static_cast<double>(memory.totalUsageInBytes) / 1048576.0);

    constexpr int kRing = 2;
    VkCommandPool cpool;
    const VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
                                       VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, g.family};
    VK_CHECK(vkCreateCommandPool(g.device, &cpci, nullptr, &cpool));
    VkCommandBuffer cmds[kRing];
    const VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, cpool,
                                          VK_COMMAND_BUFFER_LEVEL_PRIMARY, kRing};
    VK_CHECK(vkAllocateCommandBuffers(g.device, &cai, cmds));
    VkFence fences[kRing];
    for (VkFence& fence : fences) {
        const VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
        VK_CHECK(vkCreateFence(g.device, &fci, nullptr, &fence));
    }
    VkQueryPoolCreateInfo qpi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qpi.queryCount = 2 * kRing;
    VkQueryPool queries;
    VK_CHECK(vkCreateQueryPool(g.device, &qpi, nullptr, &queries));
    // Readback of the last frame's pictures.
    const VkDeviceSize bytes = VkDeviceSize(w) * h * 4;
    const int pictures = 3 + 2 * count + 1; // present, hudless, last; made, truth; the reset's
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = bytes * pictures;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer back;
    VK_CHECK(vkCreateBuffer(g.device, &bci, nullptr, &back));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g.device, back, &req);
    const VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, req.size,
                                   memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                                       VK_MEMORY_PROPERTY_HOST_CACHED_BIT)};
    VkDeviceMemory back_memory;
    VK_CHECK(vkAllocateMemory(g.device, &mai, nullptr, &back_memory));
    VK_CHECK(vkBindBufferMemory(g.device, back, back_memory, 0));
    uint8_t* data;
    VK_CHECK(vkMapMemory(g.device, back_memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&data)));

    std::vector<double> times;
    const auto draw = [&](VkCommandBuffer c, uint32_t target, float time, bool hud, bool vectors) {
        Push push{{int32_t(vectors ? rw : w), int32_t(vectors ? rh : h)}, time, hud, vectors, 1.0f};
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set[target], 0, nullptr);
        vkCmdPushConstants(c, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
        vkCmdDispatch(c, (push.size[0] + 7) / 8, (push.size[1] + 7) / 8, 1);
    };
    const auto keep = [&](VkCommandBuffer c, const Image& im, int slot) {
        VkBufferImageCopy region{};
        region.bufferOffset = bytes * slot;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {w, h, 1};
        vkCmdCopyImageToBuffer(c, im.image, VK_IMAGE_LAYOUT_GENERAL, back, 1, &region);
    };
    const int total = frames + (timing ? 0 : 1); // (one more: a reset)
    for (int n = 0; n < total; ++n) {
        const int r = n % kRing;
        VK_CHECK(vkWaitForFences(g.device, 1, &fences[r], VK_TRUE, UINT64_MAX));
        VK_CHECK(vkResetFences(g.device, 1, &fences[r]));
        if (n >= kRing) {
            uint64_t ts[2];
            VK_CHECK(vkGetQueryPoolResults(g.device, queries, 2 * r, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT));
            times.push_back(static_cast<double>(ts[1] - ts[0]) * static_cast<double>(props.limits.timestampPeriod) * 1e-6);
        }
        const VkCommandBuffer c = cmds[r];
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK_CHECK(vkBeginCommandBuffer(c, &bi));
        if (n == 0) {
            std::vector<const Image*> all = {&motion, &depth};
            for (const Image* t : targets) all.push_back(t);
            for (const Image& m : made) all.push_back(&m);
            for (const Image* im : all) {
                VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                ib.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
                ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                ib.image = im->image;
                ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                                     nullptr, 1, &ib);
            }
        }
        const float time = static_cast<float>(n);
        const bool reset = n == 0 || n == frames;
        everything(c);
        draw(c, 0, time, true, false);
        draw(c, 1, time, false, false);
        draw(c, 0, time, false, true);
        if (n == frames - 1 && !timing) {
            draw(c, 2, time - 1, true, false);
            for (int i = 0; i < count; ++i)
                draw(c, uint32_t(3 + i), time - 1 + float(i + 1) / float(count + 1), true, false);
        }
        everything(c);
        vkCmdResetQueryPool(c, queries, 2 * r, 2);
        vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries, 2 * r);
        ffxConfigureDescFrameGeneration configure{};
        configure.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        configure.frameGenerationEnabled = true;
        configure.HUDLessColor = resource(hudless);
        configure.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
        configure.generationRect = {0, 0, int32_t(w), int32_t(h)};
        configure.frameID = uint64_t(n) + 1;
        check(api.configure(&context, &configure.header) == FFX_API_RETURN_OK, "ffxConfigure");
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        ffxDispatchDescFrameGenerationPrepareCameraInfo camera{};
        camera.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_CAMERAINFO;
        camera.cameraUp[1] = camera.cameraRight[0] = camera.cameraForward[2] = 1;
        ffxDispatchDescFrameGenerationPrepare prepare{};
#pragma GCC diagnostic pop
        prepare.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE;
        prepare.header.pNext = &camera.header;
        prepare.frameID = uint64_t(n) + 1;
        prepare.commandList = c;
        prepare.renderSize = {rw, rh};
        prepare.motionVectorScale = {1, 1};
        prepare.frameTimeDelta = 1000.0f / 60;
        prepare.cameraNear = 10;
        prepare.cameraFar = 1e7f;
        prepare.cameraFovAngleVertical = 0.8f;
        prepare.viewSpaceToMetersFactor = 0.01f;
        prepare.depth = resource(depth);
        prepare.motionVectors = resource(motion);
        check(api.dispatch(&context, &prepare.header) == FFX_API_RETURN_OK, "ffxDispatch (prepare)");
        ffxDispatchDescFrameGeneration d{};
        d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
        d.commandList = c;
        d.presentColor = resource(present);
        for (int i = 0; i < count; ++i) d.outputs[i] = resource(made[static_cast<size_t>(i)]);
        d.numGeneratedFrames = static_cast<uint32_t>(count);
        d.reset = reset;
        d.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
        d.minMaxLuminance[1] = 200;
        d.generationRect = {0, 0, int32_t(w), int32_t(h)};
        d.frameID = uint64_t(n) + 1;
        check(api.dispatch(&context, &d.header) == FFX_API_RETURN_OK, "ffxDispatch");
        everything(c);
        vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries, 2 * r + 1);
        if (!timing && n == frames - 1) {
            keep(c, present, 0);
            keep(c, hudless, 1);
            keep(c, last, 2);
            for (int i = 0; i < count; ++i) {
                keep(c, made[static_cast<size_t>(i)], 3 + i);
                keep(c, truth[static_cast<size_t>(i)], 3 + count + i);
            }
        } else if (!timing && n == frames) {
            keep(c, made[static_cast<size_t>(count - 1)], pictures - 1);
        }
        everything(c);
        VK_CHECK(vkEndCommandBuffer(c));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &c;
        VK_CHECK(vkQueueSubmit(g.queue, 1, &si, fences[r]));
    }
    VK_CHECK(vkDeviceWaitIdle(g.device));
    std::sort(times.begin(), times.end());
    if (!times.empty()) {
        std::printf("GPU time of a frame's generation: median %.3f ms, fastest %.3f, slowest %.3f (%zu frames)\n",
                    times[times.size() / 2], times.front(), times.back(), times.size());
    }
    if (!timing) {
        const auto difference = [&](int a, int b, bool hud) {
            double sum = 0;
            size_t pixels = 0;
            const uint32_t edge = h / 20; // (what comes in at the borders is unknown to it)
            for (uint32_t y = edge; y < h - edge; ++y)
                for (uint32_t x = edge; x < w - edge; ++x) {
                    const double px = x * 1080.0 / h, py = y * 1080.0 / h;
                    const bool bar = py > 62 && py < 108 && px > 102 && px < 898;
                    if (bar != hud) continue;
                    const uint8_t *p = data + bytes * uint32_t(a) + (size_t(y) * w + x) * 4,
                                  *q = data + bytes * uint32_t(b) + (size_t(y) * w + x) * 4;
                    for (int k = 0; k < 3; ++k) sum += std::abs(int(p[k]) - int(q[k]));
                    ++pixels;
                }
            return sum / (3.0 * static_cast<double>(std::max<size_t>(pixels, 1)));
        };
        for (int i = 0; i < count; ++i) {
            const int m = 3 + i, t = 3 + count + i;
            const double made_error = difference(m, t, false), last_error = difference(2, t, false),
                         this_error = difference(0, t, false), hud_error = difference(m, 0, true);
            std::printf("picture %d of %d: %.2f from the scene there (the last frame %.2f, this one %.2f); HUD %.3f\n", i + 1, count,
                        made_error, last_error, this_error, hud_error);
            check(made_error < 0.35 * std::min(last_error, this_error), "the generated picture is not clearly nearest");
            check(hud_error < 0.5, "the HUD changed");
        }
        const double after_reset = difference(pictures - 1, 0, false);
        std::printf("after a reset: %.2f from the frame before\n", after_reset);
        // (The reset's frame is one step on from picture 0: compare with what a step makes.)
        check(after_reset > 0.7 * difference(2, 0, false), "after a reset the picture is not the frame itself");
        if (jpg != nullptr) {
            const std::vector<int> column = {2, 3 + (count - 1) / 2, 3 + count + (count - 1) / 2, 0};
            const uint32_t cw = std::min(w / 2, 960u), ch = std::min(h, 1080u), cx = w / 2 - cw / 4;
            std::vector<uint8_t> sheet(size_t(cw) * column.size() * ch * 3);
            for (size_t k = 0; k < column.size(); ++k)
                for (uint32_t y = 0; y < ch; ++y)
                    for (uint32_t x = 0; x < cw; ++x)
                        std::memcpy(&sheet[(size_t(y) * cw * column.size() + k * cw + x) * 3],
                                    data + bytes * uint32_t(column[k]) + (size_t(y) * w + std::min(cx + x, w - 1)) * 4, 3);
            stbi_write_jpg(jpg, int(cw * column.size()), int(ch), 3, sheet.data(), 90);
        }
        check(validation_errors == 0, "validation errors");
    }
    api.destroy(&context, nullptr);
    std::printf("framegen_smoke: %s\n", failures == 0 ? "ok" : "FAILED");
    return failures == 0 ? 0 : 1;
}
