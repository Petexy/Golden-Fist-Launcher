// What the light by rays needs of a Vulkan device (gpu/vulkan/ray_needs.h), asked of drivers made up here: the first thing
// missing is named, and no driver is asked for a structure it does not know (the Android app's GPU check asks drivers of
// every age).

#define VK_NO_PROTOTYPES
#include "gpu/vulkan/ray_needs.h"

#include <cstdio>

namespace {

int failures = 0;

struct Driver {
    uint32_t version = VK_API_VERSION_1_3;
    std::vector<const char*> extensions = {"VK_KHR_swapchain", "VK_KHR_deferred_host_operations",
                                           "VK_KHR_acceleration_structure", "VK_KHR_ray_query"};
    bool structures = true, queries = true, many_pictures = true;
    VkShaderStageFlags stages = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    VkSubgroupFeatureFlags operations = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_QUAD_BIT;
    bool asked_features = false;
} driver;

VkResult VKAPI_CALL extensions(VkPhysicalDevice, const char*, uint32_t* count, VkExtensionProperties* out) {
    if (out != nullptr) {
        for (size_t i = 0; i < driver.extensions.size(); ++i) std::strcpy(out[i].extensionName, driver.extensions[i]);
    }
    *count = static_cast<uint32_t>(driver.extensions.size());
    return VK_SUCCESS;
}

void VKAPI_CALL properties(VkPhysicalDevice, VkPhysicalDeviceProperties* out) { out->apiVersion = driver.version; }

void VKAPI_CALL features2(VkPhysicalDevice, VkPhysicalDeviceFeatures2* out) {
    driver.asked_features = true;
    for (auto* at = static_cast<VkBaseOutStructure*>(out->pNext); at != nullptr; at = at->pNext) {
        if (at->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) {
            reinterpret_cast<VkPhysicalDeviceVulkan12Features*>(at)->shaderSampledImageArrayNonUniformIndexing = driver.many_pictures;
        } else if (at->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR) {
            reinterpret_cast<VkPhysicalDeviceRayQueryFeaturesKHR*>(at)->rayQuery = driver.queries;
        } else if (at->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR) {
            reinterpret_cast<VkPhysicalDeviceAccelerationStructureFeaturesKHR*>(at)->accelerationStructure = driver.structures;
        }
    }
}

void VKAPI_CALL properties2(VkPhysicalDevice, VkPhysicalDeviceProperties2* out) {
    for (auto* at = static_cast<VkBaseOutStructure*>(out->pNext); at != nullptr; at = at->pNext) {
        if (at->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES) continue;
        reinterpret_cast<VkPhysicalDeviceSubgroupProperties*>(at)->supportedStages = driver.stages;
        reinterpret_cast<VkPhysicalDeviceSubgroupProperties*>(at)->supportedOperations = driver.operations;
    }
}

void lacks(const char* what, const Driver& of, const char* expected, bool asked_features = true) {
    driver = of;
    const std::string got = cafe::gpu::vk::ray_light_lacks(VK_NULL_HANDLE, {extensions, properties, features2, properties2});
    if (got == expected && driver.asked_features == asked_features) return;
    std::fprintf(stderr, "FAILED %s: lacks \"%s\", not \"%s\"%s\n", what, got.c_str(), expected,
                 driver.asked_features == asked_features ? "" : "; asked for features or not");
    ++failures;
}

} // namespace

int main() {
    const Driver all;
    lacks("a driver with everything", all, "");
    Driver d = all;
    d.version = VK_API_VERSION_1_2;
    lacks("Vulkan 1.2 with the extensions", d, "");

    // Drivers that do not know the structures are not asked for them.
    d = all;
    d.version = VK_API_VERSION_1_1;
    d.extensions = {"VK_KHR_swapchain"};
    lacks("Vulkan 1.1", d, "VK_KHR_deferred_host_operations", false);
    d.extensions = all.extensions;
    lacks("Vulkan 1.1 with the extensions", d, "Vulkan 1.2", false);
    d = all;
    d.extensions = {};
    lacks("no extension at all", d, "VK_KHR_deferred_host_operations", false);
    d.extensions = {"VK_KHR_ray_query", "VK_KHR_deferred_host_operations"};
    lacks("no acceleration structures", d, "VK_KHR_acceleration_structure", false);
    d.extensions = {"VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations", "VK_KHR_ray_tracing_pipeline"};
    lacks("ray pipelines, no ray queries", d, "VK_KHR_ray_query", false);

    // The extensions named, their features off.
    d = all, d.structures = false;
    lacks("no accelerationStructure", d, "accelerationStructure");
    d = all, d.queries = false;
    lacks("no rayQuery", d, "rayQuery");
    d = all, d.many_pictures = false;
    lacks("one picture at a time", d, "shaderSampledImageArrayNonUniformIndexing");
    d = all, d.operations = VK_SUBGROUP_FEATURE_BASIC_BIT;
    lacks("no quad operations", d, "quad operations in pixel shaders");
    d = all, d.stages = VK_SHADER_STAGE_COMPUTE_BIT;
    lacks("quad operations in compute shaders only", d, "quad operations in pixel shaders");

    if (failures == 0) std::printf("ray_needs_test: ok\n");
    return failures == 0 ? 0 : 1;
}
