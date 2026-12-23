// The interface of the optional neural-rendering plugin (plugins/nr: libttt2_nr.so, ttt2_nr.dll), which the game loads
// (nr.cpp). Plain C. Every path and text is UTF-8, on Windows too.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>
#ifdef __cplusplus
extern "C" {
#endif
#define TTT2_NR_ABI_VERSION 5
typedef struct ttt2_nr ttt2_nr;              // opaque plugin state
typedef struct ttt2_nr_host {
    uint32_t abi_version;                      // TTT2_NR_ABI_VERSION
    VkInstance instance; VkPhysicalDevice physical; VkDevice device;
    VkQueue queue; uint32_t queue_family;
    PFN_vkGetInstanceProcAddr get_instance_proc_addr;
    void (*queue_lock)(void* user); void (*queue_unlock)(void* user);   // around plugin submits (weight upload)
    void (*log)(void* user, const char* line); void* user;
} ttt2_nr_host;
typedef struct ttt2_nr_config {
    const char* root;          // the engine's SPIR-V and tables (plugins/nr/tools/build_nr_root.py)
    const char* weights_file;  // the network's model file
    const char* cache_dir;     // a writable folder: pipelines, the engine's session folder
    uint32_t width, height;    // colour region the network processes (source extent)
    VkFormat format;           // colour format, e.g. VK_FORMAT_R8G8B8A8_UNORM
    float model_scale;         // network working resolution as a fraction of width/height (1.0 = full)
    float aspect;              // the picture's shape on the screen, width over height (the title draws its scene narrower)
    float intensity;           // effect strength 0..2 (the engine's range; 1 = as the network makes it)
    int style;                 // the network's own look, 0..2, or -1: TTT2_NR_STYLE's (0 without it)
} ttt2_nr_config;
typedef struct ttt2_nr_image {
    VkImage image;             // VK_NULL_HANDLE = not given
    VkFormat format;
    uint32_t width, height;    // region at the image origin
    uint32_t image_width, image_height;   // allocation extent, 0 = same as width/height
    VkImageLayout layout;      // layout before and after (our renderer keeps images in GENERAL)
    VkImageUsageFlags usage;
} ttt2_nr_image;
typedef struct ttt2_nr_frame {
    ttt2_nr_image colour;      // modified in place
    ttt2_nr_image motion;      // optional backward motion vectors
    float motion_scale_x, motion_scale_y;
    float motion_offset_x, motion_offset_y; // added to every vector, in its units (last frame's jitter minus this one's)
    ttt2_nr_image depth;       // optional
    int depth_inverted;        // our depth: near 0, far 1 -> 0
    int reset;                 // 1 = no history this frame (cuts, size change)
    uint64_t feature;          // temporal history id
} ttt2_nr_frame;
typedef struct ttt2_nr_controls { // what may change between two recordings
    float intensity;           // 0..2, as the config's
    int style;                 // 0..2
    float tone, structure;     // local tone and structure strength, 0..2
} ttt2_nr_controls;
// What the plugin exports (it defines TTT2_NR_API to say so; the game looks them up by name):
#ifndef TTT2_NR_API
#define TTT2_NR_API
#endif
TTT2_NR_API uint32_t ttt2_nr_abi(void);
// 1 if the physical device has everything the engine needs; else 0 and a reason.
TTT2_NR_API int ttt2_nr_supported(VkInstance, VkPhysicalDevice, PFN_vkGetInstanceProcAddr, char* why, size_t why_len);
// Before vkCreateDevice: adds the engine's device extensions and features to the host's create info (OR into matching
// feature structs already in its pNext chain, append missing ones). Memory stays owned by the plugin until ttt2_nr_unload.
TTT2_NR_API int ttt2_nr_patch_device_create(VkInstance, VkPhysicalDevice, PFN_vkGetInstanceProcAddr, VkDeviceCreateInfo* info);
// After device creation. Builds the network, uploads weights (submits on host->queue between queue_lock/unlock).
TTT2_NR_API ttt2_nr* ttt2_nr_create(const ttt2_nr_host*, const ttt2_nr_config*, char* why, size_t why_len);
// Records into the host's command buffer only (no submit/wait). Returns 1 when the network was recorded.
TTT2_NR_API int ttt2_nr_record(ttt2_nr*, VkCommandBuffer, const ttt2_nr_frame*);
// From the next recording on.
TTT2_NR_API void ttt2_nr_set_controls(ttt2_nr*, const ttt2_nr_controls*);
TTT2_NR_API void ttt2_nr_destroy(ttt2_nr*);   // caller has waited for the device to go idle
TTT2_NR_API void ttt2_nr_unload(void);        // frees memory handed out by ttt2_nr_patch_device_create
#ifdef __cplusplus
}
#endif
