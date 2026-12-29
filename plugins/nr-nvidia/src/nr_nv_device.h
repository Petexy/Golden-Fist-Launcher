// SPDX-License-Identifier: MIT
// Vulkan device requirements and VkDeviceCreateInfo patching for the OpenDLSS-NR backend (plugins/nr-nvidia).
#pragma once
#include <vulkan/vulkan.h>

#include <string>

namespace ttt2nr_nv {

bool device_supported(VkInstance instance, VkPhysicalDevice physical, PFN_vkGetInstanceProcAddr gipa, std::string* why);
bool patch_device_create(VkInstance instance, VkPhysicalDevice physical, PFN_vkGetInstanceProcAddr gipa,
                         VkDeviceCreateInfo* info, std::string* why);
void free_patch_memory();

}  // namespace ttt2nr_nv
