// SPDX-License-Identifier: MIT
#include "nr_device.h"

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace ttt2nr {
namespace {

std::mutex g_memory_lock;
std::vector<void*> g_memory;   // handed out by patch_device_create, freed by free_patch_memory
Extras g_extras;

void* keep(size_t bytes) {
    void* p = std::calloc(1, bytes);
    if (!p) return nullptr;
    std::lock_guard<std::mutex> l(g_memory_lock);
    g_memory.push_back(p);
    return p;
}

struct Api {
    PFN_vkGetPhysicalDeviceProperties props = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 props2 = nullptr;
    PFN_vkGetPhysicalDeviceFeatures2 features2 = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties extensions = nullptr;
    PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR coopmat = nullptr;
    bool load(VkInstance instance, PFN_vkGetInstanceProcAddr gipa) {
        if (!gipa) gipa = vkGetInstanceProcAddr;
        props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(instance, "vkGetPhysicalDeviceProperties"));
        props2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2"));
        features2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(gipa(instance, "vkGetPhysicalDeviceFeatures2"));
        extensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
            gipa(instance, "vkEnumerateDeviceExtensionProperties"));
        coopmat = reinterpret_cast<PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR>(
            gipa(instance, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR"));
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

const char* const kExtensions[] = {VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME, VK_EXT_SHADER_FLOAT8_EXTENSION_NAME,
                                   VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME};

struct Support {
    bool robustness = false;               // VK_EXT_pipeline_robustness listed and its feature on
    bool write_without_format = false;     // VkPhysicalDeviceFeatures::shaderStorageImageWriteWithoutFormat
    bool extended_formats = false;         // ... shaderStorageImageExtendedFormats
    bool buffer_device_address = false;    // offered, and of use to this system's engine
};

bool check(VkInstance instance, VkPhysicalDevice physical, PFN_vkGetInstanceProcAddr gipa, std::string* why,
           Support* support) {
    auto no = [&](const std::string& what) {
        if (why) *why = what;
        return false;
    };
    Api api;
    if (!instance || !physical || !api.load(instance, gipa)) return no("Vulkan instance functions unavailable");
    VkPhysicalDeviceProperties p{};
    api.props(physical, &p);
    if (p.apiVersion < VK_API_VERSION_1_3) return no(std::string(p.deviceName) + ": Vulkan 1.3 required");
    for (const char* e : kExtensions)
        if (!has_extension(api, physical, e)) return no(std::string(p.deviceName) + ": no " + e);

    VkPhysicalDeviceCooperativeMatrixFeaturesKHR coop{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
    VkPhysicalDeviceShaderFloat8FeaturesEXT f8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT};
    VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceWorkgroupMemoryExplicitLayoutFeaturesKHR wml{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR};
    VkPhysicalDevicePipelineRobustnessFeaturesEXT prf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_ROBUSTNESS_FEATURES_EXT};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &coop; coop.pNext = &f8; f8.pNext = &v11; v11.pNext = &v12; v12.pNext = &v13; v13.pNext = &wml;
    const bool robust_listed = has_extension(api, physical, VK_EXT_PIPELINE_ROBUSTNESS_EXTENSION_NAME);
    if (robust_listed) wml.pNext = &prf;
    api.features2(physical, &f2);
    struct { VkBool32 have; const char* name; } need[] = {
        {coop.cooperativeMatrix, "cooperativeMatrix"},
        {f8.shaderFloat8, "shaderFloat8"},
        {f8.shaderFloat8CooperativeMatrix, "shaderFloat8CooperativeMatrix"},
        {v11.storageBuffer16BitAccess, "storageBuffer16BitAccess"},
        {v12.storageBuffer8BitAccess, "storageBuffer8BitAccess"},
        {v12.shaderFloat16, "shaderFloat16"},
        {v12.shaderInt8, "shaderInt8"},
        {v12.vulkanMemoryModel, "vulkanMemoryModel"},
        {v12.vulkanMemoryModelDeviceScope, "vulkanMemoryModelDeviceScope"},
        {v13.subgroupSizeControl, "subgroupSizeControl"},
        {v13.synchronization2, "synchronization2"},
        {wml.workgroupMemoryExplicitLayout, "workgroupMemoryExplicitLayout"},
        {wml.workgroupMemoryExplicitLayout8BitAccess, "workgroupMemoryExplicitLayout8BitAccess"},
        {wml.workgroupMemoryExplicitLayout16BitAccess, "workgroupMemoryExplicitLayout16BitAccess"},
#ifdef _WIN32
        {f2.features.shaderInt16, "shaderInt16"},   // (three shaders of that network)
#endif
    };
    for (const auto& n : need)
        if (!n.have) return no(std::string(p.deviceName) + ": feature " + n.name + " missing");

    VkPhysicalDeviceSubgroupSizeControlProperties sg{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES};
    VkPhysicalDeviceSubgroupProperties sub{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceFloatControlsProperties fc{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p2.pNext = &sg; sg.pNext = &sub; sub.pNext = &fc;
    api.props2(physical, &p2);
    if (sg.minSubgroupSize > 32 || sg.maxSubgroupSize < 32 || !(sg.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT))
        return no(std::string(p.deviceName) + ": no 32-lane compute subgroups");
    const VkSubgroupFeatureFlags ops = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_SHUFFLE_BIT |
                                       VK_SUBGROUP_FEATURE_BALLOT_BIT;
    if (!(sub.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) || (sub.supportedOperations & ops) != ops)
        return no(std::string(p.deviceName) + ": compute subgroups lack basic/shuffle/ballot");
    if (!fc.shaderRoundingModeRTEFloat16) return no(std::string(p.deviceName) + ": no fp16 round-to-nearest-even");

    if (!api.coopmat) return no("vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR unavailable");
    uint32_t n = 0;
    if (api.coopmat(physical, &n, nullptr) != VK_SUCCESS) return no("cooperative matrix properties unavailable");
    std::vector<VkCooperativeMatrixPropertiesKHR> mats(n, {VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR});
    if (api.coopmat(physical, &n, mats.data()) != VK_SUCCESS) return no("cooperative matrix properties unavailable");
    bool e4m3 = false;
    for (const auto& m : mats)
        e4m3 |= m.MSize == 16 && m.NSize == 16 && m.KSize == 16 && m.scope == VK_SCOPE_SUBGROUP_KHR &&
                m.AType == VK_COMPONENT_TYPE_FLOAT8_E4M3_EXT && m.BType == VK_COMPONENT_TYPE_FLOAT8_E4M3_EXT &&
                m.CType == VK_COMPONENT_TYPE_FLOAT32_KHR && m.ResultType == VK_COMPONENT_TYPE_FLOAT32_KHR &&
                !m.saturatingAccumulation;
    if (!e4m3) return no(std::string(p.deviceName) + ": no e4m3 x e4m3 -> f32 16x16x16 cooperative matrix");

    if (support) {
        support->robustness = robust_listed && prf.pipelineRobustness;
#ifdef _WIN32
        support->buffer_device_address = v12.bufferDeviceAddress;
#endif
        support->write_without_format = f2.features.shaderStorageImageWriteWithoutFormat;
        support->extended_formats = f2.features.shaderStorageImageExtendedFormats;
    }
    return true;
}

// The host's pNext chain, walked and extended in place (the ABI lets us write the host's own feature structs).
struct Chain {
    VkDeviceCreateInfo* info;
    template <class T> T* find(VkStructureType type) {
        for (auto* p = static_cast<VkBaseOutStructure*>(const_cast<void*>(info->pNext)); p; p = p->pNext)
            if (p->sType == type) return reinterpret_cast<T*>(p);
        return nullptr;
    }
    template <class T> T* get(VkStructureType type) {
        if (T* p = find<T>(type)) return p;
        T* p = static_cast<T*>(keep(sizeof(T)));
        if (!p) return nullptr;
        p->sType = type;
        p->pNext = const_cast<void*>(info->pNext);
        info->pNext = p;
        return p;
    }
};

}  // namespace

bool device_supported(VkInstance instance, VkPhysicalDevice physical, PFN_vkGetInstanceProcAddr gipa,
                      std::string* why) {
    return check(instance, physical, gipa, why, nullptr);
}

bool patch_device_create(VkInstance instance, VkPhysicalDevice physical, PFN_vkGetInstanceProcAddr gipa,
                         VkDeviceCreateInfo* info, std::string* why) {
    if (!info) {
        if (why) *why = "no VkDeviceCreateInfo";
        return false;
    }
    Support support;
    if (!check(instance, physical, gipa, why, &support)) return false;

    // Extensions: the host's, then ours it lacks.
    std::vector<const char*> exts(info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);
    auto add_ext = [&](const char* name) {
        for (const char* e : exts)
            if (!std::strcmp(e, name)) return;
        exts.push_back(name);
    };
    for (const char* e : kExtensions) add_ext(e);
    if (support.robustness) add_ext(VK_EXT_PIPELINE_ROBUSTNESS_EXTENSION_NAME);
    auto** list = static_cast<const char**>(keep(sizeof(const char*) * exts.size()));
    if (!list) {
        if (why) *why = "out of memory";
        return false;
    }
    std::memcpy(list, exts.data(), sizeof(const char*) * exts.size());
    info->ppEnabledExtensionNames = list;
    info->enabledExtensionCount = uint32_t(exts.size());

    // Features. A promoted feature goes into the host's VkPhysicalDeviceVulkan1xFeatures when it has one, else into
    // the per-feature struct (found or appended): never both kinds for one version, which Vulkan forbids.
    Chain c{info};
    bool ok = true;
    auto must = [&](void* p) { ok &= p != nullptr; return p != nullptr; };
    if (auto* v11 = c.find<VkPhysicalDeviceVulkan11Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES)) {
        v11->storageBuffer16BitAccess = VK_TRUE;
    } else if (auto* s = c.get<VkPhysicalDevice16BitStorageFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES);
               must(s)) {
        s->storageBuffer16BitAccess = VK_TRUE;
    }
    if (auto* v12 = c.find<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)) {
        v12->storageBuffer8BitAccess = v12->shaderFloat16 = v12->shaderInt8 = VK_TRUE;
        v12->vulkanMemoryModel = v12->vulkanMemoryModelDeviceScope = VK_TRUE;
        if (support.buffer_device_address) v12->bufferDeviceAddress = VK_TRUE;
    } else {
        if (auto* s = c.get<VkPhysicalDevice8BitStorageFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES); must(s))
            s->storageBuffer8BitAccess = VK_TRUE;
        if (auto* s = c.get<VkPhysicalDeviceShaderFloat16Int8Features>(
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES); must(s))
            s->shaderFloat16 = s->shaderInt8 = VK_TRUE;
        if (auto* s = c.get<VkPhysicalDeviceVulkanMemoryModelFeatures>(
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES); must(s))
            s->vulkanMemoryModel = s->vulkanMemoryModelDeviceScope = VK_TRUE;
        if (support.buffer_device_address) {
            if (auto* s = c.get<VkPhysicalDeviceBufferDeviceAddressFeatures>(
                    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES); must(s))
                s->bufferDeviceAddress = VK_TRUE;
        }
    }
    if (auto* v13 = c.find<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES)) {
        v13->subgroupSizeControl = v13->synchronization2 = VK_TRUE;
    } else {
        if (auto* s = c.get<VkPhysicalDeviceSubgroupSizeControlFeatures>(
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES); must(s))
            s->subgroupSizeControl = VK_TRUE;
        if (auto* s = c.get<VkPhysicalDeviceSynchronization2Features>(
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES); must(s))
            s->synchronization2 = VK_TRUE;
    }
    if (support.robustness) {
        if (auto* v14 = c.find<VkPhysicalDeviceVulkan14Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES))
            v14->pipelineRobustness = VK_TRUE;
        else if (auto* s = c.get<VkPhysicalDevicePipelineRobustnessFeaturesEXT>(
                     VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_ROBUSTNESS_FEATURES_EXT); must(s))
            s->pipelineRobustness = VK_TRUE;
    }
    if (auto* s = c.get<VkPhysicalDeviceCooperativeMatrixFeaturesKHR>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR); must(s))
        s->cooperativeMatrix = VK_TRUE;
    if (auto* s = c.get<VkPhysicalDeviceShaderFloat8FeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT8_FEATURES_EXT);
        must(s))
        s->shaderFloat8 = s->shaderFloat8CooperativeMatrix = VK_TRUE;
    if (auto* s = c.get<VkPhysicalDeviceWorkgroupMemoryExplicitLayoutFeaturesKHR>(
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR); must(s))
        s->workgroupMemoryExplicitLayout = s->workgroupMemoryExplicitLayout8BitAccess =
            s->workgroupMemoryExplicitLayout16BitAccess = VK_TRUE;
    // Storage-image writes without a format (some of the engine's passes): core in 1.3 through the format feature
    // flags, the feature bit as well where the device has it. The extended formats: its motion estimator's.
    VkPhysicalDeviceFeatures* basic = nullptr;
    if (auto* f2 = c.find<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2)) {
        basic = &f2->features;
    } else if (auto* f = static_cast<VkPhysicalDeviceFeatures*>(keep(sizeof(VkPhysicalDeviceFeatures))); must(f)) {
        if (info->pEnabledFeatures) *f = *info->pEnabledFeatures;
        info->pEnabledFeatures = f;
        basic = f;
    }
    if (basic) {
        if (support.write_without_format) basic->shaderStorageImageWriteWithoutFormat = VK_TRUE;
        if (support.extended_formats) basic->shaderStorageImageExtendedFormats = VK_TRUE;
#ifdef _WIN32
        basic->shaderInt16 = VK_TRUE;
#endif
    }
    if (!ok && why) *why = "out of memory";
    if (ok) {
        std::lock_guard<std::mutex> l(g_memory_lock);
        g_extras = {support.robustness, support.buffer_device_address};
    }
    return ok;
}

Extras patched_extras() {
    std::lock_guard<std::mutex> l(g_memory_lock);
    return g_extras;
}

void free_patch_memory() {
    std::lock_guard<std::mutex> l(g_memory_lock);
    for (void* p : g_memory) std::free(p);
    g_memory.clear();
}

}  // namespace ttt2nr
