// Vulkan by function pointers on Android (see loader.h). Built on Android
// only: volk.h is force-included in every unit of the runtime there, and
// volk's own source is compiled here, so that the pointers and what fills
// them are always linked together.

#include "gpu/vulkan/loader.h"

#include "cafe/runtime.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

#include <dlfcn.h>

#define VOLK_IMPLEMENTATION
#include "volk.h"

namespace cafe::gpu::vk {
namespace {

// Android's driver interface as a Vulkan driver made for Android shows it to
// the system's loader: the symbol HMI is the driver's module; opening its
// device "vk0" gives the driver's vkGetInstanceProcAddr (the layouts of
// Android's hardware/hardware.h and hardware/hwvulkan.h, 64-bit).
struct HalDevice;
struct HalModule;
struct HalModuleMethods {
    int (*open)(const HalModule* module, const char* id, HalDevice** device);
};
struct HalModule {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char* id;
    const char* name;
    const char* author;
    HalModuleMethods* methods;
    void* dso;
    uint64_t reserved[32 - 7];
};
struct HalDevice {
    uint32_t tag;
    uint32_t version;
    HalModule* module;
    uint64_t reserved[12];
    int (*close)(HalDevice* device);
};
struct HalVulkanDevice {
    HalDevice common;
    PFN_vkEnumerateInstanceExtensionProperties enumerate_instance_extension_properties;
    PFN_vkCreateInstance create_instance;
    PFN_vkGetInstanceProcAddr get_instance_proc_addr;
};
static_assert(offsetof(HalModule, methods) == 32 && sizeof(HalModule) == 248, "hw_module_t of 64-bit Android");
static_assert(sizeof(HalDevice) == 120 && offsetof(HalVulkanDevice, get_instance_proc_addr) == 136,
              "hw_device_t, hwvulkan_device_t of 64-bit Android");

std::once_flag g_once;
PFN_vkGetInstanceProcAddr g_given = nullptr; // use_vulkan_driver()
std::string g_given_name;
PFN_vkCreateInstance g_create_instance = nullptr;
PFN_vkCreateDevice g_create_device = nullptr;

// The vkGetInstanceProcAddr of a library, by whichever interface it has.
PFN_vkGetInstanceProcAddr entry_of(void* library, const char** interface) {
    if (void* f = dlsym(library, "vkGetInstanceProcAddr")) {
        *interface = "a Vulkan loader";
        return reinterpret_cast<PFN_vkGetInstanceProcAddr>(f);
    }
    if (void* f = dlsym(library, "vk_icdGetInstanceProcAddr")) {
        *interface = "a driver (vk_icdGetInstanceProcAddr)";
        return reinterpret_cast<PFN_vkGetInstanceProcAddr>(f);
    }
    if (auto* module = static_cast<HalModule*>(dlsym(library, "HMI"))) {
        *interface = "a driver made for Android (HMI)";
        HalDevice* device = nullptr;
        if (module->methods == nullptr || module->methods->open == nullptr ||
            module->methods->open(module, "vk0", &device) != 0 || device == nullptr) {
            return nullptr;
        }
        return reinterpret_cast<HalVulkanDevice*>(device)->get_instance_proc_addr;
    }
    *interface = "no Vulkan library";
    return nullptr;
}

VKAPI_ATTR VkResult VKAPI_CALL create_device(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                             const VkAllocationCallbacks* allocator, VkDevice* device) {
    const VkResult r = g_create_device(physical, info, allocator, device);
    if (r == VK_SUCCESS) volkLoadDevice(*device); // (straight from the driver, without a loader's dispatch)
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* allocator,
                                               VkInstance* instance) {
    const VkResult r = g_create_instance(info, allocator, instance);
    if (r == VK_SUCCESS) {
        volkLoadInstanceOnly(*instance);
        g_create_device = vkCreateDevice;
        vkCreateDevice = create_device;
    }
    return r;
}

// Once, at the first Vulkan call: the pointers of the functions without an
// instance, from the given library, TTT2_VULKAN_DRIVER's, or the system's.
void load() {
    std::call_once(g_once, [] {
        if (g_given != nullptr) {
            volkInitializeCustom(g_given);
            std::fprintf(stderr, "ttt2: Vulkan: from %s\n", g_given_name.c_str());
        } else if (const char* path = std::getenv("TTT2_VULKAN_DRIVER"); path != nullptr && *path != '\0') {
            void* library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
            if (library == nullptr) fatal("TTT2_VULKAN_DRIVER=%s cannot be loaded: %s", path, dlerror());
            const char* interface = "";
            const PFN_vkGetInstanceProcAddr get = entry_of(library, &interface);
            if (get == nullptr) {
                fatal("TTT2_VULKAN_DRIVER=%s: %s, no vkGetInstanceProcAddr found (not a Vulkan loader or driver)", path,
                      interface);
            }
            volkInitializeCustom(get);
            g_given_name = path;
            std::fprintf(stderr, "ttt2: Vulkan: from %s (%s)\n", path, interface);
        } else if (volkInitialize() != VK_SUCCESS) {
            fatal("Vulkan: the system's libvulkan.so cannot be loaded: %s", dlerror());
        }
        if (vkCreateInstance == nullptr) fatal("Vulkan: the driver gives no vkCreateInstance");
        g_create_instance = vkCreateInstance;
        vkCreateInstance = create_instance;
    });
}

// Until the first Vulkan call, the functions without an instance are these:
// each fills the pointers first, then calls the real one.
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL first_get_instance_proc_addr(VkInstance instance, const char* name) {
    load();
    return vkGetInstanceProcAddr(instance, name);
}
VKAPI_ATTR VkResult VKAPI_CALL first_create_instance(const VkInstanceCreateInfo* info,
                                                     const VkAllocationCallbacks* allocator, VkInstance* instance) {
    load();
    return vkCreateInstance(info, allocator, instance);
}
VKAPI_ATTR VkResult VKAPI_CALL first_enumerate_instance_extension_properties(const char* layer, uint32_t* count,
                                                                             VkExtensionProperties* properties) {
    load();
    return vkEnumerateInstanceExtensionProperties(layer, count, properties);
}
VKAPI_ATTR VkResult VKAPI_CALL first_enumerate_instance_layer_properties(uint32_t* count, VkLayerProperties* properties) {
    load();
    return vkEnumerateInstanceLayerProperties(count, properties);
}
VKAPI_ATTR VkResult VKAPI_CALL first_enumerate_instance_version(uint32_t* version) {
    load();
    return vkEnumerateInstanceVersion != nullptr ? vkEnumerateInstanceVersion(version)
                                                 : (*version = VK_API_VERSION_1_0, VK_SUCCESS);
}

[[maybe_unused]] const bool g_installed = [] {
    vkGetInstanceProcAddr = first_get_instance_proc_addr;
    vkCreateInstance = first_create_instance;
    vkEnumerateInstanceExtensionProperties = first_enumerate_instance_extension_properties;
    vkEnumerateInstanceLayerProperties = first_enumerate_instance_layer_properties;
    vkEnumerateInstanceVersion = first_enumerate_instance_version;
    return true;
}();

void given(PFN_vkGetInstanceProcAddr get, const char* name) {
    if (vkCreateInstance != first_create_instance) fatal("Vulkan: a driver was given after Vulkan was first used");
    g_given = get;
    g_given_name = name != nullptr ? name : "the driver given";
}

} // namespace

void use_vulkan_driver(void* library, const char* name) {
    const char* interface = "";
    const PFN_vkGetInstanceProcAddr get = entry_of(library, &interface);
    if (get == nullptr) fatal("Vulkan: %s: %s, no vkGetInstanceProcAddr found", name ? name : "the driver given", interface);
    given(get, name);
}

void use_vulkan_driver(PFN_vkGetInstanceProcAddr get_instance_proc_addr, const char* name) {
    given(get_instance_proc_addr, name);
}

const char* vulkan_driver_name() {
    load();
    return g_given_name.empty() ? nullptr : g_given_name.c_str();
}

} // namespace cafe::gpu::vk
