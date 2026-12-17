#pragma once

// Where Vulkan comes from on Android (loader.cpp; built there only). A PC
// links its system's Vulkan loader and has none of this.
//
// Android's own loader (libvulkan.so) runs only the phone's own driver, and
// a phone's driver may lack what the renderer needs (Qualcomm's older ones
// have Vulkan 1.1) where another driver would have it (Mesa's Turnip for
// Adreno GPUs). So on Android every vk* the renderer calls by name is a
// function pointer (volk's, force-included before vulkan.h), filled from one
// vkGetInstanceProcAddr: the one given here, else that of the library
// TTT2_VULKAN_DRIVER names, else the system's libvulkan.so. A library may be
// a Vulkan loader (it exports vkGetInstanceProcAddr: the system's, or the
// one libadrenotools opens with another driver in it), a driver with the
// desktop interface (vk_icdGetInstanceProcAddr), or a driver made for
// Android (it exports HMI, Android's driver interface, as Mesa's do). A
// driver used without a loader has no window surfaces (offscreen only);
// with a window the surface is made by the same Vulkan
// (vkCreateAndroidSurfaceKHR, host/window.cpp), never SDL's own.
//
// The pointers are filled at the first Vulkan call; instance functions after
// vkCreateInstance, device functions straight from the driver after
// vkCreateDevice (one device at a time).

#include <vulkan/vulkan.h>

namespace cafe::gpu::vk {

// Before the first Vulkan call (the GPU's start): Vulkan from a library
// already opened (a dlopen handle, e.g. libadrenotools'), or from its
// vkGetInstanceProcAddr. `name` is for the log.
void use_vulkan_driver(void* library, const char* name);
void use_vulkan_driver(PFN_vkGetInstanceProcAddr get_instance_proc_addr, const char* name);
// The driver given (its name or TTT2_VULKAN_DRIVER's path), null for the system's.
const char* vulkan_driver_name();

} // namespace cafe::gpu::vk
