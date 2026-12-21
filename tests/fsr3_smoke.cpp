// The built-in FSR 3.1 on a real GPU, without the game (not a ctest: it needs a GPU; run it by hand):
//
//   fsr3_smoke [--fp32] [--frames N] [--speed S] [--flip-jitter] [--debug-view] [--jpg <file>] [--allow-cpu]
//
// Its own small Vulkan device (with Khronos' validation layer when installed), with the optional features FSR 3
// uses where the GPU has them (as the game enables them: shaderFloat16, 16-bit storage, shaderInt16, subgroup size
// control, extended storage image formats; --fp32: without half precision). Through load_builtin() and AMD's FFX
// API only (as the game will): a context for 640x360 -> 1920x1080, then N frames (60) of a scene moving by a
// fraction of a pixel each frame - a checkerboard with discs - drawn jittered by FSR's own sequence, with matching
// motion vectors and a flat depth (D32_SFLOAT_S8_UINT). The last output is read back and compared with the same
// scene drawn directly at 1920x1080 (16 samples a pixel) and with a bilinear stretch of an unjittered 640x360 frame:
// finite, not black, closer to the scene than the stretch and with sharper edges. --jpg writes a crop of the three
// side by side (stretch | FSR | scene, 2x). Exit 0 when all holds, 1 when not, 77 without a GPU.
//
// --speed 0: a still scene (only the jitter moves). --flip-jitter: FSR told the opposite jitter (proves the sign:
// the output must get worse). --debug-view: FSR's debug views (with --jpg: the whole output at half size).
#include "gpu/vulkan/upscale_provider.h"

#include <shaderc/shaderc.h>
#include <vulkan/vulkan.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace upscale = cafe::gpu::vk::upscale;

namespace {

[[noreturn]] void fail(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::fprintf(stderr, "fsr3_smoke: ");
    std::vfprintf(stderr, format, args);
    std::fprintf(stderr, "\n");
    va_end(args);
    std::exit(1);
}
#define VK_CHECK(call)                                                                                             \
    do {                                                                                                           \
        const VkResult r_ = (call);                                                                                \
        if (r_ != VK_SUCCESS) fail("%s: VkResult %d", #call, static_cast<int>(r_));                                \
    } while (0)

int validation_errors = 0, validation_warnings = 0, fsr_errors = 0;

// Only the validation layer's own findings count; the loader's messages (e.g. about an implicit layer installed on
// the machine) are shown and not counted.
VKAPI_ATTR VkBool32 VKAPI_CALL on_validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT type,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (!(type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT)) {
        std::fprintf(stderr, "vulkan: %s\n", data->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (validation_errors++ < 20) std::fprintf(stderr, "validation error: %s\n", data->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        if (validation_warnings++ < 20) std::fprintf(stderr, "validation warning: %s\n", data->pMessage);
    }
    return VK_FALSE;
}

void on_fsr_message(uint32_t type, const wchar_t* message) {
    if (type == FFX_API_MESSAGE_TYPE_ERROR) fsr_errors++;
    std::fprintf(stderr, "FSR %s: %ls\n", type == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "warning", message);
}

// The scene, in output pixels ("world"): a checkerboard of 30-pixel squares with discs on it. A render pixel p
// shows the world at (p + 0.5 - jitter) * scale + offset; one output pixel per render pixel for the reference.
const char* kSceneShader = R"(#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0, rgba8) uniform writeonly image2D color_out;
layout(set = 0, binding = 1, rg16f) uniform writeonly image2D motion_out;
layout(push_constant) uniform Frame {
    vec2 offset;   // world position of the frame's corner
    vec2 jitter;   // render pixels the content moves
    vec2 motion;   // what the motion vectors say (render pixels, previous - current)
    float scale;   // output pixels per render pixel
    int samples;   // per axis
    ivec2 size;
    int write_motion;
} frame;
vec3 scene(vec2 w) {
    ivec2 square = ivec2(floor(w / 30.0));
    vec3 c = ((square.x + square.y) & 1) != 0 ? vec3(0.92, 0.86, 0.70) : vec3(0.10, 0.13, 0.18);
    vec2 cell = mod(w, 150.0) - 75.0;
    if (length(cell) < 37.0) c = vec3(0.85, 0.22, 0.15);
    return c;
}
void main() {
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= frame.size.x || p.y >= frame.size.y) return;
    vec3 sum = vec3(0.0);
    for (int y = 0; y < frame.samples; ++y)
        for (int x = 0; x < frame.samples; ++x) {
            vec2 at = vec2(p) + (vec2(x, y) + 0.5) / float(frame.samples) - frame.jitter;
            sum += scene(at * frame.scale + frame.offset);
        }
    imageStore(color_out, p, vec4(sum / float(frame.samples * frame.samples), 1.0));
    if (frame.write_motion != 0) imageStore(motion_out, p, vec4(frame.motion, 0.0, 0.0));
}
)";

struct Push {
    float offset[2];
    float jitter[2];
    float motion[2];
    float scale;
    int32_t samples;
    int32_t size[2];
    int32_t write_motion;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageCreateInfo info{};
};

struct Gpu {
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    VkDevice device = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
};

uint32_t memory_type(const Gpu& g, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(g.physical, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    fail("no memory type %x", want);
}

Image make_image(const Gpu& g, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage) {
    Image im;
    im.info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    im.info.imageType = VK_IMAGE_TYPE_2D;
    im.info.format = format;
    im.info.extent = {w, h, 1};
    im.info.mipLevels = 1;
    im.info.arrayLayers = 1;
    im.info.samples = VK_SAMPLE_COUNT_1_BIT;
    im.info.tiling = VK_IMAGE_TILING_OPTIMAL;
    im.info.usage = usage;
    im.info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(g.device, &im.info, nullptr, &im.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g.device, im.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(g, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(g.device, &ai, nullptr, &im.memory));
    VK_CHECK(vkBindImageMemory(g.device, im.image, im.memory, 0));
    const bool depth = format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D32_SFLOAT;
    if (!depth) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = im.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_CHECK(vkCreateImageView(g.device, &vi, nullptr, &im.view));
    }
    return im;
}

void destroy_image(const Gpu& g, Image& im) {
    if (im.view) vkDestroyImageView(g.device, im.view, nullptr);
    vkDestroyImage(g.device, im.image, nullptr);
    vkFreeMemory(g.device, im.memory, nullptr);
}

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* data = nullptr;
};

Buffer make_readback(const Gpu& g, VkDeviceSize size) {
    Buffer b;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VK_CHECK(vkCreateBuffer(g.device, &bi, nullptr, &b.buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g.device, b.buffer, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex =
        memory_type(g, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_CHECK(vkAllocateMemory(g.device, &ai, nullptr, &b.memory));
    VK_CHECK(vkBindBufferMemory(g.device, b.buffer, b.memory, 0));
    VK_CHECK(vkMapMemory(g.device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.data));
    return b;
}

void destroy_buffer(const Gpu& g, Buffer& b) {
    vkDestroyBuffer(g.device, b.buffer, nullptr);
    vkFreeMemory(g.device, b.memory, nullptr);
}

void barrier(VkCommandBuffer cmd, VkPipelineStageFlags from, VkAccessFlags from_access, VkPipelineStageFlags to,
             VkAccessFlags to_access) {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = from_access;
    mb.dstAccessMask = to_access;
    vkCmdPipelineBarrier(cmd, from, to, 0, 1, &mb, 0, nullptr, 0, nullptr);
}

void to_general(VkCommandBuffer cmd, const Image& im, VkImageAspectFlags aspect) {
    VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    ib.srcAccessMask = 0;
    ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    ib.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ib.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = im.image;
    ib.subresourceRange = {aspect, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &ib);
}

void copy_out(VkCommandBuffer cmd, const Image& im, const Buffer& b) {
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = im.info.extent;
    vkCmdCopyImageToBuffer(cmd, im.image, VK_IMAGE_LAYOUT_GENERAL, b.buffer, 1, &region);
}

void begin(const Gpu& g) {
    VK_CHECK(vkResetCommandBuffer(g.cmd, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(g.cmd, &bi));
}

void submit_and_wait(const Gpu& g) {
    VK_CHECK(vkEndCommandBuffer(g.cmd));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &g.cmd;
    VK_CHECK(vkResetFences(g.device, 1, &g.fence));
    VK_CHECK(vkQueueSubmit(g.queue, 1, &si, g.fence));
    VK_CHECK(vkWaitForFences(g.device, 1, &g.fence, VK_TRUE, UINT64_MAX));
}

float half_to_float(uint16_t h) {
    const uint32_t sign = (h >> 15) & 1, exponent = (h >> 10) & 31, mantissa = h & 1023;
    float v;
    if (exponent == 0) v = std::ldexp(static_cast<float>(mantissa), -24);
    else if (exponent == 31) v = mantissa ? NAN : INFINITY;
    else v = std::ldexp(static_cast<float>(mantissa | 1024), static_cast<int>(exponent) - 25);
    return sign ? -v : v;
}

// RGB in [0, 1] of a w x h picture.
struct Picture {
    int w = 0, h = 0;
    std::vector<float> rgb;
    const float* at(int x, int y) const { return &rgb[(static_cast<size_t>(y) * w + x) * 3]; }
};

Picture from_rgba8(const void* data, int w, int h) {
    Picture p{w, h, std::vector<float>(static_cast<size_t>(w) * h * 3)};
    const auto* b = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i)
        for (int c = 0; c < 3; ++c) p.rgb[i * 3 + c] = b[i * 4 + c] / 255.0f;
    return p;
}

// A bilinear stretch, as the game's own quad samples (texel centres, clamped at the edges).
Picture stretch(const Picture& in, int w, int h) {
    Picture out{w, h, std::vector<float>(static_cast<size_t>(w) * h * 3)};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float u = (x + 0.5f) * in.w / w - 0.5f, v = (y + 0.5f) * in.h / h - 0.5f;
            const int x0 = static_cast<int>(std::floor(u)), y0 = static_cast<int>(std::floor(v));
            const float fx = u - x0, fy = v - y0;
            auto px = [&](int xx, int yy) {
                return in.at(std::clamp(xx, 0, in.w - 1), std::clamp(yy, 0, in.h - 1));
            };
            for (int c = 0; c < 3; ++c)
                out.rgb[(static_cast<size_t>(y) * w + x) * 3 + c] =
                    (px(x0, y0)[c] * (1 - fx) + px(x0 + 1, y0)[c] * fx) * (1 - fy) +
                    (px(x0, y0 + 1)[c] * (1 - fx) + px(x0 + 1, y0 + 1)[c] * fx) * fy;
        }
    return out;
}

float luma(const float* c) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }

// Mean |a - b| over the picture less a border (FSR's and the stretch's edges are not compared).
double difference(const Picture& a, const Picture& b, int border) {
    double sum = 0;
    size_t n = 0;
    for (int y = border; y < a.h - border; ++y)
        for (int x = border; x < a.w - border; ++x, ++n)
            for (int c = 0; c < 3; ++c) sum += std::fabs(a.at(x, y)[c] - b.at(x, y)[c]);
    return sum / (3.0 * n);
}

// Edge sharpness: the mean of the largest tenth of luma gradients (where the edges are).
double sharpness(const Picture& p, int border) {
    std::vector<float> g;
    for (int y = border; y < p.h - border; ++y)
        for (int x = border; x < p.w - border; ++x)
            g.push_back(std::fabs(luma(p.at(x + 1, y)) - luma(p.at(x, y))) +
                        std::fabs(luma(p.at(x, y + 1)) - luma(p.at(x, y))));
    const size_t top = g.size() / 10;
    std::nth_element(g.begin(), g.begin() + static_cast<std::ptrdiff_t>(top), g.end(), std::greater<float>());
    double sum = 0;
    for (size_t i = 0; i < top; ++i) sum += g[i];
    return sum / top;
}

std::vector<uint32_t> compile(const char* glsl) {
    shaderc_compiler_t compiler = shaderc_compiler_initialize();
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_2);
    shaderc_compilation_result_t result =
        shaderc_compile_into_spv(compiler, glsl, std::strlen(glsl), shaderc_compute_shader, "scene", "main", options);
    if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success)
        fail("scene shader: %s", shaderc_result_get_error_message(result));
    const auto* words = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
    std::vector<uint32_t> code(words, words + shaderc_result_get_length(result) / 4);
    shaderc_result_release(result);
    shaderc_compile_options_release(options);
    shaderc_compiler_release(compiler);
    return code;
}

} // namespace

int main(int argc, char** argv) {
    bool want_fp16 = true, allow_cpu = false, debug_view = false;
    float jitter_sign = 1, speed = 1;
    int frames = 60;
    const char* jpg = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--fp32")) want_fp16 = false;
        else if (!std::strcmp(argv[i], "--allow-cpu")) allow_cpu = true;
        else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--jpg") && i + 1 < argc) jpg = argv[++i];
        else if (!std::strcmp(argv[i], "--flip-jitter")) jitter_sign = -1;
        else if (!std::strcmp(argv[i], "--debug-view")) debug_view = true;
        else if (!std::strcmp(argv[i], "--speed") && i + 1 < argc) speed = static_cast<float>(std::atof(argv[++i]));
        else {
            std::fprintf(stderr, "usage: fsr3_smoke [--fp32] [--frames N] [--speed S] [--flip-jitter] [--debug-view] "
                                 "[--jpg file] [--allow-cpu]\n");
            return 2;
        }
    }
    constexpr uint32_t kRenderW = 640, kRenderH = 360, kOutW = 1920, kOutH = 1080;
    constexpr float kScale = static_cast<float>(kOutW) / kRenderW;

    Gpu g;
    // Instance, with validation when installed.
    uint32_t layer_count = 0;
    vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
    std::vector<VkLayerProperties> layers(layer_count);
    vkEnumerateInstanceLayerProperties(&layer_count, layers.data());
    bool validation = false;
    for (const VkLayerProperties& l : layers) validation |= !std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation");
    if (std::getenv("TTT2_FSR_SMOKE_NO_VALIDATION")) validation = false;
    const char* layer_name = "VK_LAYER_KHRONOS_validation";
    const char* debug_ext = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "fsr3_smoke";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    if (validation) {
        ici.enabledLayerCount = 1;
        ici.ppEnabledLayerNames = &layer_name;
        ici.enabledExtensionCount = 1;
        ici.ppEnabledExtensionNames = &debug_ext;
    }
    if (vkCreateInstance(&ici, nullptr, &g.instance) != VK_SUCCESS) {
        std::printf("fsr3_smoke: no Vulkan: skipped\n");
        return 77;
    }
    if (validation) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(g.instance, "vkCreateDebugUtilsMessengerEXT"));
        VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        mi.pfnUserCallback = on_validation;
        VK_CHECK(create(g.instance, &mi, nullptr, &g.messenger));
    }

    // A GPU (a discrete one first; not a CPU rasteriser unless asked).
    uint32_t device_count = 0;
    vkEnumeratePhysicalDevices(g.instance, &device_count, nullptr);
    std::vector<VkPhysicalDevice> devices(device_count);
    vkEnumeratePhysicalDevices(g.instance, &device_count, devices.data());
    int best = -1;
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(d, &p);
        if (p.apiVersion < VK_API_VERSION_1_2) continue;
        const int rank = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
                         : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                         : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU             ? (allow_cpu ? 1 : -1)
                                                                                   : 0;
        if (rank > best) {
            best = rank;
            g.physical = d;
            g.properties = p;
        }
    }
    if (g.physical == VK_NULL_HANDLE || best < 0) {
        std::printf("fsr3_smoke: no GPU: skipped\n");
        return 77;
    }

    // The optional features FSR 3 can use, where the GPU has them (as the game does with the upscaler on).
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f.pNext = &f11;
    f11.pNext = &f12;
    const bool has13 = g.properties.apiVersion >= VK_API_VERSION_1_3;
    if (has13) f12.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(g.physical, &f);
    VkPhysicalDeviceVulkan13Features e13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features e12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan11Features e11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceFeatures2 e{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    e.pNext = &e11;
    e11.pNext = &e12;
    if (has13) e12.pNext = &e13;
    e.features.shaderStorageImageExtendedFormats = f.features.shaderStorageImageExtendedFormats;
    e.features.shaderStorageImageReadWithoutFormat = f.features.shaderStorageImageReadWithoutFormat;
    e.features.shaderStorageImageWriteWithoutFormat = f.features.shaderStorageImageWriteWithoutFormat;
    const bool fp16 = want_fp16 && f12.shaderFloat16 && f.features.shaderInt16 && f11.storageBuffer16BitAccess;
    if (fp16) {
        e12.shaderFloat16 = VK_TRUE;
        e.features.shaderInt16 = VK_TRUE;
        e11.storageBuffer16BitAccess = VK_TRUE;
        e11.uniformAndStorageBuffer16BitAccess = f11.uniformAndStorageBuffer16BitAccess;
    }
    const bool subgroups = has13 && f13.subgroupSizeControl;
    e13.subgroupSizeControl = subgroups;
    e13.computeFullSubgroups = subgroups && f13.computeFullSubgroups;
    if (!f.features.shaderStorageImageExtendedFormats || !f.features.shaderStorageImageWriteWithoutFormat)
        fail("the GPU lacks storage image formats FSR needs");

    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g.physical, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(g.physical, &family_count, families.data());
    g.family = UINT32_MAX;
    for (uint32_t i = 0; i < family_count && g.family == UINT32_MAX; ++i)
        if ((families[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT))
            g.family = i;
    if (g.family == UINT32_MAX) fail("no graphics + compute queue");
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = g.family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &e;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    VK_CHECK(vkCreateDevice(g.physical, &dci, nullptr, &g.device));
    vkGetDeviceQueue(g.device, g.family, 0, &g.queue);
    std::printf("fsr3_smoke: %s (Vulkan %u.%u, driver %u), validation %s, fp16 %s, subgroup size control %s\n",
                g.properties.deviceName, VK_API_VERSION_MAJOR(g.properties.apiVersion),
                VK_API_VERSION_MINOR(g.properties.apiVersion), g.properties.driverVersion, validation ? "on" : "off",
                fp16 ? "on" : "off", subgroups ? "on" : "off");

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = g.family;
    VK_CHECK(vkCreateCommandPool(g.device, &pci, nullptr, &g.pool));
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = g.pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(g.device, &cai, &g.cmd));
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(g.device, &fci, nullptr, &g.fence));

    // The images: FSR's inputs at render size, its output, the reference.
    Image color = make_image(g, kRenderW, kRenderH, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    Image motion = make_image(g, kRenderW, kRenderH, VK_FORMAT_R16G16_SFLOAT,
                              VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    Image depth = make_image(g, kRenderW, kRenderH, VK_FORMAT_D32_SFLOAT_S8_UINT,
                             VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    Image output = make_image(g, kOutW, kOutH, VK_FORMAT_R16G16B16A16_SFLOAT,
                              VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    Image truth = make_image(g, kOutW, kOutH, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    Buffer output_back = make_readback(g, kOutW * kOutH * 8);
    Buffer truth_back = make_readback(g, kOutW * kOutH * 4);
    Buffer plain_back = make_readback(g, kRenderW * kRenderH * 4);

    // The scene's pipeline and two descriptor sets: (color, motion) and (truth, motion).
    VkDescriptorSetLayoutBinding dsb[2] = {};
    for (uint32_t i = 0; i < 2; ++i) {
        dsb[i].binding = i;
        dsb[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        dsb[i].descriptorCount = 1;
        dsb[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = 2;
    dslci.pBindings = dsb;
    VkDescriptorSetLayout set_layout;
    VK_CHECK(vkCreateDescriptorSetLayout(g.device, &dslci, nullptr, &set_layout));
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &set_layout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &range;
    VkPipelineLayout pipeline_layout;
    VK_CHECK(vkCreatePipelineLayout(g.device, &plci, nullptr, &pipeline_layout));
    const std::vector<uint32_t> code = compile(kSceneShader);
    VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smci.codeSize = code.size() * 4;
    smci.pCode = code.data();
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(g.device, &smci, nullptr, &module));
    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = module;
    cpci.stage.pName = "main";
    cpci.layout = pipeline_layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateComputePipelines(g.device, VK_NULL_HANDLE, 1, &cpci, nullptr, &pipeline));
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = 2;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &ps;
    VkDescriptorPool descriptor_pool;
    VK_CHECK(vkCreateDescriptorPool(g.device, &dpci, nullptr, &descriptor_pool));
    VkDescriptorSetLayout set_layouts[2] = {set_layout, set_layout};
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = descriptor_pool;
    dsai.descriptorSetCount = 2;
    dsai.pSetLayouts = set_layouts;
    VkDescriptorSet sets[2];
    VK_CHECK(vkAllocateDescriptorSets(g.device, &dsai, sets));
    VkDescriptorImageInfo infos[4] = {{VK_NULL_HANDLE, color.view, VK_IMAGE_LAYOUT_GENERAL},
                                      {VK_NULL_HANDLE, motion.view, VK_IMAGE_LAYOUT_GENERAL},
                                      {VK_NULL_HANDLE, truth.view, VK_IMAGE_LAYOUT_GENERAL},
                                      {VK_NULL_HANDLE, motion.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[4] = {};
    for (int i = 0; i < 4; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = sets[i / 2];
        writes[i].dstBinding = static_cast<uint32_t>(i % 2);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[i].pImageInfo = &infos[i];
    }
    vkUpdateDescriptorSets(g.device, 4, writes, 0, nullptr);
    auto draw_scene = [&](VkDescriptorSet set, const Push& push) {
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(g.cmd, pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
        vkCmdDispatch(g.cmd, (static_cast<uint32_t>(push.size[0]) + 7) / 8,
                      (static_cast<uint32_t>(push.size[1]) + 7) / 8, 1);
    };

    // FSR through AMD's FFX API, from the built-in implementation, told what the device has enabled.
    upscale::Api api;
    if (!upscale::load_builtin(api)) fail("no built-in FSR 3.1");
    upscale::set_builtin_features(fp16, subgroups);
    ffxCreateBackendVKDesc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backend.deviceContext = {g.device, g.physical, vkGetDeviceProcAddr};
    ffxCreateContextDescUpscaleVersion version{};
    version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
    version.version = FFX_UPSCALER_VERSION;
    backend.header.pNext = &version.header;
    ffxCreateContextDescUpscale create{};
    create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    create.header.pNext = &backend.header;
    create.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_DEPTH_INFINITE;
    create.maxRenderSize = {kRenderW, kRenderH};
    create.maxUpscaleSize = {kOutW, kOutH};
    create.fpMessage = on_fsr_message;

    uint64_t provider_count = 0;
    ffxQueryDescGetVersions versions{};
    versions.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    versions.device = &backend.deviceContext;  // (Vulkan: a VkDeviceContext)
    versions.outputCount = &provider_count;
    if (api.query(nullptr, &versions.header) != FFX_API_RETURN_OK || provider_count == 0)
        fail("the built-in FSR lists no upscaler");
    std::vector<uint64_t> ids(provider_count);
    std::vector<const char*> names(provider_count);
    versions.versionIds = ids.data();
    versions.versionNames = names.data();
    api.query(nullptr, &versions.header);

    const auto created_at = std::chrono::steady_clock::now();
    ffxContext context = nullptr;
    const ffxReturnCode_t created = api.create(&context, &create.header, nullptr);
    if (created != FFX_API_RETURN_OK) fail("ffxCreateContext: %u", created);
    const double create_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - created_at).count();
    ffxQueryGetProviderVersion used{};
    used.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (api.query(&context, &used.header) != FFX_API_RETURN_OK) fail("no provider version");
    std::printf("fsr3_smoke: %s: provider %s (%016llx; %llu listed), context made in %.0f ms\n", api.source.c_str(),
                used.versionName, static_cast<unsigned long long>(used.versionId),
                static_cast<unsigned long long>(provider_count), create_ms);

    int32_t phases = 0;
    ffxQueryDescUpscaleGetJitterPhaseCount phase_query{};
    phase_query.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT;
    phase_query.renderWidth = kRenderW;
    phase_query.displayWidth = kOutW;
    phase_query.pOutPhaseCount = &phases;
    if (api.query(&context, &phase_query.header) != FFX_API_RETURN_OK || phases <= 0) fail("no jitter phase count");

    // The frames. The scene moves (2.3, 1.1) output pixels a frame: motion vectors (previous - current position) of
    // (+0.77, +0.37) render pixels.
    const float velocity[2] = {2.3f * speed, 1.1f * speed};
    const auto ffx_image = [](const Image& im, uint32_t state) {
        return ffxApiGetResourceVK(reinterpret_cast<void*>(im.image),
                                   ffxApiGetImageResourceDescriptionVK(im.image, im.info, 0), state);
    };
    begin(g);
    to_general(g.cmd, color, VK_IMAGE_ASPECT_COLOR_BIT);
    to_general(g.cmd, motion, VK_IMAGE_ASPECT_COLOR_BIT);
    to_general(g.cmd, depth, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
    to_general(g.cmd, output, VK_IMAGE_ASPECT_COLOR_BIT);
    to_general(g.cmd, truth, VK_IMAGE_ASPECT_COLOR_BIT);
    submit_and_wait(g);
    double gpu_ms = 0;
    for (int frame = 0; frame < frames; ++frame) {
        float jx = 0, jy = 0;
        ffxQueryDescUpscaleGetJitterOffset jitter_query{};
        jitter_query.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET;
        jitter_query.index = frame;
        jitter_query.phaseCount = phases;
        jitter_query.pOutX = &jx;
        jitter_query.pOutY = &jy;
        if (api.query(&context, &jitter_query.header) != FFX_API_RETURN_OK) fail("no jitter offset");
        if (frame < 4) std::printf("fsr3_smoke: frame %d jitter (%.4f, %.4f)\n", frame, jx, jy);

        begin(g);
        // (Each frame waits for the last, but its writes are made visible to this one's reads by a barrier.)
        barrier(g.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
                VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        Push push{};
        push.offset[0] = velocity[0] * frame;
        push.offset[1] = velocity[1] * frame;
        push.jitter[0] = jx;
        push.jitter[1] = jy;
        push.motion[0] = velocity[0] / kScale;
        push.motion[1] = velocity[1] / kScale;
        push.scale = kScale;
        push.samples = 1;
        push.size[0] = kRenderW;
        push.size[1] = kRenderH;
        push.write_motion = 1;
        draw_scene(sets[0], push);
        VkClearDepthStencilValue flat{0.5f, 0};
        VkImageSubresourceRange depth_range{VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
        vkCmdClearDepthStencilImage(g.cmd, depth.image, VK_IMAGE_LAYOUT_GENERAL, &flat, 1, &depth_range);
        barrier(g.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

        ffxDispatchDescUpscale dispatch{};
        dispatch.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        dispatch.commandList = g.cmd;
        dispatch.color = ffx_image(color, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        dispatch.depth = ffx_image(depth, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        dispatch.motionVectors = ffx_image(motion, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        dispatch.output = ffx_image(output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        dispatch.jitterOffset = {jitter_sign * jx, jitter_sign * jy};  // the content moved (+jx, +jy) render pixels
        if (debug_view) dispatch.flags |= FFX_UPSCALE_FLAG_DRAW_DEBUG_VIEW;
        dispatch.motionVectorScale = {1.0f, 1.0f};
        dispatch.renderSize = {kRenderW, kRenderH};
        dispatch.upscaleSize = {kOutW, kOutH};
        dispatch.frameTimeDelta = 1000.0f / 60;
        dispatch.preExposure = 1.0f;
        dispatch.reset = frame == 0;
        dispatch.cameraNear = 0.1f;
        dispatch.cameraFar = 1000.0f;
        dispatch.cameraFovAngleVertical = 1.0f;
        dispatch.viewSpaceToMetersFactor = 1.0f;
        if (api.dispatch(&context, &dispatch.header) != FFX_API_RETURN_OK) fail("ffxDispatch, frame %d", frame);
        const auto at = std::chrono::steady_clock::now();
        submit_and_wait(g);
        gpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - at).count();
    }
    // The last frame's output, the scene at its position drawn at 1920x1080, and unjittered at 640x360.
    begin(g);
    barrier(g.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    copy_out(g.cmd, output, output_back);
    Push still{};
    still.offset[0] = velocity[0] * (frames - 1);
    still.offset[1] = velocity[1] * (frames - 1);
    still.scale = 1.0f;
    still.samples = 4;
    still.size[0] = kOutW;
    still.size[1] = kOutH;
    draw_scene(sets[1], still);
    still.scale = kScale;
    still.samples = 1;
    still.size[0] = kRenderW;
    still.size[1] = kRenderH;
    barrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_WRITE_BIT);
    draw_scene(sets[0], still);
    barrier(g.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_TRANSFER_READ_BIT);
    copy_out(g.cmd, truth, truth_back);
    copy_out(g.cmd, color, plain_back);
    submit_and_wait(g);

    // The checks.
    Picture fsr{static_cast<int>(kOutW), static_cast<int>(kOutH), std::vector<float>(kOutW * kOutH * 3)};
    size_t not_finite = 0;
    double mean = 0;
    const auto* halves = static_cast<const uint16_t*>(output_back.data);
    for (size_t i = 0; i < static_cast<size_t>(kOutW) * kOutH; ++i)
        for (int c = 0; c < 3; ++c) {
            const float v = half_to_float(halves[i * 4 + c]);
            if (!std::isfinite(v)) not_finite++;
            fsr.rgb[i * 3 + c] = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
            mean += fsr.rgb[i * 3 + c];
        }
    mean /= kOutW * kOutH * 3.0;
    const Picture reference = from_rgba8(truth_back.data, kOutW, kOutH);
    const Picture plain = from_rgba8(plain_back.data, kRenderW, kRenderH);
    const Picture stretched = stretch(plain, kOutW, kOutH);
    double reference_mean = 0;
    for (float v : reference.rgb) reference_mean += v;
    reference_mean /= reference.rgb.size();
    constexpr int kBorder = 24;
    const double error_fsr = difference(fsr, reference, kBorder), error_stretch = difference(stretched, reference, kBorder);
    const double sharp_fsr = sharpness(fsr, kBorder), sharp_stretch = sharpness(stretched, kBorder),
                 sharp_reference = sharpness(reference, kBorder);
    std::printf("fsr3_smoke: %d frames (%d jitter phases), %.2f ms a frame (submit to fence, incl. the scene)\n",
                frames, phases, gpu_ms / frames);
    std::printf("fsr3_smoke: output mean %.3f (scene %.3f), %zu not finite; difference from the scene: FSR %.4f, "
                "stretch %.4f; edge sharpness: FSR %.3f, stretch %.3f, scene %.3f\n",
                mean, reference_mean, not_finite, error_fsr, error_stretch, sharp_fsr, sharp_stretch,
                sharp_reference);
    std::printf("fsr3_smoke: validation: %d errors, %d warnings; FSR errors %d\n", validation_errors,
                validation_warnings, fsr_errors);

    if (jpg && debug_view) {
        // FSR's debug views (a grid over the whole output), at half size.
        const int w = kOutW / 2, h = kOutH / 2;
        std::vector<uint8_t> sheet(static_cast<size_t>(w) * h * 3);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int k = 0; k < 3; ++k)
                    sheet[(static_cast<size_t>(y) * w + x) * 3 + k] =
                        static_cast<uint8_t>(std::lround(fsr.at(2 * x, 2 * y)[k] * 255.0f));
        if (!stbi_write_jpg(jpg, w, h, 3, sheet.data(), 85)) fail("cannot write %s", jpg);
    } else if (jpg) {
        // stretch | FSR | scene: a 320x180 crop of each at 2x.
        constexpr int kCw = 320, kCh = 180, kZoom = 2, kX = 820, kY = 450;
        const int w = 3 * kCw * kZoom, h = kCh * kZoom;
        std::vector<uint8_t> sheet(static_cast<size_t>(w) * h * 3);
        const Picture* panels[3] = {&stretched, &fsr, &reference};
        for (int panel = 0; panel < 3; ++panel)
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < kCw * kZoom; ++x) {
                    const float* c = panels[panel]->at(kX + x / kZoom, kY + y / kZoom);
                    uint8_t* d = &sheet[(static_cast<size_t>(y) * w + panel * kCw * kZoom + x) * 3];
                    for (int k = 0; k < 3; ++k) d[k] = static_cast<uint8_t>(std::lround(c[k] * 255.0f));
                }
        if (!stbi_write_jpg(jpg, w, h, 3, sheet.data(), 85)) fail("cannot write %s", jpg);
        std::printf("fsr3_smoke: wrote %s (stretch | FSR | scene, 2x)\n", jpg);
    }

    api.destroy(&context, nullptr);
    vkDeviceWaitIdle(g.device);
    vkDestroyPipeline(g.device, pipeline, nullptr);
    vkDestroyShaderModule(g.device, module, nullptr);
    vkDestroyPipelineLayout(g.device, pipeline_layout, nullptr);
    vkDestroyDescriptorPool(g.device, descriptor_pool, nullptr);
    vkDestroyDescriptorSetLayout(g.device, set_layout, nullptr);
    for (Image* im : {&color, &motion, &depth, &output, &truth}) destroy_image(g, *im);
    for (Buffer* b : {&output_back, &truth_back, &plain_back}) destroy_buffer(g, *b);
    vkDestroyFence(g.device, g.fence, nullptr);
    vkDestroyCommandPool(g.device, g.pool, nullptr);
    vkDestroyDevice(g.device, nullptr);
    if (g.messenger) {
        auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(g.instance, "vkDestroyDebugUtilsMessengerEXT"));
        destroy(g.instance, g.messenger, nullptr);
    }
    vkDestroyInstance(g.instance, nullptr);

    bool ok = true;
    auto expect = [&](bool condition, const char* what) {
        if (!condition) {
            std::fprintf(stderr, "fsr3_smoke: FAIL: %s\n", what);
            ok = false;
        }
    };
    expect(not_finite == 0, "the output has NaN or infinite values");
    expect(mean > 0.1 && std::fabs(mean - reference_mean) < 0.1, "the output's brightness is not the scene's");
    expect(error_fsr < error_stretch, "FSR is not closer to the scene than a bilinear stretch");
    expect(sharp_fsr > sharp_stretch, "FSR's edges are not sharper than a bilinear stretch");
    expect(validation_errors == 0, "validation errors");
    expect(fsr_errors == 0, "FSR reported errors");
    std::printf("fsr3_smoke: %s\n", ok ? "OK" : "FAILED");
    return ok ? 0 : 1;
}
