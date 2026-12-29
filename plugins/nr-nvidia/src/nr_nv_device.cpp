// SPDX-License-Identifier: MIT
#include "nr_nv_device.h"

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace ttt2nr_nv {
namespace {

std::mutex g_memory_lock;
std::vector<void*> g_memory;

void* keep(size_t bytes) {
    void* p = std::calloc(1, bytes);
    if (!p) return nullptr;
    std::lock_guard<std::mutex> l(g_memory_lock);
    g_memory.push_back(p);
    return p;
}

const char* const kRequiredExtensions[] = {
    VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME,
    VK_EXT_SHADER_FLOAT8_EXTENSION_NAME,
    VK_NV_COOPERATIVE_MATRIX_2_EXTENSION_NAME,
    VK_NV_CUDA_KERNEL_LAUNCH_EXTENSION_NAME,
};

const char* const kOptionalExtensions[] = {
    VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME,
    VK_KHR_SHADER_CLOCK_EXTENSION_NAME,
    VK_NV_SHADER_SM_BUILTINS_EXTENSION_NAME,
};

struct Api {
    PFN_vkGetPhysicalDeviceProperties props = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 props2 = nullptr;
    PFN_vkGetPhysicalDeviceFeatures2 features2 = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties extensions = nullptr;
    bool load(VkInstance instance, PFN_vkGetInstanceProcAddr gipa) {
        if (!gipa) return false; // (in this .so that name is volk's variable, not the loader's function)
        props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(instance, "vkGetPhysicalDeviceProperties"));
        props2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2"));
        features2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(gipa(instance, "vkGetPhysicalDeviceFeatures2"));
        extensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
            gipa(instance, "vkEnumerateDeviceExtensionProperties"));
        return props && props2 && features2 && extensions;
    }
};

bool has_extension(const Api& api, VkPhysicalDevice physical, const char* name) {
    uint32_t n = 0;
    if (api.extensions(physical, nullptr, &n, nullptr) != VK_SUCCESS) return false;
    std::vector<VkExtensionProperties> list(n);
    if (api.extensions(physical, nullptr, &n, list.data()) != VK_SUCCESS) return false;
    for (const auto& e : list)
        if (!std::strcmp(e.extensionName, name)) return true;
    return false;
}

template <typename T>
T* find_in_pnext(void* head, VkStructureType type) {
    for (auto* p = static_cast<VkBaseOutStructure*>(head); p; p = p->pNext)
        if (p->sType == type) return reinterpret_cast<T*>(p);
    return nullptr;
}

void append_pnext(VkDeviceCreateInfo* info, void* node) {
    auto* base = static_cast<VkBaseOutStructure*>(node);
    base->pNext = const_cast<VkBaseOutStructure*>(static_cast<const VkBaseOutStructure*>(info->pNext));
    info->pNext = base;
}

}  // namespace

bool device_supported(VkInstance instance, VkPhysicalDevice physical, PFN_vkGetInstanceProcAddr gipa, std::string* why) {
    auto no = [&](const std::string& msg) {
        if (why) *why = msg;
        return false;
    };
    Api api;
    if (!instance || !physical || !api.load(instance, gipa)) return no("Vulkan instance functions unavailable");
    VkPhysicalDeviceProperties p{};
    api.props(physical, &p);
    if (p.apiVersion < VK_API_VERSION_1_3) return no(std::string(p.deviceName) + ": Vulkan 1.3 required");
    for (const char* e : kRequiredExtensions)
        if (!has_extension(api, physical, e)) return no(std::string(p.deviceName) + ": no " + e);

    VkPhysicalDeviceCooperativeMatrixFeaturesKHR coop{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
    VkPhysicalDeviceCooperativeMatrix2FeaturesNV coop2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_2_FEATURES_NV};
    VkPhysicalDeviceShaderFloat8FeaturesEXT f8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT};
    VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &coop;
    coop.pNext = &coop2;
    coop2.pNext = &f8;
    f8.pNext = &v11;
    v11.pNext = &v12;
    v12.pNext = &v13;
    api.features2(physical, &f2);

    struct Check { VkBool32 have; const char* name; };
    const Check need[] = {
        {coop.cooperativeMatrix, "cooperativeMatrix"},
        {coop2.cooperativeMatrixWorkgroupScope, "cooperativeMatrixWorkgroupScope"},
        {coop2.cooperativeMatrixFlexibleDimensions, "cooperativeMatrixFlexibleDimensions"},
        {coop2.cooperativeMatrixReductions, "cooperativeMatrixReductions"},
        {coop2.cooperativeMatrixConversions, "cooperativeMatrixConversions"},
        {coop2.cooperativeMatrixPerElementOperations, "cooperativeMatrixPerElementOperations"},
        {coop2.cooperativeMatrixTensorAddressing, "cooperativeMatrixTensorAddressing"},
        {coop2.cooperativeMatrixBlockLoads, "cooperativeMatrixBlockLoads"},
        {v11.uniformAndStorageBuffer16BitAccess, "uniformAndStorageBuffer16BitAccess"},
        {v12.uniformAndStorageBuffer8BitAccess, "uniformAndStorageBuffer8BitAccess"},
        {f2.features.shaderStorageImageExtendedFormats, "shaderStorageImageExtendedFormats"},
        {f2.features.shaderStorageImageWriteWithoutFormat, "shaderStorageImageWriteWithoutFormat"},
        {f8.shaderFloat8, "shaderFloat8"},
        {f8.shaderFloat8CooperativeMatrix, "shaderFloat8CooperativeMatrix"},
        {v11.storageBuffer16BitAccess, "storageBuffer16BitAccess"},
        {v12.storageBuffer8BitAccess, "storageBuffer8BitAccess"},
        {v12.shaderFloat16, "shaderFloat16"},
        {v12.shaderInt8, "shaderInt8"},
        {v12.vulkanMemoryModel, "vulkanMemoryModel"},
        {v12.vulkanMemoryModelDeviceScope, "vulkanMemoryModelDeviceScope"},
        {v12.bufferDeviceAddress, "bufferDeviceAddress"},
        {v12.hostQueryReset, "hostQueryReset"},
        {v13.subgroupSizeControl, "subgroupSizeControl"},
        {v13.computeFullSubgroups, "computeFullSubgroups"},
        {v13.synchronization2, "synchronization2"},
        {v13.maintenance4, "maintenance4"},
        {f2.features.shaderInt16, "shaderInt16"},
        {f2.features.shaderInt64, "shaderInt64"},
    };
    for (const auto& c : need)
        if (!c.have) return no(std::string(p.deviceName) + ": feature " + c.name + " missing");

    VkPhysicalDeviceSubgroupProperties sub{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p2.pNext = &sub;
    api.props2(physical, &p2);
    if (sub.subgroupSize != 32) return no(std::string(p.deviceName) + ": expected 32-lane subgroups");

    return true;
}

bool patch_device_create(VkInstance instance, VkPhysicalDevice physical, PFN_vkGetInstanceProcAddr gipa,
                         VkDeviceCreateInfo* info, std::string* why) {
    if (!info) {
        if (why) *why = "null VkDeviceCreateInfo";
        return false;
    }
    if (!device_supported(instance, physical, gipa, why)) return false;
    Api api;
    api.load(instance, gipa);

    // Extensions (deduplicated)
    std::vector<const char*> exts;
    exts.reserve(info->enabledExtensionCount + 8);
    for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) exts.push_back(info->ppEnabledExtensionNames[i]);
    auto add_ext = [&](const char* name) {
        for (const char* e : exts)
            if (!std::strcmp(e, name)) return;
        exts.push_back(name);
    };
    for (const char* e : kRequiredExtensions) add_ext(e);
    const bool has_exec = has_extension(api, physical, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
    const bool has_clock = has_extension(api, physical, VK_KHR_SHADER_CLOCK_EXTENSION_NAME);
    const bool has_sm = has_extension(api, physical, VK_NV_SHADER_SM_BUILTINS_EXTENSION_NAME);
    if (has_exec) add_ext(kOptionalExtensions[0]);
    if (has_clock) add_ext(kOptionalExtensions[1]);
    if (has_sm) add_ext(kOptionalExtensions[2]);

    auto** ext_buf = static_cast<const char**>(keep(sizeof(const char*) * exts.size()));
    if (!ext_buf) return false;
    for (size_t i = 0; i < exts.size(); ++i) ext_buf[i] = exts[i];
    info->enabledExtensionCount = static_cast<uint32_t>(exts.size());
    info->ppEnabledExtensionNames = ext_buf;

    void* pnext = const_cast<void*>(info->pNext);

    // Core features (Vulkan 1.0)
    if (auto* f2 = find_in_pnext<VkPhysicalDeviceFeatures2>(pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2)) {
        f2->features.shaderInt16 = VK_TRUE;
        f2->features.shaderInt64 = VK_TRUE;
        f2->features.shaderStorageImageExtendedFormats = VK_TRUE; // rg16f motion
        f2->features.shaderStorageImageWriteWithoutFormat = VK_TRUE; // nr_compose.comp
    } else {
        auto* copy = static_cast<VkPhysicalDeviceFeatures*>(keep(sizeof(VkPhysicalDeviceFeatures)));
        if (!copy) return false;
        if (info->pEnabledFeatures) *copy = *info->pEnabledFeatures;
        copy->shaderInt16 = VK_TRUE;
        copy->shaderInt64 = VK_TRUE;
        copy->shaderStorageImageExtendedFormats = VK_TRUE;
        copy->shaderStorageImageWriteWithoutFormat = VK_TRUE;
        info->pEnabledFeatures = copy;
    }

    // Promoted Vulkan 1.1 features
    auto* v11 = find_in_pnext<VkPhysicalDeviceVulkan11Features>(pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
    if (!v11) {
        v11 = static_cast<VkPhysicalDeviceVulkan11Features*>(keep(sizeof(VkPhysicalDeviceVulkan11Features)));
        if (!v11) return false;
        v11->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        append_pnext(info, v11);
    }
    v11->storageBuffer16BitAccess = VK_TRUE;
    v11->uniformAndStorageBuffer16BitAccess = VK_TRUE;

    // Promoted Vulkan 1.2 features
    auto* v12 = find_in_pnext<VkPhysicalDeviceVulkan12Features>(pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
    if (!v12) {
        v12 = static_cast<VkPhysicalDeviceVulkan12Features*>(keep(sizeof(VkPhysicalDeviceVulkan12Features)));
        if (!v12) return false;
        v12->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        append_pnext(info, v12);
    }
    v12->storageBuffer8BitAccess = VK_TRUE;
    v12->uniformAndStorageBuffer8BitAccess = VK_TRUE;
    v12->shaderFloat16 = VK_TRUE;
    v12->shaderInt8 = VK_TRUE;
    v12->vulkanMemoryModel = VK_TRUE;
    v12->vulkanMemoryModelDeviceScope = VK_TRUE;
    v12->hostQueryReset = VK_TRUE;
    v12->bufferDeviceAddress = VK_TRUE;

    // Promoted Vulkan 1.3 features
    auto* v13 = find_in_pnext<VkPhysicalDeviceVulkan13Features>(pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    if (!v13) {
        v13 = static_cast<VkPhysicalDeviceVulkan13Features*>(keep(sizeof(VkPhysicalDeviceVulkan13Features)));
        if (!v13) return false;
        v13->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        append_pnext(info, v13);
    }
    v13->subgroupSizeControl = VK_TRUE;
    v13->computeFullSubgroups = VK_TRUE;
    v13->synchronization2 = VK_TRUE;
    v13->maintenance4 = VK_TRUE;

    // Extension feature structs
    auto* coop = find_in_pnext<VkPhysicalDeviceCooperativeMatrixFeaturesKHR>(
        pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR);
    if (!coop) {
        coop = static_cast<VkPhysicalDeviceCooperativeMatrixFeaturesKHR*>(
            keep(sizeof(VkPhysicalDeviceCooperativeMatrixFeaturesKHR)));
        if (!coop) return false;
        coop->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR;
        append_pnext(info, coop);
    }
    coop->cooperativeMatrix = VK_TRUE;

    auto* coop2 = find_in_pnext<VkPhysicalDeviceCooperativeMatrix2FeaturesNV>(
        pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_2_FEATURES_NV);
    if (!coop2) {
        coop2 = static_cast<VkPhysicalDeviceCooperativeMatrix2FeaturesNV*>(
            keep(sizeof(VkPhysicalDeviceCooperativeMatrix2FeaturesNV)));
        if (!coop2) return false;
        coop2->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_2_FEATURES_NV;
        append_pnext(info, coop2);
    }
    coop2->cooperativeMatrixWorkgroupScope = VK_TRUE;
    coop2->cooperativeMatrixFlexibleDimensions = VK_TRUE;
    coop2->cooperativeMatrixReductions = VK_TRUE;
    coop2->cooperativeMatrixConversions = VK_TRUE;
    coop2->cooperativeMatrixPerElementOperations = VK_TRUE;
    coop2->cooperativeMatrixTensorAddressing = VK_TRUE;
    coop2->cooperativeMatrixBlockLoads = VK_TRUE;

    auto* f8 = find_in_pnext<VkPhysicalDeviceShaderFloat8FeaturesEXT>(
        pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT);
    if (!f8) {
        f8 = static_cast<VkPhysicalDeviceShaderFloat8FeaturesEXT*>(
            keep(sizeof(VkPhysicalDeviceShaderFloat8FeaturesEXT)));
        if (!f8) return false;
        f8->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT;
        append_pnext(info, f8);
    }
    f8->shaderFloat8 = VK_TRUE;
    f8->shaderFloat8CooperativeMatrix = VK_TRUE;

    if (has_clock) {
        auto* clk = find_in_pnext<VkPhysicalDeviceShaderClockFeaturesKHR>(
            pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR);
        if (!clk) {
            clk = static_cast<VkPhysicalDeviceShaderClockFeaturesKHR*>(
                keep(sizeof(VkPhysicalDeviceShaderClockFeaturesKHR)));
            if (!clk) return false;
            clk->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR;
            append_pnext(info, clk);
        }
        clk->shaderSubgroupClock = VK_TRUE;
        clk->shaderDeviceClock = VK_TRUE;
    }

    if (has_sm) {
        auto* sm = find_in_pnext<VkPhysicalDeviceShaderSMBuiltinsFeaturesNV>(
            pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SM_BUILTINS_FEATURES_NV);
        if (!sm) {
            sm = static_cast<VkPhysicalDeviceShaderSMBuiltinsFeaturesNV*>(
                keep(sizeof(VkPhysicalDeviceShaderSMBuiltinsFeaturesNV)));
            if (!sm) return false;
            sm->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SM_BUILTINS_FEATURES_NV;
            append_pnext(info, sm);
        }
        sm->shaderSMBuiltins = VK_TRUE;
    }

    if (has_exec) {
        auto* ex = find_in_pnext<VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR>(
            pnext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR);
        if (!ex) {
            ex = static_cast<VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR*>(
                keep(sizeof(VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR)));
            if (!ex) return false;
            ex->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR;
            append_pnext(info, ex);
        }
        ex->pipelineExecutableInfo = VK_TRUE;
    }

    return true;
}

void free_patch_memory() {
    std::lock_guard<std::mutex> l(g_memory_lock);
    for (void* p : g_memory) std::free(p);
    g_memory.clear();
}

}  // namespace ttt2nr_nv
