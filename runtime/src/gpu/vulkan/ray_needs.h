#pragma once

// What the light by rays (display.ini's ray_tracing, ray_light.cpp) needs of a Vulkan device: the one list of it, for
// the two that ask. The game asks with the functions it calls (context.cpp's ray_light_lacks); the Android app's GPU
// check (android/gpu_check.cpp), which is no part of the game program, with those it loads from each driver.

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace cafe::gpu::vk {

// What ray queries need (ray_shadows.cpp, ray_light.cpp).
inline constexpr const char* kRayExtensions[] = {VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
                                                 VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                                                 VK_KHR_RAY_QUERY_EXTENSION_NAME};

// The Vulkan functions it asks with.
struct DeviceQuestions {
    PFN_vkEnumerateDeviceExtensionProperties extensions;
    PFN_vkGetPhysicalDeviceProperties properties;
    PFN_vkGetPhysicalDeviceFeatures2 features2;
    PFN_vkGetPhysicalDeviceProperties2 properties2;
};

// The first thing `physical` lacks, as Vulkan names it; empty: it has all. A driver is asked only for structures it
// knows: those of the ray extensions once it has shown them, Vulkan 1.2's only of a driver of 1.2 or newer.
inline std::string ray_light_lacks(VkPhysicalDevice physical, const DeviceQuestions& ask) {
    uint32_t count = 0;
    ask.extensions(physical, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    ask.extensions(physical, nullptr, &count, available.data());
    available.resize(count);
    for (const char* name : kRayExtensions) {
        if (std::none_of(available.begin(), available.end(),
                         [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; }))
            return name;
    }
    VkPhysicalDeviceProperties device;
    ask.properties(physical, &device);
    if (device.apiVersion < VK_API_VERSION_1_2) return "Vulkan 1.2";
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceRayQueryFeaturesKHR query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, &f12};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR structure{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &query};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &structure};
    ask.features2(physical, &features);
    if (!structure.accelerationStructure) return "accelerationStructure";
    if (!query.rayQuery) return "rayQuery";
    if (!f12.shaderSampledImageArrayNonUniformIndexing) return "shaderSampledImageArrayNonUniformIndexing";
    VkPhysicalDeviceSubgroupProperties subgroups{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &subgroups};
    ask.properties2(physical, &properties);
    if (!(subgroups.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) ||
        !(subgroups.supportedOperations & VK_SUBGROUP_FEATURE_QUAD_BIT))
        return "quad operations in pixel shaders";
    return {};
}

} // namespace cafe::gpu::vk
