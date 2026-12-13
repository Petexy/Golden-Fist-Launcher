// The app's GPU check (libttt2check.so, its own process): what the phone's
// Vulkan driver offers of what the game's renderer needs, as the player can
// read it before playing. The same rules as gpu/vulkan/context.cpp's choice
// of GPU (written again here: that one is part of the game, built on the
// phone later; keep the two alike): what is needed, what has a way around it
// and which way the game would take. The game's own log names what it took.

#include <jni.h>
#include <vulkan/vulkan.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

bool has(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (const auto& e : list)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

void add(std::string& out, const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    out += line;
}

std::string version(uint32_t v) {
    return std::to_string(VK_API_VERSION_MAJOR(v)) + "." + std::to_string(VK_API_VERSION_MINOR(v)) + "." +
           std::to_string(VK_API_VERSION_PATCH(v));
}

const char* kind(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "graphics chip";
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete graphics card";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual GPU";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "the processor drawing (no graphics chip)";
    default: return "other";
    }
}

// One device: its lines, and whether the game can run on it.
bool check_device(VkPhysicalDevice physical, std::string& out) {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(physical, &p);
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> exts(n);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, exts.data());

    const bool v12 = p.apiVersion >= VK_API_VERSION_1_2;
    const bool v13 = p.apiVersion >= VK_API_VERSION_1_3;
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    const bool named = v12 || has(exts, VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME);
    if (named) {
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        p2.pNext = &driver;
        vkGetPhysicalDeviceProperties2(physical, &p2);
    }
    add(out, "Device: %s (%s)\n", p.deviceName, kind(p.deviceType));
    add(out, "Driver: %s %s (version 0x%08x), Vulkan %s\n", named ? driver.driverName : "(not named)",
        named ? driver.driverInfo : "", p.driverVersion, version(p.apiVersion).c_str());

    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    if (v12) f2.pNext = &f12;
    if (v13) f12.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(physical, &f2);
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    bool coherent = false;
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        coherent |= (memory.memoryTypes[i].propertyFlags & want) == want;
    }

    // What the game needs (context.cpp: without these the device is left out, or the game stops).
    std::string missing;
    const auto need = [&](bool ok, const char* what) {
        add(out, "  %-4s %s\n", ok ? "yes" : "NO", what);
        if (!ok) missing += std::string(missing.empty() ? "" : ", ") + what;
    };
    out += "Needed:\n";
    need(v13, "Vulkan 1.3");
    need(has(exts, VK_KHR_SWAPCHAIN_EXTENSION_NAME), "a swapchain (VK_KHR_swapchain)");
    const bool imports = has(exts, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
    const bool places = has(exts, VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME) && has(exts, VK_KHR_MAP_MEMORY_2_EXTENSION_NAME);
    need(imports || places || coherent, "a way to share the game's memory (host import, placed or host-visible memory)");
    need(v12 && f12.bufferDeviceAddress, "bufferDeviceAddress");
    need(v13 && f13.dynamicRendering, "dynamicRendering");
    need(v13 && f13.synchronization2, "synchronization2");
    need(v13 && f13.shaderDemoteToHelperInvocation, "shaderDemoteToHelperInvocation");
    if (!v13) out += "  (a Vulkan 1.1 or 1.2 driver cannot be asked for the 1.3 features)\n";

    // What has a way around it: the way the game takes when it is missing.
    const bool pushes = has(exts, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
    out += "Ways around what the driver lacks:\n";
    add(out, "  %-4s push descriptors%s\n", pushes ? "yes" : "no", pushes ? "" : " -> descriptor sets");
    add(out, "  %-4s guest memory shared in place%s\n", imports || places ? "yes" : "no",
        imports    ? " (host import)"
        : places   ? " (placed mapping)"
        : coherent ? " -> the device's memory moved into place by hand"
                   : "");
    add(out, "  %-4s BC textures%s\n", f2.features.textureCompressionBC ? "yes" : "no",
        f2.features.textureCompressionBC ? "" : " -> decoded when loaded");
    add(out, "  %-4s stores in vertex shaders%s\n", f2.features.vertexPipelineStoresAndAtomics ? "yes" : "no",
        f2.features.vertexPipelineStoresAndAtomics ? "" : " -> stream-out by a compute pass");
    out += "Optional:\n";
    add(out, "  %-4s custom border colours\n", has(exts, VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME) ? "yes" : "no");
    add(out, "  %-4s memory budget\n", has(exts, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) ? "yes" : "no");
    add(out, "  %-4s present wait\n", has(exts, "VK_KHR_present_wait2") ? "yes" : "no");

    if (missing.empty()) {
        add(out, "Verdict: the game can run on %s.\n", p.deviceName);
    } else {
        add(out, "Verdict: the game cannot run on this driver: it lacks %s.\n", missing.c_str());
    }
    return missing.empty();
}

std::string report() {
    std::string out;
    uint32_t loader = VK_API_VERSION_1_0;
    if (auto enumerate = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
            vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"))) {
        enumerate(&loader);
    }
    add(out, "Vulkan loader: %s\n", version(loader).c_str());
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Golden Fist Launcher GPU check";
    app.apiVersion = loader >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : loader;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance instance;
    if (const VkResult r = vkCreateInstance(&ici, nullptr, &instance); r != VK_SUCCESS) {
        add(out, "No Vulkan instance (VkResult %d): the game cannot run on this phone.\n", static_cast<int>(r));
        return out;
    }
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());
    if (count == 0) out += "No Vulkan device: the game cannot run on this phone.\n";
    for (uint32_t i = 0; i < count; ++i) {
        if (i) out += "\n";
        check_device(devices[i], out);
    }
    vkDestroyInstance(instance, nullptr);
    return out;
}

} // namespace

extern "C" JNIEXPORT jstring JNICALL Java_io_github_petexy_goldenfist_GpuCheckActivity_report(JNIEnv* env, jclass) {
    const std::string text = report();
    return env->NewStringUTF(text.c_str());
}
