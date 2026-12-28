// Ray traced shadows in place of the title's own (TTT2_RT_SHADOWS; without it,
// or 0, off, and nothing of it asked of the device). 1: the title's look, by
// rays that find what its map would hold. 2: a natural one, a small round
// light seen or not seen from the surface itself (latte/shadow_lookup.h).
//
// The title draws its shadow casters into a depth map seen from the light
// (the fighters, just skinned, and a list of stage parts it chooses), draws
// that map into a picture of mean and mean squared depth, and its scene's
// pixel shaders read the picture once each (latte/shadow_lookup.h). Here:
//
//  - each draw into the map is noted (ray_caster): the same meshes, places,
//    culling, cut-outs and depth biases, this pass's and no others;
//  - at the draw that makes the picture (ray_convert) they become
//    acceleration structures: the stage's meshes one each, kept by their
//    contents; the skinned ones anew every frame from the vertices the
//    stream-out draws just wrote; and a top level one of them all;
//  - the title's draws of the map and the picture, which nobody reads then,
//    go: they are recorded into a command buffer of their own (ray_open),
//    which is not sent (ray_leave_out);
//  - the scene's draws that read the picture get their shader with rays in
//    the read's place (ray_wanted, ray_give), which find what the map would
//    hold there: the depth of the thing nearest the light. What the title
//    makes of it, how strong, how soft by distance, is untouched.
//
// Whatever does not fit (a caster drawn in a way not known, a shader without
// the one read, a driver that cannot build from guest memory) leaves the
// title's map in use, whole: for that pass, or that shader (its picture filled
// by rays where the map was left out: ray_fill). Never both in one pixel.
// Without the memory for it, the rays are given up for good (NoMemory).
//
// An extra frame (interpolate.cpp) draws the same casters with places and a
// map matrix between two frames': the skinned meshes are the frame's, only
// the top level structure is made again.

#include "gpu/deep_snow.h"
#include "gpu/vulkan/ray_shadow_math.h"
#include "gpu/vulkan/renderer.h"
#include "gpu/vulkan/memory_watch.h"

#include "gpu/gpu.h"

#include "gpu/latte.h"
#include "latte/shadow_lookup.h"

#include "cafe/runtime.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace cafe::gpu::vk {
namespace {

using namespace latte;

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// How far before the map's front plane the rays start (world units: mm):
// what is nearer the light than that plane is drawn onto it by the title.
constexpr float kBefore = 200000.0f;
// The alpha under which the title's cut-out caster shader draws nothing.
constexpr float kCutOut = 0.1f;
constexpr uint64_t kBlock = 16u << 20;
constexpr uint64_t kUnused = 1800; // frames (30 s) after which a mesh not drawn is dropped
constexpr uint32_t kFrames = 8;    // buffers of the frames' tables, used in turn
constexpr VkBufferUsageFlags kInput = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;

// Thrown where the device has no memory for the rays' data, caught where the
// renderer calls in (ray_caster, ray_convert, ray_fill): the game goes on
// with the title's shadows.
struct NoMemory {};

// (Nothing unknown about the draws: not reported.)
constexpr char kNotNoted[] = "an extra frame whose own had no rays";

// A texture's alpha (or another component, level 0) into a buffer, a byte a texel, rows a multiple of 4 long.
constexpr char kAlphaShader[] = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 8, local_size_y = 8) in;
layout(buffer_reference, std430, buffer_reference_align = 4) writeonly buffer Out { uint w[]; };
layout(push_constant) uniform Job { uvec2 to; ivec2 size; int component; } job;
layout(set = 0, binding = 0) uniform sampler2D picture;
void main() {
    ivec2 at = ivec2(gl_GlobalInvocationID.xy);
    int words = (job.size.x + 3) / 4;
    if (at.x >= words || at.y >= job.size.y) return;
    uint packed = 0u;
    for (int i = 0; i < 4; ++i) {
        float a = texelFetch(picture, ivec2(min(at.x * 4 + i, job.size.x - 1), at.y), 0)[job.component];
        packed |= uint(clamp(a, 0.0, 1.0) * 255.0 + 0.5) << (8 * i);
    }
    Out(job.to).w[at.y * words + at.x] = packed;
}
)";

} // namespace

struct Renderer::RayShadows {
    explicit RayShadows(Context& c) : ctx(c) {}
    Context& ctx;

    // (Defined with the structures, below.)
    struct Still;
    struct Caster;
    template <typename F>
    bool together(Still& still, const std::vector<const Caster*>& casters, std::vector<bool>& in, bool replaying,
                  uint64_t frame_number, F build);

    // A buffer, or NoMemory. (TTT2_RT_NO_MEMORY=n: the n-th and all after it are refused, to try that.)
    int refuse = 0, asked = 0;
    bool no_memory = false;
    Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags, VkMemoryPropertyFlags preferred = 0) {
        Buffer b;
        if (refuse == 0 || ++asked < refuse) {
            if (preferred != 0) b = ctx.try_create_buffer(size, usage, flags | preferred);
            if (b.buffer == VK_NULL_HANDLE) b = ctx.try_create_buffer(size, usage, flags);
        }
        if (b.buffer == VK_NULL_HANDLE || ((flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && b.mapped == nullptr)) {
            ctx.destroy_buffer(b);
            throw NoMemory{};
        }
        return b;
    }

    // Buffers handed out in pieces.
    struct Arena {
        VkBufferUsageFlags usage = 0;
        VkMemoryPropertyFlags flags = 0, preferred = 0;
        ray::Pieces pieces;
        std::vector<Buffer> blocks;
    };
    ray::Pieces::Piece take(Arena& a, uint64_t size) {
        ray::Pieces::Piece p = a.pieces.take(size);
        if (!p.valid()) {
            a.blocks.push_back(buffer(std::max(kBlock, (size + 255) / 256 * 256), a.usage, a.flags, a.preferred));
            a.pieces.add_block(a.blocks.back().size);
            p = a.pieces.take(size);
        }
        return p;
    }
    static VkDeviceAddress at(const Arena& a, const ray::Pieces::Piece& p) { return a.blocks[p.block].address + p.offset; }
    uint8_t* written_at(const ray::Pieces::Piece& p) { return data.blocks[p.block].mapped + p.offset; }

    struct Structure {
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        VkDeviceAddress address = 0;
        ray::Pieces::Piece memory;
    };
    // An index list as triangles, by the contents of the title's.
    struct Indices {
        std::vector<uint32_t> triangles;
        uint32_t first = 0, last = 0; // vertices
        ray::Pieces::Piece memory;
        uint64_t used = 0;
    };
    Indices* list_of(const Registers& regs, const Draw& d, VkPrimitiveTopology topology, bool restart, uint64_t& key);
    // Coordinates in the texture at the triangles' corners.
    struct Corners {
        ray::Pieces::Piece memory;
        uint64_t used = 0;
    };
    // A stage mesh: its structure, and what it is to be built from until it is.
    struct Mesh {
        Structure structure;
        ray::Pieces::Piece vertices, indices;
        uint32_t vertex_count = 0, solid = 0, tested = 0; // (triangles: those, then those)
        uint32_t stride = 12;
        bool brief = false; // another one in the next frame, may be: it goes soon
        uint64_t used = 0;
    };
    // Stage parts that keep their places to each other (all but what moves by
    // itself), together in one structure: rays cross one tree, not a hundred
    // that overlap. For each way of being met (culling, bias).
    struct Part {
        Mesh* mesh = nullptr;
        ray::Matrix place{}; // in the first part's space
    };
    struct Still {
        std::vector<Part> parts;  // built
        Structure structure;
        std::vector<Part> last;   // the last frame's, all of them
        uint32_t frames = 0;      // for so many frames the same ones have not moved
        uint64_t steady = 0, used = 0; // (a hash of which)
        std::unordered_map<const Mesh*, uint64_t> movers; // parts that did move: left alone up to this frame
    };
    struct Alpha {
        uint64_t loaded = 0; // of the texture
        ray::Pieces::Piece memory;
        uint32_t width = 0, height = 0;
        VkImageView view = VK_NULL_HANDLE;
        int component = 3;
        bool copied = false;
        // Read back once, to know which triangles never meet its holes.
        Buffer back;
        uint64_t back_value = 0;
        bool known = false;
        ray::AlphaBlocks blocks;
        uint64_t used = 0;
    };
    // The triangles of a cut-out mesh where its texture is solid all over,
    // then those where it is not; those where it is empty all over left out.
    struct Split {
        std::vector<uint32_t> triangles;
        uint32_t solid = 0, tested = 0;
        ray::Pieces::Piece memory, corners; // (corners: of the tested ones)
        uint64_t used = 0;
    };
    // How a caster's vertex shader finds a vertex, by the shader.
    struct Layout {
        bool ok = false, skinned = false, placed = false;
        uint32_t position = 0, position_offset = 0; // vertex buffer, bytes
        uint32_t corner = UINT32_MAX, corner_offset = 0;
        bool moving = false; // it moves the coordinates (constants 4 and 8)
        uint32_t color = UINT32_MAX, color_offset = 0; // four half floats
    };
    // (kSwayed: cut out by a texture that a second one moves, leaves in the wind.)
    enum class Pixels : uint8_t { kUnknown, kSolid, kCutOut, kCutOutMoved, kSwayed };

    struct Caster {
        uint32_t draw = 0;
        Indices* indices = nullptr;
        Mesh* mesh = nullptr;          // null: skinned
        VkDeviceAddress vertices = 0;  // skinned: vertex 0's position
        VkDeviceAddress buffer = 0;    // (that one's, where it starts)
        uint32_t stride = 0;
        // Its triangles in turn: `solid` that block, `tested` against its
        // texture; and where their indices (skinned) and coordinates are.
        uint32_t solid = 0, tested = 0;
        const ray::Pieces::Piece* triangles = nullptr;
        const ray::Pieces::Piece* corners = nullptr;
        Alpha* alpha = nullptr;
        Alpha* sway[2] = {}; // the alpha and the green of the texture that moves its coordinates
        uint32_t wrap = 0;
        float moved[2] = {};
        ray::Matrix world{};
        float bias = 0;
        uint8_t cull = 0; // 1 front, 2 back (the title's bits)
        bool counter_clockwise = true, up = true;
        // For the traced light: which of the title's draws it is, its vertices'
        // buffer, and whether it is a fighter's hair (seen at its scene's draw).
        uint32_t index_address = 0, index_count = 0, base_vertex = 0;
        uint64_t buffer_size = 0;
        bool hair = false;
        bool person = false; // the stage's; then:
        VkImageView picture = VK_NULL_HANDLE;
        VkDeviceAddress corners_at = 0;
        uint32_t corner_stride = 0;
        bool loose = false; // a broken piece of the stage (ray_loose)
        bool snow = false;  // and of those: a block of the deep snow
    };
    std::vector<Caster> loose, loose_next; // those of the last frame; those this one has drawn so far
    uint64_t loose_frame = 0;
    std::vector<std::pair<uint32_t, bool>> entries; // the casters' table: which of `casters`, and whether its cut-out triangles
    std::vector<GroundTile> ground; // the stage's field, behind them: kGround + a tile's number x kGroundParts + its part's
    static constexpr uint32_t kGround = 1u << 31, kGroundParts = 64;
    std::unordered_map<uint64_t, uint64_t> hair;    // draws of hair, by indices' address and number: the last frame
    struct Drawn {
        uint64_t solid = 0, blended = 0; // the last frame that drew it so
    };
    std::unordered_map<uint64_t, Drawn> drawn;      // a fighter's draws, with the traced light, by the same

    PFN_vkGetAccelerationStructureBuildSizesKHR sizes = nullptr;
    PFN_vkCreateAccelerationStructureKHR create = nullptr;
    PFN_vkDestroyAccelerationStructureKHR destroy = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR address = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR build = nullptr;

    uint32_t rays = 1;
    float spread = 1.5f; // of the title's map's texels to each side: the width of its own blur
    bool shadows = false; // (else for the traced light alone)
    bool share = false;  // one ray a pixel, each quad's four together
    float alike = 0.001f;
    latte::RayLook look = latte::RayLook::kTitles;
    // kNatural (latte::RayFrame):
    float light_size = 0.0f;
    uint32_t samples = 4;
    float start[2][4] = {}, lift = 0, fade = 0, strands = 0;
    std::vector<VkDeviceAddress> skinned_vertices; // this pass's skinned casters' buffers, in order
    bool statistics = false;
    uint32_t scratch_alignment = 256;

    Arena data, structures;
    Buffer scratch;
    std::unordered_map<uint64_t, Indices> indices;
    std::unordered_map<uint64_t, Corners> corners;
    std::unordered_map<uint64_t, Mesh> meshes;
    std::map<std::pair<const Texture*, int>, Alpha> alphas; // by component
    std::unordered_map<uint64_t, Split> splits;
    std::vector<Alpha*> to_copy;
    uint64_t blocks_frame = 0; // the last frame that looked through a texture (one a frame: it takes a moment)
    std::unordered_map<const ShaderModule*, Layout> layouts;
    std::unordered_map<const ShaderModule*, Pixels> pixels;
    std::map<std::array<uint32_t, 4>, Still> stills;
    ray::Matrix still_world{}; // where the one just looked at stands
    // Skinned meshes, a structure for each way they are placed and culled.
    std::vector<Structure> skinned;
    uint64_t skinned_of = 0; // what they were built from
    uint64_t skinned_frame = UINT64_MAX;
    Structure top;

    // What can go once the GPU finished with a submission.
    struct Gone {
        uint64_t value;
        Structure structure;
        ray::Pieces::Piece data;
        Buffer buffer;
    };
    std::vector<Gone> gone;

    struct Frame {
        Buffer buffer;
        uint64_t value = 0;
        uint64_t instances_at = 0; // (for ray_check)
        uint32_t instances = 0, entries = 0;
    };
    Frame frames[kFrames];
    uint32_t frame = 0;

    // The map being drawn: its casters since its last clear.
    const Target* map = nullptr;
    ray::Matrix matrix{};
    bool matrix_set = false;
    std::vector<Caster> casters;
    const char* failed = nullptr; // why the title's map stays in use
    // The stage's people (the traced light alone): the title draws them into no
    // shadow map. What the scene's draws of them showed the last time; their
    // vertices are written before the map is drawn, in one order, at an address
    // of its own each frame: known again as the n-th writing of so many.
    struct Written {
        uint32_t address, stride, vertices;
    };
    std::vector<Written> written;
    uint64_t written_frame = UINT64_MAX;
    struct Person {
        uint32_t stride = 0, vertices = 0, nth = 0; // the writing
        uint32_t index_address = 0, index_count = 0, base_vertex = 0;
        uint64_t indices = 0; // (their list's key)
        uint8_t cull = 0;
        bool counter_clockwise = true, up = true;
        ray::Matrix place{};  // in the stage
        uint32_t picture[7] = {};
        uint32_t corners = 0, corner_stride = 0, corner_bytes = 0; // (guest memory)
        uint64_t seen = 0;
        size_t shown = 0; // which of the stage's places the title showed then
    };
    std::vector<Person> people;
    std::vector<Caster> cast_people; // this frame's: its extra frames have them again
    std::vector<Person> cast_as;
    uint64_t cast_frame = UINT64_MAX;

    // The title frame's, for its extra frames, by their place among its draws.
    // (Only of the frame right before: ray_note.)
    uint64_t noted_frame = UINT64_MAX;
    std::unordered_map<uint32_t, Caster> noted;

    // The picture the rays stand in for: its target; null: none (yet).
    const Target* picture = nullptr;
    ray::ThisPass structures_of;  // the pass they were built in,
    uint64_t built_frame = 0;     // and its frame
    // The map's draws in a command buffer of their own: since which of the
    // renderer's other work (side_work_); and whether they were left out, so
    // that the picture holds nothing of this pass.
    bool open = false, left_out = false, keep_map = false;
    uint64_t open_side_work = 0;
    Buffer fill_texels;
    VkPipelineLayout fill_layout = VK_NULL_HANDLE;
    VkPipeline fill_pipeline = VK_NULL_HANDLE;

    VkDescriptorSetLayout alpha_set = VK_NULL_HANDLE;
    VkPipelineLayout alpha_layout = VK_NULL_HANDLE;
    VkPipeline alpha_pipeline = VK_NULL_HANDLE;
    VkSampler alpha_sampler = VK_NULL_HANDLE;

    // The builds' time on the GPU, and what there was.
    static constexpr uint32_t kTimed = 16;
    VkQueryPool queries = VK_NULL_HANDLE;
    bool query_written[kTimed] = {};
    uint32_t query_next = 0;
    double window = 0, gpu_ms = 0, gpu_max = 0, cpu_ms = 0, cpu_max = 0, note_ms = 0;
    uint64_t timed = 0, builds = 0, casters_seen = 0, replaced = 0, on_skinned = 0, kept = 0, new_meshes = 0, failures = 0, left = 0, fills = 0, solid = 0, tested = 0, instances = 0;
    uint64_t swept = 0;
};

void Renderer::ray_start() {
    if (!ctx_.ray_query || rays_ != nullptr) return;
    if (!ray_shadows_asked() && !ray_light_asked()) return; // (the device can, and nobody wants it: Context::init)
    auto x = std::make_unique<RayShadows>(ctx_);
    const auto load = [&](auto& f, const char* name) {
        f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(vkGetDeviceProcAddr(ctx_.device, name));
        return f != nullptr;
    };
    if (!load(x->sizes, "vkGetAccelerationStructureBuildSizesKHR") || !load(x->create, "vkCreateAccelerationStructureKHR") ||
        !load(x->destroy, "vkDestroyAccelerationStructureKHR") ||
        !load(x->address, "vkGetAccelerationStructureDeviceAddressKHR") ||
        !load(x->build, "vkCmdBuildAccelerationStructuresKHR")) {
        std::fprintf(stderr, "ttt2: GPU: no ray traced shadows: the driver lacks the structures' commands\n");
        return;
    }
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    properties.pNext = &limits;
    vkGetPhysicalDeviceProperties2(ctx_.physical, &properties);
    x->scratch_alignment = std::max(limits.minAccelerationStructureScratchOffsetAlignment, 256u);
    if (const char* n = std::getenv("TTT2_RT_RAYS")) x->rays = std::atoi(n) >= 4 ? 4 : 1;
    if (const char* s = std::getenv("TTT2_RT_SPREAD")) x->spread = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 8.0f);
    // One ray a pixel is shared by four where the device can (TTT2_RT_SHARE=0: each its own).
    VkPhysicalDeviceSubgroupProperties subgroups{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    properties.pNext = &subgroups;
    vkGetPhysicalDeviceProperties2(ctx_.physical, &properties);
    const char* share = std::getenv("TTT2_RT_SHARE");
    x->share = x->rays == 1 && !(share != nullptr && *share == '0') && (subgroups.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) &&
               (subgroups.supportedOperations & VK_SUBGROUP_FEATURE_QUAD_BIT);
    if (x->share) x->alike = 9.0f; // (never: what it costs is more than its finer edges show)
    if (const char* s = std::getenv("TTT2_RT_ALIKE")) x->alike = static_cast<float>(std::atof(s));
    const auto number = [](const char* name, float standard, float least, float most) {
        const char* v = std::getenv(name);
        return v != nullptr && *v != '\0' ? std::clamp(static_cast<float>(std::atof(v)), least, most) : standard;
    };
    // (For the traced light alone, ray_light.cpp: the structures of what moves, everything where it is.)
    x->shadows = ray_shadows_asked();
    if (!x->shadows) {
        x->look = RayLook::kNatural;
    } else if (std::atoi(std::getenv("TTT2_RT_SHADOWS")) >= 2) {
        if (x->share) x->look = RayLook::kNatural;
        else std::fprintf(stderr, "ttt2: GPU: the natural look of the shadows needs shared rays: the game's look by rays\n");
    }
    // How wide the light is, in degrees (the sun is half a degree); how far
    // from the surface what is in the way begins to count, in world units
    // (mm): on fighters for fighters, and for the stage's parts everywhere.
    x->light_size = std::tan(number("TTT2_RT_LIGHT_WIDTH", 2.0f, 0.0f, 20.0f) * 0.5f * 3.14159265f / 180.0f);
    x->samples = static_cast<uint32_t>(number("TTT2_RT_SAMPLES", 4, 1, 32));
    const float body = number("TTT2_RT_START_BODY", 15.0f, 0.0f, 2000.0f), stage = number("TTT2_RT_START_STAGE", 400.0f, 0.0f, 2000.0f);
    const float starts[2][4] = {{0.25f * stage, stage, 1.0f, 6.0f}, {5.0f, 30.0f, 0.2f * body, body}};
    std::memcpy(x->start, starts, sizeof(starts));
    x->lift = number("TTT2_RT_LIFT", 15.0f, 0.0f, 500.0f);
    x->fade = number("TTT2_RT_FADE", 0.25f, 0.001f, 1.0f);
    x->strands = number("TTT2_RT_HAIR", 0.5f, 0.0f, 1.0f);
    if (const char* n = std::getenv("TTT2_RT_NO_MEMORY")) x->refuse = std::atoi(n);
    x->keep_map = std::getenv("TTT2_RT_KEEP_MAP") != nullptr;
    x->statistics = std::getenv("TTT2_RT_STATS") != nullptr;
    x->data.usage = kInput | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    x->data.flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    x->data.preferred = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    x->structures.usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    x->structures.flags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * RayShadows::kTimed;
    VK_CHECK(vkCreateQueryPool(ctx_.device, &qci, nullptr, &x->queries));
    if (x->shadows) std::fprintf(stderr, "ttt2: GPU: ray traced shadows in place of the game's (%s look, %u ray%s a pixel%s)\n",
                 x->look == RayLook::kNatural ? "a natural" : "its own", x->rays, x->rays == 1 ? "" : "s",
                 x->share ? ", shared by four, more at edges" : "");
    rays_ = x.release();
}

void Renderer::ray_stop() {
    if (rays_ == nullptr) return;
    RayShadows& x = *rays_;
    wait_value(submitted_); // (not for the whole device: a room may be traced on a queue of its own)
    const auto structure = [&](RayShadows::Structure& s) {
        if (s.handle == VK_NULL_HANDLE) return;
        if (memory_watched() != 0) living_memory().structure_dead(s.address);
        x.destroy(ctx_.device, s.handle, nullptr);
    };
    for (auto& [key, m] : x.meshes) structure(m.structure);
    for (auto& [key, m] : x.stills) structure(m.structure);
    for (auto& s : x.skinned) structure(s);
    for (auto& g : x.gone) {
        structure(g.structure);
        ctx_.destroy_buffer(g.buffer);
    }
    structure(x.top);
    for (RayShadows::Arena* a : {&x.data, &x.structures}) {
        for (Buffer& b : a->blocks) ctx_.destroy_buffer(b);
    }
    for (auto& f : x.frames) ctx_.destroy_buffer(f.buffer);
    for (auto& [t, a] : x.alphas) ctx_.destroy_buffer(a.back);
    ctx_.destroy_buffer(x.scratch);
    ctx_.destroy_buffer(x.fill_texels);
    if (x.fill_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(ctx_.device, x.fill_pipeline, nullptr);
        vkDestroyPipelineLayout(ctx_.device, x.fill_layout, nullptr);
    }
    vkDestroyQueryPool(ctx_.device, x.queries, nullptr);
    if (x.alpha_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(ctx_.device, x.alpha_pipeline, nullptr);
        vkDestroyPipelineLayout(ctx_.device, x.alpha_layout, nullptr);
        vkDestroyDescriptorSetLayout(ctx_.device, x.alpha_set, nullptr);
        vkDestroySampler(ctx_.device, x.alpha_sampler, nullptr);
    }
    delete rays_;
    rays_ = nullptr;
}

// Given up for the rest of the session: what was recorded may use the data, so
// it goes first; from here on every pass is the title's.
void Renderer::ray_give_up(const char* why) {
    std::fprintf(stderr, "ttt2: GPU: ray traced shadows: %s: off from here on, the game's own shadows instead\n", why);
    // (A caster's draw may be half way, its indices in the upload ring already.)
    const uint32_t touched = chunks_touched_, video_touched = video_chunks_touched_;
    submit(false);
    chunks_touched_ = touched;
    video_chunks_touched_ = video_touched;
    ray_stop();
}

void Renderer::ray_forget(const Target* t) {
    if (rays_->map == t) {
        rays_->map = nullptr;
        rays_->casters.clear();
        rays_->matrix_set = false;
    }
    if (rays_->picture == t) {
        rays_->picture = nullptr;
        rays_->left_out = false;
    }
}

// ----------------------------------------------------------------- casters

// The map cleared: what it held casts no more.
void Renderer::ray_cleared(const Target* depth) {
    RayShadows& x = *rays_;
    if (x.map != depth) return;
    x.casters.clear();
    x.matrix_set = false;
    x.failed = nullptr;
}

// Whether a draw into `depth` alone may be a shadow caster's: a square depth
// buffer of the title's own size (never one of the screen's).
bool Renderer::ray_map(const Target* depth) const {
    return depth != nullptr && depth->format == 0x80E && depth->pitch == depth->height && !depth->scale.upscaled();
}

// Before the first draw into the map of a pass: what was recorded goes, and
// the map's draws come into a command buffer of their own.
void Renderer::ray_open() {
    RayShadows& x = *rays_;
    if (x.open || x.keep_map) return;
    submit(false);
    x.open = true;
    x.open_side_work = side_work_;
}

bool Renderer::ray_opened() const { return rays_->open; }

// A draw that is not the map's comes between its draws and the picture's: the
// command buffer holds more than the map now, and is sent. (A fighter's
// skinning thrown away with it would leave last frames' vertices in its
// buffer: other meshes' where the draws changed.)
void Renderer::ray_other_draw(bool stream_out) {
    RayShadows& x = *rays_;
    if (side_work_ == x.open_side_work) {
        static const bool told = std::getenv("TTT2_STRETCH_CHECK") != nullptr;
        static uint32_t lines = 0;
        if (told && lines++ < 200) {
            std::fprintf(stderr, "ttt2: stretch check: frame %llu, battle %u: a draw of another kind among the shadow map's%s\n",
                         static_cast<unsigned long long>(frame_number_), gpu::shown_fight_frame(), stream_out ? ": SKINNING" : "");
        }
        ++side_work_;
    }
}

// The map's draws thrown away, if the command buffer holds nothing else (a
// texture loaded on the way, an image made); false: they are sent.
bool Renderer::ray_leave_out() {
    RayShadows& x = *rays_;
    if (!x.open || side_work_ != x.open_side_work) return false;
    if (!recording_) return true;
    if (rendering_) vkCmdEndRendering(cmd_);
    rendering_ = false;
    VK_CHECK(vkEndCommandBuffer(cmd_));
    Slot& slot = slots_[slot_];
    slot.value = 0; // (never sent: nothing to wait for, no time of it)
    if (!slot.descriptors.pools.empty()) reset_descriptor_pools(slot.descriptors);
    recording_ = false;
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
    chunks_touched_ = video_chunks_touched_ = 0;
    return true;
}

// Whether a draw turns the map into the picture (one square of the map's
// size, from the map alone): by what its registers name, its textures not
// touched yet.
bool Renderer::ray_converts(const Registers& regs, const Draw& d, const Target* color, uint32_t color_count,
                            const Target* depth) const {
    const RayShadows& x = *rays_;
    if (x.map == nullptr || color == nullptr || color_count != 1 || depth != nullptr || d.count > 4 ||
        color->pitch != x.map->pitch || color->height != x.map->height || color->image.format != VK_FORMAT_R8G8B8A8_UNORM) {
        return false;
    }
    const uint32_t base = kResourceBase + resource::kPsTexture * resource::kWords * 4;
    return (regs[base + 24] >> 30) == (resource::kTypeValidTexture >> 30) &&
           ((regs[base + 8] << 8) & ~0x700u) == (x.map->address & ~0x700u);
}

void Renderer::ray_caster(const Registers& regs, const Draw& d, const ShaderModule* vs, const ShaderModule* ps,
                          const abi::DrawConstants& dc, const uint32_t* vb_address, const Target* depth, bool plain,
                          VkPrimitiveTopology topology, bool restart, uint32_t draw_index) {
    try {
        ray_note(regs, d, vs, ps, dc, vb_address, depth, plain, topology, restart, draw_index);
    } catch (const NoMemory&) {
        ray_give_up("no memory for a caster");
    }
}

// The draw's index list as triangles (guest memory); null: of no known form.
Renderer::RayShadows::Indices* Renderer::RayShadows::list_of(const Registers& regs, const Draw& d, VkPrimitiveTopology topology, bool restart, uint64_t& key) {
    const uint32_t type = regs[reg::VGT_DMA_INDEX_TYPE], swap = (type >> 2) & 3;
    const bool wide = type & 1;
    if (wide && swap == 1) return nullptr;
    const uint32_t marker = regs[reg::VGT_MULTI_PRIM_IB_RESET_INDX];
    const uint8_t* source = guest_pointer(d.index_address);
    const uint32_t how[4] = {type, static_cast<uint32_t>(topology), restart, restart ? marker : 0};
    key = ray::hash(source, size_t{d.count} * (wide ? 4 : 2), ray::hash(how, sizeof(how)));
    Indices& list = indices[key];
    if (!list.memory.valid() && list.used == 0) {
        std::vector<uint32_t> in(d.count);
        for (uint32_t i = 0; i < d.count; ++i) {
            uint32_t v;
            if (wide) {
                std::memcpy(&v, source + 4 * size_t{i}, 4);
                if (swap == 2) v = __builtin_bswap32(v);
            } else {
                uint16_t h;
                std::memcpy(&h, source + 2 * size_t{i}, 2);
                v = swap != 0 ? static_cast<uint16_t>((h >> 8) | (h << 8)) : h;
            }
            in[i] = restart && v == marker ? 0xFFFFFFFFu : v;
        }
        list.triangles = ray::triangles(in, topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST    ? ray::Topology::kList
                                            : topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP ? ray::Topology::kStrip
                                                                                               : ray::Topology::kFan,
                                        restart);
        if (!list.triangles.empty()) {
            const auto [lo, hi] = std::minmax_element(list.triangles.begin(), list.triangles.end());
            list.first = *lo;
            list.last = *hi;
        }
    }
    return &list;
}

// Something that broke off the stage and flies or lies about, a draw of the
// scene: the title's shadow map does not have it, and the traced light's room
// has not either. It stands in the light's way in the next frame, where it is
// now.
void Renderer::ray_loose(const Draw& d, const abi::DrawConstants& dc, const uint32_t* vb_address, const float* world) {
    if (rays_ == nullptr || rays_->no_memory || replaying_) return;
    RayShadows& x = *rays_;
    if (x.loose_frame != frame_number_) {
        x.loose_frame = frame_number_;
        x.loose_next.clear();
    }
    const abi::Buffer& b = dc.vb[0];
    if (x.loose_next.size() >= 256 || d.count > 65536 || b.stride < 12 || vb_address[0] == 0) return;
    const bool snow = d.source == Draw::kAuto; // (a strip as it lies there)
    if (!snow && !guest_memory_committed(d.index_address, d.count * 2)) return;
    try {
        const uint8_t* const source = snow ? nullptr : guest_pointer(d.index_address);
        constexpr uint32_t kLoose[2] = {0x4C4F4F53, 1};
        const uint64_t index_key = snow ? ray::hash(&d.count, sizeof(d.count), ray::hash(kLoose, 4)) : ray::hash(source, size_t{d.count} * 2, ray::hash(kLoose, sizeof(kLoose)));
        RayShadows::Indices& list = x.indices[index_key];
        if (list.used == 0) { // (a strip with cuts, high byte first: as every mesh of a stage)
            std::vector<uint32_t> in(d.count);
            for (uint32_t i = 0; i < d.count; ++i) {
                const uint32_t v = snow ? i : uint32_t{source[2 * size_t{i}]} << 8 | source[2 * size_t{i} + 1];
                in[i] = v == 0xFFFF ? 0xFFFFFFFFu : v;
            }
            list.triangles = ray::triangles(in, ray::Topology::kStrip, true);
            if (!list.triangles.empty()) {
                const auto [lo, hi] = std::minmax_element(list.triangles.begin(), list.triangles.end());
                list.first = *lo;
                list.last = *hi;
            }
        }
        list.used = frame_number_;
        if (list.triangles.empty()) return;
        const uint64_t from = (uint64_t{list.first} + dc.base_vertex) * b.stride, to = (uint64_t{list.last} + dc.base_vertex) * b.stride + 12;
        if (to > b.size || !guest_memory_committed(vb_address[0], static_cast<uint32_t>(to))) return;
        const uint8_t* const at = guest_pointer(vb_address[0]) + from;
        const uint64_t what[2] = {b.stride, 2};
        RayShadows::Mesh& mesh = x.meshes[ray::hash(at, size_t{list.last - list.first} * b.stride + 12, ray::hash(what, sizeof(what), index_key))];
        if (mesh.vertex_count == 0) {
            const uint32_t count = list.last - list.first + 1;
            mesh.stride = snow ? 32 : 12;
            mesh.brief = snow;
            mesh.vertices = x.take(x.data, uint64_t{count} * mesh.stride);
            mesh.indices = x.take(x.data, list.triangles.size() * 4);
            mesh.solid = static_cast<uint32_t>(list.triangles.size() / 3);
            uint32_t* p = reinterpret_cast<uint32_t*>(x.written_at(mesh.vertices));
            if (snow) {
                const std::vector<float> shaped = deep_snow::shaped(at, count, list.triangles);
                std::memcpy(p, shaped.data(), shaped.size() * sizeof(float));
            }
            for (uint32_t v = 0; !snow && v < count; ++v) {
                uint32_t w[3];
                std::memcpy(w, at + size_t{v} * b.stride, 12);
                for (const uint32_t k : w) *p++ = __builtin_bswap32(k);
            }
            uint32_t* i = reinterpret_cast<uint32_t*>(x.written_at(mesh.indices));
            for (const uint32_t v : list.triangles) *i++ = v - list.first;
            mesh.vertex_count = count;
        }
        mesh.used = frame_number_;
        RayShadows::Caster c;
        std::memcpy(c.world.data(), world, 64);
        c.indices = &list;
        c.mesh = &mesh;
        c.solid = mesh.solid;
        c.index_address = d.index_address;
        c.index_count = d.count;
        c.loose = true;
        c.snow = snow;
        x.loose_next.push_back(c);
    } catch (const NoMemory&) {
        ray_give_up("no memory for a broken piece");
    }
}

void Renderer::ray_note(const Registers& regs, const Draw& d, const ShaderModule* vs, const ShaderModule* ps,
                        const abi::DrawConstants& dc, const uint32_t* vb_address, const Target* depth, bool plain,
                        VkPrimitiveTopology topology, bool restart, uint32_t draw_index) {
    RayShadows& x = *rays_;
    const double start = now_ms();
    if (x.map != depth) {
        x.map = depth;
        x.casters.clear();
        x.matrix_set = false;
        x.failed = nullptr;
    }
    if (x.picture != nullptr) x.picture = nullptr; // (a new map: the last one's rays are over)
    if (x.failed != nullptr) return;
    const auto give_up = [&](const char* why) { x.failed = why; };
    if (!replaying_ && x.noted_frame != frame_number_) {
        x.noted_frame = frame_number_;
        x.noted.clear();
    }

    // Its constants (as the draw reads them: an extra frame's blended).
    const auto constants = [&](uint32_t bank, uint32_t first, uint32_t count, float* out) {
        const abi::Buffer& b = dc.vs_cb[bank];
        DeviceBytes at;
        if (b.size < 16 * (first + count) ||
            !locate_bytes((b.address_lo | uint64_t{b.address_hi} << 32) + 16 * first, 16 * count, at) || at.host == nullptr) {
            return false;
        }
        std::memcpy(out, at.host, 16 * count);
        return true;
    };
    auto known = x.layouts.find(vs);
    if (known == x.layouts.end()) {
        RayShadows::Layout l;
        // The caster shaders read the light's matrix (block 3), the depth's
        // scale and offset (7) and its bias (8), and where the mesh is not
        // in the world already, its matrix (2). One moves the coordinates in
        // the texture as well (4).
        const uint32_t banks = vs->info.constant_bank_mask;
        l.moving = banks == 0x19Cu;
        l.placed = banks == 0x18Cu || l.moving;
        uint64_t hash = 0;
        const Program* fetch = program(regs[reg::SQ_PGM_START_FS] << 8, regs[reg::SQ_PGM_START_FS + 4] << 3, hash);
        if ((banks == 0x188u || l.placed) && fetch != nullptr) {
            // The first attribute is the position, the second the coordinates in the texture.
            std::vector<VtxInstruction> reads;
            for (const auto& clause : fetch->vtx_clauses) reads.insert(reads.end(), clause.begin(), clause.end());
            for (const VtxInstruction& v : reads) {
                const uint32_t buffer = v.buffer_id - 160;
                if (buffer >= 16 || vs->info.vb_extent[buffer] == 0 || v.src_gpr != 0 || v.src_rel || v.src_sel_x != 0) continue;
                if (v.data_format == 0x30 && v.endian == 2 && !l.ok) { // three floats, big-endian: the title's own
                    l.ok = true;
                    l.position = buffer;
                    l.position_offset = v.offset;
                } else if (v.data_format == 0x23 && v.endian == 0 && !l.ok) { // four, as the GPU wrote them
                    l.ok = l.skinned = true;
                    l.position = buffer;
                    l.position_offset = v.offset;
                } else if (v.data_format == 0x10 && v.endian == 1 && l.corner == UINT32_MAX) { // two half floats
                    l.corner = buffer;
                    l.corner_offset = v.offset;
                } else if (v.data_format == 0x20 && v.endian == 1 && l.color == UINT32_MAX) { // four half floats
                    l.color = buffer;
                    l.color_offset = v.offset;
                }
            }
        }
        known = x.layouts.emplace(vs, l).first;
    }
    const RayShadows::Layout& layout = known->second;
    // (The traced light has the stage in its room.)
    if (light_on() && layout.ok && !layout.skinned) return;
    if (!layout.ok) return give_up("a caster's vertex shader");

    ray::Matrix matrix, world{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float depth_scale[4], bias[4];
    if (!constants(3, 0, 4, matrix.data()) || !constants(7, 22, 1, depth_scale) || !constants(8, 42, 1, bias) ||
        (layout.placed && !constants(2, 0, 4, world.data()))) {
        return give_up("a caster's constants");
    }
    if (depth_scale[0] != 1.0f || depth_scale[1] != 0.0f) return give_up("a caster's depth scale");
    if (world[3] != 0 || world[7] != 0 || world[11] != 0 || world[15] != 1) return give_up("a caster's place");
    if (!x.matrix_set) {
        x.matrix = matrix;
        x.matrix_set = true;
    } else if (std::memcmp(&matrix, &x.matrix, sizeof(matrix)) != 0) {
        // (An extra frame blends each draw's own copy of it: the same but for rounding.)
        for (int i = 0; i < 16; ++i) {
            if (std::abs(matrix[i] - x.matrix[i]) > 1e-3f * std::max(1.0f, std::abs(x.matrix[i]))) return give_up("two lights in a map");
        }
    }

    RayShadows::Caster c;
    if (replaying_) {
        // (The frame it belongs to had none noted, the light being off when its map was
        // drawn: what is there is a former frame's, or a former fight's, long gone.)
        if (x.noted_frame + 1 != frame_number_) return give_up(kNotNoted);
        const auto it = x.noted.find(draw_index);
        if (it == x.noted.end()) return give_up("an extra frame's caster");
        c = it->second;
        if (c.solid + c.tested == 0) return;
        c.world = world;
        if (layout.skinned) c.buffer = dc.vb[layout.position].address_lo | uint64_t{dc.vb[layout.position].address_hi} << 32; // (its draws may read a copy)
        x.casters.push_back(c);
        x.note_ms += now_ms() - start;
        return;
    }
    c.draw = draw_index;
    c.world = world;
    c.bias = bias[2];
    c.index_address = d.index_address;
    c.index_count = d.count;
    c.base_vertex = dc.base_vertex;
    c.hair = x.hair.contains(uint64_t{d.index_address} << 32 | d.count);
    const uint32_t mode = regs[reg::PA_SU_SC_MODE_CNTL];
    c.cull = mode & 3;
    // (Nothing of it is ever drawn: an extra frame has to know that too.)
    const auto nothing = [&] {
        if (logging_) x.noted[draw_index] = RayShadows::Caster{};
    };
    if (c.cull == 3) return nothing();
    // (Glass stands in no light's way: neither the lamps', nor what it lies on.)
    if (light_on() && ray_see_through(d)) return nothing();
    c.counter_clockwise = !((mode >> 2) & 1);
    c.up = std::bit_cast<float>(regs[reg::PA_CL_VPORT_XSCALE_0 + 8]) < 0;

    auto pixels = x.pixels.find(ps);
    if (pixels == x.pixels.end()) {
        RayShadows::Pixels p = RayShadows::Pixels::kUnknown;
        if (ps->info.texture_mask == 0) p = RayShadows::Pixels::kSolid;
        else if (ps->info.glsl.find("0x3DCCCCCDu") != std::string::npos) { // (the limit)
            const auto reads = [&](const char* what) { return ps->info.glsl.find(what) != std::string::npos; };
            constexpr const char* kFirst = "texture(tex0, vec2(intBitsToFloat(R[1].x), intBitsToFloat(R[1].y)))";
            if (ps->info.texture_mask == 1) p = reads(kFirst) ? RayShadows::Pixels::kCutOutMoved : RayShadows::Pixels::kCutOut;
            // (Its first read, at the moved coordinates, moves the plain ones, which lie behind them in the same input.)
            if (ps->info.texture_mask == 3 && reads("texture(tex1, vec2(intBitsToFloat(R[1].x), intBitsToFloat(R[1].y)))") &&
                reads("intBitsToFloat(R[1].z)") && reads("intBitsToFloat(R[1].w)") && reads("intBitsToFloat(R[0].w)") && reads(kFirst)) {
                p = RayShadows::Pixels::kSwayed;
            }
        }
        pixels = x.pixels.emplace(ps, p).first;
    }
    if (pixels->second == RayShadows::Pixels::kUnknown) return give_up("a caster's pixel shader");
    const bool cut_out = pixels->second != RayShadows::Pixels::kSolid, swayed = pixels->second == RayShadows::Pixels::kSwayed;
    if (layout.moving && (swayed || pixels->second == RayShadows::Pixels::kCutOutMoved)) {
        float by[4], turn[4];
        if (!constants(8, 4, 1, by) || !constants(4, 26, 1, turn)) return give_up("a caster's moving texture");
        for (int i = 0; i < 2; ++i) c.moved[i] = by[i] + turn[i] * by[2];
    }

    // Its triangles.
    if (!plain || d.source != Draw::kIndexBuffer || d.host_indices != nullptr || d.num_instances > 1 ||
        (topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST &&
         topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN)) {
        return give_up("a caster without an index buffer");
    }
    uint64_t index_key = 0;
    RayShadows::Indices* const listed = x.list_of(regs, d, topology, restart, index_key);
    if (listed == nullptr) return give_up("a caster's index format");
    RayShadows::Indices& list = *listed;
    list.used = frame_number_;
    if (list.triangles.empty()) return nothing(); // (covers nothing)
    c.indices = &list;

    // Vertex `first` + base of a vertex buffer in guest memory; null if the draw reads past its end.
    const auto guest_vertices = [&](uint32_t buffer, uint32_t offset, uint32_t bytes) -> const uint8_t* {
        const abi::Buffer& b = dc.vb[buffer];
        const uint64_t from = (uint64_t{list.first} + dc.base_vertex) * b.stride + offset;
        const uint64_t to = (uint64_t{list.last} + dc.base_vertex) * b.stride + offset + bytes;
        const uint32_t at = vb_address[buffer];
        if (b.stride == 0 || at == 0 || to > b.size || !guest_memory_committed(at, static_cast<uint32_t>(to))) return nullptr;
        return guest_pointer(at) + from;
    };
    const std::vector<uint32_t>* shape = &list.triangles; // (in the order they are built)
    ray::Pieces::Piece* shape_memory = &list.memory;
    c.solid = cut_out ? 0 : static_cast<uint32_t>(list.triangles.size() / 3);
    uint64_t corner_key = 0, split_key = 0;
    const uint8_t* corner_at = nullptr;
    if (cut_out) {
        if (layout.corner == UINT32_MAX) return give_up("a cut-out caster without coordinates");
        corner_at = guest_vertices(layout.corner, layout.corner_offset, 4);
        if (corner_at == nullptr) return give_up("a cut-out caster's coordinates");
        // (All of its vertices' bytes: the coordinates lie among them.)
        const uint32_t stride = dc.vb[layout.corner].stride;
        const uint32_t what[2] = {stride, 1};
        corner_key = ray::hash(corner_at, size_t{list.last - list.first} * stride + 4, ray::hash(what, 8, index_key));
        // Its texture's alpha; or another component of another slot's. Null: no such picture.
        const auto plane = [&](uint32_t slot, int component) -> RayShadows::Alpha* {
            uint32_t words[7];
            for (int i = 0; i < 7; ++i) words[i] = regs[kResourceBase + ((resource::kPsTexture + slot) * resource::kWords + i) * 4];
            const Texture* t = texture(words);
            // (A render target shown as the texture itself: that one's image, new with every write.)
            const Image* const image = t == nullptr ? nullptr : t->viewed != nullptr ? &t->viewed->image : &t->image;
            const VkImageView view = t == nullptr ? VK_NULL_HANDLE : t->viewed != nullptr ? t->target_view : t->view;
            if (view == VK_NULL_HANDLE || image->view_type != VK_IMAGE_VIEW_TYPE_2D || image->width > 4096 || image->height > 4096) {
                return nullptr;
            }
            const uint64_t loaded = t->viewed != nullptr ? t->viewed->written : t->loaded;
            RayShadows::Alpha& a = x.alphas[{t, component}];
            if (a.loaded != loaded || !a.memory.valid()) {
                if (a.memory.valid()) x.gone.push_back({submitted_ + 1, {}, a.memory, {}});
                a.memory = {};
                a.loaded = loaded;
                a.width = image->width;
                a.height = image->height;
                a.view = view;
                a.component = component;
                a.copied = a.known = false;
                if (a.back.buffer != VK_NULL_HANDLE) x.gone.push_back({submitted_ + 1, {}, {}, a.back});
                a.back = {};
                a.memory = x.take(x.data, uint64_t{(a.width + 3) & ~3u} * a.height);
            }
            a.used = frame_number_;
            return &a;
        };
        c.alpha = plane(0, 3);
        if (c.alpha == nullptr) return give_up("a cut-out caster's texture");
        RayShadows::Alpha& alpha = *c.alpha;
        const auto wrap = [&](uint32_t slot) {
            const uint32_t s = regs[kSamplerBase + (sampler::kPs + slot) * sampler::kWords * 4];
            const auto axis = [](uint32_t clamp) { return clamp == 0 ? 0u : clamp == 1 ? 1u : 2u; };
            return axis(s & 7) | axis((s >> 3) & 7) << 4;
        };
        c.wrap = wrap(0);
        const uint8_t* color_at = nullptr;
        if (swayed) {
            c.sway[0] = plane(1, 3);
            c.sway[1] = plane(1, 1);
            color_at = layout.color == UINT32_MAX ? nullptr : guest_vertices(layout.color, layout.color_offset + 6, 2);
            if (c.sway[0] == nullptr || c.sway[1] == nullptr || color_at == nullptr) return give_up("a swaying caster's texture");
            c.wrap |= wrap(1) << 8;
            // (The weights lie elsewhere in the same vertices, or not.)
            const uint32_t color_stride = dc.vb[layout.color].stride;
            const uint32_t with[2] = {color_stride, 2};
            corner_key = ray::hash(color_at, size_t{list.last - list.first} * color_stride + 2, ray::hash(with, 8, corner_key));
        }

        const auto corner = [&](uint32_t vertex) { // two half floats, low bytes first
            uint32_t v;
            std::memcpy(&v, corner_at + size_t{vertex - list.first} * stride, 4);
            return ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
        };
        if (alpha.back.buffer != VK_NULL_HANDLE && x.blocks_frame != frame_number_) {
            uint64_t done = 0;
            VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
            if (done >= alpha.back_value) {
                x.blocks_frame = frame_number_;
                alpha.blocks = ray::AlphaBlocks::of(alpha.back.mapped, alpha.width, alpha.height, (alpha.width + 3) & ~3u);
                alpha.known = true;
                ctx_.destroy_buffer(alpha.back);
            }
        }
        // (What moves meets other parts of the texture every frame.)
        if (alpha.known && !swayed && c.moved[0] == 0 && c.moved[1] == 0) {
            const uint64_t what_split[2] = {alpha.loaded, c.wrap};
            split_key = ray::hash(what_split, sizeof(what_split), corner_key);
            RayShadows::Split& split = x.splits[split_key];
            if (split.used == 0) {
                std::vector<uint32_t> tested, corners;
                for (size_t i = 0; i < list.triangles.size(); i += 3) {
                    float uv[6];
                    uint32_t at[3];
                    for (int k = 0; k < 3; ++k) {
                        at[k] = corner(list.triangles[i + k]);
                        uv[2 * k] = ray::half(static_cast<uint16_t>(at[k]));
                        uv[2 * k + 1] = ray::half(static_cast<uint16_t>(at[k] >> 16));
                    }
                    const int met = alpha.blocks.triangle(uv, c.wrap & 15, c.wrap >> 4, kCutOut);
                    if (met < 0) continue;
                    auto& to = met > 0 ? split.triangles : tested;
                    to.insert(to.end(), &list.triangles[i], &list.triangles[i] + 3);
                    if (met == 0) corners.insert(corners.end(), at, at + 3);
                }
                split.solid = static_cast<uint32_t>(split.triangles.size() / 3);
                split.tested = static_cast<uint32_t>(tested.size() / 3);
                split.triangles.insert(split.triangles.end(), tested.begin(), tested.end());
                if (!corners.empty()) {
                    split.corners = x.take(x.data, corners.size() * 4);
                    std::memcpy(x.written_at(split.corners), corners.data(), corners.size() * 4);
                }
            }
            split.used = frame_number_;
            c.solid = split.solid;
            c.tested = split.tested;
            c.corners = &split.corners;
            shape = &split.triangles;
            shape_memory = &split.memory;
            if (split.triangles.empty()) return nothing(); // (holes alone)
        } else {
            RayShadows::Corners& corners = x.corners[corner_key];
            if (!corners.memory.valid()) {
                corners.memory = x.take(x.data, list.triangles.size() * (swayed ? 8 : 4));
                uint32_t* out = reinterpret_cast<uint32_t*>(x.written_at(corners.memory));
                for (const uint32_t v : list.triangles) {
                    *out++ = corner(v);
                    if (swayed) {
                        const uint8_t* const w = color_at + size_t{v - list.first} * dc.vb[layout.color].stride;
                        *out++ = uint32_t{w[0]} << 8 | w[1];
                    }
                }
            }
            corners.used = frame_number_;
            c.corners = &corners.memory;
            c.tested = static_cast<uint32_t>(list.triangles.size() / 3);
        }
    }

    if (layout.skinned) {
        const abi::Buffer& b = dc.vb[layout.position];
        if (b.size == 0 || b.stride == 0 || (b.address_lo & 3) != 0 || (b.stride & 3) != 0) return give_up("a skinned caster's vertices");
        const VkDeviceAddress at = b.address_lo | uint64_t{b.address_hi} << 32;
        uint32_t guest = 0;
        if (!ctx_.guest_build_input && guest_.guest_address(at, 16, guest)) return give_up("skinned vertices in guest memory");
        c.vertices = at + uint64_t{dc.base_vertex} * b.stride + layout.position_offset;
        c.stride = b.stride;
        if (!shape_memory->valid()) {
            *shape_memory = x.take(x.data, shape->size() * 4);
            std::memcpy(x.written_at(*shape_memory), shape->data(), shape->size() * 4);
        }
        c.triangles = shape_memory;
        c.buffer = at;
        c.buffer_size = b.size;
    } else {
        const uint8_t* at = guest_vertices(layout.position, layout.position_offset, 12);
        if (at == nullptr) return give_up("a caster's vertices");
        const uint32_t stride = dc.vb[layout.position].stride;
        const uint64_t what[3] = {stride, cut_out, split_key};
        const uint64_t key = ray::hash(at, size_t{list.last - list.first} * stride + 12, ray::hash(what, sizeof(what), index_key));
        RayShadows::Mesh& mesh = x.meshes[key];
        if (mesh.vertex_count == 0) {
            mesh.vertex_count = list.last - list.first + 1;
            mesh.solid = c.solid;
            mesh.tested = c.tested;
            mesh.vertices = x.take(x.data, uint64_t{mesh.vertex_count} * 12);
            mesh.indices = x.take(x.data, shape->size() * 4);
            uint32_t* p = reinterpret_cast<uint32_t*>(x.written_at(mesh.vertices));
            for (uint32_t v = 0; v < mesh.vertex_count; ++v) {
                uint32_t w[3];
                std::memcpy(w, at + size_t{v} * stride, 12);
                for (int k = 0; k < 3; ++k) *p++ = __builtin_bswap32(w[k]);
            }
            uint32_t* i = reinterpret_cast<uint32_t*>(x.written_at(mesh.indices));
            for (const uint32_t v : *shape) *i++ = v - list.first;
        }
        mesh.used = frame_number_;
        c.mesh = &mesh;
    }
    x.casters.push_back(c);
    if (logging_) x.noted[draw_index] = c;
    x.note_ms += now_ms() - start;
}

// ------------------------------------------------------- the stage's people

void Renderer::ray_written(uint32_t address, uint32_t stride, uint32_t vertices) {
    RayShadows& x = *rays_;
    if (x.written_frame != frame_number_) {
        x.written_frame = frame_number_;
        x.written.clear();
    }
    if (x.written.size() < 1024) x.written.push_back({address, stride, vertices});
}

// A draw of the scene that is no fighter's: with vertices the GPU wrote in this
// frame it is one of the stage's people, and stands in the light's way from the
// next frame on. (All of it solid: what is cut out of a skirt is not seen in a
// shadow so far off.)
void Renderer::ray_person(const Registers& regs, const Draw& d, const ShaderModule* vs, const abi::DrawConstants& dc, const uint32_t* vb_address,
                          bool plain, VkPrimitiveTopology topology, bool restart) {
    RayShadows& x = *rays_;
    if (x.written_frame != frame_number_ || vs->info.vb_extent[1] < 16 || dc.vb[1].size == 0 || vb_address[1] == 0 || !light_on()) return;
    if (((regs[reg::CB_COLOR_CONTROL] >> 8) & 1) != 0 || ((regs[reg::DB_DEPTH_CONTROL] >> 2) & 1) == 0) return; // (blended, or leaves no depth)
    const auto at = std::find_if(x.written.begin(), x.written.end(), [&](const RayShadows::Written& w) { return w.address == vb_address[1]; });
    if (at == x.written.end() || at->stride != dc.vb[1].stride || (at->stride & 3) != 0 || at->stride < 32) return;
    if (!plain || d.source != Draw::kIndexBuffer || d.host_indices != nullptr || d.num_instances > 1 || d.count > 1u << 18 ||
        (topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST && topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN)) return;
    float world[16];
    DeviceBytes bytes;
    const abi::Buffer& b = dc.vs_cb[2];
    if (((vs->info.constant_bank_mask >> 2) & 1) == 0 || b.size < 64 || !locate_bytes(b.address_lo | uint64_t{b.address_hi} << 32, 64, bytes) || bytes.host == nullptr) return;
    std::memcpy(world, bytes.host, 64);
    RayShadows::Person p;
    if (!light_from_stage(world, p.place.data())) return;
    p.stride = at->stride;
    p.vertices = at->vertices;
    p.nth = static_cast<uint32_t>(std::count_if(x.written.begin(), at, [&](const RayShadows::Written& w) { return w.stride == p.stride && w.vertices == p.vertices; }));
    p.index_address = d.index_address;
    p.index_count = d.count;
    p.base_vertex = dc.base_vertex;
    const RayShadows::Indices* const list = x.list_of(regs, d, topology, restart, p.indices);
    if (list == nullptr || list->triangles.empty() || uint64_t{list->last} + p.base_vertex >= p.vertices) return;
    const uint32_t mode = regs[reg::PA_SU_SC_MODE_CNTL];
    p.cull = mode & 3;
    p.counter_clockwise = !((mode >> 2) & 1);
    p.up = std::bit_cast<float>(regs[reg::PA_CL_VPORT_XSCALE_0 + 8]) < 0;
    if (p.cull == 3) return;
    // Its picture and its coordinates there (two half floats: the first such it reads), for the mirrors.
    for (int i = 0; i < 7; ++i) p.picture[i] = regs[kResourceBase + (resource::kPsTexture * resource::kWords + i) * 4];
    uint64_t hash = 0;
    if (const Program* fetch = program(regs[reg::SQ_PGM_START_FS] << 8, regs[reg::SQ_PGM_START_FS + 4] << 3, hash)) {
        for (const auto& clause : fetch->vtx_clauses) {
            for (const VtxInstruction& v : clause) {
                const uint32_t buffer = v.buffer_id - 160;
                if (p.corners != 0 || buffer >= 16 || v.data_format != 0x10 || v.endian != 1 || dc.vb[buffer].stride == 0 || vb_address[buffer] == 0) continue;
                const uint64_t end = (uint64_t{p.vertices}) * dc.vb[buffer].stride;
                if (end > dc.vb[buffer].size || v.offset + 4 > dc.vb[buffer].stride || ((vb_address[buffer] | v.offset | dc.vb[buffer].stride) & 3) != 0) continue;
                p.corners = vb_address[buffer] + v.offset;
                p.corner_stride = dc.vb[buffer].stride;
                p.corner_bytes = static_cast<uint32_t>(end) - v.offset;
            }
        }
    }
    p.seen = frame_number_;
    p.shown = light_shows();
    const auto same = std::find_if(x.people.begin(), x.people.end(), [&](const RayShadows::Person& o) {
        return o.index_address == p.index_address && o.index_count == p.index_count && o.stride == p.stride && o.vertices == p.vertices && o.nth == p.nth;
    });
    if (same != x.people.end()) *same = p;
    else if (x.people.size() < 128) x.people.push_back(p);
}

// Before the structures are built: this frame's people among the casters.
void Renderer::ray_people() {
    RayShadows& x = *rays_;
    static const bool wanted = [] { // (TTT2_RT_LIGHT_PEOPLE=0: without them, to see what they take)
        const char* v = std::getenv("TTT2_RT_LIGHT_PEOPLE");
        return v == nullptr || *v != '0';
    }();
    if (!wanted || x.failed != nullptr || x.casters.empty() || !x.matrix_set) return;
    float stage[16];
    light_stage(stage);
    const auto placed = [&](RayShadows::Caster c, const RayShadows::Person& p) {
        // (Its picture looked up anew each time: the title may have let it go.)
        const Texture* const t = p.corners == 0 || (p.picture[6] >> 30) != (resource::kTypeValidTexture >> 30) ? nullptr : texture(p.picture);
        const Image* const image = t == nullptr ? nullptr : t->viewed != nullptr ? &t->viewed->image : &t->image;
        if (image != nullptr && image->view_type == VK_IMAGE_VIEW_TYPE_2D && guest_memory_committed(p.corners, p.corner_bytes)) {
            const abi::Buffer b = buffer_descriptor(p.corners, p.corner_bytes, p.corner_stride);
            if (b.size == p.corner_bytes) {
                c.picture = t->viewed != nullptr ? t->target_view : t->view;
                c.corners_at = (b.address_lo | uint64_t{b.address_hi} << 32) + uint64_t{p.base_vertex} * p.corner_stride;
                c.corner_stride = p.corner_stride;
            }
        }
        const ray::Matrix& place = p.place;
        for (int r = 0; r < 4; ++r) {
            for (int k = 0; k < 4; ++k) {
                c.world[4 * r + k] = place[4 * r] * stage[k] + place[4 * r + 1] * stage[4 + k] + place[4 * r + 2] * stage[8 + k] + place[4 * r + 3] * stage[12 + k];
            }
        }
        x.casters.push_back(c);
    };
    if (replaying_) {
        for (size_t i = 0; x.cast_frame + 1 == frame_number_ && i < x.cast_people.size(); ++i) placed(x.cast_people[i], x.cast_as[i]);
        return;
    }
    x.cast_frame = frame_number_;
    x.cast_people.clear();
    x.cast_as.clear();
    std::erase_if(x.people, [&](const RayShadows::Person& p) { return p.seen + 8 < frame_number_; });
    if (x.written_frame != frame_number_) return;
    for (const RayShadows::Person& p : x.people) {
        if (p.shown != light_shows()) continue; // (something broke, or is whole again: those of the other place are not here)
        uint32_t nth = 0;
        const auto at = std::find_if(x.written.begin(), x.written.end(), [&](const RayShadows::Written& w) {
            return w.stride == p.stride && w.vertices == p.vertices && nth++ == p.nth;
        });
        const auto list = x.indices.find(p.indices);
        if (at == x.written.end() || list == x.indices.end() || list->second.triangles.empty()) continue;
        // Where the GPU put them: video memory if this very frame wrote all of them there, else the title's own.
        const uint32_t begin = at->address, end = begin + p.vertices * p.stride;
        VkDeviceAddress from = 0;
        for (const auto& s : shadows_) {
            if (begin < s->begin || end > s->end) continue;
            const auto span = s->written.upper_bound(begin);
            if (span == s->written.begin()) continue;
            const auto& [first, w] = *std::prev(span);
            if (first > begin || w.end < end || w.frame != frame_number_) continue;
            from = s->buffer.address + (begin - s->begin);
            s->used_frame = frame_number_;
        }
        if (from == 0 && ctx_.guest_build_input && !touches_shadow(begin, end) && guest_memory_committed(begin, end - begin)) {
            const abi::Buffer b = buffer_descriptor(begin, end - begin, p.stride);
            if (b.size == end - begin) from = b.address_lo | uint64_t{b.address_hi} << 32;
        }
        if (from == 0 || (from & 3) != 0) continue;
        RayShadows::Indices& l = list->second;
        l.used = frame_number_;
        if (!l.memory.valid()) {
            l.memory = x.take(x.data, l.triangles.size() * 4);
            std::memcpy(x.written_at(l.memory), l.triangles.data(), l.triangles.size() * 4);
        }
        RayShadows::Caster c;
        c.person = true;
        c.indices = &l;
        c.triangles = &l.memory;
        c.solid = static_cast<uint32_t>(l.triangles.size() / 3);
        c.buffer = from;
        c.buffer_size = end - begin;
        c.vertices = from + uint64_t{p.base_vertex} * p.stride;
        c.stride = p.stride;
        c.cull = p.cull;
        c.counter_clockwise = p.counter_clockwise;
        c.up = p.up;
        c.index_address = p.index_address;
        c.index_count = p.index_count;
        c.base_vertex = p.base_vertex;
        x.cast_people.push_back(c);
        x.cast_as.push_back(p);
        placed(c, p);
    }
}

// -------------------------------------------------------------- structures

// Which of `casters` (all met in one way) are in `still`'s structure, all of
// whose parts stand to each other as they did when it was built, or none.
// Made anew (`build`) once the ones that do not move against each other have
// been the same for a moment. still_world: where it stands. False: none of them.
template <typename F>
bool Renderer::RayShadows::together(Still& still, const std::vector<const Caster*>& casters, std::vector<bool>& in, bool replaying,
                                    uint64_t frame_number, F build) {
    // All in the space of the place most of them share, or the first's.
    size_t best = 0, most = 0;
    for (size_t n = 0; n < casters.size() && most * 2 < casters.size(); ++n) {
        size_t same = 0;
        for (const Caster* c : casters) same += c->world == casters[n]->world;
        if (same > most) most = same, best = n;
    }
    double back[16];
    if (!ray::inverse(casters[best]->world, back)) return false;
    still_world = casters[best]->world;
    std::vector<Part> now(casters.size());
    for (size_t n = 0; n < casters.size(); ++n) {
        now[n].mesh = casters[n]->mesh;
        const ray::Matrix& w = casters[n]->world;
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                double v = 0;
                for (int k = 0; k < 4; ++k) v += w[4 * row + k] * back[4 * k + column];
                now[n].place[4 * row + column] = static_cast<float>(v);
            }
        }
    }
    // (Half a millimetre, and what turns a point 5 m away by as much.)
    const auto stays = [](const Part& a, const Part& b) {
        if (a.mesh != b.mesh) return false;
        for (int i = 0; i < 16; ++i) {
            if (!(std::abs(a.place[i] - b.place[i]) <= (i >= 12 ? 0.5f : 1e-4f))) return false;
        }
        return true;
    };
    const auto take = [&] {
        size_t k = 0;
        for (size_t n = 0; n < now.size() && k < still.parts.size(); ++n) {
            if (stays(now[n], still.parts[k])) in[n] = true, ++k;
        }
        if (k == still.parts.size() && k != 0) {
            still.used = frame_number;
            return true;
        }
        in.assign(in.size(), false);
        if (!replaying && k != still.parts.size()) still.movers[still.parts[k].mesh] = frame_number + 600;
        return false;
    };
    const bool whole = take();
    if (replaying) return whole;
    std::vector<size_t> steady;
    uint64_t which = now.size();
    if (still.last.size() == now.size()) {
        for (size_t n = 0; n < now.size(); ++n) {
            const auto mover = still.movers.find(now[n].mesh);
            if (!stays(now[n], still.last[n]) || (mover != still.movers.end() && mover->second > frame_number)) continue;
            steady.push_back(n);
            const uint64_t what[2] = {n, reinterpret_cast<uintptr_t>(now[n].mesh)};
            which = ray::hash(what, sizeof(what), which);
        }
    }
    still.frames = which == still.steady ? still.frames + 1 : 0;
    still.steady = which;
    if (still.frames == 8 && steady.size() > 1 && (!whole || steady.size() > still.parts.size())) {
        still.parts.clear();
        for (const size_t n : steady) still.parts.push_back(now[n]);
        build(still);
        in.assign(in.size(), false);
        for (const size_t n : steady) in[n] = true;
        still.used = frame_number;
        still.last = std::move(now);
        return true;
    }
    still.last = std::move(now);
    return whole;
}

// The title draws its map (`depth`) into the picture its scene reads
// (`picture`): the casters noted since the map's clear become structures.
// True: the map's draws were left out, and this one is to be.
bool Renderer::ray_convert(const Target* picture) {
    try {
        if (rays_->no_memory) throw NoMemory{};
        if (light_on()) ray_people();
        const bool left_out = ray_build(picture);
        if (rays_->picture == nullptr) light_failed();
        return left_out;
    } catch (const NoMemory&) { // (before anything of the title's was left out)
        ray_give_up("no memory for the structures");
        light_failed();
        return false;
    }
}

bool Renderer::ray_build(const Target* picture) {
    RayShadows& x = *rays_;
    const Target* const depth = x.map;
    x.picture = nullptr;
    const bool open = x.open;
    const char* const failed = x.failed != nullptr ? x.failed : !x.casters.empty() && !x.matrix_set ? "no light" : nullptr;
    const ray::Map map = failed == nullptr && x.matrix_set ? ray::map_of(x.matrix) : ray::Map{};
    if (failed != nullptr || (!x.casters.empty() && !map.ok)) {
        ++x.failures;
        if (failed != kNotNoted) report_ray_failure(failed != nullptr ? failed : "the light's matrix");
        x.open = false;
        ray_free();
        return false;
    }
    const double start = now_ms();
    if (!replaying_ && x.loose_frame != 0) { // (what the last frame drew of them; an extra frame has its frame's)
        if (x.loose_frame + 1 >= frame_number_) x.loose.swap(x.loose_next);
        else x.loose.clear();
        x.loose_next.clear();
        if (x.loose.empty()) x.loose_frame = 0;
    }
    if (light_on() && !x.casters.empty()) x.casters.insert(x.casters.end(), x.loose.begin(), x.loose.end());
    ray_free();

    // This pass's tables, in memory the GPU has finished with.
    x.frame = (x.frame + 1) % kFrames;
    RayShadows::Frame& f = x.frames[x.frame];
    if (f.value > submitted_) submit(false);
    wait_value(f.value);
    uint32_t geometries = 0;
    for (const auto& c : x.casters) geometries += (c.solid != 0) + (c.tested != 0);
    x.ground.clear();
    if (light_on() && !x.casters.empty()) light_ground(x.ground);
    for (const GroundTile& g : x.ground) geometries += g.parts;
    const uint64_t casters_at = 256, instances_at = casters_at + (uint64_t{geometries} * sizeof(RayCaster) + 255) / 256 * 256;
    const uint64_t places_at = instances_at + (uint64_t{geometries} * sizeof(VkAccelerationStructureInstanceKHR) + 255) / 256 * 256;
    const uint64_t bytes = places_at + uint64_t{geometries} * sizeof(VkTransformMatrixKHR) + 256;
    if (f.buffer.size < bytes) {
        ctx_.destroy_buffer(f.buffer);
        f.buffer = x.buffer(std::max<uint64_t>(bytes, 65536), kInput | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    }
    f.value = submitted_ + 1;
    RayFrame head{};
    head.rays = x.rays;
    head.samples = x.samples;
    head.light_size = x.light_size;
    head.lift = x.lift;
    head.fade = x.fade;
    head.strands = x.strands;
    std::memcpy(head.start, x.start, sizeof(head.start));
    const bool natural = x.look == RayLook::kNatural;
    head.alike = x.alike;
    head.spread[0] = head.spread[1] = x.spread / static_cast<float>(depth->pitch);
    RayCaster* const table = reinterpret_cast<RayCaster*>(f.buffer.mapped + casters_at);
    auto* const instances = reinterpret_cast<VkAccelerationStructureInstanceKHR*>(f.buffer.mapped + instances_at);
    uint32_t entries = 0, instance_count = 0;
    for (const auto& c : x.casters) head.largest_bias = std::max(head.largest_bias, c.bias);
    // (The bias is of the depth divided by w, which changes over the map: its middle's.)
    // (The natural look: everything where it is.)
    head.move = map.ok && !natural ? 1.0f / (map.depth_step * map.back[2][3]) : 0;
    const auto address_words = [](VkDeviceAddress a, uint32_t* out) {
        out[0] = static_cast<uint32_t>(a);
        out[1] = static_cast<uint32_t>(a >> 32);
    };
    // Hair, lace: most of it holes and strands.
    const auto strands = [](const RayShadows::Caster& c) { return c.mesh == nullptr && (c.tested > c.solid || c.hair); };
    x.entries.clear();
    const auto entry = [&](const RayShadows::Caster& c) { // (one for each of its geometries)
        RayCaster e{};
        e.bias = c.bias;
        e.kind = (c.mesh == nullptr ? 1u : 0u) | (strands(c) ? 2u : 0u);
        const uint32_t which = static_cast<uint32_t>(&c - x.casters.data()); // (all of them are the list's own)
        if (c.solid != 0) table[entries++] = e, x.entries.push_back({which, false});
        if (c.tested != 0) {
            x.entries.push_back({which, true});
            address_words(x.at(x.data, *c.corners), e.corners);
            address_words(x.at(x.data, c.alpha->memory), e.alpha);
            e.size = c.alpha->width | c.alpha->height << 16;
            e.wrap = c.wrap;
            e.moved[0] = c.moved[0];
            e.moved[1] = c.moved[1];
            if (c.sway[0] != nullptr) {
                e.sway_size = c.sway[0]->width | c.sway[0]->height << 16;
                for (int i = 0; i < 2; ++i) address_words(x.at(x.data, c.sway[i]->memory), e.sway[i]);
            }
            e.limit = kCutOut;
            table[entries++] = e;
        }
    };
    // How the instance is met: from both sides, or its front turned to what the title draws of it.
    const auto facing = [&](const RayShadows::Caster& c) -> VkGeometryInstanceFlagsKHR {
        if (c.cull == 0) return VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        const bool front = ray::ray_front_is_front(x.matrix, c.world, c.up, c.counter_clockwise);
        return front == (c.cull == 2) ? 0 : VK_GEOMETRY_INSTANCE_TRIANGLE_FLIP_FACING_BIT_KHR;
    };
    const auto instance = [&](const RayShadows::Caster& c, VkGeometryInstanceFlagsKHR flags, uint32_t first, VkDeviceAddress structure) {
        VkAccelerationStructureInstanceKHR i{};
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 4; ++column) i.transform.matrix[row][column] = c.world[4 * column + row];
        }
        i.instanceCustomIndex = first & 0xFFFFFF;
        for (int row = 0; row < 3; ++row) i.transform.matrix[row][3] -= map.light[row] * head.move * c.bias;
        i.mask = strands(c) ? kRayStrands : kRaySolid;
        // (The traced light asks every layer of it, in one search with what is solid.)
        i.flags = (flags | (strands(c) && light_on() ? VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR : 0)) & 0xFF;
        i.accelerationStructureReference = structure;
        instances[instance_count++] = i;
    };

    // What is to be built, each with its share of the scratch memory.
    struct Build {
        std::vector<VkAccelerationStructureGeometryKHR> geometries;
        std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        VkDeviceSize scratch = 0;
    };
    std::vector<Build> builds;
    const auto triangles = [&](Build& b, VkDeviceAddress vertices, uint32_t stride, uint32_t last, VkDeviceAddress indices,
                               uint32_t solid, uint32_t tested) {
        VkAccelerationStructureGeometryKHR g{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        auto& t = g.geometry.triangles;
        t = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
        t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
        t.vertexData.deviceAddress = vertices;
        t.vertexStride = stride;
        t.maxVertex = last;
        t.indexType = VK_INDEX_TYPE_UINT32;
        t.indexData.deviceAddress = indices;
        if (solid != 0) {
            g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            b.geometries.push_back(g);
            b.ranges.push_back({solid, 0, 0, 0});
        }
        if (tested != 0) {
            g.flags = VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;
            b.geometries.push_back(g);
            b.ranges.push_back({tested, solid * 12, 0, 0});
        }
    };
    // Sizes it, and its structure made or, if too small, made anew.
    const auto prepare = [&](Build& b, RayShadows::Structure& s, VkAccelerationStructureTypeKHR type,
                             VkBuildAccelerationStructureFlagsKHR flags) {
        b.info.type = type;
        b.info.flags = flags;
        b.info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        b.info.geometryCount = static_cast<uint32_t>(b.geometries.size());
        b.info.pGeometries = b.geometries.data();
        std::vector<uint32_t> counts;
        for (const auto& r : b.ranges) counts.push_back(r.primitiveCount);
        VkAccelerationStructureBuildSizesInfoKHR size{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        x.sizes(ctx_.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &b.info, counts.data(), &size);
        if (!s.memory.valid() || s.memory.size < size.accelerationStructureSize) {
            if (s.handle != VK_NULL_HANDLE) x.gone.push_back({submitted_ + 1, s, {}, {}});
            // (One made anew every frame, whose size comes and goes: some room.)
            const bool kept = flags & VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR && type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            s = {};
            RayShadows::Structure made;
            made.memory = x.take(x.structures, kept ? size.accelerationStructureSize : size.accelerationStructureSize * 5 / 4);
            VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
            ci.buffer = x.structures.blocks[made.memory.block].buffer;
            ci.offset = made.memory.offset;
            ci.size = made.memory.size;
            ci.type = type;
            if (x.create(ctx_.device, &ci, nullptr, &made.handle) != VK_SUCCESS) throw NoMemory{};
            s = made;
            VkAccelerationStructureDeviceAddressInfoKHR ai{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
            ai.accelerationStructure = s.handle;
            s.address = x.address(ctx_.device, &ai);
            if (memory_watched() != 0) living_memory().structure_born(s.address);
        }
        b.info.dstAccelerationStructure = s.handle;
        b.scratch = (size.buildScratchSize + x.scratch_alignment - 1) / x.scratch_alignment * x.scratch_alignment;
    };
    const auto make_room = [&](const std::vector<Build>& list) { // (scratch memory for all of them at once)
        VkDeviceSize total = x.scratch_alignment;
        for (const Build& b : list) total += b.scratch;
        if (x.scratch.size >= total) return;
        const Buffer larger = x.buffer(total + total / 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (x.scratch.buffer != VK_NULL_HANDLE) x.gone.push_back({submitted_ + 1, {}, {}, x.scratch});
        x.scratch = larger;
    };
    const auto record = [&](std::vector<Build>& list) {
        if (list.empty()) return;
        VkDeviceAddress at = (x.scratch.address + x.scratch_alignment - 1) / x.scratch_alignment * x.scratch_alignment;
        std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> ranges;
        for (Build& b : list) {
            b.info.scratchData.deviceAddress = at;
            at += b.scratch;
            infos.push_back(b.info);
            ranges.push_back(b.ranges.data());
            for (size_t i = 0; memory_watched() != 0 && i < b.geometries.size(); ++i) {
                if (b.geometries[i].geometryType != VK_GEOMETRY_TYPE_TRIANGLES_KHR) continue;
                const auto& t = b.geometries[i].geometry.triangles;
                check_bytes("a structure's vertices", t.vertexData.deviceAddress, VkDeviceSize{t.maxVertex} * t.vertexStride + 12);
                check_bytes("a structure's indices", t.indexData.deviceAddress, b.ranges[i].primitiveOffset + VkDeviceSize{b.ranges[i].primitiveCount} * 12);
            }
        }
        x.build(cmd(), static_cast<uint32_t>(infos.size()), infos.data(), ranges.data());
        barrier();
    };

    // The stage's meshes: what stands still as one, the others each for itself.
    const auto shown = [](const RayShadows::Caster& c) { return c.mesh != nullptr; };
    builds.reserve(x.casters.size() + 64);
    std::map<std::array<uint32_t, 4>, std::vector<const RayShadows::Caster*>> ways;
    for (const auto& c : x.casters) {
        if (shown(c)) ways[{c.cull, std::bit_cast<uint32_t>(c.bias), uint32_t{c.up} | uint32_t{c.snow} << 4, c.counter_clockwise}].push_back(&c);
    }
    std::vector<VkTransformMatrixKHR> places;
    const auto build_still = [&](RayShadows::Still& still) {
        // (The places are copied into the tables' buffer, behind the instances.)
        Build& b = builds.emplace_back();
        for (const RayShadows::Part& part : still.parts) {
            const RayShadows::Mesh& m = *part.mesh;
            const size_t from = b.geometries.size();
            triangles(b, x.at(x.data, m.vertices), 12, m.vertex_count - 1, x.at(x.data, m.indices), m.solid, m.tested);
            VkTransformMatrixKHR t;
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < 4; ++column) t.matrix[row][column] = part.place[4 * column + row];
            }
            for (size_t g = from; g < b.geometries.size(); ++g) {
                b.geometries[g].geometry.triangles.transformData.deviceAddress =
                    f.buffer.address + places_at + places.size() * sizeof(VkTransformMatrixKHR);
            }
            places.push_back(t);
        }
        prepare(b, still.structure, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
        ++x.new_meshes;
    };
    for (auto& [way, casters] : ways) {
        // A stage can have more than one such body (what turns with the
        // camera, what stands in the world): the largest first, then what it
        // left. Each once the one before is there.
        // (Snow changes from picture to picture under the fighters' feet: each block for itself.)
        for (uint32_t body = 0; body < 4 && casters.size() > 1 && !casters[0]->snow; ++body) {
            std::vector<bool> in(casters.size(), false);
            RayShadows::Still& still = x.stills[{way[0], way[1], way[2] | way[3] << 1, body}];
            if (!x.together(still, casters, in, replaying_, frame_number_, build_still)) break;
            std::vector<const RayShadows::Caster*> others;
            bool first = true;
            for (size_t n = 0; n < casters.size(); ++n) {
                if (!in[n]) {
                    others.push_back(casters[n]);
                    continue;
                }
                if (first) {
                    RayShadows::Caster whole = *casters[n];
                    whole.world = x.still_world;
                    instance(whole, facing(whole), entries, still.structure.address);
                    first = false;
                }
                entry(*casters[n]);
            }
            casters = std::move(others);
        }
        for (const auto* c : casters) {
            RayShadows::Mesh& m = *c->mesh;
            if (m.structure.handle == VK_NULL_HANDLE) {
                Build& b = builds.emplace_back();
                triangles(b, x.at(x.data, m.vertices), m.stride, m.vertex_count - 1, x.at(x.data, m.indices), m.solid, m.tested);
                prepare(b, m.structure, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                        VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
                ++x.new_meshes;
            }
            instance(*c, facing(*c), entries, m.structure.address);
            entry(*c);
        }
    }
    if (!places.empty()) std::memcpy(f.buffer.mapped + places_at, places.data(), places.size() * sizeof(places[0]));
    // The skinned ones: one structure for each way they are placed, met and biased.
    struct Group {
        const RayShadows::Caster* like;
        VkGeometryInstanceFlagsKHR flags;
        std::vector<const RayShadows::Caster*> casters;
    };
    std::vector<Group> groups;
    for (const auto& c : x.casters) {
        if (shown(c)) continue;
        const VkGeometryInstanceFlagsKHR flags = facing(c);
        auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.flags == flags && g.like->bias == c.bias && g.like->world == c.world && strands(*g.like) == strands(c); });
        if (it == groups.end()) it = groups.insert(groups.end(), Group{&c, flags, {}});
        it->casters.push_back(&c);
    }
    uint64_t of = groups.size();
    for (const Group& g : groups) {
        for (const auto* c : g.casters) {
            const uint64_t what[4] = {c->vertices, reinterpret_cast<uintptr_t>(c->triangles), c->stride, uint64_t{c->solid} << 32 | c->tested};
            of = ray::hash(what, sizeof(what), of);
        }
        of = of * 31 + g.casters.size();
    }
    // (An extra frame has its frame's vertices, and their structures.)
    const uint64_t vertices_of = replaying_ ? x.noted_frame : frame_number_;
    const bool again = x.skinned_frame == vertices_of && x.skinned_of == of && replaying_;
    if (x.skinned.size() < groups.size()) x.skinned.resize(groups.size());
    for (size_t n = 0; n < groups.size(); ++n) {
        const Group& g = groups[n];
        if (!again) {
            Build& b = builds.emplace_back();
            for (const auto* c : g.casters) {
                triangles(b, c->vertices, c->stride, c->indices->last, x.at(x.data, *c->triangles), c->solid,
                          c->tested);
            }
            // (For the light of a whole room many more rays go through it. "Allow
            // update" is never used: a driver builds those much faster, and
            // rays cross them all but as fast.)
            prepare(b, x.skinned[n], VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                    light_on() ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR
                               : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR);
        }
        instance(*g.like, g.flags, entries, x.skinned[n].address);
        for (const auto* c : g.casters) entry(*c);
    }
    x.skinned_of = of;
    x.skinned_frame = vertices_of;
    // The ground's tiles: their structures are there.
    for (const GroundTile& g : x.ground) {
        VkAccelerationStructureInstanceKHR i{};
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 4; ++column) i.transform.matrix[row][column] = g.world[4 * column + row];
        }
        i.instanceCustomIndex = entries & 0xFFFFFF;
        i.mask = kRaySolid;
        i.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        i.accelerationStructureReference = g.structure;
        instances[instance_count++] = i;
        for (uint32_t k = 0; k < g.parts; ++k) {
            MovingThing thing;
            table[entries++] = light_ground_part(*g.place, g.first + k, thing);
            x.entries.push_back({RayShadows::kGround | static_cast<uint32_t>(&g - x.ground.data()) * RayShadows::kGroundParts | k, thing.tested});
        }
    }

    // All of them.
    std::vector<Build> all(instance_count != 0 ? 1 : 0);
    if (instance_count != 0) {
        VkAccelerationStructureGeometryKHR g{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        g.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
        g.geometry.instances.data.deviceAddress = f.buffer.address + instances_at;
        all[0].geometries.push_back(g);
        all[0].ranges.push_back({instance_count, 0, 0, 0});
        prepare(all[0], x.top, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
        address_words(x.top.address, head.structure);
        std::memcpy(head.back, map.back, sizeof(head.back));
        std::copy(map.light, map.light + 3, head.light);
        head.light[3] = kBefore;
        head.depth_step = map.depth_step;
    }
    address_words(f.buffer.address + casters_at, head.casters);
    f.instances_at = instances_at;
    f.instances = instance_count;
    f.entries = entries;
    std::memcpy(f.buffer.mapped, &head, sizeof(head));
    x.skinned_vertices.clear();
    for (const auto& c : x.casters) {
        if (c.mesh == nullptr) x.skinned_vertices.push_back(c.buffer);
    }
    std::sort(x.skinned_vertices.begin(), x.skinned_vertices.end());
    make_room(builds);
    make_room(all);
    ray_make_alpha();

    // All there is to have is there. From here on it is recorded, and the
    // title's map left out.
    x.left_out = open && ray_leave_out();
    x.left += x.left_out;
    x.open = false;
    // (The skinned vertices were written before the map was drawn from them: a
    // barrier lies between. This one is for the structures and tables' reuse.)
    if (rendering_) end_rendering();
    else barrier();
    const uint32_t q = x.query_next;
    if (x.query_written[q]) {
        uint64_t t[2] = {};
        if (vkGetQueryPoolResults(ctx_.device, x.queries, 2 * q, 2, sizeof(t), t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            const double ms = static_cast<double>(t[1] - t[0]) * ctx_.properties.limits.timestampPeriod / 1e6;
            x.gpu_ms += ms;
            x.gpu_max = std::max(x.gpu_max, ms);
            ++x.timed;
        }
    }
    x.query_next = (q + 1) % RayShadows::kTimed;
    x.query_written[q] = true;
    vkCmdResetQueryPool(cmd(), x.queries, 2 * q, 2);
    vkCmdWriteTimestamp2(cmd(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x.queries, 2 * q);
    ray_copy_alpha();
    record(builds);
    record(all);
    vkCmdWriteTimestamp2(cmd(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x.queries, 2 * q + 1);
    x.picture = picture;
    x.structures_of.done();
    x.built_frame = frame_number_;
    const double ms = now_ms() - start;
    ++x.builds;
    x.casters_seen += x.casters.size();
    x.instances += instance_count;
    for (const auto& c : x.casters) x.solid += c.solid, x.tested += c.tested;
    x.cpu_ms += ms;
    x.cpu_max = std::max(x.cpu_max, ms);
    return x.left_out;
}

// The picture, for a shader that reads it as the title does though the map
// was left out: made by rays, as large and as soft as the title's.
bool Renderer::ray_missing(const Texture& t) const {
    const RayShadows& x = *rays_;
    const Target* const from = t.viewed != nullptr ? t.viewed : t.source;
    // (Of another pass: the title has drawn the picture itself since, the light being off, or will. With the
    // shadows by rays every map is noted, and the last one's structures stay a while: but a stage's tiles do not.)
    if (!x.structures_of.there() && (!x.shadows || !x.ground.empty() || x.built_frame + 2 < frame_number_)) return false;
    return x.left_out && x.picture != nullptr && from == x.picture;
}

void Renderer::ray_fill() {
    try {
        ray_make_picture();
    } catch (const NoMemory&) { // (this one time the picture stays as it was; given up between passes, not in a draw)
        rays_->no_memory = true;
        rays_->left_out = false;
    }
}

void Renderer::ray_make_picture() {
    RayShadows& x = *rays_;
    Target& t = const_cast<Target&>(*x.picture);
    if (x.fill_pipeline == VK_NULL_HANDLE) {
        const std::string glsl = ray_picture_shader();
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 20};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &x.fill_layout));
        x.fill_pipeline = ray_compute(glsl.c_str(), x.fill_layout);
    }
    const VkDeviceSize bytes = VkDeviceSize{t.pitch} * t.height * 4;
    if (x.fill_texels.size < bytes) {
        const Buffer larger = x.buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (x.fill_texels.buffer != VK_NULL_HANDLE) x.gone.push_back({submitted_ + 1, {}, {}, x.fill_texels});
        x.fill_texels = larger;
    }
    if (rendering_) end_rendering();
    else barrier();
    RayShadows::Frame& f = x.frames[x.frame];
    f.value = submitted_ + 1;
    const uint32_t job[5] = {static_cast<uint32_t>(f.buffer.address), static_cast<uint32_t>(f.buffer.address >> 32),
                             static_cast<uint32_t>(x.fill_texels.address), static_cast<uint32_t>(x.fill_texels.address >> 32), t.pitch};
    vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, x.fill_pipeline);
    vkCmdPushConstants(cmd(), x.fill_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(job), job);
    vkCmdDispatch(cmd(), (t.pitch + 7) / 8, (t.height + 7) / 8, 1);
    barrier();
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {t.pitch, t.height, 1};
    t.clear_aspect = 0;
    vkCmdCopyBufferToImage(cmd(), x.fill_texels.buffer, t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    barrier();
    t.written = stamp();
    note_target_written(&t);
    x.left_out = false;
    ++x.fills;
}

VkPipeline Renderer::ray_compute(const char* glsl, VkPipelineLayout layout) {
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compilation_result_t result =
        shaderc_compile_into_spv(compiler_, glsl, std::strlen(glsl), shaderc_compute_shader, "rays", "main", options);
    shaderc_compile_options_release(options);
    if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
        fatal("Vulkan: a shader of the ray traced shadows does not compile: %s", shaderc_result_get_error_message(result));
    }
    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mci.codeSize = shaderc_result_get_length(result);
    mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &module));
    shaderc_result_release(result);
    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    cpi.layout = layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateComputePipelines(ctx_.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipeline));
    vkDestroyShaderModule(ctx_.device, module, nullptr);
    return pipeline;
}

void Renderer::report_ray_failure(const char* why) {
    static std::vector<std::string> said;
    if (std::find(said.begin(), said.end(), why) != said.end()) return;
    said.emplace_back(why);
    std::fprintf(stderr, "ttt2: GPU: ray traced shadows: %s is not one they know: the game's own map used for it\n", why);
}

// What ray_copy_alpha needs, made.
void Renderer::ray_make_alpha() {
    RayShadows& x = *rays_;
    x.to_copy.clear();
    for (const auto& c : x.casters) {
        for (RayShadows::Alpha* a : {c.alpha, c.sway[0], c.sway[1]}) {
            if (a == nullptr || a->copied || std::find(x.to_copy.begin(), x.to_copy.end(), a) != x.to_copy.end()) continue;
            x.to_copy.push_back(a);
            if (a->component != 3) continue; // (nothing to be known of it)
            if (a->back.buffer == VK_NULL_HANDLE) {
                a->back = x.buffer(VkDeviceSize{(a->width + 3) & ~3u} * a->height, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                   VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            }
            a->back_value = UINT64_MAX; // (until it is copied)
        }
    }
}

// The planes of the cut-out casters' textures not copied yet.
void Renderer::ray_copy_alpha() {
    RayShadows& x = *rays_;
    if (x.to_copy.empty()) return;
    for (RayShadows::Alpha* const a : x.to_copy) {
        if (x.alpha_pipeline == VK_NULL_HANDLE) {
            const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
            VkDescriptorSetLayoutCreateInfo dci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            dci.flags = set_layout_flags();
            dci.bindingCount = 1;
            dci.pBindings = &binding;
            VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dci, nullptr, &x.alpha_set));
            const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 20};
            VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            pli.setLayoutCount = 1;
            pli.pSetLayouts = &x.alpha_set;
            pli.pushConstantRangeCount = 1;
            pli.pPushConstantRanges = &range;
            VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &x.alpha_layout));
            note_set_layout(x.alpha_layout, x.alpha_set);
            x.alpha_pipeline = ray_compute(kAlphaShader, x.alpha_layout);
            VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &x.alpha_sampler));
        }
        const VkDescriptorImageInfo image{x.alpha_sampler, a->view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &image;
        vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, x.alpha_pipeline);
        bind_descriptors(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, x.alpha_layout, 1, &w);
        const VkDeviceAddress to = x.at(x.data, a->memory);
        const uint32_t job[5] = {static_cast<uint32_t>(to), static_cast<uint32_t>(to >> 32), a->width, a->height,
                                 static_cast<uint32_t>(a->component)};
        vkCmdPushConstants(cmd(), x.alpha_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(job), job);
        vkCmdDispatch(cmd(), ((a->width + 3) / 4 + 7) / 8, (a->height + 7) / 8, 1);
        a->copied = true;
    }
    barrier();
    for (RayShadows::Alpha* const a : x.to_copy) {
        if (a->component != 3) continue;
        const VkBufferCopy region{a->memory.offset, 0, VkDeviceSize{(a->width + 3) & ~3u} * a->height};
        vkCmdCopyBuffer(cmd(), x.data.blocks[a->memory.block].buffer, a->back.buffer, 1, &region);
        a->back_value = submitted_ + 1;
    }
    barrier();
    x.to_copy.clear();
}

// What the GPU has finished with goes; now and then, what was not drawn for long.
void Renderer::ray_free() {
    RayShadows& x = *rays_;
    if (!replaying_ && frame_number_ >= x.swept + 60) {
        x.swept = frame_number_;
        const auto old = [&](uint64_t used) { return used + kUnused < frame_number_; };
        const auto data = [&](const ray::Pieces::Piece& p) {
            if (p.valid()) x.gone.push_back({submitted_ + 1, {}, p, {}});
        };
        std::erase_if(x.stills, [&](auto& e) { // (before the meshes: its parts are used at least as long)
            if (!old(e.second.used) || e.second.structure.handle == VK_NULL_HANDLE) return false;
            x.gone.push_back({submitted_ + 1, e.second.structure, {}, {}});
            return true;
        });
        std::erase_if(x.meshes, [&](auto& e) {
            if (!old(e.second.used) && !(e.second.brief && e.second.used + 8 < frame_number_)) return false;
            if (e.second.structure.handle != VK_NULL_HANDLE) x.gone.push_back({submitted_ + 1, e.second.structure, {}, {}});
            data(e.second.vertices);
            data(e.second.indices);
            return true;
        });
        const auto sweep = [&](auto& map) {
            std::erase_if(map, [&](auto& e) {
                if (!old(e.second.used)) return false;
                data(e.second.memory);
                return true;
            });
        };
        sweep(x.indices);
        sweep(x.corners);
        for (auto& [key, split] : x.splits) {
            if (old(split.used)) data(split.corners);
        }
        sweep(x.splits);
        for (auto& [t, a] : x.alphas) {
            if (old(a.used) && a.back.buffer != VK_NULL_HANDLE) x.gone.push_back({submitted_ + 1, {}, {}, a.back});
        }
        sweep(x.alphas);
        std::erase_if(x.hair, [&](const auto& e) { return old(e.second); });
        std::erase_if(x.drawn, [&](const auto& e) { return old(std::max(e.second.solid, e.second.blended)); });
    }
    if (x.gone.empty()) return;
    uint64_t done = 0;
    VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
    std::erase_if(x.gone, [&](RayShadows::Gone& g) {
        if (g.value > done) return false;
        if (g.structure.handle != VK_NULL_HANDLE) {
            if (memory_watched() != 0) living_memory().structure_dead(g.structure.address);
            x.destroy(ctx_.device, g.structure.handle, nullptr);
            x.structures.pieces.give(g.structure.memory);
        }
        x.data.pieces.give(g.data);
        ctx_.destroy_buffer(g.buffer);
        return true;
    });
}

// ---------------------------------------------------------------- the scene

// Whether the draw's pixel shader reads the picture the rays stand in for.
bool Renderer::ray_wanted(const Registers& regs) const {
    const RayShadows& x = *rays_;
    // (Built long ago: meshes not drawn since are let go, ray_free.)
    if (x.picture == nullptr || x.built_frame + kUnused / 2 < frame_number_ || (!x.structures_of.there() && !x.ground.empty())) return false;
    const uint32_t base = kResourceBase + (resource::kPsTexture + kShadowSlot) * resource::kWords * 4;
    if ((regs[base + 24] >> 30) != (resource::kTypeValidTexture >> 30)) return false;
    return ((regs[base + 8] << 8) & ~0x700u) == (x.picture->address & ~0x700u);
}

// The rays' data for a draw whose shader has them.
void Renderer::ray_give(const ShaderModule* vs, abi::DrawConstants& dc) {
    RayShadows& x = *rays_;
    RayShadows::Frame& f = x.frames[x.frame];
    f.value = submitted_ + 1;
    const bool skinned = x.look == RayLook::kNatural && ray_skinned(vs, dc);
    x.on_skinned += skinned;
    dc.ps_buf[kRayBuffer] = {static_cast<uint32_t>(f.buffer.address), static_cast<uint32_t>(f.buffer.address >> 32), sizeof(RayFrame),
                             // (Whether its surface is a skinned caster's own.)
                             skinned};
    ++x.replaced;
}

bool Renderer::ray_skinned(const ShaderModule* vs, const abi::DrawConstants& dc) const {
    const auto& all = rays_->skinned_vertices;
    for (int i = 0; i < 16; ++i) { // (of those it reads: others may be left bound)
        const abi::Buffer& b = dc.vb[i];
        if (b.size != 0 && vs->info.vb_extent[i] != 0 && std::binary_search(all.begin(), all.end(), b.address_lo | VkDeviceAddress{b.address_hi} << 32)) return true;
    }
    return false;
}

// Whether the title's shadow map has rays in its place now.
bool Renderer::ray_on() const { return rays_ != nullptr && (rays_->shadows || light_on()); }

void Renderer::ray_pass() {
    if (rays_ == nullptr) return;
    RayShadows& x = *rays_;
    x.structures_of.next();
    if (x.shadows) return;
    // (With the traced light alone nobody notes a map while the light is off:
    // what the last lit one had stands for nothing in this pass.)
    x.open = x.left_out = false;
    x.casters.clear();
    x.matrix_set = false;
    x.failed = nullptr;
}

void Renderer::ray_used() {
    if (rays_ != nullptr && rays_->structures_of.there()) rays_->frames[rays_->frame].value = submitted_ + 1;
}

uint64_t Renderer::ray_last_use() const {
    uint64_t last = 0;
    for (const RayShadows::Frame& f : rays_->frames) last = std::max(last, f.value);
    return last;
}

void Renderer::ray_picture_gone(VkImageView view) {
    for (RayShadows::Caster& c : rays_->casters) {
        if (c.picture == view) c.picture = VK_NULL_HANDLE;
    }
}

void Renderer::ray_let_go(const Buffer& b) {
    if (rays_ == nullptr) return;
    RayShadows& x = *rays_;
    const auto in = [&](const RayShadows::Caster& c) { return c.mesh == nullptr && c.vertices >= b.address && c.vertices < b.address + b.size; };
    if (std::any_of(x.noted.begin(), x.noted.end(), [&](const auto& e) { return in(e.second); })) {
        x.noted.clear();
        x.noted_frame = UINT64_MAX - 1;
    }
    if (std::any_of(x.cast_people.begin(), x.cast_people.end(), in)) x.cast_frame = UINT64_MAX - 1;
    if (std::any_of(x.casters.begin(), x.casters.end(), in)) {
        x.casters.clear();
        x.structures_of.forget();
    }
    x.skinned_frame = UINT64_MAX; // (another may come to lie there)
}

// What moves, as this pass's structure and its casters' table (0: nothing).
// Never a former pass's: the one in which a stage's mark is seen first builds
// none, as the light was off when its map was drawn, and the last there is
// belongs to the fight before, whose vertices were given back in the menus.
void Renderer::ray_structure(VkDeviceAddress& structure, VkDeviceAddress& casters) {
    structure = casters = 0;
    if (rays_ == nullptr || rays_->picture == nullptr || !rays_->structures_of.there()) return;
    RayShadows::Frame& f = rays_->frames[rays_->frame];
    f.value = submitted_ + 1;
    RayFrame head;
    std::memcpy(&head, f.buffer.mapped, sizeof(head));
    structure = head.structure[0] | VkDeviceAddress{head.structure[1]} << 32;
    casters = head.casters[0] | VkDeviceAddress{head.casters[1]} << 32;
}

// What this submission's rays read (memory_watch.h).
void Renderer::ray_check() {
    const RayShadows& x = *rays_;
    const RayShadows::Frame& f = x.frames[x.frame];
    if (f.value != submitted_ + 1 || f.buffer.mapped == nullptr) return;
    RayFrame head;
    std::memcpy(&head, f.buffer.mapped, sizeof(head));
    const auto address = [](const uint32_t* w) { return w[0] | VkDeviceAddress{w[1]} << 32; };
    if (address(head.structure) == 0) return;
    check_structure("what moves", address(head.structure));
    check_bytes("the casters' table", address(head.casters), VkDeviceSize{f.entries} * sizeof(RayCaster));
    for (uint32_t i = 0; i < f.instances; ++i) {
        VkAccelerationStructureInstanceKHR one;
        std::memcpy(&one, f.buffer.mapped + f.instances_at + i * sizeof(one), sizeof(one));
        check_structure("one of what moves", one.accelerationStructureReference);
    }
    for (uint32_t i = 0; i < f.entries; ++i) {
        RayCaster c;
        std::memcpy(&c, f.buffer.mapped + (address(head.casters) - f.buffer.address) + i * sizeof(c), sizeof(c));
        if (address(c.alpha) == 0) continue;
        check_bytes("a caster's picture", address(c.alpha), VkDeviceSize{((c.size & 0xFFFF) + 3) & ~3u} * (c.size >> 16));
        check_bytes("a caster's corners", address(c.corners), 12);
    }
}

// The same casters for the traced light, in their table's order.
void Renderer::ray_things(std::vector<MovingThing>& out) const {
    out.clear();
    const RayShadows& x = *rays_;
    for (const auto& [which, tested] : x.entries) {
        if ((which & RayShadows::kGround) != 0) {
            const GroundTile& g = x.ground[(which & ~RayShadows::kGround) / RayShadows::kGroundParts];
            MovingThing& t = out.emplace_back();
            light_ground_part(*g.place, g.first + which % RayShadows::kGroundParts, t);
            std::memcpy(t.world, g.world, sizeof(t.world));
            continue;
        }
        if (which >= x.casters.size()) { // (the map was cleared again since: nothing is known of them any more)
            if (memory_watched() != 0) std::fprintf(stderr, "ttt2: GPU: ADDRESS CHECK: frame %llu: the casters of this pass are gone, %zu of them listed\n", static_cast<unsigned long long>(frame_number_), x.entries.size());
            out.clear();
            return;
        }
        const RayShadows::Caster& c = x.casters[which];
        MovingThing& t = out.emplace_back();
        t.vertices = c.vertices;
        t.indices = c.triangles != nullptr ? x.at(x.data, *c.triangles) + (tested ? uint64_t{c.solid} * 12 : 0) : 0;
        t.stride = c.stride;
        t.triangles = c.mesh != nullptr ? 0 : tested ? c.tested : c.solid; // (a stage's: none, it is in the room)
        t.first = c.indices->first;
        t.last = c.indices->last;
        t.buffer = c.buffer;
        t.buffer_size = c.buffer_size;
        t.index_address = c.index_address;
        t.index_count = c.index_count;
        t.base_vertex = c.base_vertex;
        t.cull = c.cull;
        t.counter_clockwise = c.counter_clockwise;
        t.tested = tested;
        t.strands = c.mesh == nullptr && (c.tested > c.solid || c.hair);
        std::memcpy(t.world, c.world.data(), sizeof(t.world));
        t.person = c.person;
        t.picture = c.picture;
        t.corners = c.corners_at;
        t.corner_stride = c.corner_stride;
        if (c.loose) {
            t.loose = true;
            t.vertices = x.at(x.data, c.mesh->vertices);
            t.indices = x.at(x.data, c.mesh->indices);
            t.snow = c.snow;
            t.stride = c.mesh->stride;
            t.triangles = c.solid;
            t.first = 0;
            t.last = c.mesh->vertex_count - 1;
        }
    }
}

// A draw of the scene that is a fighter's hair: its shadow caster lets light through from the next frame on.
void Renderer::ray_hair(const Draw& d) { rays_->hair[uint64_t{d.index_address} << 32 | d.count] = frame_number_; }

// How the scene draws a part of a fighter; and whether it is glass: always laid over what is
// behind it, never solid as well (cloth's soft edge is drawn once more over the solid cloth).
void Renderer::ray_drawn(const Draw& d, bool blended) {
    RayShadows::Drawn& one = rays_->drawn[uint64_t{d.index_address} << 32 | d.count];
    (blended ? one.blended : one.solid) = frame_number_;
}
bool Renderer::ray_see_through(const Draw& d) const {
    if (rays_ == nullptr) return false;
    const auto it = rays_->drawn.find(uint64_t{d.index_address} << 32 | d.count);
    return it != rays_->drawn.end() && it->second.blended != 0 && it->second.solid + 60 < it->second.blended;
}

RayLook Renderer::ray_look() const { return rays_->look; }

bool Renderer::ray_share() const { return rays_->share; }

void Renderer::ray_kept() { ++rays_->kept; }

void Renderer::ray_statistics() {
    RayShadows& x = *rays_;
    const double now = now_ms();
    if (x.window == 0) x.window = now;
    if (!x.statistics || now - x.window < 5000) return;
    x.window = now;
    if (x.builds != 0) {
        const double n = static_cast<double>(x.builds);
        std::fprintf(stderr, "ttt2: GPU: ray shadows: %llu passes, %.1f casters, structures %.3f ms on the GPU (%.3f the most), "
                             "%.3f ms (%.3f) and noting %.3f ms on the processor; %.0f triangles solid, %.0f tested; %.1f draws with rays (%.1f of skinned ones), %.1f with the map; "
                             "%llu structures new, %zu meshes; %.0f instances; %llu passes without; the map left out %llu times, filled %llu; %.1f + %.1f MiB\n",
                     static_cast<unsigned long long>(x.builds), static_cast<double>(x.casters_seen) / n,
                     x.timed ? x.gpu_ms / static_cast<double>(x.timed) : 0, x.gpu_max, x.cpu_ms / n, x.cpu_max, x.note_ms / n,
                     static_cast<double>(x.solid) / n, static_cast<double>(x.tested) / n,
                     static_cast<double>(x.replaced) / n, static_cast<double>(x.on_skinned) / n, static_cast<double>(x.kept) / n,
                     static_cast<unsigned long long>(x.new_meshes), x.meshes.size(), static_cast<double>(x.instances) / n, static_cast<unsigned long long>(x.failures),
                     static_cast<unsigned long long>(x.left), static_cast<unsigned long long>(x.fills),
                     static_cast<double>(x.data.pieces.used()) / 1048576, static_cast<double>(x.structures.pieces.used()) / 1048576);
    }
    x.gpu_ms = x.gpu_max = x.cpu_ms = x.cpu_max = x.note_ms = 0;
    x.timed = x.builds = x.casters_seen = x.replaced = x.on_skinned = x.kept = x.new_meshes = x.failures = x.left = x.fills = x.solid = x.tested = x.instances = 0;
}

} // namespace cafe::gpu::vk
