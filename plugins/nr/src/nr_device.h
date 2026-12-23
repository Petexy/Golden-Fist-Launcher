// SPDX-License-Identifier: MIT
// What the engine needs of the Vulkan device, and adding it to the host's vkCreateDevice.
//
// The list is the union of the engine's own device checks (DLSSNR-AMD nrvk.hpp Context::create / adopt,
// nr_device_features.hpp) and of what its SPIR-V declares (OpCapability across all 71 modules of the engine root):
// cooperative matrix, float8 (+ its cooperative matrices, e4m3 16x16x16 -> f32 at subgroup scope), workgroup memory
// explicit layout (+ 8/16-bit access), 8/16-bit storage buffers, float16 + int8 arithmetic, the Vulkan memory model
// (+ device scope), subgroup size control with 32-lane compute subgroups, synchronization2, subgroup basic / shuffle /
// ballot in compute, fp16 round-to-nearest-even, storage-image writes without format; pipeline robustness when the
// driver offers it (the engine then builds its pipelines without robust access). On Windows, where the engine's network
// is another build of it, 16-bit integers, and buffer device addresses when offered (faster reads there; without them it
// runs its other shaders).
#pragma once
#include <vulkan/vulkan.h>

#include <string>

namespace ttt2nr {

// True if `physical` has everything; else false and the first missing thing in `why`.
bool device_supported(VkInstance, VkPhysicalDevice, PFN_vkGetInstanceProcAddr, std::string* why);

// Adds the extensions and features to `info` (OR into feature structs already in its pNext chain - the
// VkPhysicalDeviceVulkan1xFeatures ones or the per-feature ones, whichever the host uses - append missing ones).
// The memory it hands out stays alive until free_patch_memory().
bool patch_device_create(VkInstance, VkPhysicalDevice, PFN_vkGetInstanceProcAddr, VkDeviceCreateInfo* info,
                         std::string* why);
void free_patch_memory();

// What the last patch_device_create added of the things the network runs without.
struct Extras {
    bool robustness = false;
    bool buffer_device_address = false;
};
Extras patched_extras();

}  // namespace ttt2nr
