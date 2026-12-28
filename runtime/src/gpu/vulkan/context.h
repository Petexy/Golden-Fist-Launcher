#pragma once

// The Vulkan device the renderer runs on, guest memory as the GPU sees it,
// and the small allocation helpers the renderer uses.
//
// Guest memory (MEM1, MEM2) is imported with VK_EXT_external_memory_host,
// so shaders and transfers read the title's buffers in place. Where a driver
// cannot (Mesa's for Apple's and other ARM64 GPUs), it is the device's own
// memory instead, mapped at the guest addresses before the title is loaded
// (VK_EXT_map_memory_placed; prepare_guest_memory()). It is system
// memory: on a discrete GPU the renderer keeps what the GPU reads most
// (stream-out output, the constants of stream-out draws) in video memory as
// well (shadows.cpp), and copies stream-out output back.
//
// What a driver may lack, each with a way around it, chosen at start from
// what the driver reports (a device that needs none is always preferred);
// TTT2_GPU_FORCE=<name>[,<name>...] takes a way on a driver that has the
// feature (testing):
//   sets    no VK_KHR_push_descriptor: descriptor sets from pools of each
//           command buffer (renderer.cpp)
//   mremap  neither host memory import nor placed mapping: host-visible
//           memory of the device, mapped by the driver where it likes and
//           moved onto the guest addresses with mremap (GuestMemory::move_here)
//   bc      no textureCompressionBC: BC1-5 textures decoded by a compute
//           shader on upload (textures.cpp)
//   streamout  no vertexPipelineStoresAndAtomics: stream-out written by a
//           compute pass, the vertex shader made a compute shader (draw.cpp)
//   noncoherent  no memory that the processor caches and the GPU sees through
//           those caches (some Adreno GPUs): its caches written back and
//           dropped by hand (guest_caches.h; on a computer a test of that)
//   rays    no ray queries: the title's own shadows with TTT2_RT_SHADOWS=1 too
//   nofsr   none of FSR's optional features: FSR 3 in full floats, no FSR 4,
//           no generated frames
//   oneline no second compute queue: a room's light traced on the drawing
//           queue, with pauses (ray_light.cpp)
//   fullfloat  no half floats, 16-bit integers or 16-bit storage: FSR 3's
//           shaders in full floats
//   swapstorage, swapimages, swapmode  a swapchain refused whose images a
//           shader writes, that has more images than the surface needs, or
//           that is not FIFO: a plainer one (swapchain_asks.h); noswap: each
// TTT2_GPU=offscreen renders without a window: no surface, no swapchain,
// frames "shown" at their time (captures work as usual).

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cafe::gpu::vk {

class GuestCaches;

[[noreturn]] void check_failed(const char* expression, VkResult result, const char* file, int line);
#define VK_CHECK(expression)                                                                                  \
    do {                                                                                                      \
        const VkResult vk_check_result_ = (expression);                                                       \
        if (vk_check_result_ != VK_SUCCESS) ::cafe::gpu::vk::check_failed(#expression, vk_check_result_,       \
                                                                         __FILE__, __LINE__);                 \
    } while (0)

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint8_t* mapped = nullptr;
    VkDeviceAddress address = 0;
    VkDeviceSize size = 0;
};

struct Context {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    // A queue of a compute-only family (AMD's asynchronous compute rings):
    // presentation runs there so it never waits behind rendering.
    // UINT32_MAX / null if the GPU has none.
    uint32_t present_family = UINT32_MAX;
    VkQueue present_queue = VK_NULL_HANDLE;
    // With what the traced light needs: a second queue of that family, on which
    // a room's light is traced (room_tracer.h) beside the drawing. Null: none.
    VkQueue trace_queue = VK_NULL_HANDLE;
    bool storage_without_format = false;
    // On a computer (Context::init): FSR 3's half floats,
    // 16-bit integers and storage enabled; subgroup size control enabled;
    // all of FSR 4's features enabled; the storage image formats, read and
    // written without naming them, that frame generation needs.
    bool upscaler_half = false, upscaler_wave64 = false, upscaler_fsr4 = false, upscaler_formats = false;
    // On a computer whose card has all of the traced light's needs, and where that (ray_light.cpp) or
    // TTT2_RT_SHADOWS (ray_shadows.cpp) is asked for at the start: acceleration structures and ray queries
    // enabled, whether anything uses them or not; and whether guest memory's buffers may be built from.
    bool ray_query = false, guest_build_input = false;
    bool rays_refused = false; // the driver has ray queries and refused the device with them
    // The same for the light's other need: shaders may choose a texture of many by a number that differs from
    // pixel to pixel.
    bool many_pictures = false;
    // The usage of a buffer whose vertices a structure may be built from.
    VkBufferUsageFlags build_input() const {
        return ray_query ? VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR : 0;
    }
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceMemoryProperties memory{};
    bool custom_border_color = false;
    bool validation = false;
    // VK_KHR_present_wait2: the presentation thread learns when each image
    // reaches the screen (surface support is checked separately).
    bool present_wait = false;
    bool surface_capabilities2 = false; // VK_KHR_get_surface_capabilities2
    bool pipeline_cache_control = false; // pipelineCreationCacheControl: a creation can ask "only if cached"
    bool memory_budget = false;         // VK_EXT_memory_budget
    uint32_t max_push_descriptors = 32;
    bool placed_memory = false;         // guest memory must be the device's own, mapped in place
    // Set before init(): no window (TTT2_GPU=offscreen), and whether guest
    // memory is still empty (prepare_guest_memory: it may be moved in place).
    bool offscreen = false;
    bool early = false;
    // The game's own device: with what neural rendering needs, where that is on (nr.h).
    bool neural = false;
    // Only `instance`, `physical` and `properties`: the GPU the game would take, no device.
    bool only_choose = false;
    // The ways around what the driver lacks (see above), after init():
    bool push_descriptors = true;       // false: descriptor sets ("sets")
    bool moved_memory = false;          // placed_memory by mremap ("mremap")
    bool bc_textures = true;            // false: BC decoded on upload ("bc")
    bool vertex_stores = true;          // false: stream-out by a compute pass ("streamout")
    bool swiftshader = false;           // SwiftShader (the Android emulator's -gpu swiftshader_indirect)
    // gfxstream (the Android emulator's GPU): what shaders read and write by
    // device address in host-visible memory was coherent with the processor
    // only in cached kinds: buffers the processor shares are taken cached
    // where it can.
    bool cached_host_memory = false;
    // Asked for before init(), true after it if the GPU has it:
    // VK_KHR_pipeline_executable_properties (TTT2_PIPELINE_STATS).
    bool pipeline_statistics = false;
    PFN_vkWaitForPresent2KHR wait_for_present = nullptr;

    PFN_vkGetMemoryHostPointerPropertiesEXT get_memory_host_pointer_properties = nullptr;
    PFN_vkCmdPushDescriptorSetKHR cmd_push_descriptor_set = nullptr;
    PFN_vkMapMemory2KHR map_memory2 = nullptr;

    // Creates the instance (with the window's surface extensions) and device.
    void init(const std::vector<const char*>& instance_extensions);

    // The first memory type with `flags` and `preferred`, else with `flags`
    // (host-visible: a cached one first where cached_host_memory).
    uint32_t memory_type(uint32_t type_bits, VkMemoryPropertyFlags flags, VkMemoryPropertyFlags preferred = 0) const;
    Buffer create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags,
                         VkMemoryPropertyFlags preferred = 0);
    // The same, but an empty Buffer if no memory type has `flags` or the
    // allocation fails; types without `avoid` first (host-visible: cached
    // ones before them where cached_host_memory).
    Buffer try_create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags,
                             VkMemoryPropertyFlags avoid = 0);
    // Video memory the driver says is left for this process (its budget
    // less its use, VK_EXT_memory_budget), UINT64_MAX if it cannot tell.
    VkDeviceSize video_memory_left() const;
    void destroy_buffer(Buffer& buffer);
    VkDeviceMemory allocate_image_memory(VkImage image);
    VkFormatFeatureFlags format_features(VkFormat format) const {
        VkFormatProperties p;
        vkGetPhysicalDeviceFormatProperties(physical, format, &p);
        return p.optimalTilingFeatures;
    }
};

// Guest memory regions as buffers.
class GuestMemory {
public:
    // Imports what is committed (VK_EXT_external_memory_host).
    void init(Context& context);
    // Puts memory of the device in their place (Context::placed_memory):
    // before anything is in guest memory.
    void place(Context& context);
    // The same without VK_EXT_map_memory_placed (Context::moved_memory): the
    // driver's own mapping moved onto the guest addresses with mremap.
    void move_here(Context& context);
    // Whether the GPU does not see it through the processor's caches
    // (guest_caches.h), and what then keeps them in step.
    bool by_hand() const { return by_hand_; }
    void keep_in_step(GuestCaches& caches) const;
    // The buffer and offset holding guest bytes [address, address + size), or
    // false if the range is not in an imported region.
    bool locate(uint32_t address, uint32_t size, VkBuffer& buffer, VkDeviceSize& offset) const;
    // Device address of a guest address (0 if not imported) and how many bytes
    // from there are in the same region.
    VkDeviceAddress device_address(uint32_t address, uint32_t& available) const;
    // The guest address of device address range [device, device + size),
    // or false if it is not all in one imported region.
    bool guest_address(VkDeviceAddress device, uint32_t size, uint32_t& address) const;

private:
    struct Region {
        uint32_t base;
        uint32_t size;
        Buffer buffer;
        // Where guest byte `base` is in the buffer: 0 but for memory moved
        // here from a driver's mapping that does not start on a page.
        VkDeviceSize offset = 0;
    };
    std::vector<Region> regions_;
    bool by_hand_ = false;
    void apart(Context& context);
    void check_by_hand(Context& context);
};

// What prepare_guest_memory() made, for the renderer; false if it made nothing.
bool take_prepared(Context& context, GuestMemory& memory);

// TTT2_GPU=offscreen: Vulkan without a window.
bool offscreen_asked();
// TTT2_RT_SHADOWS: ray traced shadows asked for (0 or not set: no).
bool ray_shadows_asked();
// Traced light (ray_light.cpp): 0 off, 1 low, 2 high: display.ini's ray_tracing at the start, then what the
// game's Options set (Renderer::light_settings); TTT2_RT_LIGHT over both (`forced`: it is set).
int ray_light_level();
bool ray_light_asked();
bool ray_light_forced();
// Whether a card has all the traced light needs; empty: it has, else what is missing (for the log and the launcher).
std::string ray_light_lacks(VkPhysicalDevice physical);
// TTT2_GPU_FORCE names `way` (see above).
bool forced(const char* way);

// Host-visible memory the renderer writes per draw and per transfer
// (constants, indices, staging), in chunks used in turn: the renderer moves
// to the next chunk once the GPU has finished every submission that used it.
class UploadRing {
public:
    static constexpr uint32_t kChunks = 8;
    void init(Context& context, VkDeviceSize size);
    // A ring in memory of a type with `flags` (host-visible); false if there is none.
    bool init(Context& context, VkDeviceSize size, VkMemoryPropertyFlags flags);
    // Null when the current chunk is full.
    uint8_t* allocate(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize& offset);
    uint32_t chunk() const { return chunk_; }
    // Makes `count` chunks from `first` the current position, as one
    // allocation of `size` bytes from the start of `first`.
    uint8_t* take_span(uint32_t first, uint32_t count, VkDeviceSize size, VkDeviceSize& offset) {
        chunk_ = first + count - 1;
        used_ = size - (count - 1) * chunk_size();
        offset = first * chunk_size();
        return buffer_.mapped + offset;
    }
    uint32_t next_chunk() const { return (chunk_ + 1) % kChunks; }
    void advance() {
        chunk_ = next_chunk();
        used_ = 0;
    }
    VkDeviceSize chunk_size() const { return buffer_.size / kChunks; }
    VkBuffer buffer() const { return buffer_.buffer; }
    VkDeviceAddress address() const { return buffer_.address; }
    uint8_t* mapped() const { return buffer_.mapped; }

private:
    Buffer buffer_;
    uint32_t chunk_ = 0;
    VkDeviceSize used_ = 0; // in the current chunk
};

} // namespace cafe::gpu::vk
