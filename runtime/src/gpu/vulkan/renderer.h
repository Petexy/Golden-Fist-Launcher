#pragma once

// The Vulkan backend: renders the command processor's draws, clears and
// copies, and presents the TV scan buffer in the window.
//
// Synchronous with the command processor: work is recorded into one
// command buffer and submitted, and waited for, before the command
// processor retires a submission or completes a frame. Everything the
// guest can observe therefore happens after the GPU work it depends on,
// and guest memory the GPU reads in place (vertex and uniform buffers)
// cannot change underneath it.
//
// Surfaces: render targets and depth buffers live on the GPU, keyed by
// address, format and size; textures are images created from guest memory
// (detiled) or copied from a render target at the same address when the
// GPU wrote it last.
//
// Upscaling (display.ini's resolution or TTT2_SCALE, else enough to cover
// the display): targets the size of the screen and its halvings get images
// `scale_` times larger, 1, 1.5, 2, 3 or 4; everything else (shadow maps,
// the GPU's texture-compression targets, the GamePad screen) keeps the
// title's size. Passes into upscaled targets scale the viewport and
// scissor, shaders see the title's pixel coordinates, and textures copied
// from upscaled targets stay upscaled (shaders scale their texel
// coordinates and sizes). At 1.5 a title pixel covers one or two image
// pixels: sizes round up (scaled()), and edges take the image pixels whose
// centres fall inside them.
//
// The picture's shape (display.ini's `picture`): on a screen that is not
// 16:9 the screen-sized targets are also wider (or higher) than 16:9, by
// axis: `screen_scale_` x and y (Scale), the scene drawn with the title's
// camera widened (title/wide_view.cpp), and the 2D layer (the HUD, menus:
// Lumen's draws into the TV image) kept in the 16:9 box in its middle
// (Renderer::box_, draw.cpp). On a 16:9 screen, or with `picture = 16:9`,
// x = y = scale_: everything as before.
//
// With an upscaler (display.ini's upscaler) the TV image is larger
// than the rest: the TV image and the depth buffer of its 2D layer, and
// targets copied from them (output targets: output_target()), are
// output_scale_ times the title's size, every other screen-sized target the
// render scale (scale_). The game's stretch of its finished scene into the
// TV image is the upscaler's slot (upscale.cpp); without an upscaler, or
// with both scales the same, output_scale_ == scale_ and nothing differs.

#include "gpu/backend.h"
#include "gpu/nr_panel.h"
#include "gpu/overlay.h"
#include "gpu/picture_time.h"
#include "gpu/screen_cover.h"
#include "host/display_settings.h"
#include "host/touch_screen.h"
#include "gpu/vulkan/camera_cut.h"
#include "gpu/vulkan/context.h"
#include "gpu/vulkan/formats.h"
#include "gpu/vulkan/guest_caches.h"
#include "gpu/vulkan/jobs.h"
#include "gpu/vulkan/leave_out.h"
#include "gpu/vulkan/nr.h"
#include "gpu/graphics_can.h"
#include "gpu/vulkan/nr_guard.h"
#include "gpu/vulkan/nr_heads.h"
#include "gpu/vulkan/swapchain_asks.h"
#include "latte/program.h"
#include "latte/shader_abi.h"
#include "latte/shadow_lookup.h"
#include "latte/traced_light.h"
#include "latte/translate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct shaderc_compiler;

namespace cafe::gpu {
namespace stage {
struct Hand;
}
struct RoomLight;
}

namespace cafe::gpu::vk {

// A size in the title's pixels in image pixels at `scale`, rounded up (at
// 1.5 an odd size gives half a pixel: a texture copied from a target of a
// dynamic width can have one), and an image's size in the title's pixels,
// rounded down. Both are exact at the whole scales.
inline uint32_t scaled(uint32_t n, float scale) {
    return static_cast<uint32_t>(std::ceil(static_cast<double>(n) * scale));
}
inline uint32_t unscaled(uint32_t pixels, float scale) {
    return static_cast<uint32_t>(std::floor(static_cast<double>(pixels) / scale));
}

// An image's size over the title's, by axis (both 1: the title's size).
struct Scale {
    float x = 1, y = 1;
    bool operator==(const Scale&) const = default;
    bool upscaled() const { return x != 1 || y != 1; }
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE; // all levels and layers, identity swizzle
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t width = 0, height = 0, layers = 1, levels = 1;
    VkImageViewType view_type = VK_IMAGE_VIEW_TYPE_2D;
};

// A color or depth buffer the GPU renders into.
constexpr uint32_t kDepthViewKey = 0x80000000u; // Target::views: the depth aspect alone, as it is
struct Target {
    uint32_t address = 0;   // of the level/slice rendered to, swizzle removed
    uint32_t format = 0;    // GX2 surface format
    uint32_t pitch = 0;     // elements
    uint32_t height = 0;    // aligned rows
    uint32_t tile_mode = 0;
    uint32_t base_reg = 0;  // its address register (address >> 8, the bank/pipe swizzle included)
    bool depth = false;
    Scale scale;            // image size over the title's size
    bool write_back = false; // copied to guest memory after the GPU writes it (see Renderer::retired)
    uint32_t write_back_bytes = 0; // its size if it could be (gpu::cpu_read_targets), else 0
    bool write_back_queued = false;
    Image image;
    uint64_t written = 0;   // event stamp of the last GPU write
    uint64_t overwritten = 0; // event stamp of the last CPU write to its memory
    uint32_t end = 0;       // first byte past its memory
    // Interpolation: targets read in a frame before it writes them carry
    // content between frames; replays start from their content at the
    // start of the frame, and the next frame gets the real frame's.
    uint64_t written_frame = 0; // frame_number_ of the last write by a real frame
    uint64_t remade_frame = 0;  // ... in which a texture was made anew in it (note_remade): its replays leave it as it is
    bool carried = false;       // read before written in this frame
    bool start_copied = false;  // start_copy holds this frame's start
    bool rewrites = false;      // was rewritten after being carried before: copy its start
    Image start_copy, end_copy;
    // Views of it for the textures that show it (Renderer::view_target), by
    // their component selects.
    std::vector<std::pair<uint32_t, VkImageView>> views;
    // Aspects cleared but not yet in the image: the next pass into it
    // begins with the clear, anything else does it first (do_clear).
    VkImageAspectFlags clear_aspect = 0;
    VkClearColorValue clear_color{};
    VkClearDepthStencilValue clear_depth{};
    Image view_copy; // its content before the view window's replay, put back after it
    // Its last use (rendered into, copied, found for a texture): the title
    // frame and the submission recording it (Renderer::evict_unused).
    uint64_t used_frame = 0, used_value = 0;
    // The last title frame a draw rendered into it, and whether the frame
    // before that one did too: what is drawn anew every frame heals by
    // itself after a draw was left out (Renderer::draw, shaders compiled
    // in the background).
    uint64_t drawn_frame = UINT64_MAX - 1;
    bool redrawn = false;
    // A depth buffer whose stencil's top bit holds the upscaler's marks
    // (Renderer::UpscaleMotion::kMark).
    bool marked = false;
};

struct Texture {
    std::array<uint32_t, 7> words{}; // the resource, key
    Image image;
    VkImageView view = VK_NULL_HANDLE; // with the resource's component selects
    uint32_t memory[2][2] = {}; // guest ranges [begin, end): base levels, mip levels
    // Where its levels are, as render targets holding them are found (the
    // swizzle bits of macro-tiled ones cleared); from the resource words,
    // whose surface layout costs too much to work out at every draw.
    std::array<uint32_t, 14> level_address{};
    uint64_t loaded = 0;     // event stamp the contents correspond to
    uint64_t hash = 0;       // of the guest data last loaded
    bool dirty = true;       // the CPU wrote its memory since it was loaded
    const Target* source = nullptr; // render target the contents came from
    // The render target sampled itself in place of `image`, which keeps
    // what it held (set at every use, Renderer::view_target).
    const Target* viewed = nullptr;
    VkImageView target_view = VK_NULL_HANDLE;
    Scale scale;            // image size over the resource's size (copied from upscaled targets)
    // A replacement (gpu/replacements.h) matched the contents: its index,
    // the generation of replacement contents loaded, whether the image is
    // RGBA8 for them.
    int replacement = -1;
    uint64_t replacement_generation = 0;
    bool rgba = false;
    // Whether its picture has a dark border all round (Renderer::dark_border),
    // for the contents of hash `border_of` (0: not worked out).
    uint64_t border_of = 0;
    bool dark_border = false;
    // The last flat draw that sampled it from memory: its frame, its place in
    // the frame's record and its target (Renderer::note_remade).
    uint64_t read_frame = 0;
    uint32_t read_draw = 0;
    Target* read_into = nullptr;
    uint64_t used_frame = 0, used_value = 0; // last bound: the title frame, the submission recording it
    // TTT2_GPU_AB with BC textures decoded: the contents decoded as well, for
    // the frames rendered with them (`image` keeps the device's BC format).
    Image decoded;
    VkImageView decoded_view = VK_NULL_HANDLE;
};

// With shaders compiled in the background, `job` is what is still making
// the module (or the pipeline): the gpu thread drops it once it has seen
// the job done, and only then reads the handle. No job and no handle:
// it failed.
struct ShaderModule {
    VkShaderModule module = VK_NULL_HANDLE;
    latte::TranslatedShader info;
    bool cached = false; // its SPIR-V came from the disk cache
    uint64_t glsl_hash = 0; // of its GLSL: the name of its SPIR-V in the disk cache
    mutable JobPool::Ref job;
    bool rays = false;       // a pixel shader with ray traced shadows (latte/shadow_lookup.h)
    bool light = false;      // and one with the traced light in the title's place (latte/traced_light.h)
    latte::LitBy lit_by = latte::LitBy::kNothing;
    bool reads_light = false; // (its text does: some only lost the old light)
    uint64_t record_key = 0; // its key in the shaders' record (draw.cpp): the shader's it was made for (a title's; 0: another form)
    mutable int8_t fighters = -1; // a vertex shader: whether fighters are drawn with it (-1: its text was not asked yet)

    // Its text says it, and reading that takes some 40 us: once, not at every draw.
    bool of_fighters() const {
        if (fighters < 0) fighters = latte::vertex_light(info.glsl).skinned;
        return fighters != 0;
    }
};

struct Pipeline {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    const ShaderModule* vs = nullptr;
    const ShaderModule* ps = nullptr;
    mutable JobPool::Ref job;
    uint32_t state[22] = {};    // what else it bakes in, as the shaders' record keeps it (draw.cpp)
    mutable uint32_t noted = 0; // for which stage it was noted last (Renderer::note_use)
    mutable bool unseen = false; // begun by a draw nobody saw (draw_unseen): no picture was shown without it yet
};

class Renderer final : public Backend {
public:
    Renderer();
    ~Renderer() override;
    const char* name() const override { return "Vulkan"; }
    void draw(const Registers& regs, const Draw& draw) override;
    void draw_unseen(const Registers& regs, const Draw& draw, bool fight) override;
    void select_try(uint32_t token) override { select_try_ = true, select_token_ = token; }
    void clear_color(const Registers& regs, const gx2::ColorBuffer& buffer, const float rgba[4]) override;
    void clear_depth_stencil(const Registers& regs, const gx2::DepthBuffer& buffer, uint32_t flags, float depth,
                             uint32_t stencil) override;
    void copy_surface(const gx2::Surface& src, uint32_t src_level, uint32_t src_slice, const gx2::Surface& dst,
                      uint32_t dst_level, uint32_t dst_slice) override;
    void resolve_color(const gx2::ColorBuffer& src, const gx2::Surface& dst, uint32_t dst_level,
                       uint32_t dst_slice) override;
    void expand_depth(const gx2::DepthBuffer&) override {}
    void convert_depth(const gx2::DepthBuffer& src, const gx2::Surface& dst, uint32_t dst_level,
                       uint32_t dst_slice) override;
    void copy_to_scan_buffer(const gx2::ColorBuffer& buffer, uint32_t scan_target) override;
    void swap() override;
    void invalidate(uint32_t address, uint32_t size, uint32_t coherency_flags) override;
    void cpu_wrote(uint32_t address, uint32_t size) override;
    void sync() override;
    uint64_t flush() override;
    void wait_for(uint64_t value) override;
    uint32_t frames_per_frame() const override { return frames_per_frame_; }
    bool want_replays() override;
    bool draws_extra_frames() override { return !generates_frames(); }
    bool logs_frames() override;
    bool want_view_replay() override;
    void begin_replay(uint32_t n) override;
    void end_replay() override;
    void frame_shown() override;
    void apply_settings() override; // (live_settings.cpp)
    bool bench_next() override;
    void retired(uint64_t value) override;

private:
    // ----------------------------------------------------- commands (renderer.cpp)
    VkCommandBuffer cmd();
    // Ends the command buffer being recorded and submits it; returns the
    // timeline value that signals its completion. With `wait`, waits for
    // every submission so far.
    uint64_t submit(bool wait);
    void wait_value(uint64_t value);
    void barrier();
    uint8_t* upload(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize& offset);
    // `shared`: used by the presentation queue too (concurrent sharing).
    Image create_image(VkFormat format, VkImageAspectFlags aspect, uint32_t width, uint32_t height, uint32_t layers,
                       uint32_t levels, VkImageUsageFlags usage, VkImageViewType view_type, bool shared = false);
    // Without the renderer's own commands, for another thread's: `ready` turns it to the general layout.
    Image make_image(VkFormat format, VkImageAspectFlags aspect, uint32_t width, uint32_t height, uint32_t layers, uint32_t levels,
                     VkImageUsageFlags usage, VkImageViewType view_type, bool shared, VkImageMemoryBarrier2& ready);
    void destroy_image(Image& image);
    void end_rendering();
    uint64_t stamp() { return ++events_; }

    // Descriptors of a draw or dispatch: pushed (VK_KHR_push_descriptor), or
    // without it written into a set of their own from pools (`pools`: the
    // command buffer being recorded's, reset once the GPU finished it).
    struct DescriptorPools {
        std::vector<VkDescriptorPool> pools;
        size_t current = 0; // the pool sets come from (those before it are full)
    };
    // (sets: a set although the device pushes, for TTT2_GPU_AB's "sets" frames.)
    void bind_descriptors(VkCommandBuffer c, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t count,
                          const VkWriteDescriptorSet* writes, DescriptorPools* pools = nullptr, bool sets = false);
    void reset_descriptor_pools(DescriptorPools& pools);
    // Set layouts are made for pushing when the device can; without that
    // the set layout of each pipeline layout is noted, for its sets.
    VkDescriptorSetLayoutCreateFlags set_layout_flags() const {
        return ctx_.push_descriptors ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0;
    }
    void note_set_layout(VkPipelineLayout layout, VkDescriptorSetLayout set, bool sets = false);
    // TTT2_GPU_AB (bench.cpp): draws of the frame rendered again with
    // descriptor sets though the device pushes them (pipelines of their own),
    // or with the BC textures our shader decoded.
    bool draw_sets_ = false, draw_decoded_ = false, draw_fresh_ = false;
    std::mutex set_layouts_mutex_;
    std::unordered_map<VkPipelineLayout, VkDescriptorSetLayout> set_layouts_;
    DescriptorPools present_descriptors_; // the presentation thread's (present_cmd_)

    // ------------- a menu's background behind the 3D scene (backdrop.cpp)
    struct Backdrop {
        static constexpr uint32_t kPictures = 4; // a title frame's, extra ones included (shown_per_frame)
        enum Step { kNotYet, kBefore, kPicture, kPieces, kOver }; // of the background's draws
        Target pictures[kPictures]; // the backdrops: a title frame's own, and each of its extra ones'
        uint32_t picture = 0;       // the one being drawn
        Step step = kNotYet;
        static constexpr uint32_t kMostBefore = 32; // draws before the background, else there is none
        uint32_t before = 0;
        bool wanted = false; // (gpu::models_before_background, for the title's frame)
        bool scene = false;  // this picture has such a scene
        bool filled = false; // ... which began with a backdrop
        uint32_t texture = 0; // the particles'
        // How the scene's values are shown (the last pass of its post
        // processing): times `factor`, plus a colour. The last frame's.
        float factor = 2, added[3] = {};
        uint64_t used_frame = 0;
        // How this picture's scene was filled (backdrop_keep looks for it).
        const Target* from = nullptr;
        const Target* into = nullptr;
        struct {
            float back[4];             // what is taken away, one over the factor
            float size[2], jitter[2];  // the scene's part in use and where the upscaler moved it, in its pixels
        } fill{};
        VkFormat formats[2] = {}; // the scene's and the TV image's: the pipelines are for them
        VkPipeline pipelines[2] = {}; // fill the scene; keep the background as drawn
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
    } backdrop_;
    void backdrop_begin(uint32_t picture);
    VkPipeline backdrop_pipeline(uint32_t which, VkFormat format);
    void backdrop_pass(uint32_t which, const Target& into, VkExtent2D size, const float rect[4]);
    void backdrop_keep(Target& tv);
    void backdrop_scene(Target& scene, uint32_t width);
    void backdrop_shown(const Registers& regs, const latte::abi::DrawConstants& dc);
    const Target* backdrop_draw(const Registers& regs, const Target& tv);
    void backdrop_show(const Target& own, Target& tv);

    // ------------------------------------------------- targets (targets.cpp)
    Target* color_target(uint32_t base_reg, uint32_t size_reg, uint32_t info_reg);
    Target* color_target(const gx2::ColorBuffer& buffer);
    Target* depth_target(uint32_t base_reg, uint32_t size_reg, uint32_t info_reg);
    Target* depth_target(const gx2::DepthBuffer& buffer);
    Target* find_target(uint32_t address, uint32_t format, bool depth);
    // Copies the top-left width x height (in the title's pixels) of a target
    // into `dst` (an image `dst_scale` times the title's size); filtered
    // when the scales differ.
    void copy_target_region(const Target& src, const Image& dst, Scale dst_scale, uint32_t dst_layer,
                            uint32_t width, uint32_t height);
    // The screen's size (1280x720) or one of its halvings (targets.cpp).
    bool screen_sized(uint32_t width, uint32_t height) const;
    // The scale of a target's image: 1 but for screen-sized ones, which are
    // screen_scale_, or output_screen_scale_ for output targets.
    Scale target_scale(uint32_t address, bool depth, uint32_t width, uint32_t height) const;
    uint32_t image_rows(uint32_t height, Scale scale) const;
    static uint32_t seen_rows(uint32_t height);
    void set_write_back(Target& t) const;
    // With the TV image larger than the rest (split_): the targets at the
    // output scale, by address (colour or depth): the TV image's, the depth
    // buffer of its 2D layer, targets copied from them. promote_to_output
    // adds one and makes its images again at the output scale.
    bool output_target(uint32_t address, bool depth) const {
        for (const auto& [a, d] : output_targets_) {
            if (a == address && d == depth) return true;
        }
        return false;
    }
    void promote_to_output(const Target& t, const char* why);
    std::vector<std::pair<uint32_t, bool>> output_targets_;
    // Targets not at the scale target_scale() gives them, made again at it
    // (all, or those at `address`), and what was copied from them found again.
    void rescale_targets(bool all, uint32_t address = 0, bool depth = false);
    uint32_t scene_depth_address_ = 0; // the 3D scene's depth buffer (upscale.cpp): never the TV image's
    uint64_t mixed_texture_draws_ = 0; // draws sampling textures of two scales (statistics)
    bool upscale_trace_ = false;       // TTT2_UPSCALE_TRACE=1: what the upscaler does, logged
    // A clear is kept with its target until something uses the image: a
    // pass into it begins with the clear (free on a tile-based GPU, which
    // else fills its tiles from an image just cleared); before anything
    // else the image is cleared.
    void do_clear(const Target& t);
    // A target the next commands change: the TV or GamePad image still in
    // it is kept first.
    void change_target(const Target& t) {
        if (scan_source_[0].target == &t || scan_source_[1].target == &t) release_scan(t);
    }
    // Write-back: on the console the GPU renders into guest memory, and the
    // title reads some targets with the CPU (the exposure of some stages:
    // the scene's average colour, rendered to one element of a 64x64
    // target and read two frames later). Small targets at the title's size
    // are copied to staging memory at the end of each submission that
    // wrote them and tiled into guest memory once it finished (retired);
    // larger ones too while the title says it reads them
    // (gpu::cpu_read_targets: the paint mode's 256 x 256 tiles).
    static constexpr uint64_t kWriteBackBytes = 64u << 10;
    void queue_write_back(Target* t);
    void copy_write_backs();
    struct WriteBack {
        uint64_t value;     // submission that copies it to staging
        uint32_t staging;   // index in write_back_staging_
        uint32_t address, base_reg, tile_mode, bpp, pitch, height;
    };
    std::vector<Target*> write_back_targets_; // written since the last submission
    std::mutex write_back_mutex_;             // the members below: the retirement thread uses them too
    std::deque<WriteBack> write_backs_;
    std::vector<Buffer> write_back_staging_;
    std::vector<uint32_t> write_back_free_;

    // ----------------------------------------------- textures (textures.cpp)
    Texture* texture(const uint32_t words[7]);
    void create_texture_image(Texture& t, Scale scale);
    void load_texture(Texture& t);
    void mark_textures_dirty(uint32_t address, uint64_t end);
    bool load_texture_from_targets(Texture& t);
    // Shows a render target as the texture itself, without a copy of it:
    // when the texture is its one level, at its size and in its format, and
    // the draw does not render into it.
    bool view_target(Texture& t, Target& src, uint32_t width, uint32_t height, const uint32_t sel[4]);
    std::array<const Target*, 9> attached_{}; // what the draw being recorded renders into
    void copy_depth_to_texture(const Target& src, Texture& t, uint32_t width, uint32_t height);
    VkSampler sampler(const uint32_t words[3], const float border[4], bool compare);
    // BC1-5 without the device's support (ctx_.bc_textures false): textures
    // in an uncompressed format, their blocks decoded on upload by a compute
    // shader (decode_blocks: `rows` rows of `blocks_x` blocks at device
    // address `src`, texels at `dst` in rows of blocks_x * 4).
    bool decode_bc_ = false;
    bool ab_bc_ = false; // TTT2_GPU_AB: both, the decoded ones for its "bc" frames
    void decode_blocks(VkDeviceAddress src, VkDeviceAddress dst, uint32_t blocks_x, uint32_t rows, VkFormat bc);
    VkPipelineLayout bc_layout_ = VK_NULL_HANDLE;
    VkPipeline bc_pipeline_ = VK_NULL_HANDLE;
    // Stream-out without vertexPipelineStoresAndAtomics (Context::vertex_stores
    // false; stream_out.cpp): a draw's stream-out written by `cs`, its vertex
    // shader translated as a compute shader, with the draw's descriptors
    // (those of the vertex stage are taken), for `count` vertices (by the
    // 32-bit indices at device address `indices`, if not 0) and `instances`.
    void stream_out_dispatch(const ShaderModule* cs, uint32_t write_count, const VkWriteDescriptorSet* writes,
                             VkDeviceAddress indices, uint32_t count, uint32_t instances);
    // TTT2_GPU_AB's "so" frames: what a stream-out draw is to write (buffers
    // `mask`, `vertices` of `strides` bytes) filled with ones first, so that
    // what it leaves out shows (NaN for a float).
    void poison_stream_out(const latte::abi::DrawConstants& dc, uint8_t mask, const uint16_t* strides, uint32_t vertices);
    // TTT2_GPU_AB's "so-check" frames (TTT2_SHADOWS=0, vertex shaders
    // that store): each stream-out draw's output made by compute as well,
    // into the upload ring, and what the draw's vertex shader wrote copied
    // next to it; compared word by word once the frame is done
    // (stream_out_check_report). (Against the frame's own output it would
    // not do: a replay reads the title's data as it is by then, and the
    // title has moved on: fighters 0.2 units further.)
    struct SoCheck {
        uint32_t guest = 0, bytes = 0, stride = 0, draw = 0;
        VkDeviceSize computed = 0, left = 0; // in the upload ring
        uint64_t turns = 0;                  // the ring's turns when they were taken
        bool copied = false;
    };
    std::vector<SoCheck> so_checks_;
    void stream_out_check(const ShaderModule* cs, const latte::abi::DrawConstants& dc, uint8_t mask, const uint16_t* strides,
                          uint32_t vertices, uint32_t write_count, const VkWriteDescriptorSet* writes,
                          VkDeviceAddress indices, uint32_t count, uint32_t instances);
    void stream_out_check_copy();
    void stream_out_check_report();
    std::unordered_map<uint64_t, VkPipelineLayout> so_layouts_;
    std::unordered_map<const ShaderModule*, VkPipeline> so_pipelines_[2]; // [with descriptor sets]
    VkPipelineLayout fill_layout_ = VK_NULL_HANDLE;
    VkPipeline fill_pipeline_ = VK_NULL_HANDLE;
    Buffer depth_staging_; // video memory for depth -> texture copies
    // A 1x1 2D image of zeros, for texture slots with nothing bound.
    const Image& null_texture();
    Image null_texture_;
    // Targets and textures the title stopped using. Each match loads its
    // fighters, stage and effects at other addresses, and each new address
    // made new images that stayed: video memory and the scans of every
    // target (find_target, cpu_wrote; thousands a frame) grew all session.
    // Every 60 title frames (swap), textures not bound for kUnusedFrames
    // and targets not used for as long whose memory holds newer data are
    // freed once the GPU finished with them; a texture bound again is made
    // again. TTT2_EVICT=0 keeps everything.
    static constexpr uint64_t kUnusedFrames = 1800; // 30 s
    template <typename T>
    void note_used(T& x) {
        x.used_frame = frame_number_;
        x.used_value = submitted_ + 1; // (the command buffer being recorded)
    }
    void evict_unused();
    void drop_target(Target* t);
    bool evict_ = true;
    uint64_t evicted_targets_ = 0, evicted_textures_ = 0; // (statistics)

    // ---------------------------------------------------- draws (draw.cpp)
    const ShaderModule* shader(latte::Stage stage, uint32_t address, uint32_t size, uint32_t fetch_address,
                               uint32_t fetch_size, const latte::ShaderEnvironment& env, bool rays = false,
                               const latte::LightDraw* light = nullptr);
    const latte::Program* program(uint32_t address, uint32_t size, uint64_t& hash);
    // A draw of a polygon the title registered as still (gpu/still_draws.h): its pass's last-frame slot reads this frame's.
    bool keep_still(const Registers& regs, const Draw& d, latte::abi::DrawConstants& dc, uint32_t* vb_address);
    bool left_out(const Registers& regs);
    VkPipelineLayout pipeline_layout(uint32_t vs_textures, uint32_t ps_textures, bool vs_registers, bool ps_registers,
                                     uint32_t vs_blocks, uint32_t ps_blocks);
    // Bytes at a device address in a buffer a draw can bind them from
    // (guest memory, a frame record's copies, the upload ring, the video
    // memory ring of stream-out draws' constants), with what the CPU sees
    // of them.
    struct DeviceBytes {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        const uint8_t* host = nullptr;
    };
    bool locate_bytes(VkDeviceAddress address, VkDeviceSize size, DeviceBytes& out) const;
    const Pipeline* pipeline(const Registers& regs, const ShaderModule* vs, const ShaderModule* ps,
                             const VkFormat* colors, uint32_t color_count, VkFormat depth, uint32_t topology_class, bool faded = false);
    const ShaderModule* no_pixels();
    latte::abi::Buffer buffer_descriptor(uint32_t address, uint32_t size, uint32_t stride) const;
    uint8_t fighter_look(const Registers& regs, const ShaderModule* vs, uint32_t draw_index, uint32_t& look);
    // This frame's draws with a look by their first two vertex buffers (high, low word): the look.
    std::unordered_map<uint64_t, uint32_t> look_vertices_;

    // -------------------------------------- video-memory copies (shadows.cpp)
    // Guest memory is system memory, which a discrete GPU reads over the bus
    // (uncached on some), 4 bytes at a time. What it reads most is kept in
    // video memory too: stream-out output (skinned fighters), written there
    // and copied back to guest memory, and the constants of the stream-out
    // draws that write it (bone palettes), copied at the draw.
public: // (shadows.cpp's helpers use it)
    struct StreamShadow {
        uint32_t begin = 0, end = 0; // guest range: the lowest buffer base seen .. the buffer's end
        Buffer buffer;               // video memory, end - begin bytes
        uint64_t used_frame = 0;     // last frame a draw wrote or read it
        // Ranges stream-out wrote here (disjoint, by start): with the frame
        // and the time of the command buffer that wrote them.
        struct Span {
            uint32_t end;
            uint64_t frame;
            double time;
        };
        std::map<uint32_t, Span> written;
    };

private:
    // A draw's stream-out writes: into video memory (noted and copied back
    // once recorded), and into guest memory, which forget what video memory
    // holds there.
    struct StreamWrites {
        struct Write {
            StreamShadow* shadow;
            uint32_t index, begin, end;   // buffer, guest range
            latte::abi::Buffer guest;     // the descriptor writing guest memory instead
        };
        Write video[4];
        uint32_t video_count = 0;
        uint32_t guest[4][2];
        uint32_t guest_count = 0;
    };
    // Guest ranges a draw reads or writes in place, for the copies back
    // before it that have yet to finish.
    struct GuestRanges {
        uint32_t range[96][2]; // (vertex buffers, both stages' blocks and buffers: 80 at most)
        uint32_t count = 0;
        bool overflow = false; // (then taken to touch everything)
        void add(uint32_t begin, uint64_t end) {
            if (end <= begin) return;
            if (count == 96) {
                overflow = true;
                return;
            }
            range[count][0] = begin;
            range[count++][1] = static_cast<uint32_t>(std::min<uint64_t>(end, UINT32_MAX));
        }
    };
    void init_shadows();
    void stream_out_target(uint32_t index, uint32_t base, uint32_t offset, uint32_t size, uint32_t stride,
                           bool complete, uint32_t vertices, latte::abi::Buffer& so, StreamWrites& writes);
    void note_stream_writes(const StreamWrites& writes);
    void redirect_vertex_buffers(const ShaderModule* vs, latte::abi::DrawConstants& dc, const uint32_t* vb_address,
                                 uint32_t first, uint32_t last, bool stream_out_draw, GuestRanges& reads);
    // The guest bytes [lo, hi) the fetches from vertex buffer `b` at `address` can read for the vertex indices
    // first..last; false: any of it (then all).
    static bool vertex_bytes(const latte::abi::Buffer& b, uint32_t address, uint32_t extent, uint32_t base_vertex,
                             uint32_t first, uint32_t last, uint64_t& lo, uint64_t& hi);
    // Before a draw where the GPU does not see the processor's caches (guest_caches.cpp).
    void keep_in_step(const ShaderModule* vs, const ShaderModule* ps, const latte::abi::DrawConstants& dc,
                      const uint32_t* vb_address, uint32_t first, uint32_t last, uint32_t written_buffers,
                      const uint16_t* written_strides);
    void video_constants(const Registers& regs, const ShaderModule* vs, latte::abi::DrawConstants& dc);
    int copies_back_pending(const GuestRanges& ranges, const StreamWrites& writes) const;
    void forget_written(uint32_t address, uint64_t end);
    void copy_back();
    void update_shadows();
    void check_shadows();
    void print_shadow_statistics(uint64_t frames);
    bool touches_shadow(uint32_t begin, uint64_t end) const;
    bool shadows_on_ = false;        // stream-out output in video memory
    bool video_constants_on_ = false; // and the constants of the draws writing it
    int shadow_check_ = 0;           // TTT2_SHADOW_CHECK: 1 copies against guest memory, 2 both paths drawn
    std::vector<std::unique_ptr<StreamShadow>> shadows_;
    struct StreamBuffer {
        uint32_t begin, end;       // the lowest base seen, the end
        uint64_t first, last;      // frames it was seen in: the first of a run without long gaps, the last
        uint64_t retry;            // no copy before this frame (there was no video memory for it)
    };
    std::vector<StreamBuffer> stream_buffers_; // stream-out buffers of 1 MiB or more seen (shadow candidates)
    struct StreamOutRange {
        uint32_t begin, end;
        uint64_t value; // the submission writing it
    };
    std::vector<StreamOutRange> stream_out_in_place_; // stream-out written in guest memory, not yet finished
    struct CopyBack {
        StreamShadow* shadow;
        uint32_t begin, end;
    };
    std::vector<CopyBack> copy_backs_; // written since the last barrier, copied back at the next
    std::vector<CopyBack> unsynced_;   // copied back since the last barrier (still running)
    double recording_time_ = 0;        // when the command buffer being recorded began
    UploadRing video_ring_;            // video memory the CPU writes (constants)
    uint64_t video_chunk_value_[UploadRing::kChunks] = {};
    uint32_t video_chunks_touched_ = 0;
    uint32_t draw_video_chunks_ = 0;   // the draw being built's copies
    Buffer check_staging_;
    struct ShadowStats {
        uint64_t written = 0, copied = 0, hits = 0, old = 0, partial = 0, unpredictable = 0;
        uint64_t constants = 0, blocks = 0, in_place = 0, vertex_bytes = 0, flushes = 0;
        uint64_t checked = 0, checked_bytes = 0, differ = 0;
    } shadow_stats_;
    uint64_t check_logged_ = 0;

    // ----------------------------------------- ray traced shadows (ray_shadows.cpp)
    // In place of the title's own, with TTT2_RT_SHADOWS=1 or 2 and a device that
    // has them; and what moves, for the traced light while that is on. Else rays_
    // is null and nothing of it runs.
    struct RayShadows;
    RayShadows* rays_ = nullptr;
    void ray_start();
    void ray_stop();
    bool ray_map(const Target* depth) const;
    void ray_cleared(const Target* depth);
    // draw.cpp: a draw into the title's shadow map (`plain`: its indices as they are, no quads or loops).
    void ray_caster(const Registers& regs, const Draw& d, const ShaderModule* vs, const ShaderModule* ps,
                    const latte::abi::DrawConstants& dc, const uint32_t* vb_address, const Target* depth, bool plain,
                    VkPrimitiveTopology topology, bool restart, uint32_t draw_index);
    void ray_open(); // (before the first of them)
    bool ray_opened() const;
    void ray_other_draw(bool stream_out); // (one that is not the map's, among them)
    // draw.cpp: the draw of the map into the picture the scene reads.
    bool ray_converts(const Registers& regs, const Draw& d, const Target* color, uint32_t color_count, const Target* depth) const;
    bool ray_convert(const Target* picture);
    bool ray_leave_out();
    // draw.cpp: a texture that is the picture though it was left out, and the picture made after all.
    bool ray_missing(const Texture& t) const;
    void ray_fill();
    VkPipeline ray_compute(const char* glsl, VkPipelineLayout layout);
    // Images made and textures loaded, counted: work a command buffer holds besides its draws.
    uint64_t side_work_ = 0;
    void ray_make_alpha();
    void ray_copy_alpha();
    void ray_note(const Registers& regs, const Draw& d, const ShaderModule* vs, const ShaderModule* ps,
                  const latte::abi::DrawConstants& dc, const uint32_t* vb_address, const Target* depth, bool plain,
                  VkPrimitiveTopology topology, bool restart, uint32_t draw_index);
    bool ray_build(const Target* picture);
    void ray_make_picture();
    void ray_give_up(const char* why);  // for good: rays_ is null then
    void ray_forget(const Target* t);   // a target that goes
    void ray_free();
    void report_ray_failure(const char* why);
    // draw.cpp: a draw that reads it, and what its shader with rays needs.
    bool ray_wanted(const Registers& regs) const;
    void ray_give(const ShaderModule* vs, latte::abi::DrawConstants& dc);
    bool ray_skinned(const ShaderModule* vs, const latte::abi::DrawConstants& dc) const;
    bool ray_share() const;
    latte::RayLook ray_look() const;
    void ray_kept(); // (one whose shader is not of the known form: the map)
    void ray_statistics();
    bool ray_on() const;
    void ray_structure(VkDeviceAddress& structure, VkDeviceAddress& casters);
    // What the structures and their tables name (the fighters' vertices, a
    // stage's tiles, pictures) is the title's or the stage's, and goes when a
    // fight is over. So all of it counts for the pass it was built in, and no longer:
    void ray_pass();                  // the next pass: nothing is built for it yet
    void ray_used();                  // (what is recorded now reads them)
    uint64_t ray_last_use() const;    // the last submission that builds or reads them (a stage's tiles are among them)
    void ray_let_go(const Buffer& b); // that buffer goes: an extra frame of the last one is not to look for it
    void picture_gone(VkImageView view); // (a texture's or target's)
    void ray_picture_gone(VkImageView view);
    struct LightPlace;
    struct MovingThing {
        VkDeviceAddress vertices = 0, indices = 0, buffer = 0; // vertex 0's place; three words a triangle; the vertices' buffer
        uint64_t buffer_size = 0;
        uint32_t stride = 0, triangles = 0, first = 0, last = 0;
        uint32_t index_address = 0, index_count = 0, base_vertex = 0; // the title's draw
        uint8_t cull = 0; // 1 front, 2 back
        bool counter_clockwise = true, tested = false, strands = false;
        bool loose = false; // a broken piece of the stage
        bool snow = false;  // a block of the deep snow: lit as ground is
        bool ground = false; // of a tile of the stage's field: `picture` and `corners` are known
        uint32_t ground_part = 0;
        const LightPlace* place = nullptr; // (whose tile it is: the title may show another of the stage's by now)
        bool thin = false;   // light comes through it
        float world[16] = {};
        // One of the stage's people: with its picture, and where its coordinates in it are.
        bool person = false;
        VkImageView picture = VK_NULL_HANDLE;
        VkDeviceAddress corners = 0;
        uint32_t corner_stride = 0;
    };
    void ray_things(std::vector<MovingThing>& out) const;
    // A tile of ground that repeats (RoomLight::Field), where it is now: its
    // structure and its parts, from `first` on (light_ground_part).
    struct GroundTile {
        const LightPlace* place = nullptr;
        VkDeviceAddress structure = 0;
        uint32_t first = 0, parts = 0;
        float world[16] = {};
    };
    void light_ground(std::vector<GroundTile>& out) const;
    const latte::RayCaster& light_ground_part(const LightPlace& place, uint32_t part, MovingThing& thing) const;
    bool light_ground_note(const Draw& d, const float* world, bool faded, const std::function<const float*()>& start);
    bool light_painted(const Draw& d) const;
    void light_flare(const Registers& regs, const Draw& d, const latte::abi::DrawConstants& dc);
    void light_pulse(const Registers& regs, const Draw& d, const latte::abi::DrawConstants& dc);
    void ray_loose(const Draw& d, const latte::abi::DrawConstants& dc, const uint32_t* vb_address, const float* world);
    void ray_hair(const Draw& d);
    // The stage's people, whom the title's shadow map does not know (traced light).
    void ray_written(uint32_t address, uint32_t stride, uint32_t vertices); // vertices the GPU writes
    void ray_person(const Registers& regs, const Draw& d, const ShaderModule* vs, const latte::abi::DrawConstants& dc, const uint32_t* vb_address,
                    bool plain, VkPrimitiveTopology topology, bool restart);
    void ray_people();
    void ray_drawn(const Draw& d, bool blended);
    bool ray_see_through(const Draw& d) const;

    // --------------------------------------------- traced light (ray_light.cpp)
    // In place of all the title's, with ray_light_level() 1 or 2, a device that can
    // and the stage's room; else light_ is null, or light_on() false.
    struct RayLight;
    RayLight* light_ = nullptr;
    void light_start();
    // What the player chose (0 off, 1 low, 2 high), at every boundary between two frames (apply_settings): where it is
    // another than before it changes, else at most what is left of it from an earlier change is done.
    void light_settings(int want);
    bool light_leaving_ = false; // turned off, and not all of it gone yet
    struct LightMaking; // a stage's room made from its files while the title loads it
    LightMaking* light_making_ = nullptr;
    void light_make();
    void light_make_one(const stage::Hand& hand); // (the making's thread)
    void light_want(const stage::Hand& hand);
    bool light_settled() const;
    void light_scene();
    void light_watch(const ShaderModule* vs, const latte::abi::DrawConstants& dc);
    void light_made(); // (at a pass's start: what is ready is taken into use)
    // The fighters' intros (gpu/studio.h): while one is on their studio is in light_, and the stage's room stands aside.
    void light_studio_make(); // (the making's thread)
    void light_studio_tables();
    void light_studio();      // (at a pass's start: whether one is on)
    void light_wall(const Registers& regs, const uint32_t* indices, const ShaderModule* ps, const latte::abi::DrawConstants& dc, const uint32_t* vb_address, const Target* color, const Target* depth);
    void light_hand_on(RayLight* from, RayLight* to);
    RayLight* light_load(const RoomLight& room, std::string& why, RayLight* with_passes = nullptr); // any thread; that one is filled, or freed
    void light_passes(RayLight& light, uint32_t pictures, bool bursts, bool beams);
    void light_free(RayLight* light); // (once every submission that read any of it is done: it waits for those)
    void light_free(LightPlace* place);
    LightPlace* light_fill(const RayLight& light, const RoomLight& room, const LightPlace* other, bool refuse);
    bool light_ground_build(LightPlace& place, const std::function<void(const std::function<void(VkCommandBuffer)>&)>& run);
    bool light_frames(RayLight& light);
    void light_set(LightPlace& place);
    void light_place(latte::TracedFrame& t, const LightPlace& place, bool bursts_in_air) const;
    void light_eye(latte::TracedFrame& t, const LightPlace& place) const;
    void light_thrown_note(const ShaderModule* vs, const latte::abi::DrawConstants& dc);
    void light_thrown(latte::TracedFrame& t) const;
    bool light_own_look(const Draw& d) const;
    VkPipeline light_draw_pipeline(VkPipelineLayout layout, const std::string& vertex, const std::string& fragment, bool lay_on = false, VkFormat format = VK_FORMAT_R32_UINT);
    void light_moving(const latte::TracedFrame& t);
    void light_beams(const Target* color);
    const Target* light_scene_owes() const;
    bool light_things(latte::TracedFrame& t, const Buffer& tables);
    void light_clock(const ShaderModule* vs, const latte::abi::DrawConstants& dc);
    void light_fighter(const ShaderModule* vs, const ShaderModule* ps, const Registers& regs, const Draw& d, const latte::abi::DrawConstants& dc, VkImageView picture);
    void light_stamp(uint32_t part, bool end);
    void light_begin_draw(const latte::TracedFrame& t, VkPipeline pipeline);
    void light_stop();
    bool light_on() const;
    void light_failed(); // (this pass has the title's light)
    void light_pass(bool over = false); // the next pass: a frame's, an extra frame's (over: one of the title's ended)
    // draw.cpp: whether a draw's pixel shader gets it; what the shader reads.
    // `unseen`: the draw is not made (draw_unseen).
    bool light_wanted(const Registers& regs, const Draw& d, const ShaderModule* vs, const Target* color, const Target* depth, latte::LightDraw& draw, bool& skip, bool unseen = false);
    // The same in the light the draw is going to have: an intro's, or the coming fight's (`broken`: in the stage's second place).
    bool light_wanted_then(const Registers& regs, const Draw& d, const ShaderModule* vs, const Target* color, const Target* depth, bool fight, bool broken, latte::LightDraw& draw, bool& skip);
    bool light_in_studio() const; // a fighter's intro is on
    void light_note(const Registers& regs, const Draw& d, const ShaderModule* vs, const latte::abi::DrawConstants& dc, const uint32_t* vb_address,
                    const Target* color, const Target* depth);
    bool light_give(const Registers& regs, const Draw& d, const ShaderModule* vs, const ShaderModule* ps, latte::abi::DrawConstants& dc,
                    const Target* color, const Target* depth, Scale scale, const float jitter[2]);
    bool light_size(uint32_t width, uint32_t height);
    void light_room(const latte::TracedFrame& t);
    void light_left_out();
    // Where the stage stands, as last seen; a place in the world -> one in it.
    void light_stage(float out[16]) const;
    size_t light_shows() const;
    bool light_from_stage(const float world[16], float out[16]) const;
    void light_ride_known() const;
    void light_ride(float out[3]) const;
    void light_statistics();
    // With TTT2_CHECK_ADDRESSES (memory_watch.h), before each submission: every
    // address in the tables its commands read is one that lives.
    void check_addresses();
    void ray_check();
    void light_check();
    void check_found(const std::string& what);
    void check_bytes(const char* what, VkDeviceAddress address, VkDeviceSize bytes);
    void check_structure(const char* what, VkDeviceAddress address);
    // A view as wide as its picture, at a size where that is no whole number of
    // pixels: the last column's middle would be outside, and stay black.
    static float light_width(float x, float width, float picture) {
        const float left = picture - (x + width);
        return x > -1 && x < 1 && left > 0 && left < 1 ? width + left : width;
    }

    // ---------------------------------------- interpolation (interpolate.cpp)
public: // record types, shared with interpolate.cpp's helpers
    struct ConstantSource {
        uint8_t stage; // 0 vertex, 1 pixel
        uint8_t kind;  // 0 uniform block, 1 buffer resource
        uint8_t index;
        uint32_t address, size, stride;
    };
    struct ConstantSources {
        ConstantSource slots[64];
        uint32_t count = 0;
        void add(const ConstantSource& s) {
            if (count < 64 && s.size != 0) slots[count++] = s;
        }
        const ConstantSource* begin() const { return slots; }
        const ConstantSource* end() const { return slots + count; }
    };
    struct SlotRecord {
        uint8_t stage, kind, index;
        uint32_t offset, size, stride;
        bool big_endian;
        uint64_t hash; // of the contents
    };
    struct DrawRecord {
        uint64_t key;
        uint32_t first_slot, slot_count;
        uint64_t hash; // of all its constants
        bool blend;    // a depth-tested (3D) draw: its constants blend in replays
        bool has_range = false; // its vertex indices' range is known (shadows.cpp), for replays:
        uint32_t first_index = 0, last_index = 0;
        uint32_t look = 0;      // a fighter's look (draw.cpp's fighter_look), for replays
        uint8_t look_kind = 0;
        bool skipped = false;   // left out while its shaders compiled: replays leave it out too (and note_remade's)
        bool whole_screen = false; // a draw of the 2D layer over the whole screen (Renderer::whole_screen)
        bool spill = false;        // an effect past the screen's edges over a wide picture (screen_cover::spills)
        uint8_t extend = 0;        // ... drawn on out to the picture's edges: 1 a tile, 2 a band (out_of_box)
        bool in_part = false;      // the scene's picture in a part of the screen (Renderer::scene_in_part)
        // What the frame's draw found, for its replays (the same registers):
        // its shaders and pipeline, and its converted indices in the upload
        // ring while their chunk is not written again (ring_turns_).
        const ShaderModule* vs = nullptr;
        const ShaderModule* ps = nullptr;
        const Pipeline* pipe = nullptr;
        VkDeviceSize index_offset = 0;
        uint32_t index_count = 0;
        uint64_t index_turn = 0;
    };
    // A frame's draws and the constant data they read, copied into
    // GPU-visible memory: the frame's own draws read it there too, so a
    // replay sees exactly what the frame saw.
    struct FrameRecord {
        std::vector<DrawRecord> draws;
        std::vector<SlotRecord> slots;
        Buffer data;
        size_t used = 0;
        struct Snapshot {
            uint32_t offset;
            bool big_endian;
            uint64_t hash;
        };
        std::map<uint64_t, Snapshot> snapshots; // (address << 32 | size) -> copy in data
        bool overflow = false;
        void clear();
    };
    struct Difference {
        uint32_t changed = 0, large = 0, compared = 0, odd = 0;
        double distance = 0;
        float most = 0; // one float's
        // Nearer: fewer words that are not floats changed, then the floats
        // moved less.
        bool operator<(const Difference& o) const { return odd != o.odd ? odd < o.odd : distance < o.distance; }
    };

private:
    Difference difference(const FrameRecord& a_frame, const DrawRecord& a, const FrameRecord& b_frame,
                          const DrawRecord& b);
    std::unordered_map<uint64_t, Difference> block_differences_; // (previous, current offset) -> difference
    static uint32_t shown_per_frame(); // frames to show per frame of the title's, by the settings and the display
    void init_interpolation();
    uint32_t begin_draw_record(const Registers& regs, const Draw& d);
    static constexpr uint32_t kMaxSnapshot = 256u << 10;
    bool snapshot(uint32_t address, uint32_t size, uint32_t& offset, bool& swapped, uint64_t& hash);
    void record_constants(uint32_t draw_index, const ConstantSources& sources, latte::abi::DrawConstants& dc);
    void replace_constants(uint32_t draw_index, latte::abi::DrawConstants& dc);
    struct Blend {
        VkDeviceAddress address; // in the ring
        uint32_t chunk;          // its ring chunk, marked used by each command buffer reading it
    };
    // Frames shown per frame the title renders. (Set between two frames; the presentation thread reads it.)
    std::atomic<uint32_t> frames_per_frame_{1};
    // Frames are logged, their draws' constants recorded and the targets
    // they carry kept (for the extra frames or the view window; set at swaps).
    bool logging_ = false;
    void create_records();
    bool replaying_ = false;
    // The view window (overlay::Window): the frame rendered again with the
    // camera's matrix replaced, its TV image kept for the overlay.
    bool view_replay_ = false;
    std::unordered_map<uint32_t, Blend> view_blocks_; // recorded block offset -> it with the camera replaced (address 0: none)
    std::vector<std::shared_ptr<const void>> view_windows_; // the windows whose cameras it looks for
    Image view_image_;
    bool view_image_valid_ = false;
    uint32_t view_replaced_ = 0; // blocks the view replay found the camera in
    uint64_t view_generation_ = 0; // overlay::window_generation() of the last view replay
    std::vector<Target*> view_kept_; // targets the view replay puts back as they were
    void view_constants(uint32_t draw_index, latte::abi::DrawConstants& dc);
    bool replayed_ = false; // this frame's extra frames were rendered
    float replay_t_ = 1.0f;          // blend position: 0 the previous frame, 1 this one
    bool replay_blend_ = false;
    uint32_t replay_draw_ = 0;
    FrameRecord frame_records_[2];
    uint64_t record_value_[2] = {}; // last submission reading each record
    int current_record_ = 0;
    std::vector<int32_t> match_;     // this frame's draw -> previous frame's, -1 none
    std::unordered_map<uint64_t, Blend> blended_; // (previous, current offset) -> blend
    std::unordered_map<uint32_t, uint32_t> shared_blocks_; // current offset -> previous, of the draws that pair
    void forget_snapshots(uint32_t address, uint32_t size);
    void note_target_written(const Target* t);
    void note_target_read(const Target* t);
    void note_remade(Target& t, uint32_t draw_index);
    void copy_image(const Image& src, const Image& dst);
    std::vector<Target*> carried_; // this frame's carried targets
    uint64_t replays_ = 0, blended_replays_ = 0, skipped_replays_ = 0, busy_skipped_replays_ = 0, slow_skipped_replays_ = 0;
    double match_seconds_ = 0, replay_seconds_ = 0;
    // The command processor's time without commands: in the statistics'
    // window, and in the frame just swapped (and that frame's time).
    double idle_seconds_ = 0, frame_idle_seconds_ = 0, frame_seconds_ = 0;
    std::chrono::steady_clock::time_point last_swap_{};
    // Whether it has the time for the replays (want_replays), from averages
    // over frames: its time to spare per frame without them, the frame's own
    // work, and their time for each second of that work (which holds when a
    // scene grows or shrinks). Then the last frame's replay time, and
    // whether they are left out.
    double spare_seconds_ = 1.0 / 60, work_seconds_ = 0, replay_ratio_ = 1.0, frame_replay_seconds_ = 0;
    bool busy_skipping_ = false;
    // The same for the GPU: its time for a frame's own work and for the
    // replays (from the command buffers' timestamps, gathered over some
    // frames), the replays' time for each second of that work, and whether
    // they are left out because frame and replays would not fit in a frame
    // of the title's (a GPU that cannot draw them would otherwise slow the
    // title down, drawing every other one).
    // While they are left out they are tried again now and then (a GPU
    // whose clock follows its load measures its frame slower without
    // them): for two windows, the second deciding, every 10 s at first and
    // less often after each try that did not fit.
    double gpu_work_window_ = 0, gpu_replay_window_ = 0, gpu_work_ = 0, gpu_replay_ratio_ = 0.9;
    uint32_t gpu_window_frames_ = 0, gpu_window_replays_ = 0, gpu_window_behind_ = 0;
    uint32_t gpu_retry_in_ = 600, gpu_retry_every_ = 600, gpu_trying_ = 0;
    bool gpu_skipping_ = false, gpu_logged_skipping_ = false;
    // While they are left out (and no view window or bench needs the log)
    // the frames are not logged either: the log costs the frame itself
    // (the constants' copies and the carried targets', on the command
    // processor's thread, which shares a phone's fast cores with the title,
    // and on the GPU, where a copy splits a tiling GPU's render pass:
    // Snapdragon 732G at 960x540, 120 fps that showed no extra frame ran
    // 43.5 fps, unlogged 50.3, 60 fps 50.7). Unlogged, the GPU's frame is
    // the frame's own work; what the
    // log adds to it (the last logged window's work to the second unlogged
    // one's: the first still holds logged command buffers) scales it into
    // what a frame with its extra frames would need, which may take them up
    // again before the next try. A try that does not fit measures it anew.
    bool gpu_unlogged_ = false;
    uint32_t gpu_unlogged_windows_ = 0;
    double gpu_last_window_work_ = 0, gpu_logged_work_ = 0, gpu_plain_work_ = 0, gpu_log_ratio_ = 1.0;
    bool extra_frames_unlogged(); // logs_frames(), each frame: whether the next one stays unlogged
    std::chrono::steady_clock::time_point replay_started_;

    // ----------------------------------------------- presentation (present.cpp)
    void start_presenter();
    uint32_t take_present_image();
    uint32_t copy_scan_to_present_image(uint64_t& ready, const Image* instead = nullptr);
    void queue_present(uint32_t image, double time, uint64_t ready);
    void show_frame();
    void show_extra_frame(const Image* generated = nullptr); // (null: the TV image, drawn again)
    void finish_frame_presentation();
    void presenter_main();
    void choose_presentation(double hz, uint32_t shown);
    void present_timed(float reported_hz, uint32_t shown);
    void present_every_refresh(float reported_hz, uint32_t shown);
    void note_presentation(double scheduled, double presented);
    // `why`: for the log (the first, the window's size, out of date...).
    void create_swapchain(VkFormat image_format, const char* why);
    SwapchainAnswer try_swapchain(VkFormat image_format, const char* why, uint32_t step, bool old_spent);
    uint32_t swapchain_step_ = 0; // of swapchain_asks.h: where the last one was made, the next begins there
    // Presents image `index` once its copy (timeline value `ready`) is done;
    // `present_id` > 0 tags the present for present waits. False if the
    // swapchain had to be recreated (nothing was presented).
    bool present_image(uint32_t index, uint64_t ready, uint64_t present_id = 0);
    std::mutex queue_mutex_; // vkQueueSubmit and vkQueuePresentKHR from either thread
    std::mutex present_mutex_;
    std::condition_variable present_cv_;
    struct QueuedFrame {
        uint32_t image;
        double time;    // steady clock seconds
        uint64_t ready; // timeline value at which the image is complete
        double reference; // when its slot was chosen (the frame's swap)
        // Presenting every refresh: the refresh it is due at, the title
        // vblank its frame started from, whether it is its frame's first
        // image (and how many refreshes after the frame's first slot it is
        // due: a frame without extra frames), and whether it was found
        // complete.
        int64_t due = 0, tick = 0;
        int32_t offset = 0;
        bool first = false, seen_ready = false, counted_late = false;
        // Copied into a swapchain image already (early_copy_): which, of
        // which swapchain.
        uint32_t swap_index = UINT32_MAX;
        uint64_t swap_generation = 0;
    };
    void queue_present(const QueuedFrame& f);
    std::deque<QueuedFrame> present_queue_;
    std::vector<Image> present_images_;
    std::vector<uint8_t> present_free_;
    uint32_t pending_real_ = UINT32_MAX; // interpolation: this frame's image, shown after its extra frames
    uint64_t pending_ready_ = 0;
    uint64_t last_image_ready_ = 0;     // timeline value of the newest presentation image
    uint64_t previous_frame_ready_ = 0; // ... of the previous title frame's last image
    uint32_t extra_frames_ = 0;
    double frame_base_time_ = 0;
    int64_t frame_base_due_ = 0, frame_base_tick_ = 0; // presenting every refresh
    void queue_frame_image(uint32_t image, uint64_t ready, uint32_t n, bool first);
    double frame_slot();
    double last_slot_ = 0;                    // display time of the last frame's slot (GPU thread)
    double slot_reference_ = 0;               // when the last slot was chosen
    std::atomic<double> present_lead_{0.004}; // swap to slot, adapted by the presentation thread
    // Presenting every refresh (FIFO, present waits) of a display that
    // refreshes refreshes_per_frame_ times per title frame: the
    // presentation thread drives the title's vblanks, frames are due at
    // refresh counts.
    std::atomic<bool> every_refresh_{false};
    bool present_waits_ = false;           // the surface tells when presents reach the screen
    bool swapchain_every_refresh_ = false; // the mode the swapchain was made for (presentation thread)
    uint64_t swapchain_generation_ = 0;    // counts swapchain creations (presentation thread)
    uint64_t present_id_ = 0;              // the last present id used (presentation thread)
    // Presenting every refresh (presentation thread): the refresh the last
    // present seen on screen showed at, and the last title vblank's; kept
    // across mode changes so frames' due refreshes stay comparable.
    int64_t refresh_count_ = 0, last_tick_ = -1;
    double measured_hz_ = 0;               // presentation thread: the window's display measured unlike reported
    // Under present_mutex_: the GPU thread is replacing the presentation
    // images and waits for the presentation thread to let go of them.
    bool present_release_ = false;
    std::atomic<uint32_t> stolen_images_{0}; // taken back from the queue unshown (statistics)
    // Without a compute queue the images are presented from the rendering
    // queue, at times. Each is copied into a swapchain image by the GPU
    // thread right after its frame's own work, in the queue's order, and
    // only presented at its time: copied at its time, the copy waited on
    // the GPU behind the next frame's work already sent and could miss its
    // refresh (on a Thor's 120 Hz screen one image in ten or more showed a
    // refresh late). An image that cannot be copied early (no swapchain
    // image free at once, the window resized) is copied at its time as
    // before; TTT2_PRESENT_LATE_COPY copies them all then.
    bool early_copy_ = false;
    std::timed_mutex swap_mutex_; // the swapchain: made, acquired from, presented to (either thread)
    // Swapchain images held by images copied early, and images waiting to
    // be copied at their time: early copies leave a swapchain image for
    // each of those and three for the compositor (a nested KWin holds
    // three), so that none takes the image an earlier one needs.
    std::atomic<uint32_t> early_held_{0}, late_copies_{0};
    std::atomic<uint32_t> missed_budget_{0}, missed_acquire_{0}, missed_busy_{0}, missed_other_{0}; // statistics
    std::atomic<uint32_t> missed_behind_{0}; // statistics: not copied early, the presentation thread being behind
    std::vector<uint8_t> rendered_signalled_; // per swapchain image: an early copy's semaphore not yet presented
    uint32_t shown_early_ = 0, shown_late_ = 0, dropped_late_ = 0; // presentation thread (statistics)
    uint32_t passed_over_ = 0; // presentation thread (statistics): images a newer one due already replaced
    // Presenting at times: whether the presentation thread is behind, an image waiting for it more than a title
    // frame after its time (under present_mutex_).
    bool presentation_behind(double now) const;
    // Presenting at times on a surface that tells when presents reach the screen: the presents not seen there yet
    // (presentation thread), and whether the compositor holds the title's images back (no early copies then).
    struct PendingPresent {
        uint64_t id = 0, generation = 0;
        double time = 0; // when presented
    };
    std::deque<PendingPresent> pending_presents_;
    std::atomic<bool> compositor_behind_{false};
    uint32_t behind_checks_ = 0;  // presentation thread: images in a row at whose time the compositor was behind
    uint32_t dropped_behind_ = 0; // presentation thread (statistics)
    bool compositor_backlog(double now);
    struct EarlyCopy {
        uint32_t index = UINT32_MAX; // swapchain image
        uint64_t generation = 0;     // of swapchain_generation_
    };
    std::vector<EarlyCopy> early_copies_;     // per presentation image (GPU thread, read under present_mutex_)
    std::vector<VkSemaphore> early_acquired_; // acquire semaphores, each free again once its copy's submit is done
    std::vector<uint64_t> early_acquired_value_;
    uint32_t early_next_ = 0;
    std::atomic<bool> swapchain_stale_{false}; // an early copy was taken back unshown: make the swapchain again
    VkSemaphore submit_wait_ = VK_NULL_HANDLE, submit_signal_ = VK_NULL_HANDLE; // binary, for the next submit
    bool copy_into_swapchain(uint32_t image, uint64_t& ready);
    bool present_early_copy(const QueuedFrame& f, uint64_t present_id);
    // TTT2_TRACE_SCREEN (presenting at times, a surface with present
    // waits): when each image reached the screen, as refreshes between
    // them, every 10 s. A thread watches the presents.
    bool screen_trace_ = false;
    struct ScreenTrace {
        uint64_t id = 0, generation = 0;
        double time = 0; // the time it was meant for
    };
    std::mutex trace_mutex_;
    std::condition_variable trace_cv_;
    std::deque<ScreenTrace> traced_;
    void watch_screen();
    // Records the copy of a presentation image into a swapchain image
    // (letterboxed, scaled by a blit; from the rendering queue).
    void record_present_blit(VkCommandBuffer cb, const Image& src, uint32_t index);
#if defined(__ANDROID__)
    void make_turn_pipeline();
    void record_present_turned(VkCommandBuffer cb, const Image& src, uint32_t index, DescriptorPools* pools);
#endif
    host::touch::Rect shown_picture(int32_t extent_w, int32_t extent_h, const Image& src, bool* one_to_one);
    std::atomic<uint32_t> refreshes_per_frame_{1};
    double refresh_period_ = 1.0 / 60.0;          // seconds
    std::atomic<int64_t> tick_refresh_{0};        // refresh of the last title vblank
    std::atomic<double> tick_time_{0};            // and when it was seen
    std::vector<float> swap_delays_;              // GPU thread: swap after its vblank, ms (statistics)
    std::atomic<int32_t> refresh_lead_{0};        // title vblank to the frame's first image, in refreshes
    int64_t frame_due();
    std::atomic<bool> compute_present_{false}; // presenting from a compute queue with a scaling shader
    void make_present_commands();
    void present_from_rendering_queue();
    uint32_t present_family_ = 0;
    VkQueue present_queue_handle_ = VK_NULL_HANDLE;
    VkPipelineLayout scale_layout_ = VK_NULL_HANDLE;
    VkPipeline scale_pipeline_ = VK_NULL_HANDLE;
    VkSampler scale_sampler_ = VK_NULL_HANDLE;
    std::vector<VkImageView> swapchain_views_;
    VkCommandPool present_pool_ = VK_NULL_HANDLE;
    VkCommandBuffer present_cmd_ = VK_NULL_HANDLE;
    VkFence present_fence_ = VK_NULL_HANDLE;

    // ------------------------------------------------- overlay (overlay.cpp)
    // Draws gpu/overlay.h's quads over a presentation image.
    void draw_overlay(const Image& target);
    VkShaderModule overlay_module(const char* source, bool vertex);
    VkPipeline overlay_pipeline(VkFormat format, bool opaque = false); // opaque: the image's alpha left out
    // The overlay's solids: `pass` 0 their nearest depths, 1 their colours
    // there, 2 those in front.
    VkPipeline overlay_solid_pipeline(VkFormat format, int pass);
    // (view: the part of the TV image they are seen in, in its pixels)
    // (area: the part of the image that the TV's 1280 x 720 covers, x, y,
    // width, height; null: all of it)
    void draw_overlay_solids(const Image& target, const void* scene, const float* view_projection, const float* view,
                             const float* area = nullptr);
    void overlay_box(const Image& target, float box[4]) const;
    // An overlay atlas as an image, uploaded when the layer's atlas changes.
    struct OverlayAtlas {
        Image image;
        const void* source = nullptr;      // the atlas `image` holds
        std::shared_ptr<const void> keep;  // (kept, so its address names it)
    };
    void draw_overlay_quads(const Image& target, OverlayAtlas& cached,
                            const std::shared_ptr<const overlay::Atlas>& atlas,
                            const std::shared_ptr<const std::vector<overlay::Quad>>& quads,
                            const float* area = nullptr, bool bounded = false);
    void draw_overlay_image(const Image& target, const Image& image, const std::vector<overlay::Quad>& quads,
                            bool opaque = false, const float* area = nullptr, bool bounded = false);
    VkPipelineLayout overlay_solid_layout_ = VK_NULL_HANDLE;
    std::map<std::pair<VkFormat, int>, VkPipeline> overlay_solid_pipelines_;
    Image overlay_depth_; // the solids' depths, at the presentation images' size
    VkPipelineLayout overlay_layout_ = VK_NULL_HANDLE;
    VkSampler overlay_sampler_ = VK_NULL_HANDLE;
    std::map<std::pair<VkFormat, bool>, VkPipeline> overlay_pipelines_;
    OverlayAtlas overlay_atlas_, overlay_hud_atlas_, overlay_pointer_atlas_, overlay_pad_atlas_, overlay_panel_atlas_;
    std::string panel_capture_;    // TTT2_CAPTURE_FIGHT: the capture to save again with neural rendering's panel
    int64_t overlay_capture_ = -1; // TTT2_CAPTURE: the TV capture to save again with the overlay

    // ------------------------------- upscaler (upscale.cpp, upscale_motion.cpp)
    // With an upscaler chosen (upscaler_): its slot is the game's stretch of
    // its finished 3D scene (the composite, at the render scale) into the
    // TV image (at the output scale), once a frame that drew a scene, and
    // once in each of its extra frames (interpolate.cpp's replays)
    // (upscale.cpp says which draws are which). There the frame's motion
    // vectors are made (upscale_motion.cpp) and upscale_dispatch() runs:
    // the upscaler writes `output` (or a debugging view does:
    // TTT2_UPSCALE_MV_DEBUG), which is copied into the TV image, and the
    // stretch is left out; or it does not (no upscaler running) and our
    // bilinear stretch writes `output` in its place (the game's samples the
    // nearest texel), the next frame starting without history.
    // An upscaler of one picture (GSR 1, or the bilinear stretch chosen as
    // such) needs none of that: upscale_spatial() draws the scene into the
    // TV image itself, in the stretch's place.
public: // (upscale.cpp's helpers use them)
    struct UpscaleFrame {
        // The game's finished scene: its image at the render scale, a view
        // of it (identity swizzle), the part of it the stretch shows (in
        // image pixels: the title's dynamic width is the whole image's).
        const Image* colour = nullptr;
        VkImageView colour_view = VK_NULL_HANDLE;
        VkRect2D colour_rect{};
        // The scene's depth (D32_SFLOAT_S8_UINT: near 0, far 1, infinite
        // far, not inverted) and a view of its depth aspect alone; null
        // without one. As large as the colour.
        const Image* depth = nullptr;
        VkImageView depth_view = VK_NULL_HANDLE;
        // Motion vectors (R16G16_SFLOAT, render_size): where each pixel's
        // point was in the last frame minus where it is now, in render
        // pixels, y down, without the jitter. Null without (no camera found).
        const Image* motion = nullptr;
        // Where this frame's picture has nothing of the last one's though the
        // vectors do not say so (R8, 1 there; as large as the motion). Null: nowhere.
        const Image* reactive = nullptr;
        VkExtent2D render_size{}, output_size{};
        // What the upscaler writes, all of it: R8G8B8A8_UNORM (storage,
        // sampled, transfer), output_size, layout GENERAL; copied into the
        // TV image after it.
        const Image* output = nullptr;
        // This frame's jitter (the scene's draws moved by it: +x right, +y
        // down, in render pixels) and its count of steps; no history (a cut,
        // a frame without vectors or slot before it, a new size), or none of
        // the upscaler's alone (it did not make the last picture); the time
        // since the last picture of its history.
        float jitter[2] = {};
        uint32_t jitter_phases = 1;
        bool reset = true, restart = true;
        bool extra = false;        // an extra frame's picture
        bool camera_still = false; // a title frame's: the camera and the stage as in the last
        float frame_ms = 0;
        // The scene's camera: its near and far (world units, cm; far
        // infinite: 0), vertical field of view (radians); 0 unknown.
        float camera_near = 0, camera_far = 0, camera_fov_y = 0;
        float view_space_to_meters = 0.01f;
    };
    // A scene draw's world matrix (upscale_motion.cpp), and which draw.
    struct UpscaleWorld {
        const ShaderModule* shader;
        uint32_t count;
        float m[16];
        int32_t last; // the same draw of the last frame (its place in the list; -1: none)
        bool moved;   // its matrix is not that one's
        bool skinned = false;    // its vertices are ones a stream-out draw made this frame:
        uint32_t vertices[4] = {}; // where (latte::abi::Buffer), kept for the next frame's vectors
        uint32_t base_vertex = 0;
        float cell[4] = {};      // the part of its texture it shows: offset x, y, size x, y
    };
    // A camera as the title's constants hold it: 4 x 4, row vectors (a point
    // p is p x M), each row's four floats in turn.
    struct UpscaleCamera {
        float view[16];      // world -> view
        float projection[16];
        float last_view[16]; // the last frame's view
    };
    // One of the velocity pass's draws, to draw again (upscale_motion.cpp):
    // its vertex buffers (latte::abi::Buffer: device address, size, stride),
    // its indices (where they are in the upload ring, and the chunk's turn
    // then: Renderer::ring_turns_) and the camera it was drawn with.
    struct UpscaleMotionDraw {
        uint32_t current[4], last[4]; // this frame's skinned vertices, the last frame's
        uint32_t base_vertex = 0;
        uint32_t count = 0;          // its indices; or vertices without them
        VkDeviceSize first = 0;      // the first of them, in the ring (bytes)
        uint64_t turn = 0;
        bool indexed = false, restart = false;
        VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkCullModeFlags cull = VK_CULL_MODE_NONE;
        VkFrontFace front = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        uint32_t camera = 0; // in UpscaleMotion::cameras
        // Not the velocity pass's but a scene's draw (a person of the stage):
        // its world matrix, the last frame's and that one's base vertex.
        bool stage = false;
        // One of its flat pictures (a crowd's people) that changed to another
        // cell of its texture: nothing of the last frame's is in it.
        bool changed = false;
        uint32_t last_base_vertex = 0;
        float world[16] = {}, last_world[16] = {};
    };
    // What the upscaler has seen: its last picture (a title frame's or an
    // extra frame's: one history for both, in the order they are drawn), the
    // title frame that is of, its sizes; its camera and its scene draws'
    // world matrices (upscale_motion.cpp).
    struct UpscaleHistory {
        uint64_t frame = UINT64_MAX;
        bool extra = false;
        bool upscaled = false; // by the upscaler (else our stretch, its history not of it)
        VkExtent2D render_size{}, output_size{};
        uint64_t camera_frame = UINT64_MAX, worlds_frame = UINT64_MAX;
        UpscaleCamera camera{};
        std::vector<UpscaleWorld> worlds;
        // The last title frame's camera and its step to it (for the cut test).
        uint64_t title_frame = UINT64_MAX, step_frame = UINT64_MAX;
        UpscaleCamera title{};
        CameraStep step{};
    };

private:
    // At the start: with an upscaler chosen, its FFX context made (FSR's
    // shaders compiled the first time, kept in the cache folder after).
    void upscale_start();
    void upscale_stop(); // (its FFX context destroyed, the GPU idle)
    void upscale_end();  // (and all else of a choice, for another upscale_start())
    host::display::Upscaler upscale_kind() const; // which runs: FSR 3 where there is no FSR 4
    // draw.cpp: a draw of the 3D scene (jittered, and noted: the slot comes
    // after the scene).
    void upscale_scene_draw(const Target* color, const Target* depth);
    // draw.cpp: the slot's draw? (Into the TV image alone, without a depth
    // buffer, sampling `picture`, a render target's.) True: done in its
    // place, the draw left out. `in_part` (scene_in_part): never; the draw
    // shows the upscaler's picture where it is there (upscale_.part_pass).
    bool upscale_slot(const Registers& regs, const Draw& d, const ShaderModule* ps, const Target& tv,
                      const Texture& picture, bool in_part);
    // The upscaler itself (FSR), in the slot: writes frame.output whole and
    // says true, or false (our bilinear stretch).
    bool upscale_dispatch(const UpscaleFrame& frame);
    float* upscale_sharpness(); // FSR's sharpening, 0 to 1, from the next frame on; null: no FSR
    // Into frame.output: 3 the picture stretched (bilinear), 1 and 2
    // TTT2_UPSCALE_MV_DEBUG's views of the vectors and the depth.
    bool upscale_show(const UpscaleFrame& frame, int mode);
    // Frame generation (framegen.cpp): the extra frames made by FSR from the
    // finished ones instead of drawn.
    struct FrameGen;
    FrameGen* framegen_ = nullptr; // (null: extra frames are drawn, or there are none)
    bool generates_frames() const { return framegen_ != nullptr && framegen_rest_ == 0; }
    bool framegen_wanted_ = false; // asked for, with extra frames to make
    bool generating_ = false;
    void framegen_start();
    void framegen_stop();
    void framegen_end();
    void framegen_off(const std::string& why); // (extra frames are drawn from here on)
    std::string framegen_failed_;              // why it goes off at this swap; empty: it does not
    // Too slow for the graphics card in two tries: drawn ones for a while
    // (title frames left of it; 0: none), then one more try, which rests it
    // twice as long if it does not fit either (at first a minute, at most 16).
    static constexpr uint32_t kRest = 3600, kLongestRest = 16 * kRest;
    uint32_t framegen_rest_ = 0, framegen_next_rest_ = kRest;
    bool framegen_slow_ = false; // it goes to rest at this swap
    void framegen_rest(const std::string& why);
    void framegen_unused();
    void framegen_wake(); // each frame of the rest: its end
    void forget_extra_frame_times();
    bool framegen_create(FrameGen& x, VkExtent2D render, VkExtent2D output, std::string& why);
    void framegen_prepare(const UpscaleFrame& frame);
    bool framegen_make();
    void show_generated();
    void framegen_statistics();
    // GSR 1 or the bilinear stretch, chosen (upscale_.spatial): `part` of
    // `colour`'s image drawn over the whole picture in the TV image.
    void upscale_spatial_start();
    void upscale_spatial(const Image& colour, VkRect2D part, Target& tv, VkExtent2D output);
    // GSR 2 (upscale_gsr2.cpp), in FSR's place in upscale_dispatch(). False: it cannot be made here.
    bool upscale_gsr2_start();
    bool upscale_gsr2(const UpscaleFrame& frame);
    void upscale_gsr2_stop(); // (its images; nothing on the GPU)
    double upscale_gsr2_ms(); // a picture's GPU time since the last time asked
    void upscale_swap();   // at the swap: the frame counted, the next frame's jitter
    // A pass over a title frame's draws begins: the frame itself (phase 0),
    // or its extra frame `phase` (from begin_replay); not `active`, one the
    // upscaler stays out of (the view window's replay, a bench).
    void upscale_begin(uint32_t phase, uint64_t frame, bool active);
    void upscale_report(); // every 10 s (TTT2_UPSCALE_TRACE=1)
    void upscale_statistics(); // every 10 s with an upscaler chosen: its frames, GPU time, fallbacks
    struct Upscale {
        // FSR through AMD's FFX API (upscale.cpp): the implementation, its
        // context, its sizes, GPU time.
        struct Ffx;
        Ffx* ffx = nullptr;
        // An upscaler of one picture (upscale_spatial_start): its pipeline, GPU time. Null: not the one chosen.
        struct Spatial;
        Spatial* spatial = nullptr;
        Spatial* spatials[2] = {}; // the stretch and GSR 1, each made at its first use
        // GSR 2: its pipelines (made at its first use), history, GPU time. Null: not the one chosen.
        struct Gsr2;
        Gsr2 *gsr2 = nullptr, *gsr2_made = nullptr;
        // With any of these: whether the title is kept from narrowing its scene, and the GPU's time a title frame, evened out.
        bool wide = false;
        double busy = 0, busy_before = 0; // seconds; busy_ever_ at the last frame
        bool jitter_on = false;    // this frame's scene jittered: FSR runs (or TTT2_UPSCALE_JITTER_TEST=1)
        bool jitter_test = false;  // TTT2_UPSCALE_JITTER_TEST=1: jittered with no upscaler to run
        bool dynamic = false;      // it takes a new render size without losing its history
        int debug = 0;             // TTT2_UPSCALE_MV_DEBUG: 1 the vectors, 2 the depth, 3 the colour alone
        bool game_fallback = false; // TTT2_UPSCALE_FALLBACK=game: the game's stretch where the upscaler does not run
        // The pass being drawn (upscale_begin): each has a number; the title
        // frame it draws; which of the frames shown for that.
        uint64_t pass = 0, frame = 0;
        uint32_t phase = 0;
        bool active = true;
        UpscaleHistory history;
        uint64_t output_frame = UINT64_MAX; // the title frame whose picture `output` holds
        bool ran = false, ran_cut = false;  // made by the upscaler; it was a cut
        // This pass's: its scene (the last scene draw's stamp, its target
        // and depth), its slot.
        uint64_t scene_pass = UINT64_MAX, scene_stamp = 0;
        const Target* scene_target = nullptr;
        uint32_t scene_width = 0; // the scene target's image width (for the phase count)
        uint64_t slot_pass = UINT64_MAX;
        uint64_t part_pass = UINT64_MAX; // the last whose `output` the game's own quad shows, in a part of the screen
        const char* missed = nullptr; // why a draw that might have been the slot was not
        // The jitter of this pass's scene draws (a title frame's is set at
        // the swap before it, an extra frame's as it begins).
        float jitter[2] = {};
        uint32_t jitter_index = 0, jitter_phases = 1;
        bool jittered = false; // this frame's scene draws were
        // The next title frame's; whether the last one was jittered, from which place in the sequence.
        float next_jitter[2] = {};
        bool next_jitter_on = false, shown_jittered = false;
        uint32_t shown_index = 0;
        Image output;              // UpscaleFrame::output
        VkPipelineLayout show_layout = VK_NULL_HANDLE;
        VkDescriptorSetLayout show_set = VK_NULL_HANDLE;
        VkPipeline show_pipeline = VK_NULL_HANDLE;
        VkSampler linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE;
        // Counters (TTT2_UPSCALE_TRACE): frames, with a scene, slots found,
        // the upscaler run, scenes without a slot, jittered frames, resets.
        uint64_t frames = 0, scenes = 0, slots = 0, dispatched = 0, no_slot = 0, jittered_frames = 0, resets = 0;
        uint64_t fallbacks = 0; // slots where our bilinear stretch took the upscaler's place
        uint64_t window_frames = 0, window_fallbacks = 0; // the same for upscale_statistics()
        uint32_t window_narrow = 0, window_wide = 0; // the scene's width in it, in the title's columns (640 to 1280)
        // Extra frames (upscale_statistics()): upscaled, and those that showed their title frame's picture.
        uint64_t window_extra = 0, window_repeated = 0;
        uint64_t slot_shader = 0; // the last slot's pixel shader (TTT2_UPSCALE_TRACE: logged when it changes)
        uint64_t promoted = 0;
        const char* last_missed = nullptr;
    } upscale_;
    // FSR's context for these largest sizes, from x.api (x.context: null when it cannot be made, and why).
    bool upscale_create(Upscale::Ffx& x, VkExtent2D render, VkExtent2D output, std::string& why);
    // Its motion vectors (upscale_motion.cpp): what the frame's draws give
    // (draw.cpp: the velocity pass's draws, the scene's camera, depth and
    // viewport), made in the slot.
    void upscale_motion_start();
    // (True: one of the velocity pass's, noted.)
    // `vertices`: vertex buffer 1's guest address.
    bool upscale_motion_draw(const Registers& regs, const ShaderModule* vs, const latte::abi::DrawConstants& dc,
                             uint32_t vertices, const Target* color, const Target* depth, bool scene, Scale pass_scale, bool indexed,
                             VkDeviceSize index_offset, uint32_t count, VkPrimitiveTopology topology, bool restart,
                             uint32_t draw_index);
    // From a stream-out draw: it writes skinned vertices from this guest address on.
    void upscale_motion_skinned(uint32_t address);
    // A replayed draw's constants where the CPU can read them (null: not there).
    const uint8_t* replayed_constants(const latte::abi::Buffer& buffer, uint32_t size) const;
    // Whether the scene's draws are noted: for the upscaler's slot, or for
    // neural rendering's vectors alone.
    bool notes_scene() const { return upscaler_ || nr_.on(); }
    // The pass's vectors for `frame` (motion, depth, the camera, a reset for
    // a cut), made the first time they are asked for: by neural rendering at
    // the scene, by the slot for its composed picture, of the same size.
    // False: none this frame.
    // `upscaler`: it asks, which has the mask of flat pictures that changed (UpscaleFrame::reactive). The network has
    // not: its vectors lead out of the picture there, where it finds no history (UpscaleMotion::network).
    bool upscale_vectors(const Image& colour, UpscaleFrame& frame, bool upscaler = false);
    // Into upscale_mv_.image for `colour`: what upscale_vectors() keeps.
    bool upscale_motion_make(const Image& colour, UpscaleFrame& frame);
    void upscale_motion_dump(const std::string& stem); // TTT2_UPSCALE_MV_DUMP, at a fight capture
    void upscale_motion_report();
    // draw.cpp: a draw of the title's velocity pass in a frame whose camera jumped (upscale_motion.cpp): to be left out.
    bool blurs_a_jump(const Registers& regs, const Target& color);
    struct BlurCamera {
        uint64_t frame = UINT64_MAX;
        CameraStep step; // the title's camera's, over its own last frame
        bool jump = false;
    } blur_camera_;
    // TTT2_STRETCH_CHECK (stretch_check.cpp): the vectors' sizes and the fighters' vertices of every title frame looked at.
    void stretch_check(uint32_t width, uint32_t height, const Target* depth, float kx, float ky, bool fighters, const UpscaleFrame& frame,
                       bool cut);
    void stretch_check_draws(VkDeviceSize records);
    void stretch_check_report();
    void stretch_picture(const Image& picture, bool generated); // TTT2_STRETCH_PICTURES
    struct StretchCheck;
    StretchCheck* stretch_ = nullptr;
    VkPipeline upscale_motion_pipeline(int which, VkFormat depth = VK_FORMAT_UNDEFINED);
    struct UpscaleMotion {
        bool on = false;       // the draws are noted
        std::string dump;      // TTT2_UPSCALE_MV_DUMP
        // This pass's (Upscale::pass): the velocity pass's draws, the
        // cameras they were drawn with.
        uint64_t pass = UINT64_MAX;
        std::vector<UpscaleMotionDraw> draws;
        // The title frame's skinned vertices (guest addresses, sorted when
        // asked), and those the velocity pass drew.
        uint64_t skinned_frame = UINT64_MAX;
        std::vector<uint32_t> skinned, fighter_vertices;
        bool skinned_sorted = false;
        std::vector<UpscaleCamera> cameras;
        UpscaleCamera camera{}; // the frame's camera (its first velocity draw's, else a scene draw's)
        int camera_from = 0;    // 0 none, 1 the velocity pass, 2 a scene draw
        // The title frame's scene draw that had its camera (UINT32_MAX: none
        // seen): in an extra frame that draw's is the one (the velocity
        // pass's draws keep the title frame's: not blended).
        uint32_t camera_draw = UINT32_MAX;
        const Target* scene_depth = nullptr;
        float viewport[4] = {};    // the scene's: NDC x scale, x offset, y scale, y offset, in its depth image's pixels
        float depth_range[2] = {}; // and its depth's: NDC z 0 at offset, scale
        // The scene's draws' world matrices (which draw: its vertex shader and
        // vertex count): with the history's, how the stage moved.
        std::vector<UpscaleWorld> worlds;
        std::vector<bool> world_used; // the history's matched already, and where to look on from
        size_t world_next = 0;
        // The bit of the scene's stencil the vectors keep a mark of their own
        // in; the title's stencil is the other seven there (Renderer::draw).
        static constexpr uint32_t kMark = 0x80;
        int mark = -1; // the draw being made: the bits to leave in the scene's stencil (-1: none)
        // The pass whose vectors `kept` are (upscale_vectors); whether there are any.
        uint64_t kept_pass = UINT64_MAX;
        bool kept_made = false;
        UpscaleFrame kept;
        // Made: the frame, what with.
        uint64_t made = UINT64_MAX;
        const Image* colour = nullptr;
        uint32_t width = 0, height = 0; // the picture's
        bool cut = false;
        // Their camera's way into the picture: NDC -> its pixels (x scale, x offset, y scale, y offset), and its depth's.
        float picture_viewport[4] = {}, picture_depth[2] = {};
        Image no_marks; // 1 x 1, for a scene without a stencil
        Image image, fighters; // vectors (RG16F), the fighters' mask (R8), the picture's size
        Image changed;         // UpscaleFrame::reactive
        Image network;         // the vectors for the neural network, where that is on and a flat picture changed
        bool network_made = false;
        VkSampler sampler = VK_NULL_HANDLE;
        VkPipelineLayout camera_layout = VK_NULL_HANDLE, fighter_layout = VK_NULL_HANDLE;
        VkDescriptorSetLayout camera_set = VK_NULL_HANDLE, fighter_set = VK_NULL_HANDLE;
        VkPipeline camera_pipeline = VK_NULL_HANDLE;
        std::vector<std::pair<VkFormat, VkPipeline>> fighter_pipelines; // by the depth format
        // GPU time of the vectors' making: timestamps in a ring of pairs.
        static constexpr uint32_t kTimed = 8;
        VkQueryPool queries = VK_NULL_HANDLE;
        bool query_written[kTimed] = {};
        uint32_t query_next = 0;
        uint64_t frames = 0, timed = 0, draws_drawn = 0, stage_drawn = 0, cuts_title = 0, cuts_jump = 0, none = 0, scene_cameras = 0;
        double gpu_ms = 0, gpu_max_ms = 0;
        double moved_max = 0, turned_max = 0; // the most the camera moved, turned in a frame (not a cut)
        double stage_turned_max = 0;          // and the stage under it
        uint32_t moved_at = 0, turned_at = 0; // the battle frames shown then
    } upscale_mv_;

    // --------------------------------------- neural rendering (nr.h, nr.cpp)
    // TTT2_NR=1: the plugin's network over the 3D scene before the title's
    // post effects, or (TTT2_NR_AT=final) over the finished scene, at the
    // title's stretch of it into the TV image; at the render scale, before
    // an upscaler.
    void init_neural();
    void neural_stop();
    // draw.cpp: a draw of the 3D scene into `color`: which target is the scene's picture.
    void neural_scene_draw(const Target* color);
    void neural_forget(); // its instances go, and come anew when it runs next
    // draw.cpp: the first draw after the scene's that reads its picture: on the scene's colour target itself.
    void neural_scene(const Target& scene);
    // draw.cpp: the title's stretch of its finished picture, where the network did not run at the scene.
    void neural_stage(const Texture& picture);
    // Both: the network over `image` (`origin`'s picture: the target itself,
    // or a texture's copy of it) whose content stamp is `content`.
    void neural_run(const Target& origin, const Image& image, uint64_t content, bool itself, bool at_scene);
    void neural_report(); // the 10 s lines
    // swap: the test panel's settings (gpu/nr_panel.h) for the next frame, all at once.
    void neural_apply();
    void neural_watch();
    void neural_off(const std::string& why); // no network from here on
    nr::Guard nr_guard_;
    bool nr_guard_on_ = false;
    bool nr_starting_ = true;  // the marker file (gpu/dlss5.h) may still be there
    double nr_guard_busy_ = 0; // the GPU's time for the title's own frames, read back since the last swap (seconds)
    nr_panel::Values nr_set_ = nr_panel::kDefaults; // as they are now
    ttt2_nr_host nr_host_{};
    double nr_busy_seen_ = 0; // busy_seconds_ at the last frame, for the panel's figure
    // What comes instead of generated extra frames where there are none: drawn ones would go without the network.
    const char* instead_of_generated() const {
        return nr_.on() ? "no extra frames while neural rendering is on" : "extra frames are drawn";
    }
    nr::Stage nr_;
    bool nr_vectors_ = false;              // it takes motion vectors (TTT2_NR_MOTION not 0)
    bool nr_at_scene_ = true;              // TTT2_NR_AT not final
    uint64_t nr_scene_frame_ = UINT64_MAX; // the last frame that drew a 3D scene
    // Its picture: the target most of its scene draws went into (that frame only).
    const Target* nr_scene_target_ = nullptr;
    std::array<std::pair<const Target*, uint32_t>, 4> nr_scene_counts_{}; // scene draws a target, this frame
    const Target* nr_run_target_ = nullptr; // the target the network ran on (in nr_frame_)
    uint64_t nr_frame_ = UINT64_MAX;       // the last frame the stage took a picture in
    int nr_last_place_ = -1;               // the last run's: 1 at the scene, 0 at the finished picture
    float nr_last_jitter_[2] = {};         // and its picture's jitter
    // The 10 s report: frames that drew a scene, runs at the scene and at
    // the finished picture, scene draws into the picture after the run.
    uint64_t nr_scene_frames_ = 0, nr_scene_runs_ = 0, nr_final_runs_ = 0, nr_late_draws_ = 0, nr_late_frames_ = 0;
    uint64_t nr_late_frame_ = UINT64_MAX;
    std::unordered_map<VkImage, uint64_t> nr_processed_; // a picture's image -> its content stamp, processed
    // The heads' run of their own (nr_heads.h, nr_heads.cpp): their picture
    // made from the scene's before the first run, the network on it in an
    // instance of its own, its change put back over the first run's.
    void neural_heads_start(const ttt2_nr_host& host, bool asked = false); // `asked`: whatever TTT2_NR_HEADS says
    void neural_heads_stop();
    // Which heads this frame, their picture and its vectors. False: none.
    bool neural_heads_make(const Image& image, const UpscaleFrame& vectors, const float (&jitter)[2], bool cut);
    void neural_heads_run(const Image& image, const UpscaleFrame& vectors, const float (&jitter)[2]);
    void neural_heads_report();
    struct NeuralHeads {
        bool on = false;
        uint32_t width = 1280, height = 720; // their picture (TTT2_NR_HEADS_ROWS)
        int show = 0;                        // TTT2_NR_HEADS_SHOW
        bool wanted = true;                  // the panel's switch: without it no head is taken (the bodies may still be)
        float body = 1;                      // TTT2_NR_BODY: how much of the first run's darkening the fighters keep
        bool trace = false;
        nr::Stage stage;
        nr::HeadBoxes boxes;
        float distance[nr::kHeads] = {};
        float shown[nr::kHeads] = {-1, -1, -1, -1};
        uint64_t made = UINT64_MAX; // the title frame whose heads are in the picture
        Image before, given, picture, motion, result;
        // How much of each head shows: counted on the GPU, read some frames later.
        static constexpr uint32_t kCounts = 4;
        Buffer counts;
        uint64_t count_frames = 0;
        uint32_t counted[kCounts] = {}; // which heads were
        VkSampler linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE;
        VkPipelineLayout make_layout = VK_NULL_HANDLE, blend_layout = VK_NULL_HANDLE, count_layout = VK_NULL_HANDLE;
        VkDescriptorSetLayout make_set = VK_NULL_HANDLE, blend_set = VK_NULL_HANDLE, count_set = VK_NULL_HANDLE;
        VkPipeline make_pipeline = VK_NULL_HANDLE, blend_pipeline = VK_NULL_HANDLE, count_pipeline = VK_NULL_HANDLE;
        VkDeviceSize records = 0; // this frame's, in the upload ring
        uint64_t frames = 0, runs = 0, resets = 0, seen[nr::kHeads + 1] = {};
    } nr_heads_;
    // The stage's run of its own (nr_scenery.cpp): over the finished picture,
    // in another look, the fighters left as they are.
    void neural_scenery_start(const ttt2_nr_host& host, bool asked = false); // `asked`: whatever TTT2_NR_STAGE says
    void neural_scenery_stop();
    // draw.cpp: the title's stretch of its finished picture, the network's other runs done.
    void neural_scenery(const Texture& picture);
    void neural_scenery_report();
    // After the first run, at the scene: its glow on the stage beside the fighters. `before`: the picture as drawn.
    void neural_scenery_edges(const Image& image, const Image& before, const UpscaleFrame& vectors, const float (&jitter)[2]);
    bool neural_scenery_result(const Image& like); // n.result, of its size
    VkPipeline neural_pipeline(const char* source, uint32_t sampled, uint32_t storage, uint32_t push,
                               VkDescriptorSetLayout& set, VkPipelineLayout& layout);
    struct NeuralScenery {
        bool on = false;
        bool wanted = true;   // the panel's switch
        uint32_t rows = 480;  // TTT2_NR_STAGE_ROWS
        uint32_t every = 1;   // TTT2_NR_STAGE_EVERY: a run in every so many frames
        float strength = 1;   // TTT2_NR_STAGE_STRENGTH
        int show = 0;         // TTT2_NR_STAGE_SHOW
        nr::Stage stage;
        uint32_t width = 0, height = 0; // the network's picture
        // The picture without the fighters, and its vectors, each level half the one before.
        static constexpr uint32_t kLevels = 9;
        uint32_t levels = 0;
        Image colour[kLevels], vectors[kLevels];
        Image given, picture;  // what the last run was given, and made of it
        Image motion[2];       // where each point was in the last run's picture, the last frame's and this one's
        Image trusted;         // those for the network: out of the picture where it has no history
        int now = 0;
        Image result;          // the picture's size
        uint64_t frame = UINT64_MAX, done = UINT64_MAX; // the last frame with it; the last looked at
        uint64_t sequence = 0; // runs, as the network's history counts them
        uint32_t since = 0;    // frames since the last run
        float fade = 0;
        VkSampler linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE;
        struct Pass {
            VkDescriptorSetLayout set = VK_NULL_HANDLE;
            VkPipelineLayout layout = VK_NULL_HANDLE;
            VkPipeline pipeline = VK_NULL_HANDLE;
            uint32_t sampled = 0, storage = 0;
        } make, down, up, give, blend, near, mend;
        bool edges = true;     // TTT2_NR_STAGE_EDGES
        Image beside;          // how much of a pixel's change comes from farther out
        Image before;          // the picture as drawn, where the heads' run keeps none
        std::unordered_map<VkImage, uint64_t> processed; // as nr_processed_
        uint64_t frames = 0, runs = 0, resets = 0, skipped = 0;
    } nr_scenery_;
    void neural_scenery_pass(const NeuralScenery::Pass& pass, std::initializer_list<VkDescriptorImageInfo> images,
                             const void* push, uint32_t bytes, uint32_t across, uint32_t down);
    void neural_scenery_fill(const void* push, uint32_t bytes);
    // TTT2_NR_SPLIT=1 (comparison shots): the left half of the picture is put
    // back as it was before the network, so one frame shows both.
    Image nr_split_;
    std::vector<Image> nr_split_old_;

    // ------------------------------------------------------ misc (renderer.cpp)
    void load_pipeline_cache();
    void save_pipeline_cache(); // returns at once: written on a thread of its own
    void drain_cache_writes();
    void capture();
    void save_image(const Image& image, const std::string& path);
    int64_t captured_frame_ = -1; // TTT2_CAPTURE: frame number and index of the last capture
    std::string fight_capture_; // TTT2_CAPTURE_FIGHT: the last capture (without .png), and of which frame
    uint64_t fight_captured_frame_ = 0;
    uint32_t captured_index_ = 0;
    uint32_t sequence_left_ = 0, sequence_frame_ = 0; // TTT2_CAPTURE_SEQUENCE: frames still to save
    uint32_t sequence_index_ = 0;                     // and the capture it follows
    bool sequence_saving_ = false;
    void save_sequence_image(uint32_t n, const Image* instead = nullptr);

    // Upscaling factor of screen-sized targets: 0.5, 2/3, 0.75, 1, 1.5, 2, 3
    // or 4 (fitted: the largest float giving the title's 720 rows their
    // pixels, 480 at 2/3), and of the TV image (the upscaler's output; the
    // same without an upscaler).
    float scale_ = 1, output_scale_ = 1;
    // The screen-sized targets' scale by axis: scale_ both on a 16:9
    // picture; x larger for a wider one, y for a higher one (set_picture).
    // And the TV image's (output_scale_'s); split_: they differ.
    Scale screen_scale_, output_screen_scale_;
    bool split_ = false;
    bool upscaling_ = false; // an upscaler chosen (display.ini's upscaler)
    // Its slot, vectors and picture before the 2D layer are wanted: with an
    // upscaler, or for frame generation (then our stretch makes the picture).
    bool upscaler_ = false;
    // The 16:9 box of the 2D layer in the TV image, in image pixels (its
    // top left and size: output_scale_ times the title's 1280 x 720), and
    // the picture (1280 x 720 times output_screen_scale_, rounded up).
    int32_t box_x_ = 0, box_y_ = 0;
    uint32_t box_w_ = 1280, box_h_ = 720;
    uint32_t picture_w_ = 1280, picture_h_ = 720;
    uint32_t render_w_ = 1280, render_h_ = 720; // the picture at the render scale (screen_scale_)
    void set_picture(float aspect); // (0 or 16/9: the 16:9 picture)
    // scale_, output_scale_, upscaling_, framegen_wanted_ and upscaler_ from the settings (`neural`: neural
    // rendering runs, or is to).
    void choose_scales(bool neural);
    // What the player chose, the environment's values applied and nothing else (choose_scales changes active()).
    host::display::Active asked_;
    void tell_settings();
    Fsr4 fsr4_failed_ = Fsr4::kCan; // why FSR 3 runs in FSR 4's place, when it does (upscale_start)
    int64_t fsr4_looked_ = 0;
    bool fsr4_came();
    bool told_ = false;
    void change_picture(const host::display::Active& wanted, bool anew = false);
    bool neural_shown() const { return nr_.on() && nr_set_[nr_panel::kOn] != 0; }
    bool player_neural_shown() const { return nr::players() && neural_shown(); } // (not a test's: TTT2_NR)
    bool picture_neural_ = false; // choose_scales' last `neural`
    // The screen's shape changed (the window resized, F11): once it has
    // kept its new shape for a moment, the screen-sized targets and what
    // was copied from them are made again at the new picture's size, their
    // content scaled into them (between frames: renderer.cpp).
    void check_picture();
    void rescale_target(Target& t, Scale scale);
    float picture_aspect_ = 0;      // the shape set_picture was given
    float pending_aspect_ = 0;      // another the screen has had since pending_since_
    double pending_since_ = 0;
    // The TV image's target (the one the title copies to the TV's scan
    // buffer: its address), and whether a draw into `color` with `depth`
    // belongs to the 2D layer kept in the 16:9 box: a draw into the TV
    // image with a depth buffer (Lumen's draws: the HUD, the menus; the
    // scene's picture is drawn into it without one).
    uint32_t tv_address_ = 0;
    bool boxed(const Target* color, const Target* depth) const {
        return (box_x_ != 0 || box_y_ != 0) && color != nullptr && depth != nullptr && color->address == tv_address_ &&
               color->scale.upscaled();
    }
    // What a draw of the 2D layer covers of the screen (gpu/screen_cover.h),
    // for quads (strips of four vertices) of Lumen's two vertex shaders
    // (draw.cpp); others: kPart. `vertices`: vertex buffer 0's guest address.
    screen_cover::Cover whole_screen(const Registers& regs, const Draw& d, uint32_t vertices, const ShaderModule* ps);
    // Such a quad: what it reaches of the screen and, a sprite, of its
    // texture (the corners' least and greatest coordinates). False: the draw
    // is not one.
    struct LumenQuad {
        screen_cover::Bounds bounds;
        bool sprite = false;
        float uv[2][2] = {{INFINITY, INFINITY}, {-INFINITY, -INFINITY}};
    };
    bool lumen_quad(const Registers& regs, const Draw& d, uint32_t vertices, LumenQuad& quad);
    // Whether a draw into the TV image alone, without a depth buffer, shows
    // the scene's finished `picture` in a part of the screen
    // (screen_cover::in_part: Combot Tuning's monitor); on a picture that is
    // not 16:9 its vertices then get the texture coordinates of the scene's
    // 16:9 middle (in the upload ring).
    bool scene_in_part(const Registers& regs, const Draw& d, const Texture& picture);
    void show_scene_middle(latte::abi::DrawConstants& dc);
    // Whether the texture of resource `words`, as loaded, has a dark border
    // all round (screen_cover::dark_border; worked out once per contents).
    bool dark_border(const uint32_t words[7]);
    void spill_into_box(latte::abi::DrawConstants& dc, const ShaderModule* vs);
    // A tile at the edge of a fill of tiles (`how` 1, screen_cover::Cover::
    // kTile) or a band from edge to edge (2, kBand), spilling: drawn on out
    // to the picture's edges, one strip in the upload ring; returns its
    // vertex count (the draw's own when it cannot).
    uint32_t out_of_box(latte::abi::DrawConstants& dc, uint32_t count, uint8_t how);
    std::vector<std::array<std::array<float, 10>, 4>> extend_quads_; // (out_of_box's, kept for their memory)
    // How far the 2D layer's textured quads of each piece of a texture
    // (texture, texture coordinates, size) reached in this and the last
    // frame (screen_cover::Spread), for tiles_across.
    std::unordered_map<uint64_t, screen_cover::Spread> tiles_now_, tiles_before_;
    uint64_t tiles_frame_ = UINT64_MAX;
    // Whether the TV image has had a draw over its whole picture since it
    // was cleared (the scene's picture, a 2D screen's background): a fill
    // over the whole screen of the 2D layer then covers the whole picture
    // too, and an effect past the screen's edges spills out of the box.
    bool tv_wide_ = false;
    Context ctx_;
    GuestMemory guest_;
    GuestCaches caches_; // (on where the GPU does not see guest memory through the processor's)
    UploadRing ring_;
    uint64_t lost_blocks_ = 0; // uniform blocks read as zeros: in no buffer locate_bytes knows
    // Zeros, the address of an empty buffer in a draw's constants: shaders
    // read buffers without branching on their size (latte/translate.cpp).
    Buffer zeros_;
    // Command buffers in turn, each reused once the GPU finished it; a
    // timeline semaphore counts finished submissions.
    static constexpr uint32_t kSlots = 32;
    struct Slot {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        uint64_t value = 0; // timeline value of its last submission
        bool replay = false; // begun while a replay was recorded (its GPU time is the replays')
        DescriptorPools descriptors; // without push descriptors: its sets' pools
    };
    VkCommandPool pool_ = VK_NULL_HANDLE;
    Slot slots_[kSlots];
    uint32_t slot_ = 0;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE; // being recorded
    bool recording_ = false;
    VkSemaphore timeline_ = VK_NULL_HANDLE;
    uint64_t submitted_ = 0;               // value of the last submission
    uint64_t chunk_value_[UploadRing::kChunks] = {}; // last submission using each upload chunk
    uint32_t chunks_touched_ = 0;          // by the command buffer being recorded
    uint64_t ring_turns_[UploadRing::kChunks] = {}; // times each chunk was taken to be written from its start
    uint64_t events_ = 1;

    // Current dynamic rendering pass.
    bool rendering_ = false;
    // A draw wrote stream-out data (guest memory, from the vertex shader)
    // since the last barrier: draws reading it need one, outside a pass.
    bool stream_out_pending_ = false;
    std::array<const Target*, 8> pass_colors_{};
    const Target* pass_depth_ = nullptr;
    uint32_t pass_width_ = 0, pass_height_ = 0;
    const Pipeline* bound_pipeline_ = nullptr;
    // The draws' dynamic state as the command buffer being recorded has it,
    // so that a draw sets only what changed (draw.cpp). Not valid in a new
    // command buffer, nor after the overlay's pipelines (whose state is
    // static but for the viewport and scissor).
    struct DynamicState {
        VkViewport viewport;
        VkRect2D scissor;
        uint32_t cull, front_face, topology, restart, discard, bias_enable, bias_set;
        float bias[3];   // constant, clamp, slope
        float blend[4];
        uint32_t depth_test, depth_write, depth_compare, stencil_test;
        std::array<uint32_t, 4> stencil_op[2];   // per face: fail, pass, depth fail, compare
        std::array<uint32_t, 3> stencil_mask[2]; // per face: reference, compare mask, write mask
    };
    DynamicState dynamic_{};
    bool dynamic_valid_ = false;

    std::vector<std::unique_ptr<Target>> targets_;
    std::unordered_map<uint64_t, std::unique_ptr<Texture>> textures_;
    // Textures and shader programs by the 64 KiB pages of guest memory they
    // use, for the CPU-write and cache-invalidation notices (hundreds a frame).
    std::unordered_map<uint32_t, std::vector<Texture*>> texture_pages_;
    std::unordered_map<uint32_t, std::vector<uint64_t>> program_pages_;
    template <typename F>
    void for_pages(uint32_t address, uint64_t end, F f) {
        for (uint64_t page = address >> 16; page <= (end - 1) >> 16; ++page) f(static_cast<uint32_t>(page));
    }
    std::unordered_map<uint64_t, VkSampler> samplers_;

    shaderc_compiler* compiler_ = nullptr;
    struct ProgramEntry {
        uint64_t hash;
        latte::Program program;
        bool ok;
    };
    std::unordered_map<uint64_t, ProgramEntry> programs_;  // by address/size
    // By program and environment (null: the shader failed), and by
    // translation (shared by the environments that translate alike).
    struct KnownShader {
        const ShaderModule* module = nullptr;
        uint64_t key = 0;
        uint32_t noted = 0; // for which stage it was noted last (note_use)
    };
    std::unordered_map<uint64_t, KnownShader> shaders_;
    std::unordered_map<uint64_t, std::unique_ptr<ShaderModule>> modules_;
    std::map<std::pair<uint64_t, uint32_t>, VkPipelineLayout> layouts_; // (textures, registers), blocks
    std::unordered_map<uint64_t, std::unique_ptr<Pipeline>> pipelines_;
    VkPipelineCache pipeline_cache_ = VK_NULL_HANDLE;
    std::atomic<uint32_t> new_pipelines_{0}; // (workers count too)
    std::atomic<bool> saving_pipelines_{false}; // being written to the disk (draw.cpp: cache_writer)

    // Shaders compiled in the background (display.ini's async_shaders):
    // the compiler and the driver's pipeline compile run on workers, and
    // a draw whose pipeline is not ready yet is left out, unless leaving
    // it out could do more than delay a part of the picture (draw.cpp).
    bool async_shaders_ = false;
    JobPool jobs_;
    std::atomic<uint32_t> pipeline_jobs_{0}; // pipelines being made on workers
    // The shaders' record (draw.cpp): read at the start; on Android without "Prepare shaders before playing" its
    // pipelines made into the caches in the background.
    void prepare_recorded_shaders();
    void stop_recorded_shaders();
    std::thread recorded_shaders_;
    std::atomic<bool> recorded_shaders_stop_{false};
    // With traced light: which shaders the coming fight needs is known from the record (what its stage and its fighters
    // needed before). They are made while the title loads, on many threads, and taken into use at a frame's end: draw.cpp,
    // "ahead".
    struct Ahead;
    std::shared_ptr<Ahead> ahead_; // what is being made
    uint64_t ahead_turn_ = 0;      // of gpu/light_wait.h: which fight's
    uint64_t ahead_said_ = 0;      // and how often one was decided
    bool ahead_asked_ = false;     // it is still to be begun
    void ahead_ready();            // (the traced light starts: the record in memory, the threads)
    void ahead_end();              // (it goes: nothing more is begun or noted)
    void ahead_swap();
    bool unseen_settled();
    void ahead_begin();
    std::vector<JobPool::Ref> unseen_jobs_; // what draw_unseen() began
    std::vector<JobPool::Ref> select_jobs_; // .. for the select screen's fighters
    bool select_try_ = false;               // this picture's are those: it is not shown
    uint32_t select_token_ = 0;
    std::unordered_map<uint64_t, bool> unseen_panes_; // by the pixel shader's key: one of a fighter's, and not hair
    std::unordered_set<const Pipeline*> unseen_fades_; // whose faded forms were begun too
    uint32_t unseen_draws_ = 0, unseen_new_ = 0; // (since the last time some were left: for the log)
    double unseen_ms_ = 0, unseen_since_ = 0, unseen_there_ = 0;
    uint64_t unseen_last_ = 0;
    void ahead_work(Ahead& a);
    void ahead_shader(Ahead& a, size_t i);
    void ahead_adopt(Ahead& a);
    VkPipelineLayout ahead_layout(const ShaderModule& vs, const ShaderModule& ps);
    std::mutex ahead_layouts_mutex_;
    std::map<std::pair<uint64_t, uint32_t>, VkPipelineLayout> ahead_layouts_; // (as layouts_', for its threads)
    JobPool many_;                 // its threads, and those of `together_` below (they stay, once there)
    // And what draws need is noted for the stage and its fighters.
    uint64_t scene_picture_ = UINT64_MAX; // the last title frame with one (light_scene)
    uint32_t noting_ = 0;          // the number of this stage and these fighters; 0: nothing is noted
    KnownShader* used_shader_ = nullptr; // shader()'s last
    // The same shaders without what other draws left in the registers (plain_key(), draw.cpp), and the slots each program samples.
    std::unordered_map<uint64_t, const ShaderModule*> plain_shaders_;
    std::unordered_map<uint64_t, uint32_t> program_textures_;
    void note_use(const ShaderModule* vs, const ShaderModule* ps, const std::array<KnownShader*, 3>& known, const Pipeline* pipe, bool lit_skinned, bool stream_out);
    // More new pipelines at once for the lit scene than may be left to the workers (its first picture, of a stage no
    // record knew): all those threads make them together, not this one one after the other. The draws that need them are
    // left out, and the picture is not shown.
    bool together_ = false;        // this draw is of those
    bool together_left_ = false;   // this picture lacks some
    std::vector<JobPool::Ref> together_jobs_;
    uint32_t held_pictures_ = 0;   // so many running were not shown
    static constexpr uint32_t kMostHeld = 8;
    // (Whose job a late shader or pipeline is: the light's forms take the driver so long that the few workers would be at
    // some of them for a second.)
    JobPool& late_jobs(bool lit) { return together_ || (lit && light_making_ != nullptr) ? many_ : jobs_; }
    bool picture_held_ = false;    // the last was not
    bool finish_together();        // at a frame's end. True: it is not to be shown
    uint32_t max_late_pipelines_ = 0;        // new ones go to the workers only while there are fewer
    uint32_t frame_late_pipelines_ = 0, max_frame_late_pipelines_ = 4; // and so many a title frame
    // This draw's shaders and pipeline are made on the gpu thread, at once
    // (always without the setting; with it, see draw()).
    bool compile_inline_ = true;
    // TTT2_TRACE_SHADERS=1: what first uses cost. This frame's, on the
    // gpu thread (ms), and the totals; the workers' own time apart.
    struct ShaderCosts {
        uint32_t translated = 0, loaded = 0, compiled = 0, pipelines = 0, hits = 0, queued = 0, waits = 0, skipped = 0;
        double translate_ms = 0, load_ms = 0, compile_ms = 0, pipeline_ms = 0, hit_ms = 0, wait_ms = 0;
        void add(const ShaderCosts& o);
        bool any() const { return translated || pipelines || hits || queued || waits || skipped; }
    };
    bool trace_shaders_ = false;
    ShaderCosts frame_costs_, total_costs_;
    double trace_last_swap_ = 0, longest_frame_ = 0;
    uint64_t long_frames_[4] = {}, long_compile_frames_[4] = {}; // over 25, 33.4, 50, 100 ms; those with first-use work in them
    std::atomic<uint64_t> worker_shaders_{0}, worker_pipelines_{0}, worker_shader_us_{0}, worker_pipeline_us_{0};
    void trace_shader_frame();

    // Scan-out: the last frame copied to each scan buffer (TV, DRC).
    // The TV's and the GamePad's images. They stay in the target the title
    // copied them from until something needs them apart (scan_image) or the
    // target changes (release_scan): shown straight from the target, the TV
    // image saves a copy a frame, and the GamePad's is rarely looked at.
    struct ScanSource {
        const Target* target = nullptr;
        uint32_t width = 0, height = 0;
        uint32_t title_width = 0, title_height = 0; // (its size in the title's pixels)
        bool shown = false; // its frame went out: not kept when the target changes
    };
    ScanSource scan_source_[2];
    Image scan_[2];
    bool scan_valid_[2] = {};
    // The GamePad's own picture (gpu::gamepad_view): the target the title
    // copies to the GamePad when it is not the one it copies to the TV.
    // While nothing wants it, the draws into it alone are left out and it is
    // not copied.
    const Target* tv_target_ = nullptr;
    const Target* gamepad_target_ = nullptr;
    uint64_t gamepad_draws_ = 0; // draws left out since the last report
    const Image& scan_image(int index);
    void release_scan(const Target& t);
    void scans_shown() { scan_source_[0].shown = scan_source_[1].shown = true; }

    // Window presentation.
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchain_format_ = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchain_extent_{};
#if defined(__ANDROID__)
    VkExtent2D swapchain_window_{};  // the window's size it was made for
    VkExtent2D swapchain_logical_{}; // its picture's size the window's way round (the extent, unless turned a quarter)
    VkSurfaceTransformFlagBitsKHR turn_ = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR; // turned for the screen here
    VkPipelineLayout turn_layout_ = VK_NULL_HANDLE;
    VkPipeline turn_pipeline_ = VK_NULL_HANDLE;
#endif
    std::vector<VkImage> swapchain_images_;
    VkSemaphore acquired_ = VK_NULL_HANDLE;
    std::vector<VkSemaphore> rendered_;
#if defined(__ANDROID__)
    // Android takes the window's surface away while the app is in the
    // background (host::window_surface): nothing is shown then, and the new
    // surface it gives afterwards gets a swapchain of its own (present.cpp).
    uint64_t surface_made_ = 1;  // host::window_surface() surface_ was made for
    bool surface_lost_ = false;  // no swapchain could be made or presented to on it
    bool system_turns_ = false;  // the swapchain is the window's way, the system turns it for the screen
    bool android_surface();      // whether there is one to present to now (swap_mutex_ held)
    void lose_surface(const char* why);
#endif

    // TTT2_TRACE_FRAME=n: log every command of frame n (counted from 0).
    bool tracing() const { return frame_number_ == trace_frame_; }
    uint64_t frame_number_ = 0;
    // The title's picture that is drawn, and its moment (an extra frame's: gpu/picture_time.h).
    PictureTime picture_time() const { return PictureTime::of(frame_number_, replaying_, replay_blend_ && !view_replay_ ? replay_t_ : 1.0f); }
    uint64_t trace_frame_ = UINT64_MAX;

    // TTT2_PROFILE_AT=seconds: GPU time of every operation of one frame.
    void profile_mark(const char* what, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0);
    void profile_report();
    VkQueryPool profile_pool_ = VK_NULL_HANDLE;
    bool profiling_ = false;
    uint64_t profile_frame_ = UINT64_MAX;
    struct ProfileMark {
        const char* what;
        uint32_t a, b, c;
    };
    std::vector<ProfileMark> profile_marks_;

    // TTT2_GPU_BENCH (bench.cpp).
    struct Bench {
        enum : uint32_t { kNoDraws = 1, kNoClears = 2, kNoCopies = 4, kOnePixel = 8, kNullTextures = 16, kStreamOut = 32,
                          kSkipPass = 64, kSkipShader = 128, kOldWays = 256, kPresentCopy = 512,
                          kNoLoads = 1024, kNoStores = 2048, kNoDepthStores = 4096, kOneTriangle = 8192,
                          kSets = 16384, kDecoded = 32768, kSoCompute = 65536, kPoison = 131072, kPoisonOnly = 262144, kSoCheck = 524288, // (the last six: TTT2_GPU_AB's)
                          kGamepadView = 1048576 }; // (the GamePad's own picture drawn: gpu::gamepad_view)
        Image present_copy;
        struct Variant {
            std::string name;
            uint32_t flags = 0, pass = 0;
            uint64_t shader = 0;
        };
        struct Pass {
            uint32_t address = 0, width = 0, height = 0, draws = 0, vertices = 0;
            bool depth = false;
            uint64_t vs = 0, ps = 0;
        };
        bool on = false, done = false;
        uint32_t flags = 0, pass = UINT32_MAX, repeat = 1;
        size_t index = 0;
        uint64_t replay_start = 0;
        double started = 0, whole = 0;
        std::vector<Variant> variants;
        std::vector<Pass> passes;
        std::map<uint64_t, Pass> shaders;
    };
    Bench bench_;
    void bench_finish();
    // TTT2_GPU_AB=start[,interval[,rounds]] (bench.cpp): frames rendered
    // again the native way and each fallback's way, their TV images saved.
    bool ab_next();
    void ab_finish();
    double ab_at_ = -1;
    uint32_t ab_round_ = 0;

    // Statistics, printed every ten seconds.
    uint64_t frames_ = 0, draws_ = 0, skipped_draws_ = 0, waits_ = 0;
    double wait_seconds_ = 0, busy_seconds_ = 0;
    double busy_ever_ = 0; // (never starts again, as busy_seconds_ does every ten seconds)
    VkQueryPool busy_pool_ = VK_NULL_HANDLE; // two timestamps per slot
    double window_start_ = 0;
#if defined(__ANDROID__)
    // Android's performance hints: the frame's start and this thread's CPU
    // time then, the GPU time already reported.
    void hint_frame();
    int64_t hint_start_ns_ = 0, hint_cpu_ns_ = 0;
    double hint_busy_seconds_ = 0;
#endif
};

} // namespace cafe::gpu::vk
