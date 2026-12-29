#include "gpu/vulkan/context.h"

#include "cafe/layout.h"
#include "cafe/runtime.h"
#include "gpu/backend.h"
#include "gpu/vulkan/guest_caches.h"
#include "gpu/vulkan/guest_memory_type.h"
#include "gpu/vulkan/memory_watch.h"
#include "gpu/vulkan/nr.h"
#include "gpu/vulkan/ray_needs.h"
#include "gpu/vulkan/upscale_provider.h"
#include "host/display_settings.h"
#if defined(__ANDROID__) || defined(_WIN32)
#include "gpu/vulkan/loader.h"
#endif

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>

#include <shaderc/shaderc.h>

#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif
#ifndef MREMAP_FIXED
#define MREMAP_FIXED 2
#endif
#endif

namespace cafe::gpu::vk {

void check_failed(const char* expression, VkResult result, const char* file, int line) {
    fatal("Vulkan: %s failed with %d (%s:%d)", expression, static_cast<int>(result), file, line);
}

namespace {

constexpr VkBufferUsageFlags kGuestUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                           VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                           VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

// Nothing can be added to a device that is there, and the game's own Options
// change the settings while it runs. So a computer's device has what any of
// them can need, as far as the graphics card has it: ray queries, FSR's
// optional features. A phone's has what was chosen when the game started: its
// drivers are the least known, and FSR is not offered there. (GSR 2 needs one
// feature more than the game: below, always on.)
#if defined(__ANDROID__)
constexpr bool kForAllSettings = false;
#else
constexpr bool kForAllSettings = true;
#endif

// Whether the run starts with FSR, to upscale or to generate frames: for the
// log. (The device can be made before the window resolves the settings:
// prepare_guest_memory.)
bool fsr_chosen() {
    std::vector<std::string> log; // (the window's to say)
    const host::display::Active active = host::display::resolved(host::display::chosen(), log);
    // (Neural rendering without an upscaler takes FSR 3: Renderer's constructor.)
    if (active.upscaler == host::display::Upscaler::kOff && nr::players()) return true;
    return host::display::is_fsr(active.upscaler) ||
           (active.extra_frames != host::display::ExtraFrames::kDrawn && active.fps > 60);
}

bool has_extension(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (const auto& e : list) {
        if (std::strcmp(e.extensionName, name) == 0) return true;
    }
    return false;
}

VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                              VkDebugUtilsMessageTypeFlagsEXT,
                                              const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        std::fprintf(stderr, "ttt2: vulkan: %s\n", data->pMessage);
    }
    return VK_FALSE;
}

// How guest memory may become the GPU's: imported, or the device's own
// mapped in its place, by the driver (placed) or moved there by hand
// (mremap). x86-64 only imports; Android may need any of them.
// TTT2_GPU_MEMORY=import, placed or mremap (or TTT2_GPU_FORCE=mremap) asks
// for one of them.
struct MemoryWays {
    bool import = true, place = false, move = false;
};
MemoryWays memory_ways() {
    const char* asked = std::getenv("TTT2_GPU_MEMORY");
    if ((asked != nullptr && std::strcmp(asked, "mremap") == 0) || forced("mremap")) return {false, false, true};
    if (asked != nullptr && std::strcmp(asked, "placed") == 0) return {false, true, false};
    if (asked != nullptr && std::strcmp(asked, "import") == 0) return {true, false, false};
#if defined(__ANDROID__)
    return {true, true, true};
#elif defined(__aarch64__)
    return {true, true, false};
#else
    return {true, false, false};
#endif
}

// The memory type of guest memory the device maps (guest_memory_type.h). Moved by hand, rather than none one the
// processor does not cache.
int guest_type(const VkPhysicalDeviceMemoryProperties& memory, uint32_t bits, bool uncached) {
    const bool first = kByHandHere != ByHand::kNever && forced("noncoherent");
    return guest_memory_type(memory, bits, uncached, first ? ByHand::kFirst : kByHandHere);
}

} // namespace

bool offscreen_asked() {
    const char* gpu = std::getenv("TTT2_GPU");
    return gpu != nullptr && std::strcmp(gpu, "offscreen") == 0;
}

bool ray_shadows_asked() {
    const char* rays = std::getenv("TTT2_RT_SHADOWS");
    return rays != nullptr && *rays != '\0' && std::strcmp(rays, "0") != 0;
}

std::string ray_light_lacks(VkPhysicalDevice physical) {
    return ray_light_lacks(physical, {vkEnumerateDeviceExtensionProperties, vkGetPhysicalDeviceProperties,
                                      vkGetPhysicalDeviceFeatures2, vkGetPhysicalDeviceProperties2});
}

bool forced(const char* way) {
    static const std::string list = [] {
        const char* v = std::getenv("TTT2_GPU_FORCE");
        return v != nullptr ? "," + std::string(v) + "," : std::string();
    }();
    return !list.empty() && list.find("," + std::string(way) + ",") != std::string::npos;
}

void Context::init(const std::vector<const char*>& instance_extensions) {
    std::vector<const char*> extensions = instance_extensions;
    std::vector<const char*> layers;
    // TTT2_VK_VALIDATION=1 enables the Khronos validation layer if installed.
    if (const char* v = std::getenv("TTT2_VK_VALIDATION"); v && *v == '1') {
        uint32_t count = 0;
        vkEnumerateInstanceLayerProperties(&count, nullptr);
        std::vector<VkLayerProperties> available(count);
        vkEnumerateInstanceLayerProperties(&count, available.data());
        for (const auto& l : available) {
            if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) validation = true;
        }
        if (validation) {
            layers.push_back("VK_LAYER_KHRONOS_validation");
            extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        } else {
            std::fprintf(stderr, "ttt2: TTT2_VK_VALIDATION: the validation layer is not installed\n");
        }
    }
    {
        uint32_t count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
        // (Offscreen: no surface, nor the extension that needs one.)
        surface_capabilities2 = !offscreen && has_extension(available, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        if (surface_capabilities2 &&
            std::none_of(extensions.begin(), extensions.end(), [](const char* e) {
                return std::strcmp(e, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) == 0;
            })) {
            extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        }
    }
#if defined(__aarch64__) && defined(__linux__)
    // Mesa's driver for Apple's GPUs (26.0 and newer) says it has
    // vertexPipelineStoresAndAtomics, which stream-out needs, only when its
    // option for it is on; drivers read their options from the environment.
    setenv("hk_enable_vertex_pipeline_stores_atomics", "true", 0);
#endif
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Tekken Tag Tournament 2";
    app.pEngineName = "ttt2";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    ici.ppEnabledExtensionNames = extensions.data();
    ici.enabledLayerCount = static_cast<uint32_t>(layers.size());
    ici.ppEnabledLayerNames = layers.data();
    const VkResult created = vkCreateInstance(&ici, nullptr, &instance);
#if defined(_WIN32)
    // (No driver registered with the PC's Vulkan loader, or a loader of Vulkan 1.0.)
    if (created == VK_ERROR_INCOMPATIBLE_DRIVER) fatal("%s", kNoVulkan);
#endif
    VK_CHECK(created);
    if (validation) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        VkDebugUtilsMessengerCreateInfoEXT dci{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        dci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        dci.pfnUserCallback = debug_callback;
        VkDebugUtilsMessengerEXT messenger;
        if (create) create(instance, &dci, nullptr, &messenger);
    }

    // A discrete GPU with everything the renderer needs, else the first that
    // has it; one that needs a way around something it lacks only when no GPU
    // needs none; the processor drawing (llvmpipe, SwiftShader) only when
    // there is no GPU at all, whatever it has.
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());
    const MemoryWays ways = memory_ways();
    const auto rank = [](const VkPhysicalDeviceProperties& p) {
        return p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
    };
    int best = -1, best_rank = -1;
    std::vector<uint32_t> usable;
    VkPhysicalDeviceProperties old{}; // (the GPU left out for its driver's Vulkan, the one with the newest)
#if defined(__ANDROID__)
    bool adreno = false; // (a GPU of Qualcomm's left out: Mesa's Turnip would run the game on it)
#endif
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t n = 0;
        vkEnumerateDeviceExtensionProperties(devices[i], nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> exts(n);
        vkEnumerateDeviceExtensionProperties(devices[i], nullptr, &n, exts.data());
        std::string missing;
        if (!offscreen && !has_extension(exts, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            missing += std::string(" ") + VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        }
        const bool pushes = has_extension(exts, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME) && !forced("sets");
        const bool imports = ways.import && has_extension(exts, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
        VkPhysicalDeviceMemoryProperties types;
        vkGetPhysicalDeviceMemoryProperties(devices[i], &types);
        const bool cached = guest_type(types, ~0u, false) >= 0;
        const bool places = ways.place && has_extension(exts, VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME) &&
                            has_extension(exts, VK_KHR_MAP_MEMORY_2_EXTENSION_NAME) && cached;
        // (Moved by hand only while guest memory is still empty, and not for
        // a driver drawing with the processor in this process, llvmpipe or
        // SwiftShader on Linux: it reads its memory through its own mapping,
        // which is gone then. The Android emulator's SwiftShader runs on the
        // host, behind gfxstream: there the pages themselves are shared.)
        VkPhysicalDeviceProperties kind;
        vkGetPhysicalDeviceProperties(devices[i], &kind);
#if defined(__ANDROID__)
        const bool in_process = false;
#else
        const bool in_process = kind.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
#endif
        const bool moves = ways.move && early && !in_process && guest_type(types, ~0u, true) >= 0;
        if (!imports && !places && !moves) {
            if (ways.import) missing += std::string(" ") + VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
            if (ways.place) missing += std::string(" ") + (cached ? VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME : "memory the processor caches");
            if (ways.move && early) missing += " host-visible coherent memory";
        }
        VkPhysicalDeviceFeatures features;
        vkGetPhysicalDeviceFeatures(devices[i], &features);
        const bool bc = features.textureCompressionBC && !forced("bc");
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devices[i], &p);
        if (!missing.empty() || p.apiVersion < VK_API_VERSION_1_3) {
            std::fprintf(stderr, "ttt2: GPU: %s left out: Vulkan %u.%u%s%s\n", p.deviceName,
                         VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
                         missing.empty() ? "" : ", without", missing.c_str());
            if (p.apiVersion < VK_API_VERSION_1_3 && p.apiVersion > old.apiVersion) old = p;
#if defined(__ANDROID__)
            // (What of Vulkan 1.2 and 1.3 the renderer needs, by the extensions that bring it to older drivers.)
            struct Need {
                const char* extension;
                uint32_t core; // (the version that has it)
                const char* what;
            };
            const Need needs[] = {{VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME, VK_API_VERSION_1_3, "dynamic rendering"},
                                  {VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME, VK_API_VERSION_1_3, "synchronization2"},
                                  {VK_EXT_SHADER_DEMOTE_TO_HELPER_INVOCATION_EXTENSION_NAME, VK_API_VERSION_1_3,
                                   "demote to helper invocation"},
                                  {VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME, VK_API_VERSION_1_2, "timeline semaphores"},
                                  {VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, VK_API_VERSION_1_2, "buffer device addresses"}};
            std::string lacks;
            for (const Need& need : needs) {
                if (p.apiVersion < need.core && !has_extension(exts, need.extension)) {
                    lacks += std::string(lacks.empty() ? "" : ", ") + need.what;
                }
            }
            if (p.apiVersion < VK_API_VERSION_1_3) {
                std::fprintf(stderr, "ttt2: GPU: %s: its driver has Vulkan %u.%u, the game needs 1.3%s%s\n", p.deviceName,
                             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
                             lacks.empty() ? "" : "; it lacks ", lacks.c_str());
            }
            adreno |= p.vendorID == 0x5143; // (Qualcomm's)
#endif
            continue;
        }
        usable.push_back(i);
        const bool complete = pushes && (imports || places) && bc && features.vertexPipelineStoresAndAtomics;
        const int r = (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 6) + (complete ? 3 : 0) + rank(p);
        if (best < 0 || r > best_rank) {
            best = static_cast<int>(i);
            best_rank = r;
            properties = p;
            placed_memory = !imports;
            moved_memory = !imports && !places;
            push_descriptors = pushes;
            bc_textures = bc;
        }
    }
    if (best < 0) {
#if defined(__ANDROID__)
        if (adreno && vulkan_driver_name() == nullptr) {
            fatal("Vulkan: the phone's own GPU driver cannot run the game (above: what it lacks). On this Adreno GPU "
                  "Mesa's Turnip driver can: the app loads it in place of the phone's (without the app: "
                  "TTT2_VULKAN_DRIVER=<path of Turnip's libvulkan_freedreno.so>)");
        }
#else
        if (old.apiVersion != 0) {
            fatal("The graphics driver of %s has Vulkan %u.%u, and the game needs Vulkan 1.3: install the newest driver for "
                  "it. If that one has no Vulkan 1.3 either, the graphics card is too old for the game.", old.deviceName,
                  VK_API_VERSION_MAJOR(old.apiVersion), VK_API_VERSION_MINOR(old.apiVersion));
        }
#endif
        fatal("Vulkan: no GPU supports Vulkan 1.3 with%s a way for guest memory (external host memory, placed or "
              "host-visible memory)", offscreen ? "" : " swapchain and");
    }
    physical = devices[best];
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    std::fprintf(stderr, "ttt2: GPU: %s\n", properties.deviceName);
    if (only_choose) return;
    swiftshader = std::strstr(properties.deviceName, "SwiftShader") != nullptr;
    // (Measured on the emulator over RADV: of buffers with a device address,
    // only those in cached memory always showed the GPU what the processor
    // wrote and the processor what the GPU wrote; uncached ones lost words
    // both ways, and stale addresses read from them faulted the GPU.)
    cached_host_memory = std::strstr(properties.deviceName, "GFXStream") != nullptr;
    if (cached_host_memory) {
        const VkMemoryPropertyFlags kind = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                           VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        bool cached = false;
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) cached |= (memory.memoryTypes[i].propertyFlags & kind) == kind;
        std::fprintf(stderr, cached ? "ttt2: GPU: gfxstream: memory shared with the processor taken cached (its uncached "
                                      "kind is not coherent)\n"
                                    : "ttt2: GPU: gfxstream offers no cached memory: what the processor and the GPU share "
                                      "may lose words (an AMD host: start the emulator with -feature "
                                      "-VulkanAllocateDeviceMemoryOnly)\n");
    }
    if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
        std::fprintf(stderr, "ttt2: GPU: this is the processor drawing, no graphics chip: far too slow to play\n");
    }
    for (uint32_t i : usable) {
        if (static_cast<int>(i) == best) continue;
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devices[i], &p);
        std::fprintf(stderr, "ttt2: GPU: %s usable too (a discrete GPU goes first, else the first listed)\n",
                     p.deviceName);
    }

    if (push_descriptors) {
        VkPhysicalDevicePushDescriptorPropertiesKHR pushing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 limits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        limits.pNext = &pushing;
        vkGetPhysicalDeviceProperties2(physical, &limits);
        max_push_descriptors = pushing.maxPushDescriptors;
    }

    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &family_count, families.data());
    queue_family = UINT32_MAX;
    for (uint32_t i = 0; i < family_count; ++i) {
        if ((families[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
            (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
            queue_family = i;
            break;
        }
    }
    if (queue_family == UINT32_MAX) fatal("Vulkan: no graphics queue");
    for (uint32_t i = 0; i < family_count; ++i) {
        if ((families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && !(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
            present_family = i;
            break;
        }
    }

    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> available(n);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, available.data());
    std::vector<const char*> device_extensions;
    if (!offscreen) device_extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    if (push_descriptors) device_extensions.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
    if (moved_memory) {
        // (no extension: plain host-visible memory)
    } else if (placed_memory) {
        device_extensions.push_back(VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME);
        device_extensions.push_back(VK_KHR_MAP_MEMORY_2_EXTENSION_NAME);
    } else {
        device_extensions.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
    }
    custom_border_color = has_extension(available, VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
    if (custom_border_color) device_extensions.push_back(VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
    present_wait = !offscreen && surface_capabilities2 && has_extension(available, VK_KHR_PRESENT_ID_2_EXTENSION_NAME) &&
                   has_extension(available, VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME);
    memory_budget = has_extension(available, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (memory_budget) device_extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    VkPhysicalDeviceCustomBorderColorFeaturesEXT border{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f12;
    f12.pNext = &f13;
    VkPhysicalDevicePresentId2FeaturesKHR id2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR};
    VkPhysicalDevicePresentWait2FeaturesKHR wait2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR};
    id2.pNext = &wait2;
    border.pNext = present_wait ? &id2 : nullptr;
    f13.pNext = custom_border_color ? static_cast<void*>(&border) : present_wait ? static_cast<void*>(&id2) : nullptr;
    vkGetPhysicalDeviceFeatures2(physical, &f2);
    present_wait = present_wait && id2.presentId2 && wait2.presentWait2;
    const auto require = [](VkBool32 feature, const char* name) {
        if (!feature) fatal("Vulkan: the GPU lacks %s", name);
    };
    require(f12.bufferDeviceAddress, "bufferDeviceAddress");
    require(f13.dynamicRendering, "dynamicRendering");
    require(f13.synchronization2, "synchronization2");
    require(f13.shaderDemoteToHelperInvocation, "shaderDemoteToHelperInvocation");
    // (Forced: not enabled either, so that the validation layer would name a store left in a vertex shader.)
    vertex_stores = f2.features.vertexPipelineStoresAndAtomics && !forced("streamout");

    VkPhysicalDeviceVulkan13Features e13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    e13.dynamicRendering = VK_TRUE;
    e13.synchronization2 = VK_TRUE;
    e13.shaderDemoteToHelperInvocation = VK_TRUE;
    e13.maintenance4 = f13.maintenance4;
    e13.pipelineCreationCacheControl = f13.pipelineCreationCacheControl;
    pipeline_cache_control = f13.pipelineCreationCacheControl;
    VkPhysicalDeviceVulkan12Features e12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    e12.bufferDeviceAddress = VK_TRUE;
    e12.samplerMirrorClampToEdge = f12.samplerMirrorClampToEdge;
    e12.timelineSemaphore = f12.timelineSemaphore;
    e12.pNext = &e13;
    VkPhysicalDeviceCustomBorderColorFeaturesEXT eborder{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT};
    if (custom_border_color) {
        eborder.customBorderColors = border.customBorderColors;
        eborder.customBorderColorWithoutFormat = border.customBorderColorWithoutFormat;
        custom_border_color = border.customBorderColors && border.customBorderColorWithoutFormat;
        e13.pNext = &eborder;
    }
    VkPhysicalDevicePresentId2FeaturesKHR eid2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR};
    VkPhysicalDevicePresentWait2FeaturesKHR ewait2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR};
    if (present_wait) {
        device_extensions.push_back(VK_KHR_PRESENT_ID_2_EXTENSION_NAME);
        device_extensions.push_back(VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME);
        eid2.presentId2 = VK_TRUE;
        ewait2.presentWait2 = VK_TRUE;
        eid2.pNext = &ewait2;
        ewait2.pNext = const_cast<void*>(e13.pNext);
        e13.pNext = &eid2;
    }
    VkPhysicalDeviceFeatures2 e2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    e2.pNext = &e12;
    VkPhysicalDeviceFeatures& ef = e2.features;
    const VkPhysicalDeviceFeatures& af = f2.features;
    ef.vertexPipelineStoresAndAtomics = vertex_stores ? VK_TRUE : VK_FALSE;
    ef.textureCompressionBC = bc_textures ? VK_TRUE : VK_FALSE;
    ef.independentBlend = af.independentBlend;
    ef.dualSrcBlend = af.dualSrcBlend;
    ef.logicOp = af.logicOp;
    ef.depthClamp = af.depthClamp;
    ef.depthBiasClamp = af.depthBiasClamp;
    ef.fillModeNonSolid = af.fillModeNonSolid;
    ef.wideLines = af.wideLines;
    ef.largePoints = af.largePoints;
    ef.samplerAnisotropy = af.samplerAnisotropy;
    ef.shaderClipDistance = af.shaderClipDistance;
    ef.imageCubeArray = af.imageCubeArray;
    ef.fragmentStoresAndAtomics = af.fragmentStoresAndAtomics;
    ef.shaderImageGatherExtended = af.shaderImageGatherExtended;
    ef.depthBounds = af.depthBounds;
    ef.shaderStorageImageWriteWithoutFormat = af.shaderStorageImageWriteWithoutFormat;
    storage_without_format = af.shaderStorageImageWriteWithoutFormat;

    // VK_EXT_extended_dynamic_state, on whichever GPU offers it, for RADV
    // 26.3.0 and 26.3.1 (Mesa): there a fragment shader writing depth or
    // stencil gets a "PS epilog" when the depth/stencil test enable is
    // dynamic, but the cache those epilogs live in is only made when the
    // device enables one of a list of features, this one among them, not for
    // the core Vulkan 1.3 states our draws use. Without it the first such draw
    // (the one after the title screen) reads a null pointer in the driver.
    // The draws need nothing new from it (they set the core 1.3 versions of
    // the states), no Mesa driver but RADV reads the feature, and RADV only
    // for that cache. Mesa's main branch makes the cache always: once 26.3.x
    // is gone this can go.
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT eds{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT};
    if (has_extension(available, VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        query.pNext = &eds;
        vkGetPhysicalDeviceFeatures2(physical, &query);
    }
    if (eds.extendedDynamicState) {
        device_extensions.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME);
        eds.pNext = e2.pNext;
        e2.pNext = &eds;
    }

    VkPhysicalDeviceMapMemoryPlacedFeaturesEXT placing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAP_MEMORY_PLACED_FEATURES_EXT};
    if (placed_memory && !moved_memory) {
        VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        query.pNext = &placing;
        vkGetPhysicalDeviceFeatures2(physical, &query);
        require(placing.memoryMapPlaced, "memoryMapPlaced");
        placing.memoryMapRangePlaced = placing.memoryUnmapReserve = VK_FALSE;
        placing.pNext = e2.pNext;
        e2.pNext = &placing;
    }

    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR executables{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR};
    pipeline_statistics = pipeline_statistics &&
                          has_extension(available, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
    if (pipeline_statistics) {
        device_extensions.push_back(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
        executables.pipelineExecutableInfo = VK_TRUE;
        executables.pNext = e2.pNext;
        e2.pNext = &executables;
    }

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci[2]{};
    qci[0].sType = qci[1].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci[0].queueFamilyIndex = queue_family;
    qci[0].queueCount = 1;
    qci[0].pQueuePriorities = &priority;
    qci[1].queueFamilyIndex = present_family;
    qci[1].queueCount = 1;
    const float compute_priorities[2] = {1.0f, 0.0f};
    qci[1].pQueuePriorities = compute_priorities;
#if defined(__linux__)
    {
        // Mesa's Turnip (Adreno) draws each render pass either in tiles of the
        // chip's own memory or straight into memory. By default it picks from
        // an estimate of the bytes each way moves, which takes the tiles for
        // passes that are faster drawn straight (the shadow pass); asked to, it
        // times both ways while the game runs and keeps the faster one. The
        // picture is the same either way. Read when the device is made; a
        // value already set (a player's, a test's) stays.
        VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        props2.pNext = &driver;
        vkGetPhysicalDeviceProperties2(physical, &props2);
        if (driver.driverID == VK_DRIVER_ID_MESA_TURNIP) {
            const char* own = std::getenv("TU_AUTOTUNE_ALGO");
            if (own && *own) {
                std::fprintf(stderr, "ttt2: GPU: Turnip draws each pass as TU_AUTOTUNE_ALGO=%s, set before the "
                                     "game started, says\n",
                             own);
            } else {
                setenv("TU_AUTOTUNE_ALGO", "profiled", 1);
                std::fprintf(stderr, "ttt2: GPU: Turnip times both ways of drawing each pass and keeps the faster "
                                     "(TU_AUTOTUNE_ALGO=profiled)\n");
            }
        }
    }
#endif
    // Ray traced shadows (TTT2_RT_SHADOWS=1) and traced light (ray_light_level()): ray queries and the structures
    // they need. When asked for; and for the light, which can be turned on later (Renderer::light_settings), on
    // every computer whose card has all of it.
    const auto unlinked = [&e2](void* features) {
        for (auto* at = reinterpret_cast<VkBaseOutStructure*>(&e2); at->pNext != nullptr; at = at->pNext) {
            if (at->pNext != features) continue;
            at->pNext = at->pNext->pNext;
            return;
        }
    };
    VkPhysicalDeviceAccelerationStructureFeaturesKHR estructure{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR equery{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    const bool light_too = ray_light_asked() || (kForAllSettings && ray_light_lacks(physical).empty());
    if (light_too || ray_shadows_asked()) {
        ray_query = !forced("rays") && std::all_of(std::begin(kRayExtensions), std::end(kRayExtensions),
                                                         [&](const char* name) { return has_extension(available, name); });
        if (ray_query) {
            VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            estructure.pNext = &equery;
            query.pNext = &estructure;
            vkGetPhysicalDeviceFeatures2(physical, &query);
            ray_query = estructure.accelerationStructure && equery.rayQuery;
        }
        if (ray_query) {
            estructure = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
            estructure.accelerationStructure = VK_TRUE;
            equery.rayQuery = VK_TRUE;
            equery.pNext = e2.pNext;
            estructure.pNext = &equery;
            e2.pNext = &estructure;
            device_extensions.insert(device_extensions.end(), std::begin(kRayExtensions), std::end(kRayExtensions));
            if (light_too) { // (it stays with the device should the rays be refused: core 1.2)
                if (present_family != UINT32_MAX && families[present_family].queueCount > 1 && !forced("oneline")) qci[1].queueCount = 2;
                many_pictures = f12.shaderSampledImageArrayNonUniformIndexing != VK_FALSE;
                e12.shaderSampledImageArrayNonUniformIndexing = f12.shaderSampledImageArrayNonUniformIndexing;
            }
        } else if (ray_shadows_asked() || ray_light_asked()) {
            std::fprintf(stderr, "ttt2: GPU: no ray traced shadows or light: %s has no ray queries\n", properties.deviceName);
        }
    }
    // FSR's optional features, on a computer, and only
    // those the device has: FSR 3's half floats, 16-bit storage and integers,
    // subgroup size control, typed storage-image reads; FSR 4's cooperative
    // matrices, 8-bit floats, compute derivatives, 8-bit integers, the memory
    // model, variable pointers, integer dot products. (Features can change a
    // driver's paths: TTT2_GPU_FORCE=nofsr leaves them out, to find that out.)
    const VkPhysicalDeviceFeatures2 e2_plain = e2;
    const VkPhysicalDeviceVulkan12Features e12_plain = e12;
    const VkPhysicalDeviceVulkan13Features e13_plain = e13;
    const size_t extensions_plain = device_extensions.size();
    VkPhysicalDeviceVulkan11Features e11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
#ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
    VkPhysicalDeviceCooperativeMatrixFeaturesKHR ecoop{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
#endif
#ifdef VK_EXT_SHADER_FLOAT8_EXTENSION_NAME
    VkPhysicalDeviceShaderFloat8FeaturesEXT efloat8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT};
#endif
#ifdef VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME
    VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR ederiv{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR};
#endif
#if defined(__linux__) && defined(VK_EXT_COOPERATIVE_MATRIX_MAINTENANCE_1_EXTENSION_NAME)
    VkPhysicalDeviceCooperativeMatrixMaintenance1FeaturesEXT emaint1{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_MAINTENANCE_1_FEATURES_EXT};
#endif
    bool coopmat_conversions = false;
    std::string upscaler_features, upscaler_missing;
    // (The motion vectors are written as RG16F: upscale_motion.cpp. A phone's GSR 2 takes them.)
    if (!kForAllSettings) ef.shaderStorageImageExtendedFormats = af.shaderStorageImageExtendedFormats;
    if (kForAllSettings && !forced("nofsr")) {
        VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
        VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        query.pNext = &f11;
#ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
        VkPhysicalDeviceCooperativeMatrixFeaturesKHR fcoop{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
        const bool has_coop = has_extension(available, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME);
        if (has_coop) fcoop.pNext = query.pNext, query.pNext = &fcoop;
#endif
#ifdef VK_EXT_SHADER_FLOAT8_EXTENSION_NAME
        VkPhysicalDeviceShaderFloat8FeaturesEXT ffloat8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT};
        const bool has_float8 = has_extension(available, VK_EXT_SHADER_FLOAT8_EXTENSION_NAME);
        if (has_float8) ffloat8.pNext = query.pNext, query.pNext = &ffloat8;
#endif
#ifdef VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME
        VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR fderiv{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR};
        const bool has_deriv = has_extension(available, VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
        if (has_deriv) fderiv.pNext = query.pNext, query.pNext = &fderiv;
#endif
#if defined(__linux__) && defined(VK_EXT_COOPERATIVE_MATRIX_MAINTENANCE_1_EXTENSION_NAME)
        VkPhysicalDeviceCooperativeMatrixMaintenance1FeaturesEXT fmaint1{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_MAINTENANCE_1_FEATURES_EXT};
        const bool has_maint1 = has_extension(available, VK_EXT_COOPERATIVE_MATRIX_MAINTENANCE_1_EXTENSION_NAME);
        if (has_maint1) fmaint1.pNext = query.pNext, query.pNext = &fmaint1;
#endif
        vkGetPhysicalDeviceFeatures2(physical, &query);
        const auto take = [&](VkBool32 have, VkBool32& enable, const char* name) {
            if (have) enable = VK_TRUE;
            (have ? upscaler_features : upscaler_missing) += std::string(" ") + name;
            return have != VK_FALSE;
        };
        VkBool32 int16 = af.shaderInt16;
        if (forced("fullfloat")) {
            f12.shaderFloat16 = f11.storageBuffer16BitAccess = f11.uniformAndStorageBuffer16BitAccess = int16 = VK_FALSE;
        }
        // FSR 3. (Its half-float shaders do their integers in 16 bits too. They use no group operation: the quad
        // swaps are in passes with full floats only, so shaderSubgroupExtendedTypes is not needed;
        // tests/fsr3_shader_test.cpp checks both, and that
        // they keep nothing of 16 bits in buffers: no Adreno has that for uniform ones.)
        bool half = take(f12.shaderFloat16, e12.shaderFloat16, "shaderFloat16");
        take(f11.storageBuffer16BitAccess, e11.storageBuffer16BitAccess, "storageBuffer16BitAccess");
        take(f11.uniformAndStorageBuffer16BitAccess, e11.uniformAndStorageBuffer16BitAccess,
             "uniformAndStorageBuffer16BitAccess");
        half = take(int16, ef.shaderInt16, "shaderInt16") && half;
        upscaler_half = half;
        upscaler_wave64 = take(f13.subgroupSizeControl, e13.subgroupSizeControl, "subgroupSizeControl");
        take(f13.computeFullSubgroups, e13.computeFullSubgroups, "computeFullSubgroups");
        upscaler_formats = take(af.shaderStorageImageExtendedFormats, ef.shaderStorageImageExtendedFormats,
                                "shaderStorageImageExtendedFormats");
        upscaler_formats = take(af.shaderStorageImageReadWithoutFormat, ef.shaderStorageImageReadWithoutFormat,
                                "shaderStorageImageReadWithoutFormat") &&
                           upscaler_formats && storage_without_format;
        // FSR 4.
        bool fsr4 = take(f12.shaderInt8, e12.shaderInt8, "shaderInt8");
        fsr4 = take(f12.vulkanMemoryModel, e12.vulkanMemoryModel, "vulkanMemoryModel") && fsr4;
        fsr4 = take(f11.variablePointers, e11.variablePointers, "variablePointers") && fsr4;
        fsr4 = take(f11.variablePointersStorageBuffer, e11.variablePointersStorageBuffer, "variablePointersStorageBuffer") && fsr4;
        fsr4 = take(f13.shaderIntegerDotProduct, e13.shaderIntegerDotProduct, "shaderIntegerDotProduct") && fsr4;
        // What AMD's FSR 4 code uses besides (Khronos' validation layer names them while it runs): Device-scope
        // atomics, partially bound descriptors, barriers on a depth+stencil image's depth alone.
        take(f12.vulkanMemoryModelDeviceScope, e12.vulkanMemoryModelDeviceScope, "vulkanMemoryModelDeviceScope");
        take(f12.descriptorBindingPartiallyBound, e12.descriptorBindingPartiallyBound, "descriptorBindingPartiallyBound");
        take(f12.separateDepthStencilLayouts, e12.separateDepthStencilLayouts, "separateDepthStencilLayouts");
        e11.pNext = e2.pNext;
        e2.pNext = &e11;
        const auto extension = [&](bool have, const char* name, void* features, void*& next) {
            if (!have) {
                upscaler_missing += std::string(" ") + name;
                return false;
            }
            device_extensions.push_back(name);
            upscaler_features += std::string(" ") + name;
            next = e2.pNext;
            e2.pNext = features;
            return true;
        };
#ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
        ecoop.cooperativeMatrix = VK_TRUE;
        const bool coop = extension(has_coop && fcoop.cooperativeMatrix, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME, &ecoop,
                                    ecoop.pNext);
        fsr4 = coop && fsr4;
#else
        const bool coop = false;
        fsr4 = false;
        upscaler_missing += " VK_KHR_cooperative_matrix (not in these headers)";
#endif
#ifdef VK_EXT_SHADER_FLOAT8_EXTENSION_NAME
        efloat8.shaderFloat8 = VK_TRUE;
        efloat8.shaderFloat8CooperativeMatrix = coop && ffloat8.shaderFloat8CooperativeMatrix;
        fsr4 = extension(has_float8 && ffloat8.shaderFloat8, VK_EXT_SHADER_FLOAT8_EXTENSION_NAME, &efloat8,
                         efloat8.pNext) &&
               efloat8.shaderFloat8CooperativeMatrix && fsr4;
#else
        (void)coop;
        fsr4 = false;
        upscaler_missing += " VK_EXT_shader_float8 (not in these headers)";
#endif
#ifdef VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME
        ederiv.computeDerivativeGroupLinear = VK_TRUE;
        fsr4 = extension(has_deriv && fderiv.computeDerivativeGroupLinear, VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME,
                         &ederiv, ederiv.pNext) &&
               fsr4;
#else
        fsr4 = false;
        upscaler_missing += " VK_KHR_compute_shader_derivatives (not in these headers)";
#endif
#if defined(__linux__) && defined(VK_EXT_COOPERATIVE_MATRIX_MAINTENANCE_1_EXTENSION_NAME)
        // Linux: AMD's FP8 shaders (RDNA 4) declare NVIDIA's matrix conversions, which RADV lacks; the ffx-vk-linux
        // library that runs AMD's DLLs here rewrites them to this extension's (upscale::set_amd_features).
        emaint1.cooperativeMatrixConversions = VK_TRUE;
        coopmat_conversions = extension(has_maint1 && fmaint1.cooperativeMatrixConversions,
                                        VK_EXT_COOPERATIVE_MATRIX_MAINTENANCE_1_EXTENSION_NAME, &emaint1, emaint1.pNext);
#endif
        upscaler_fsr4 = fsr4;
    }
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &e2;
    dci.queueCreateInfoCount = present_family != UINT32_MAX ? 2 : 1;
    dci.pQueueCreateInfos = qci;
    dci.enabledExtensionCount = static_cast<uint32_t>(device_extensions.size());
    dci.ppEnabledExtensionNames = device_extensions.data();
    // The optional neural-rendering plugin's extensions and features
    // (gpu/vulkan/nr.h), added to these structures in place.
    // Should it fail, or the driver refuse the device with them, the device
    // is made from these copies, as without it.
    const auto chain = [&] {
        return std::make_tuple(dci, e2, e11, e12, e13, eborder, eid2, ewait2, eds, placing, executables, estructure, equery
#ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
                               , ecoop
#endif
#ifdef VK_EXT_SHADER_FLOAT8_EXTENSION_NAME
                               , efloat8
#endif
        );
    };
    std::optional<decltype(chain())> plain;
    const auto restore = [&] {
        std::tie(dci, e2, e11, e12, e13, eborder, eid2, ewait2, eds, placing, executables, estructure, equery
#ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
                 , ecoop
#endif
#ifdef VK_EXT_SHADER_FLOAT8_EXTENSION_NAME
                 , efloat8
#endif
                 ) = *plain;
    };
    bool nr_patched = false;
    if (neural && nr::wanted()) {
        plain = chain();
        nr_patched = nr::patch_device(instance, physical, dci);
        if (!nr_patched) restore();
    }
    VkResult made = vkCreateDevice(physical, &dci, nullptr, &device);
    if (made != VK_SUCCESS && nr_patched) {
        nr::device_refused();
        restore();
        made = vkCreateDevice(physical, &dci, nullptr, &device);
    }
    // Refused by the driver, the device is made without the upscaler's
    // features; if that is not it, with them and without the rays; then
    // without either. So nobody loses the one for the other, which he may
    // never have chosen.
    if (made != VK_SUCCESS) {
        const VkResult refused = made;
        const VkPhysicalDeviceFeatures2 e2_all = e2;
        const VkPhysicalDeviceVulkan12Features e12_all = e12;
        const VkPhysicalDeviceVulkan13Features e13_all = e13;
        const std::vector<const char*> extensions_all = device_extensions;
        const bool upscaler = !upscaler_features.empty(), rays = ray_query;
        struct Without {
            bool upscaler, rays;
            const char* what;
        };
        for (const Without& w : {Without{true, false, "the upscaler's features"}, Without{false, true, "ray queries"},
                                 Without{true, true, "the upscaler's features and ray queries"}}) {
            if (made == VK_SUCCESS || (w.upscaler && !upscaler) || (w.rays && !rays)) continue;
            e2 = w.upscaler ? e2_plain : e2_all;
            e12 = w.upscaler ? e12_plain : e12_all;
            e13 = w.upscaler ? e13_plain : e13_all;
            device_extensions = extensions_all;
            if (w.upscaler) device_extensions.resize(extensions_plain);
            if (w.rays) {
                unlinked(&estructure);
                unlinked(&equery);
                std::erase_if(device_extensions, [](const char* name) {
                    return std::any_of(std::begin(kRayExtensions), std::end(kRayExtensions),
                                       [&](const char* ray) { return std::strcmp(name, ray) == 0; });
                });
            }
            dci.enabledExtensionCount = static_cast<uint32_t>(device_extensions.size());
            dci.ppEnabledExtensionNames = device_extensions.data();
            made = vkCreateDevice(physical, &dci, nullptr, &device);
            if (made != VK_SUCCESS) continue;
            std::fprintf(stderr, "ttt2: GPU: the driver refused the device with all that the settings can need (%d): made "
                                 "without %s\n",
                         static_cast<int>(refused), w.what);
            if (w.rays) ray_query = false, rays_refused = true;
            if (w.upscaler) {
                upscaler_features.clear();
                upscaler_half = upscaler_wave64 = upscaler_fsr4 = upscaler_formats = false;
            }
        }
    }
    if (made != VK_SUCCESS) check_failed("vkCreateDevice(physical, &dci, nullptr, &device)", made, __FILE__, __LINE__);
    upscale::set_amd_features(coopmat_conversions && !upscaler_features.empty()); // (not when made without them)
    if ((!upscaler_features.empty() || !upscaler_missing.empty()) && fsr_chosen()) {
        std::fprintf(stderr, "ttt2: GPU: for the upscaler:%s%s%s (FSR 3 in half floats: %s; FSR 4's features: %s)\n",
                     upscaler_features.c_str(), upscaler_missing.empty() ? "" : "; the device lacks",
                     upscaler_missing.c_str(), upscaler_half ? "yes" : "no", upscaler_fsr4 ? "all" : "not all");
    }
    if (ray_query) {
        // (Guest memory imported from the process: a driver may not build from such buffers.)
        VkPhysicalDeviceExternalBufferInfo info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO};
        info.usage = kGuestUsage | build_input();
        info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
        VkExternalBufferProperties external{VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
        vkGetPhysicalDeviceExternalBufferProperties(physical, &info, &external);
        guest_build_input = placed_memory || (external.externalMemoryProperties.externalMemoryFeatures &
                                              VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) != 0;
    }
    vkGetDeviceQueue(device, queue_family, 0, &queue);
    if (present_family != UINT32_MAX) vkGetDeviceQueue(device, present_family, 0, &present_queue);
    if (qci[1].queueCount > 1) vkGetDeviceQueue(device, present_family, 1, &trace_queue);
    if (moved_memory) {
        // (vkMapMemory)
    } else if (placed_memory) {
        map_memory2 = reinterpret_cast<PFN_vkMapMemory2KHR>(vkGetDeviceProcAddr(device, "vkMapMemory2KHR"));
    } else {
        get_memory_host_pointer_properties = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(
            vkGetDeviceProcAddr(device, "vkGetMemoryHostPointerPropertiesEXT"));
    }
    if (push_descriptors) {
        cmd_push_descriptor_set =
            reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(device, "vkCmdPushDescriptorSetKHR"));
    }
    // The ways taken around what the driver lacks (none on a PC's GPU: no line then).
    if (!push_descriptors || moved_memory || !bc_textures || !vertex_stores) {
        std::fprintf(stderr, "ttt2: GPU: ways around what %s lacks:%s%s%s%s\n",
                     forced("sets") || forced("mremap") || forced("bc") || forced("streamout") ? "the driver (TTT2_GPU_FORCE)"
                                                                                            : "the driver",
                     push_descriptors ? "" : " descriptor sets (no push descriptors);",
                     moved_memory ? " guest memory moved into place (no host import, no placed mapping);" : "",
                     bc_textures ? "" : " BC textures decoded on upload;",
                     vertex_stores ? "" : " stream-out by a compute pass (no vertex shader stores);");
    }
    if (present_wait) {
        wait_for_present = reinterpret_cast<PFN_vkWaitForPresent2KHR>(vkGetDeviceProcAddr(device, "vkWaitForPresent2KHR"));
        present_wait = wait_for_present != nullptr;
    }
}

uint32_t Context::memory_type(uint32_t type_bits, VkMemoryPropertyFlags flags, VkMemoryPropertyFlags preferred) const {
    if (cached_host_memory && (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) {
        for (const VkMemoryPropertyFlags extra : {preferred, VkMemoryPropertyFlags{0}}) {
            const VkMemoryPropertyFlags wanted = flags | extra | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
            for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
                if ((type_bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
            }
        }
    }
    for (uint32_t i = 0; i < memory.memoryTypeCount && preferred != 0; ++i) {
        const VkMemoryPropertyFlags wanted = flags | preferred;
        if ((type_bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
    }
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & flags) == flags) return i;
    }
    fatal("Vulkan: no memory type 0x%X with properties 0x%X", type_bits, flags);
}

Buffer Context::create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags,
                              VkMemoryPropertyFlags preferred) {
    Buffer b;
    b.size = size;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    VK_CHECK(vkCreateBuffer(device, &bci, nullptr, &b.buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, b.buffer, &req);
    VkMemoryAllocateFlagsInfo flags_info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags_info.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.pNext = &flags_info;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, flags, preferred);
    VK_CHECK(vkAllocateMemory(device, &mai, nullptr, &b.memory));
    VK_CHECK(vkBindBufferMemory(device, b.buffer, b.memory, 0));
    if (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        void* p = nullptr;
        VK_CHECK(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &p));
        b.mapped = static_cast<uint8_t*>(p);
    }
    VkBufferDeviceAddressInfo bai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    bai.buffer = b.buffer;
    b.address = vkGetBufferDeviceAddress(device, &bai);
    if (memory_watched() != 0) living_memory().born(b.address, size);
    return b;
}

Buffer Context::try_create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags,
                                  VkMemoryPropertyFlags avoid) {
    Buffer b;
    b.size = size;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (vkCreateBuffer(device, &bci, nullptr, &b.buffer) != VK_SUCCESS) return Buffer{};
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, b.buffer, &req);
    int type = -1;
    // (pass 0: a cached type, for cached_host_memory; 1: any; both without `avoid`; 2: any type at all)
    const bool cached_first = cached_host_memory && (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    for (int pass = cached_first ? 0 : 1; pass < 3 && type < 0; ++pass) {
        const VkMemoryPropertyFlags wanted = flags | (pass == 0 ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0);
        for (uint32_t i = 0; i < memory.memoryTypeCount && type < 0; ++i) {
            const VkMemoryPropertyFlags f = memory.memoryTypes[i].propertyFlags;
            if ((req.memoryTypeBits & (1u << i)) && (f & wanted) == wanted && (pass == 2 || !(f & avoid))) {
                type = static_cast<int>(i);
            }
        }
    }
    VkMemoryAllocateFlagsInfo flags_info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags_info.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.pNext = &flags_info;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = static_cast<uint32_t>(type);
    if (type < 0 || vkAllocateMemory(device, &mai, nullptr, &b.memory) != VK_SUCCESS) {
        vkDestroyBuffer(device, b.buffer, nullptr);
        return Buffer{};
    }
    VK_CHECK(vkBindBufferMemory(device, b.buffer, b.memory, 0));
    if (memory.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        void* p = nullptr;
        if (vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) {
            destroy_buffer(b);
            return Buffer{};
        }
        b.mapped = static_cast<uint8_t*>(p);
    }
    VkBufferDeviceAddressInfo bai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    bai.buffer = b.buffer;
    b.address = vkGetBufferDeviceAddress(device, &bai);
    if (memory_watched() != 0) living_memory().born(b.address, size);
    return b;
}

VkDeviceSize Context::video_memory_left() const {
    if (!memory_budget) return UINT64_MAX;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    p.pNext = &budget;
    vkGetPhysicalDeviceMemoryProperties2(physical, &p);
    // The largest device-local heap.
    int heap = -1;
    for (uint32_t i = 0; i < p.memoryProperties.memoryHeapCount; ++i) {
        const VkMemoryHeap& h = p.memoryProperties.memoryHeaps[i];
        if ((h.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
            (heap < 0 || h.size > p.memoryProperties.memoryHeaps[heap].size)) {
            heap = static_cast<int>(i);
        }
    }
    if (heap < 0) return UINT64_MAX;
    // (TTT2_VIDEO_MEMORY=<MiB>, a test: as if the card had so much for this program.)
    static const VkDeviceSize most = [] {
        const char* v = std::getenv("TTT2_VIDEO_MEMORY");
        return v != nullptr && *v != '\0' ? static_cast<VkDeviceSize>(std::strtoull(v, nullptr, 10)) << 20 : VkDeviceSize{UINT64_MAX};
    }();
    budget.heapBudget[heap] = std::min(budget.heapBudget[heap], most);
    return budget.heapBudget[heap] > budget.heapUsage[heap] ? budget.heapBudget[heap] - budget.heapUsage[heap] : 0;
}

// (Under watch, memory_watch.h: kept for a while, and with a processor's driver out of reach.)
static void keep_given_back(VkDevice device, const Buffer& b) {
    static std::mutex mutex;
    static std::deque<Buffer> kept;
    static VkDeviceSize bytes = 0;
    living_memory().dead(b.address);
#if !defined(_WIN32)
    if (memory_watched() >= 2 && b.mapped != nullptr && b.address == reinterpret_cast<uintptr_t>(b.mapped)) {
        const uintptr_t page = static_cast<uintptr_t>(sysconf(_SC_PAGESIZE)), start = reinterpret_cast<uintptr_t>(b.mapped);
        const uintptr_t first = (start + page - 1) / page * page, last = (start + b.size) / page * page;
        std::memset(b.mapped, 0xFB, std::min<size_t>(first - start, b.size)); // (its last page's rest is another's, perhaps)
        if (last > first) {
            madvise(reinterpret_cast<void*>(first), last - first, MADV_DONTNEED);
            if (mprotect(reinterpret_cast<void*>(first), last - first, PROT_NONE) == 0) return; // (for good)
        }
    }
#endif
    std::lock_guard lock(mutex);
    kept.push_back(b);
    bytes += b.size;
    while (bytes > VkDeviceSize{2} << 30) {
        vkDestroyBuffer(device, kept.front().buffer, nullptr);
        vkFreeMemory(device, kept.front().memory, nullptr);
        bytes -= kept.front().size;
        kept.pop_front();
    }
}

void Context::destroy_buffer(Buffer& b) {
    if (memory_watched() != 0 && b.buffer != VK_NULL_HANDLE && b.memory != VK_NULL_HANDLE && b.address != 0) {
        keep_given_back(device, b);
        b = Buffer{};
        return;
    }
    if (b.buffer) vkDestroyBuffer(device, b.buffer, nullptr);
    if (b.memory) vkFreeMemory(device, b.memory, nullptr);
    b = Buffer{};
}

VkDeviceMemory Context::allocate_image_memory(VkImage image) {
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, image, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory mem;
    VK_CHECK(vkAllocateMemory(device, &mai, nullptr, &mem));
    VK_CHECK(vkBindImageMemory(device, image, mem, 0));
    return mem;
}

// ---------------------------------------------------------- guest memory

namespace {

struct Range {
    uint32_t base, size;
};
// MEM2 holds the title's data and heaps, MEM1 its fast memory; together
// they hold every buffer the GPU reads.
// (guest_caches.h.)
constexpr const char* kByHand = ": the GPU shares no caches with the processor, they are written back by hand";
constexpr Range kRanges[] = {{layout::kMem2Base, layout::kMem2End - layout::kMem2Base},
                             {layout::kMem1Base, layout::kMem1Size}};

} // namespace

void GuestMemory::init(Context& c) {
    if (forced("noncoherent")) return apart(c);
    for (const Range& r : kRanges) {
        // Import the committed part from the region's start.
        uint32_t size = 0;
        while (size < r.size && guest_memory_committed(r.base + size, 0x10000)) size += 0x10000;
        if (size == 0) continue;
        void* host = guest_pointer(r.base);
        VkMemoryHostPointerPropertiesEXT props{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
        VK_CHECK(c.get_memory_host_pointer_properties(c.device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
                                                     host, &props));
        Region region{r.base, size, {}};
        VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
        ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.pNext = &ext;
        bci.size = size;
        VkImportMemoryHostPointerInfoEXT import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT};
        import.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
        import.pHostPointer = host;
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        flags.pNext = &import;
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.pNext = &flags;
        mai.allocationSize = size;
        VkMemoryRequirements req;
        const char* step = nullptr; // (for the message: where it failed)
        const auto bring_in = [&]() -> VkResult {
            step = "vkCreateBuffer (guest memory)";
            bci.usage = kGuestUsage | (c.guest_build_input ? c.build_input() : 0);
            if (const VkResult r = vkCreateBuffer(c.device, &bci, nullptr, &region.buffer.buffer); r != VK_SUCCESS) {
                region.buffer.buffer = VK_NULL_HANDLE;
                return r;
            }
            vkGetBufferMemoryRequirements(c.device, region.buffer.buffer, &req);
            const uint32_t types = props.memoryTypeBits & req.memoryTypeBits;
            step = "the choice of a memory type (guest memory)";
            if (types == 0 && c.guest_build_input) return VK_ERROR_INVALID_EXTERNAL_HANDLE; // (tried again below)
            mai.memoryTypeIndex = c.memory_type(types, 0);
            step = "vkAllocateMemory (guest memory)";
            if (const VkResult r = vkAllocateMemory(c.device, &mai, nullptr, &region.buffer.memory); r != VK_SUCCESS) {
                region.buffer.memory = VK_NULL_HANDLE;
                return r;
            }
            step = "vkBindBufferMemory (guest memory)";
            return vkBindBufferMemory(c.device, region.buffer.buffer, region.buffer.memory, 0);
        };
        VkResult brought = bring_in();
        if (brought != VK_SUCCESS && c.guest_build_input) {
            // (The usage that structures are built from is the one thing asked here that nothing but the traced light
            // needs, and that can do with copies: ray_shadows.cpp.)
            std::fprintf(stderr, "ttt2: GPU: guest memory is not taken for the rays' structures: %s failed with %d\n", step,
                         static_cast<int>(brought));
            vkDestroyBuffer(c.device, region.buffer.buffer, nullptr);
            vkFreeMemory(c.device, region.buffer.memory, nullptr);
            region.buffer = {};
            c.guest_build_input = false;
            brought = bring_in();
        }
        if (brought != VK_SUCCESS) check_failed(step, brought, __FILE__, __LINE__);
        const VkMemoryType& type = c.memory.memoryTypes[mai.memoryTypeIndex];
        VkBufferDeviceAddressInfo bai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        bai.buffer = region.buffer.buffer;
        region.buffer.address = vkGetBufferDeviceAddress(c.device, &bai);
        region.buffer.size = size;
        if (memory_watched() != 0) living_memory().born(region.buffer.address, region.buffer.size);
        // (Whether the GPU caches it, HOST_CACHED 0x8, decides much of what reading it costs.)
        const VkMemoryHeap& heap = c.memory.memoryHeaps[type.heapIndex];
        std::fprintf(stderr,
                     "ttt2: GPU: guest memory 0x%08X-0x%08X imported (memory type %u of 0x%X, flags 0x%X; heap %u, "
                     "flags 0x%X, %llu MiB)\n",
                     r.base, r.base + size - 1, mai.memoryTypeIndex, props.memoryTypeBits & req.memoryTypeBits,
                     type.propertyFlags, type.heapIndex, heap.flags, static_cast<unsigned long long>(heap.size >> 20));
        regions_.push_back(region);
        keep_guest_memory_fast(r.base, size);
    }
}

// TTT2_GPU_FORCE=noncoherent where the GPU imports guest memory (a computer's): a memory of its own instead, brought in
// step with the title's by the same calls that do it on a phone (guest_caches.h).
void GuestMemory::apart(Context& c) {
    for (const Range& r : kRanges) {
        Region region{r.base, r.size, {}};
        region.buffer = c.create_buffer(r.size, kGuestUsage, kSeenByBoth, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        std::memset(region.buffer.mapped, 0, r.size);
        regions_.push_back(region);
    }
    by_hand_ = true;
    std::fprintf(stderr, "ttt2: GPU: TEST: guest memory kept apart from the GPU's, in step only by what is written back and dropped by hand\n");
}

void GuestMemory::keep_in_step(GuestCaches& caches) const {
    if (!by_hand_) return;
    caches.start();
    for (const Region& r : regions_) {
        if (r.buffer.mapped != nullptr) caches.simulate(r.base, r.size, r.buffer.mapped); // (apart())
    }
}

void GuestMemory::place(Context& c) {
    for (const Range& r : kRanges) {
        Region region{r.base, r.size, {}};
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = r.size;
        bci.usage = kGuestUsage | (c.guest_build_input ? c.build_input() : 0);
        VK_CHECK(vkCreateBuffer(c.device, &bci, nullptr, &region.buffer.buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(c.device, region.buffer.buffer, &req);
        if (req.size > r.size) {
            fatal("Vulkan: guest memory 0x%08X needs %llu bytes more than it has", r.base,
                  static_cast<unsigned long long>(req.size - r.size));
        }
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.pNext = &flags;
        mai.allocationSize = r.size;
        const int type = guest_type(c.memory, req.memoryTypeBits, false);
        if (type < 0) fatal("Vulkan: the driver has no memory the processor caches for guest memory 0x%08X", r.base);
        mai.memoryTypeIndex = static_cast<uint32_t>(type);
        VK_CHECK(vkAllocateMemory(c.device, &mai, nullptr, &region.buffer.memory));
        VK_CHECK(vkBindBufferMemory(c.device, region.buffer.buffer, region.buffer.memory, 0));
        VkMemoryMapPlacedInfoEXT at{VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT};
        at.pPlacedAddress = guest_pointer(r.base);
        VkMemoryMapInfoKHR map{VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR};
        map.pNext = &at;
        map.flags = VK_MEMORY_MAP_PLACED_BIT_EXT;
        map.memory = region.buffer.memory;
        map.size = VK_WHOLE_SIZE;
        void* mapped = nullptr;
        VK_CHECK(c.map_memory2(c.device, &map, &mapped));
        if (mapped != at.pPlacedAddress) fatal("Vulkan: guest memory 0x%08X was not mapped in its place", r.base);
        std::memset(mapped, 0, r.size); // (the title's .bss and heaps start as zeros; Vulkan promises nothing)
        VkBufferDeviceAddressInfo bai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        bai.buffer = region.buffer.buffer;
        region.buffer.address = vkGetBufferDeviceAddress(c.device, &bai);
        region.buffer.size = r.size;
        if (memory_watched() != 0) living_memory().born(region.buffer.address, region.buffer.size);
        const VkMemoryPropertyFlags kind = c.memory.memoryTypes[type].propertyFlags;
        std::fprintf(stderr, "ttt2: GPU: guest memory 0x%08X-0x%08X is the device's, mapped in place (memory type %u, flags 0x%X)%s\n",
                     r.base, r.base + r.size - 1, mai.memoryTypeIndex, kind, kept_by_hand(kind) ? kByHand : "");
        regions_.push_back(region);
        by_hand_ = by_hand_ || kept_by_hand(kind);
    }
    if (by_hand_) check_by_hand(c);
}

namespace {

// One command buffer on the device's queue, waited for.
template <typename Record>
void run_once(Context& c, Record record) {
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = c.queue_family;
    VkCommandPool pool;
    VK_CHECK(vkCreateCommandPool(c.device, &pci, nullptr, &pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb;
    VK_CHECK(vkAllocateCommandBuffers(c.device, &ai, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cb, &bi));
    record(cb);
    VK_CHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    VK_CHECK(vkQueueSubmit(c.queue, 1, &si, VK_NULL_HANDLE));
    VK_CHECK(vkQueueWaitIdle(c.queue));
    vkDestroyCommandPool(c.device, pool, nullptr);
}

#if !defined(_WIN32)
void host_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    const VkPipelineStageFlags stages =
        VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    vkCmdPipelineBarrier(cb, stages, stages, 0, 1, &mb, 0, nullptr, 0, nullptr);
}

// Shaders reach guest memory by device address, which transfer commands do
// not: memory a fill and a copy see right may still lose what a shader reads
// or writes there (on the emulator's gfxstream, its uncached kinds lost a few
// words in a hundred that way and passed a check by transfers). So a shader
// reads the processor's words of the first half, 16 bytes at a time as draws
// read guest memory, and writes each plus one into the second half.
constexpr const char* kCheckShader = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 64) in;
layout(buffer_reference, std430, buffer_reference_align = 16) buffer Quads { uvec4 q[]; };
layout(push_constant) uniform Check { uvec2 address; uint quads; } check;
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i < check.quads) Quads(check.address).q[check.quads + i] = Quads(check.address).q[i] + uvec4(1u);
}
)";

struct ShaderCheck {
    uint32_t words = 0;
    uint32_t written_unseen = 0; // the shader's write not seen by the processor
    uint32_t read_otherwise = 0; // the processor's word read otherwise by the shader
};

// `words` words at `host` (device address `device`): the first half the
// processor's, the second the shader's. `by_hand`: the caches kept in step
// as they are for the renderer's draws.
ShaderCheck check_by_shader(Context& c, uint32_t* host, VkDeviceAddress device, uint32_t words, bool by_hand) {
    shaderc_compiler_t compiler = shaderc_compiler_initialize();
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler, kCheckShader, std::strlen(kCheckShader),
                                                                   shaderc_compute_shader, "check", "main", options);
    shaderc_compile_options_release(options);
    if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
        fatal("Vulkan: the guest memory check shader does not compile: %s", shaderc_result_get_error_message(result));
    }
    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mci.codeSize = shaderc_result_get_length(result);
    mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(c.device, &mci, nullptr, &module));
    shaderc_result_release(result);
    shaderc_compiler_release(compiler);
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &range;
    VkPipelineLayout layout;
    VK_CHECK(vkCreatePipelineLayout(c.device, &pli, nullptr, &layout));
    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main",
                 nullptr};
    cpi.layout = layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateComputePipelines(c.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipeline));
    vkDestroyShaderModule(c.device, module, nullptr);

    const uint32_t half = words / 2 / 4 * 4;
    constexpr uint32_t kUnwritten = 0x5A5A1234u;
    for (uint32_t i = 0; i < half; ++i) {
        host[i] = static_cast<uint32_t>(i * 2654435761u);
        host[half + i] = kUnwritten;
    }
    if (by_hand) {
        write_back(host, VkDeviceSize{half} * 4);
        write_back_and_drop(host + half, VkDeviceSize{half} * 4);
        caches_written();
    }
    run_once(c, [&](VkCommandBuffer cb) {
        host_barrier(cb);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        const uint32_t job[4] = {static_cast<uint32_t>(device), static_cast<uint32_t>(device >> 32), half / 4, 0};
        vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof job, job);
        vkCmdDispatch(cb, (half / 4 + 63) / 64, 1, 1);
        host_barrier(cb);
    });
    if (by_hand) {
        write_back_and_drop(host + half, VkDeviceSize{half} * 4);
        caches_written();
    }
    ShaderCheck check;
    check.words = half;
    for (uint32_t i = 0; i < half; ++i) {
        const uint32_t got = host[half + i];
        if (got == static_cast<uint32_t>(i * 2654435761u) + 1u) continue;
        ++(got == kUnwritten ? check.written_unseen : check.read_otherwise);
    }
    vkDestroyPipeline(c.device, pipeline, nullptr);
    vkDestroyPipelineLayout(c.device, layout, nullptr);
    return check;
}
#endif

} // namespace

// Guest memory the GPU does not see through the processor's caches: before the title is loaded, whether writing them back
// by hand is enough on this device, on the first MiB (a picture with holes in it would be the only word of it later).
void GuestMemory::check_by_hand(Context& c) {
#if !defined(_WIN32)
    const Region& r = regions_.front();
    constexpr uint32_t kChecked = 1u << 20;
    auto* const words = static_cast<uint32_t*>(static_cast<void*>(guest_pointer(r.base)));
    const ShaderCheck check = check_by_shader(c, words, r.buffer.address + r.offset, kChecked / 4, true);
    std::memset(words, 0, kChecked);
    if (check.written_unseen != 0 || check.read_otherwise != 0) {
        fatal("Vulkan: this phone's GPU shares no memory with the processor that the game could run in: with the "
              "processor's caches written back by hand, of %u words %u of the GPU's were not seen by the processor and %u "
              "of the processor's not by the GPU",
              check.words, check.written_unseen, check.read_otherwise);
    }
#else
    (void)c;
#endif
}

// Without VK_EXT_map_memory_placed the device's memory is mapped where the
// driver likes: the mapping is moved onto the guest addresses with mremap,
// whole (kgsl's moves only so), or whole pages from the first page boundary
// in it (a driver that maps many allocations from one large mapping,
// gfxstream's, may start this one inside a page: guest memory then begins
// that far into the allocation). The range
// it leaves is mapped again inaccessible, so that nothing else is put where
// the driver believes its mapping is. A driver whose GPU does not use the
// mapping's pages themselves (a CPU driver drawing through the pointer it
// gave) is found by a check of both directions, by transfers and by a
// shader through the device address.
void GuestMemory::move_here(Context& c) {
#if defined(_WIN32)
    (void)c;
    fatal("Vulkan: guest memory cannot be moved into place on Windows");
#else
    const auto page = static_cast<VkDeviceSize>(sysconf(_SC_PAGESIZE));
    // A piece of guest memory [base, base + bytes) moved into place; false
    // if the driver has no allocation that large (the emulator's SwiftShader
    // gives at most 768 MiB at once: the range then goes in smaller pieces,
    // regions of their own, as imported memory is in pieces where committed).
    const auto move_piece = [&](const uint32_t base, const uint32_t bytes) -> bool {
        const Range r{base, bytes};
        Region region{r.base, r.size, {}};
        // First an allocation of the range's size, moved whole where the
        // driver maps it from a page boundary (kgsl, the Adreno kernel driver
        // under Qualcomm's and Turnip's, moves only whole mappings: a part
        // fails with ERANGE). Where the mapping starts inside a page
        // (gfxstream), room for the first page boundary and a whole page
        // after the range: the pages moved are the allocation's alone.
        VkDeviceSize size = 0;
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        void* mapped = nullptr;
        for (const VkDeviceSize room : {VkDeviceSize{0}, 2 * page}) {
            size = r.size + room;
            VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bci.size = size;
            bci.usage = kGuestUsage | (c.guest_build_input ? c.build_input() : 0);
            VK_CHECK(vkCreateBuffer(c.device, &bci, nullptr, &region.buffer.buffer));
            VkMemoryRequirements req;
            vkGetBufferMemoryRequirements(c.device, region.buffer.buffer, &req);
            const int type = guest_type(c.memory, req.memoryTypeBits, true);
            if (type < 0) fatal("Vulkan: no host-visible coherent memory for guest memory 0x%08X", r.base);
            VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
            flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
            mai.pNext = &flags;
            mai.allocationSize = req.size;
            mai.memoryTypeIndex = static_cast<uint32_t>(type);
            const VkResult allocated = vkAllocateMemory(c.device, &mai, nullptr, &region.buffer.memory);
            if (allocated == VK_ERROR_OUT_OF_DEVICE_MEMORY || allocated == VK_ERROR_OUT_OF_HOST_MEMORY) {
                vkDestroyBuffer(c.device, region.buffer.buffer, nullptr);
                return false;
            }
            VK_CHECK(allocated);
            mai.pNext = nullptr;
            VK_CHECK(vkBindBufferMemory(c.device, region.buffer.buffer, region.buffer.memory, 0));
            VK_CHECK(vkMapMemory(c.device, region.buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
            if (room != 0 || (req.size == r.size && reinterpret_cast<uintptr_t>(mapped) % page == 0)) break;
            vkUnmapMemory(c.device, region.buffer.memory);
            vkDestroyBuffer(c.device, region.buffer.buffer, nullptr);
            vkFreeMemory(c.device, region.buffer.memory, nullptr);
        }
        const auto at = reinterpret_cast<uintptr_t>(mapped);
        const VkDeviceSize first = (page - at % page) % page;
        // (Guest memory is read 16 bytes at a time at 16-byte addresses.)
        if (first % 16 != 0) {
            fatal("Vulkan: the driver maps guest memory 0x%08X at %p, %llu bytes before a page: not a multiple of 16",
                  r.base, mapped, static_cast<unsigned long long>(first));
        }
        void* target = guest_pointer(r.base);
        void* moved = mremap(reinterpret_cast<void*>(at + first), r.size, r.size, MREMAP_MAYMOVE | MREMAP_FIXED, target);
        if (moved != target) {
            fatal("Vulkan: the driver's mapping of guest memory 0x%08X cannot be moved into place: %s", r.base,
                  std::strerror(errno));
        }
        if (mmap(reinterpret_cast<void*>(at + first), r.size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE,
                 -1, 0) == MAP_FAILED) {
            fatal("Vulkan: cannot keep the old place of guest memory 0x%08X: %s", r.base, std::strerror(errno));
        }
        VkBufferDeviceAddressInfo bai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        bai.buffer = region.buffer.buffer;
        region.buffer.address = vkGetBufferDeviceAddress(c.device, &bai);
        region.buffer.size = size;
        if (memory_watched() != 0) living_memory().born(region.buffer.address, region.buffer.size);
        region.offset = first;
        // Both directions, on the first 64 KiB: the GPU's fill seen by the
        // processor, the processor's writes copied by the GPU.
        constexpr VkDeviceSize kChecked = 0x10000;
        auto* words = static_cast<uint32_t*>(target);
        const VkMemoryPropertyFlags kind = c.memory.memoryTypes[mai.memoryTypeIndex].propertyFlags;
        const auto keep_in_step = [&] { // (guest_caches.h)
            if (!kept_by_hand(kind)) return;
            write_back_and_drop(words, kChecked);
            caches_written();
        };
        keep_in_step();
        Buffer copy = c.create_buffer(kChecked, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        run_once(c, [&](VkCommandBuffer cb) {
            host_barrier(cb);
            vkCmdFillBuffer(cb, region.buffer.buffer, first, kChecked, 0x5A5A1234u);
            host_barrier(cb);
        });
        keep_in_step();
        uint32_t fill_unseen = 0, copied_otherwise = 0;
        for (VkDeviceSize i = 0; i < kChecked / 4; i += 61) fill_unseen += words[i] != 0x5A5A1234u;
        for (VkDeviceSize i = 0; i < kChecked / 4; ++i) words[i] = static_cast<uint32_t>(i * 2654435761u);
        keep_in_step();
        run_once(c, [&](VkCommandBuffer cb) {
            host_barrier(cb);
            const VkBufferCopy range{first, 0, kChecked};
            vkCmdCopyBuffer(cb, region.buffer.buffer, copy.buffer, 1, &range);
            host_barrier(cb);
        });
        const auto* copied = reinterpret_cast<const uint32_t*>(copy.mapped);
        for (VkDeviceSize i = 0; i < kChecked / 4; ++i) copied_otherwise += copied[i] != static_cast<uint32_t>(i * 2654435761u);
        c.destroy_buffer(copy);
        // And by device address, as shaders reach it, on the first MiB (both
        // checks always run, so that a refusal says what each of them saw).
        const auto checked_words = static_cast<uint32_t>(std::min<VkDeviceSize>(r.size, 1u << 20) / 4);
        const ShaderCheck shader = check_by_shader(c, words, region.buffer.address + first, checked_words, kept_by_hand(kind));
        if (fill_unseen != 0 || copied_otherwise != 0 || shader.written_unseen != 0 || shader.read_otherwise != 0) {
            fatal("Vulkan: guest memory 0x%08X moved into place is not what the GPU uses (memory type %u, flags 0x%X). "
                  "By transfers: %u of %llu words filled by the GPU not seen by the processor, %u of %llu of the "
                  "processor's copied otherwise. By a shader through the device address: of %u words, %u written "
                  "not seen by the processor, %u of the processor's read otherwise",
                  r.base, mai.memoryTypeIndex, kind, fill_unseen,
                  static_cast<unsigned long long>((kChecked / 4 + 60) / 61), copied_otherwise,
                  static_cast<unsigned long long>(kChecked / 4), shader.words, shader.written_unseen,
                  shader.read_otherwise);
        }
        std::memset(target, 0, r.size); // (the title's .bss and heaps start as zeros; Vulkan promises nothing)
        std::fprintf(stderr,
                     "ttt2: GPU: guest memory 0x%08X-0x%08X is the device's, moved into place (memory type %u, flags "
                     "0x%X; from %llu bytes into the allocation)%s\n",
                     r.base, r.base + r.size - 1, mai.memoryTypeIndex, kind, static_cast<unsigned long long>(first),
                     kept_by_hand(kind) ? kByHand : "");
        regions_.push_back(region);
        by_hand_ = by_hand_ || kept_by_hand(kind);
        return true;
    };
    for (const Range& r : kRanges) {
        uint32_t piece = r.size;
        for (uint32_t at = r.base; at - r.base < r.size;) {
            const uint32_t bytes = std::min(piece, r.size - (at - r.base));
            if (move_piece(at, bytes)) {
                at += bytes;
            } else if (piece > (64u << 20)) {
                piece /= 2;
            } else {
                fatal("Vulkan: the driver has no %u MiB of host-visible memory for guest memory 0x%08X", bytes >> 20, at);
            }
        }
    }
#endif
}

namespace {

struct Prepared {
    Context context;
    GuestMemory memory;
};
std::unique_ptr<Prepared> g_prepared;

} // namespace

bool take_prepared(Context& context, GuestMemory& memory) {
    if (g_prepared == nullptr) return false;
    context = g_prepared->context;
    memory = std::move(g_prepared->memory);
    g_prepared.reset();
    return true;
}

bool GuestMemory::locate(uint32_t address, uint32_t size, VkBuffer& buffer, VkDeviceSize& offset) const {
    for (const Region& r : regions_) {
        if (address >= r.base && uint64_t{address} + size <= uint64_t{r.base} + r.size) {
            buffer = r.buffer.buffer;
            offset = r.offset + (address - r.base);
            return true;
        }
    }
    return false;
}

bool GuestMemory::guest_address(VkDeviceAddress device, uint32_t size, uint32_t& address) const {
    for (const Region& r : regions_) {
        const VkDeviceAddress start = r.buffer.address + r.offset;
        if (device >= start && device - start + size <= r.size) {
            address = r.base + static_cast<uint32_t>(device - start);
            return true;
        }
    }
    return false;
}

VkDeviceAddress GuestMemory::device_address(uint32_t address, uint32_t& available) const {
    for (const Region& r : regions_) {
        if (address >= r.base && address - r.base < r.size) {
            available = r.size - (address - r.base);
            return r.buffer.address + r.offset + (address - r.base);
        }
    }
    available = 0;
    return 0;
}

// ------------------------------------------------------------ upload ring

void UploadRing::init(Context& c, VkDeviceSize size) {
    buffer_ = c.create_buffer(size,
                              VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                  VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}

bool UploadRing::init(Context& c, VkDeviceSize size, VkMemoryPropertyFlags flags) {
    buffer_ = c.try_create_buffer(size,
                                  VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                  flags | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    return buffer_.mapped != nullptr;
}

uint8_t* UploadRing::allocate(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize& offset) {
    const VkDeviceSize base = chunk_ * chunk_size();
    const VkDeviceSize start = (base + used_ + alignment - 1) / alignment * alignment;
    if (start + size > base + chunk_size()) return nullptr;
    used_ = start + size - base;
    offset = start;
    return buffer_.mapped + start;
}

} // namespace cafe::gpu::vk

void cafe::gpu::prepare_guest_memory() {
    using namespace vk;
    const MemoryWays ways = memory_ways();
    if (!ways.place && !ways.move) return;
    if (const char* gpu = std::getenv("TTT2_GPU"); gpu != nullptr && std::strcmp(gpu, "null") == 0) return;
    // There is no window yet to say which kind of surface it will have
    // (none without one).
    uint32_t count = 0;
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS) return;
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
    std::vector<const char*> extensions;
    const bool offscreen = offscreen_asked();
    for (const char* name :
         {"VK_KHR_surface", "VK_KHR_wayland_surface", "VK_KHR_xlib_surface", "VK_KHR_xcb_surface", "VK_KHR_android_surface"}) {
        if (!offscreen && has_extension(available, name)) extensions.push_back(name);
    }
    auto prepared = std::make_unique<Prepared>();
    prepared->context.offscreen = offscreen;
    prepared->context.early = true;
    prepared->context.neural = true;
    prepared->context.init(extensions);
    if (prepared->context.moved_memory) prepared->memory.move_here(prepared->context);
    else if (prepared->context.placed_memory) prepared->memory.place(prepared->context);
    g_prepared = std::move(prepared);
}
