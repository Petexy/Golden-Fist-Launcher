// Textures and samplers.
//
// A texture is a GPU image for one texture resource (the seven
// SQ_TEX_RESOURCE words). Its contents come from guest memory, detiled,
// or from a render target at the same address if the GPU wrote that last.
// GX2Invalidate (SURFACE_SYNC) marks textures whose memory the CPU wrote;
// a dirty texture reloads if the data's hash changed. Textures matching a
// replacement (gpu/replacements.h) show its RGBA8 contents instead.
// Textures and targets the title stopped using are freed (evict_unused).

#include "gpu/vulkan/renderer.h"

#include "gpu/latte.h"
#include "gpu/replacements.h"
#include "gpu/tiling.h"
#include "gx2/internal.h"

#include "cafe/runtime.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#include "host/digest.h"

namespace cafe::gpu::vk {
namespace {

using namespace latte;

uint64_t hash_words(const uint32_t* words, size_t count) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < count; ++i) h = (h ^ words[i]) * 0x100000001B3ull;
    return h;
}

// Fast hash of guest data, 8 bytes at a time.
uint64_t hash_bytes(const uint8_t* data, size_t size) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ size;
    size_t i = 0;
    for (; i + 8 <= size; i += 8) {
        uint64_t v;
        std::memcpy(&v, data + i, 8);
        h = (h ^ (v * 0xBF58476D1CE4E5B9ull)) * 0x94D049BB133111EBull;
        h ^= h >> 29;
    }
    for (; i < size; ++i) h = (h ^ data[i]) * 0x100000001B3ull;
    return h;
}

// ------------------------------------------------- BC textures, decoded
//
// For devices without textureCompressionBC. Our own decoder, from the
// formats' definitions (Khronos Data Format Specification, "S3TC" and
// "RGTC"): one invocation per 4x4 block; colours interpolated in 8 bits per
// component, rounded to nearest. BC1-3 give RGBA8 (sRGB ones RGBA8 sRGB,
// interpolated before the conversion, as the definition says), BC4 R8, BC5
// RG8 (unsigned or signed): formats every Vulkan device samples and filters.

bool is_bc(VkFormat f) { return f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_BC5_SNORM_BLOCK; }

// The uncompressed format for a BC format, and its bytes per texel.
VkFormat decoded_bc_format(VkFormat f, uint32_t& bytes) {
    switch (f) {
    case VK_FORMAT_BC4_UNORM_BLOCK: bytes = 1; return VK_FORMAT_R8_UNORM;
    case VK_FORMAT_BC4_SNORM_BLOCK: bytes = 1; return VK_FORMAT_R8_SNORM;
    case VK_FORMAT_BC5_UNORM_BLOCK: bytes = 2; return VK_FORMAT_R8G8_UNORM;
    case VK_FORMAT_BC5_SNORM_BLOCK: bytes = 2; return VK_FORMAT_R8G8_SNORM;
    case VK_FORMAT_BC1_RGB_SRGB_BLOCK:
    case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
    case VK_FORMAT_BC2_SRGB_BLOCK:
    case VK_FORMAT_BC3_SRGB_BLOCK: bytes = 4; return VK_FORMAT_R8G8B8A8_SRGB;
    default: bytes = 4; return VK_FORMAT_R8G8B8A8_UNORM;
    }
}

constexpr const char* kBcShader = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 64) in;
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Blocks { uint w[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) writeonly buffer Texels { uint w[]; };
layout(push_constant) uniform Job {
    uvec2 src, dst;   // device addresses: blocks, texels
    uint blocks_x;    // blocks in a row
    uint rows;        // rows of blocks (every slice's)
    uint kind;        // 1-5: BC1-5; +8: signed (BC4, BC5)
    uint pitch;       // words in a row of texels
} job;

uvec3 rgb565(uint c) {
    uint r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
    return uvec3((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));
}

// A colour block (words c: endpoints, then 2-bit indices), texel i. Three
// colours and transparent black when c0 <= c1, unless always four (BC2, BC3).
uvec4 colour(uint c, uint indices, uint i, bool always_four) {
    uint e0 = c & 0xFFFFu, e1 = c >> 16;
    uvec3 a = rgb565(e0), b = rgb565(e1);
    uint s = (indices >> (2u * i)) & 3u;
    if (s == 0u) return uvec4(a, 255u);
    if (s == 1u) return uvec4(b, 255u);
    if (always_four || e0 > e1) return uvec4(s == 2u ? (2u * a + b + 1u) / 3u : (a + 2u * b + 1u) / 3u, 255u);
    return s == 2u ? uvec4((a + b + 1u) / 2u, 255u) : uvec4(0u);
}

// A BC4 block (BC3's alpha, BC5's halves): words lo, hi; texel i; the value
// as an unsigned byte, or a signed one (its bits).
uint single(uint lo, uint hi, uint i, bool signed_) {
    uint p = 16u + 3u * i;
    uint s = p < 32u ? (lo >> p) | (p > 29u ? hi << (32u - p) : 0u) : hi >> (p - 32u);
    s &= 7u;
    if (!signed_) {
        int a = int(lo & 0xFFu), b = int((lo >> 8) & 0xFFu), v;
        if (s == 0u) v = a;
        else if (s == 1u) v = b;
        else if (a > b) v = ((8 - int(s)) * a + (int(s) - 1) * b + 3) / 7;
        else if (s == 6u) v = 0;
        else if (s == 7u) v = 255;
        else v = ((6 - int(s)) * a + (int(s) - 1) * b + 2) / 5;
        return uint(v);
    }
    int a = max(int(lo << 24) >> 24, -127), b = max(int(lo << 16) >> 24, -127);
    float v;
    if (s == 0u) v = float(a);
    else if (s == 1u) v = float(b);
    else if (a > b) v = round(float((8 - int(s)) * a + (int(s) - 1) * b) / 7.0);
    else if (s == 6u) v = -127.0;
    else if (s == 7u) v = 127.0;
    else v = round(float((6 - int(s)) * a + (int(s) - 1) * b) / 5.0);
    return uint(int(v)) & 0xFFu;
}

void main() {
    uint block = (gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x) * 64u + gl_LocalInvocationID.x;
    if (block >= job.blocks_x * job.rows) return;
    uint bx = block % job.blocks_x, by = block / job.blocks_x;
    uint kind = job.kind & 7u;
    bool signed_ = (job.kind & 8u) != 0u;
    Blocks src = Blocks(job.src);
    Texels dst = Texels(job.dst);
    uint at = block * (kind == 1u || kind == 4u ? 2u : 4u);
    uint w0 = src.w[at], w1 = src.w[at + 1u];
    uint w2 = kind == 1u || kind == 4u ? 0u : src.w[at + 2u], w3 = kind == 1u || kind == 4u ? 0u : src.w[at + 3u];
    for (uint y = 0u; y < 4u; ++y) {
        uint row = (by * 4u + y) * job.pitch;
        if (kind == 4u) {
            uint packed = 0u;
            for (uint x = 0u; x < 4u; ++x) packed |= single(w0, w1, y * 4u + x, signed_) << (8u * x);
            dst.w[row + bx] = packed;
        } else if (kind == 5u) {
            for (uint x = 0u; x < 4u; x += 2u) {
                uint i = y * 4u + x;
                dst.w[row + bx * 2u + x / 2u] = single(w0, w1, i, signed_) | single(w2, w3, i, signed_) << 8 |
                                                single(w0, w1, i + 1u, signed_) << 16 | single(w2, w3, i + 1u, signed_) << 24;
            }
        } else {
            for (uint x = 0u; x < 4u; ++x) {
                uint i = y * 4u + x;
                uvec4 c;
                if (kind == 1u) {
                    c = colour(w0, w1, i, false);
                } else {
                    c = colour(w2, w3, i, true);
                    c.a = kind == 2u ? ((i < 8u ? w0 : w1) >> (4u * (i & 7u)) & 15u) * 17u : single(w0, w1, i, false);
                }
                dst.w[row + bx * 4u + x] = c.r | c.g << 8 | c.b << 16 | c.a << 24;
            }
        }
    }
}
)";

VkImageViewType view_type_of(uint32_t dim) {
    switch (dim) {
    case gx2::kDim1D: return VK_IMAGE_VIEW_TYPE_1D;
    case gx2::kDim3D: return VK_IMAGE_VIEW_TYPE_3D;
    case gx2::kDimCube: return VK_IMAGE_VIEW_TYPE_CUBE;
    case gx2::kDim1DArray: return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
    case gx2::kDim2DArray: case gx2::kDim2DMsaaArray: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    default: return VK_IMAGE_VIEW_TYPE_2D;
    }
}

struct Resource {
    uint32_t dim, tile_mode, width, height, depth, format, base, mips, base_level, last_level, first_slice, last_slice;
    bool depth_tiles;
    uint32_t sel[4];
};

Resource decode(const uint32_t* w) {
    Resource r{};
    r.dim = w[0] & 7;
    r.tile_mode = (w[0] >> 3) & 0xF;
    r.depth_tiles = (w[0] >> 7) & 1;
    r.width = ((w[0] >> 19) & 0x1FFF) + 1;
    r.height = (w[1] & 0x1FFF) + 1;
    r.depth = ((w[1] >> 13) & 0x1FFF) + 1;
    r.format = texture_surface_format(w[1], w[4]);
    r.base = w[2] << 8;
    r.mips = w[3] << 8;
    for (int i = 0; i < 4; ++i) r.sel[i] = (w[4] >> (16 + 3 * i)) & 7;
    r.base_level = (w[4] >> 28) & 0xF;
    r.last_level = w[5] & 0xF;
    r.first_slice = (w[5] >> 4) & 0x1FFF;
    r.last_slice = (w[5] >> 17) & 0x1FFF;
    if (r.dim == gx2::kDim1D || r.dim == gx2::kDim1DArray) r.height = 1;
    if (r.dim == gx2::kDimCube) r.depth *= 6;
    if (r.dim == gx2::kDim1D || r.dim == gx2::kDim2D || r.dim == gx2::kDim2DMsaa) r.depth = 1;
    if (r.dim == gx2::kDim2DMsaa || r.dim == gx2::kDim2DMsaaArray) r.last_level = 0; // LAST_LEVEL holds the samples
    return r;
}

// The GX2 surface a resource describes, laid out as GX2 laid it out.
gx2::Surface surface_of(const Resource& r) {
    gx2::Surface s{};
    s.dim = r.dim == gx2::kDim2DMsaa ? gx2::kDim2D : r.dim == gx2::kDim2DMsaaArray ? gx2::kDim2DArray : r.dim;
    s.width = r.width;
    s.height = r.height;
    s.depth = r.depth;
    s.mip_levels = r.last_level + 1;
    s.format = r.format;
    s.use = gx2::surface_use::kTexture | (r.depth_tiles ? gx2::surface_use::kDepthBuffer : 0);
    s.tile_mode = r.tile_mode;
    s.swizzle = gx2::is_macro_tiled(r.tile_mode) ? (r.base & 0x700) : 0;
    s.image = gx2::is_macro_tiled(r.tile_mode) ? r.base & ~0x700u : r.base;
    s.mipmaps = gx2::is_macro_tiled(r.tile_mode) ? r.mips & ~0x700u : r.mips;
    gx2::calc_surface_size_and_alignment(s);
    return s;
}

VkComponentSwizzle component(const FormatInfo& f, uint32_t sel) {
    static constexpr VkComponentSwizzle kRgba[] = {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                                   VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    switch (sel) {
    case 0: case 1: case 2: case 3: {
        const VkComponentSwizzle m[] = {f.swizzle.r, f.swizzle.g, f.swizzle.b, f.swizzle.a};
        return m[sel] == VK_COMPONENT_SWIZZLE_IDENTITY ? kRgba[sel] : m[sel];
    }
    case 4: return VK_COMPONENT_SWIZZLE_ZERO;
    default: return VK_COMPONENT_SWIZZLE_ONE;
    }
}

} // namespace

Texture* Renderer::texture(const uint32_t words[7]) {
    const uint64_t key = hash_words(words, 7);
    auto& entry = textures_[key];
    if (entry && !std::equal(entry->words.begin(), entry->words.end(), words)) {
        fatal("GPU: texture key collision");
    }
    if (!entry) {
        const Resource r = decode(words);
        const FormatInfo f = color_format(r.format);
        if (f.format == VK_FORMAT_UNDEFINED) {
            static uint32_t reported = 0;
            if (reported != r.format) {
                std::fprintf(stderr, "ttt2: gpu: unsupported texture format 0x%03X (dim %u, %ux%u)\n", r.format, r.dim,
                             r.width, r.height);
            }
            reported = r.format;
            textures_.erase(key);
            return nullptr;
        }
        auto t = std::make_unique<Texture>();
        std::copy(words, words + 7, t->words.begin());
        create_texture_image(*t, Scale{});
        const gx2::Surface s = surface_of(r);
        t->memory[0][0] = s.image;
        t->memory[0][1] = s.image + s.image_size;
        t->memory[1][0] = s.mipmaps;
        t->memory[1][1] = s.mip_levels > 1 ? uint32_t{s.mipmaps} + s.mipmap_size : uint32_t{s.mipmaps};
        for (uint32_t level = 0; level < std::min(r.last_level + 1, 14u); ++level) {
            uint32_t address = level == 0 ? uint32_t{s.image}
                                          : s.mipmaps + (level > 1 ? uint32_t{s.mip_level_offset[level - 1]} : 0u);
            if (gx2::is_macro_tiled(r.tile_mode)) address &= ~0x700u;
            t->level_address[level] = address;
        }
        for (const auto& range : t->memory) {
            if (range[1] > range[0]) for_pages(range[0], range[1], [&](uint32_t page) { texture_pages_[page].push_back(t.get()); });
        }
        entry = std::move(t);
    }
    note_used(*entry);
    load_texture(*entry);
    return entry.get();
}

// (Re)creates a texture's image and view, `scale` times the resource's size.
void Renderer::create_texture_image(Texture& t, Scale scale) {
    if (t.image.image != VK_NULL_HANDLE) {
        submit(true); // recorded work may still use the old image
        picture_gone(t.view); // (the rest of this pass is not to)
        vkDestroyImageView(ctx_.device, t.view, nullptr);
        destroy_image(t.image);
    }
    if (t.decoded.image != VK_NULL_HANDLE) {
        vkDestroyImageView(ctx_.device, t.decoded_view, nullptr);
        destroy_image(t.decoded);
        t.decoded_view = VK_NULL_HANDLE;
    }
    const Resource r = decode(t.words.data());
    const FormatInfo f = color_format(t.rgba ? fmt::k8_8_8_8 : r.format);
    t.scale = scale;
    const uint32_t layers = r.depth;
    uint32_t texel_bytes = 0;
    const VkFormat decoded = is_bc(f.format) ? decoded_bc_format(f.format, texel_bytes) : f.format;
    const VkFormat format = decode_bc_ ? decoded : f.format;
    t.image = create_image(format, VK_IMAGE_ASPECT_COLOR_BIT, scaled(r.width, scale.x), scaled(r.height, scale.y),
                           layers, r.last_level + 1,
                           VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           view_type_of(r.dim));
    if (ab_bc_ && decoded != f.format) {
        t.decoded = create_image(decoded, VK_IMAGE_ASPECT_COLOR_BIT, scaled(r.width, scale.x), scaled(r.height, scale.y),
                                 layers, r.last_level + 1,
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                 view_type_of(r.dim));
    }
    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = t.image.image;
    vci.viewType = view_type_of(r.dim);
    vci.format = format;
    vci.components = {component(f, r.sel[0]), component(f, r.sel[1]), component(f, r.sel[2]), component(f, r.sel[3])};
    const uint32_t base_level = std::min(r.base_level, r.last_level);
    const uint32_t array_layers = r.dim == gx2::kDim3D ? 1 : layers;
    uint32_t first = std::min(r.first_slice, array_layers - 1);
    uint32_t count = std::min(r.last_slice, array_layers - 1) - first + 1;
    if (vci.viewType == VK_IMAGE_VIEW_TYPE_CUBE) {
        first = 0;
        count = 6;
    } else if (vci.viewType == VK_IMAGE_VIEW_TYPE_2D || vci.viewType == VK_IMAGE_VIEW_TYPE_1D ||
               vci.viewType == VK_IMAGE_VIEW_TYPE_3D) {
        count = 1;
    }
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, base_level, r.last_level - base_level + 1, first, count};
    VK_CHECK(vkCreateImageView(ctx_.device, &vci, nullptr, &t.view));
    if (t.decoded.image != VK_NULL_HANDLE) {
        vci.image = t.decoded.image;
        vci.format = decoded;
        VK_CHECK(vkCreateImageView(ctx_.device, &vci, nullptr, &t.decoded_view));
    }
}

void Renderer::decode_blocks(VkDeviceAddress src, VkDeviceAddress dst, uint32_t blocks_x, uint32_t rows, VkFormat bc) {
    if (bc_pipeline_ == VK_NULL_HANDLE) {
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result =
            shaderc_compile_into_spv(compiler_, kBcShader, std::strlen(kBcShader), shaderc_compute_shader, "bc", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: the BC decoding shader does not compile: %s", shaderc_result_get_error_message(result));
        }
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = shaderc_result_get_length(result);
        mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        VkShaderModule module;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &module));
        shaderc_result_release(result);
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 32};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &bc_layout_));
        VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main",
                     nullptr};
        cpi.layout = bc_layout_;
        VK_CHECK(vkCreateComputePipelines(ctx_.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &bc_pipeline_));
        vkDestroyShaderModule(ctx_.device, module, nullptr);
    }
    uint32_t texel_bytes = 0;
    decoded_bc_format(bc, texel_bytes);
    const uint32_t kind = bc <= VK_FORMAT_BC1_RGBA_SRGB_BLOCK ? 1
                          : bc <= VK_FORMAT_BC2_SRGB_BLOCK    ? 2
                          : bc <= VK_FORMAT_BC3_SRGB_BLOCK    ? 3
                          : bc <= VK_FORMAT_BC4_SNORM_BLOCK   ? 4
                                                              : 5;
    const bool signed_ = bc == VK_FORMAT_BC4_SNORM_BLOCK || bc == VK_FORMAT_BC5_SNORM_BLOCK;
    const uint32_t job[8] = {static_cast<uint32_t>(src), static_cast<uint32_t>(src >> 32), static_cast<uint32_t>(dst),
                             static_cast<uint32_t>(dst >> 32), blocks_x, rows, kind | (signed_ ? 8u : 0u),
                             blocks_x * texel_bytes};
    const VkCommandBuffer c = cmd();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, bc_pipeline_);
    vkCmdPushConstants(c, bc_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof job, job);
    const uint32_t groups = (blocks_x * rows + 63) / 64;
    const uint32_t gx = std::min(groups, 65535u);
    vkCmdDispatch(c, gx, (groups + gx - 1) / gx, 1);
    profile_mark("BC decode", blocks_x, rows, kind);
}

void Renderer::copy_depth_to_texture(const Target& src, Texture& t, uint32_t width, uint32_t height) {
    note_target_read(&src);
    do_clear(src);
    const uint32_t bytes = src.image.format == VK_FORMAT_D16_UNORM ? 2 : 4;
    if (t.scale != src.scale) create_texture_image(t, src.scale);
    width = std::min({scaled(width, src.scale.x), src.image.width, t.image.width});
    height = std::min({scaled(height, src.scale.y), src.image.height, t.image.height});
    // Through a buffer in video memory: depth and colour images do not
    // copy directly. (The barriers order reuse across submissions.)
    const VkDeviceSize size = VkDeviceSize{width} * height * bytes;
    if (depth_staging_.size < size) {
        if (depth_staging_.buffer != VK_NULL_HANDLE) {
            submit(true);
            ctx_.destroy_buffer(depth_staging_);
        }
        depth_staging_ = ctx_.create_buffer(std::max<VkDeviceSize>(size, 64u << 20),
                                            VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    }
    if (bench_.flags & Bench::kNoCopies) return;
    end_rendering();
    barrier();
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vkCmdCopyImageToBuffer(cmd(), src.image.image, VK_IMAGE_LAYOUT_GENERAL, depth_staging_.buffer, 1, &region);
    barrier();
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vkCmdCopyBufferToImage(cmd(), depth_staging_.buffer, t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    barrier();
    profile_mark("depth to texture", src.address, width, height);
}

bool Renderer::view_target(Texture& t, Target& src, uint32_t width, uint32_t height, const uint32_t sel[4]) {
    if (bench_.flags & Bench::kOldWays || scaled(width, src.scale.x) != src.image.width ||
        scaled(height, src.scale.y) != src.image.height ||
        std::find(attached_.begin(), attached_.end(), &src) != attached_.end()) {
        return false;
    }
    // Depth sampled through a depth view, filtered if it may be.
    const bool depth = src.depth;
    if (depth && !(ctx_.format_features(src.image.format) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) return false;
    const uint32_t key = sel[0] | sel[1] << 3 | sel[2] << 6 | sel[3] << 9;
    VkImageView view = VK_NULL_HANDLE;
    for (const auto& [k, v] : src.views) {
        if (k == key) view = v;
    }
    if (view == VK_NULL_HANDLE) {
        const FormatInfo f = depth ? FormatInfo{} : color_format(src.format);
        const auto select = [&](uint32_t s) {
            // (A depth view's other components read as 0, 0, 1; its ONE
            // need not be supported.)
            if (depth) return s == 0 ? VK_COMPONENT_SWIZZLE_R : s == 3 || s == 5 ? VK_COMPONENT_SWIZZLE_A : VK_COMPONENT_SWIZZLE_ZERO;
            return component(f, s);
        };
        VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vci.image = src.image.image;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = src.image.format;
        vci.components = {select(sel[0]), select(sel[1]), select(sel[2]), select(sel[3])};
        vci.subresourceRange = {depth ? VkImageAspectFlags{VK_IMAGE_ASPECT_DEPTH_BIT} : src.image.aspect, 0, 1, 0, 1};
        VK_CHECK(vkCreateImageView(ctx_.device, &vci, nullptr, &view));
        src.views.emplace_back(key, view);
    }
    do_clear(src);
    t.viewed = &src;
    t.target_view = view;
    return true;
}

static void report_target_texture_once(uint32_t format, Scale scale) {
    static bool reported = false;
    if (!reported) {
        std::fprintf(stderr, "ttt2: gpu: compressed texture (fmt 0x%03X) over an upscaled render target (x%g)\n", format,
                     static_cast<double>(scale.x));
    }
    reported = true;
}

// Render targets holding a texture's levels: written by the GPU after the
// CPU last wrote that memory, with elements of the texture's size. Elements
// are texels, or 4x4 blocks of a compressed texture: the title compresses
// textures on the GPU by rendering each block as one 64- or 128-bit texel
// (BC1 over R16G16B16A16, BC3 over R32G32B32A32), and the console reads the
// same memory either way. Returns false when level 0 has no such target.
bool Renderer::load_texture_from_targets(Texture& t) {
    const Resource r = decode(t.words.data());
    const FormatInfo f = color_format(r.format);
    const uint32_t levels = std::min(r.last_level + 1, 14u);
    const Target* sources[14] = {};
    uint64_t newest = 0;
    for (uint32_t level = 0; level < levels; ++level) {
        const uint32_t address = t.level_address[level];
        const Target* src = find_target(address, 0, false);
        if (src == nullptr || src->written <= src->overwritten) {
            if (level == 0) return false;
            continue;
        }
        if (color_format(src->format).bytes != f.bytes) {
            static std::set<uint64_t> reported;
            if (reported.insert(uint64_t{address} << 32 | r.format << 12 | src->format).second) {
                std::fprintf(stderr,
                             "ttt2: gpu: texture 0x%08X level %u (fmt 0x%03X, %ux%u) over a render target of format "
                             "0x%03X\n",
                             address, level, r.format, r.width, r.height, src->format);
            }
            if (level == 0) return false;
            continue;
        }
        sources[level] = src;
        note_target_read(src);
        newest = std::max(newest, src->written);
    }
    if (levels == 1 && r.depth == 1 && (r.dim == gx2::kDim2D || r.dim == gx2::kDim2DMsaa) &&
        color_format(sources[0]->format).format == f.format &&
        view_target(t, *const_cast<Target*>(sources[0]), r.width, r.height, r.sel)) {
        return true;
    }
    if (t.source == sources[0] && t.loaded >= newest && t.scale == sources[0]->scale) return true;
    // An upscaled target gives an upscaled texture; levels of another scale
    // than level 0 are left out.
    const Scale scale = sources[0]->scale;
    if (scale.upscaled() && f.compressed) {
        report_target_texture_once(r.format, scale);
        return false;
    }
    if (t.scale != scale) create_texture_image(t, scale);
    if (bench_.flags & Bench::kNoCopies) return true;
    const uint32_t block = f.compressed ? 4 : 1;
    for (uint32_t level = 0; level < levels; ++level) {
        if (sources[level]) do_clear(*sources[level]);
    }
    end_rendering();
    barrier();
    for (uint32_t level = 0; level < levels; ++level) {
        const Target* src = sources[level];
        if (src == nullptr || src->scale != scale) continue;
        // The level's size, within the destination's level: at 1.5 an odd
        // size rounds up, and the image's levels halve its rounded size.
        const uint32_t width =
            std::min(scaled(std::max(1u, r.width >> level), scale.x), std::max(1u, t.image.width >> level));
        const uint32_t height =
            std::min(scaled(std::max(1u, r.height >> level), scale.y), std::max(1u, t.image.height >> level));
        // In source texels, which are the destination's blocks.
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
        region.extent = {std::min((width + block - 1) / block, src->image.width),
                         std::min((height + block - 1) / block, src->image.height), 1};
        if (f.compressed && (decode_bc_ || t.decoded.image != VK_NULL_HANDLE)) {
            // The blocks to a buffer, decoded, into the image.
            const uint32_t bw = region.extent.width, bh = region.extent.height;
            uint32_t texel_bytes = 0;
            decoded_bc_format(f.format, texel_bytes);
            const VkDeviceSize blocks_room = (VkDeviceSize{bw} * bh * f.bytes + 255) & ~VkDeviceSize{255};
            VkDeviceSize blocks_at = 0;
            upload(blocks_room + VkDeviceSize{bw} * 4 * bh * 4 * texel_bytes, 16, blocks_at);
            const VkDeviceSize texels_at = blocks_at + blocks_room;
            VkBufferImageCopy out{};
            out.bufferOffset = blocks_at;
            out.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            out.imageExtent = {bw, bh, 1};
            vkCmdCopyImageToBuffer(cmd(), src->image.image, VK_IMAGE_LAYOUT_GENERAL, ring_.buffer(), 1, &out);
            barrier();
            decode_blocks(ring_.address() + blocks_at, ring_.address() + texels_at, bw, bh, f.format);
            barrier();
            VkBufferImageCopy in{};
            in.bufferOffset = texels_at;
            in.bufferRowLength = bw * 4;
            in.bufferImageHeight = bh * 4;
            in.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
            in.imageExtent = {std::min(width, bw * 4), std::min(height, bh * 4), 1};
            vkCmdCopyBufferToImage(cmd(), ring_.buffer(), decode_bc_ ? t.image.image : t.decoded.image,
                                   VK_IMAGE_LAYOUT_GENERAL, 1, &in);
            if (decode_bc_) continue;
        }
        vkCmdCopyImage(cmd(), src->image.image, VK_IMAGE_LAYOUT_GENERAL, t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                       &region);
    }
    barrier();
    profile_mark("texture from target", sources[0]->address, scaled(r.width, scale.x), scaled(r.height, scale.y));
    t.source = sources[0];
    t.loaded = stamp();
    ++side_work_;
    t.dirty = false;
    return true;
}

void Renderer::load_texture(Texture& t) {
    t.viewed = nullptr;
    const Resource r = decode(t.words.data());
    const FormatInfo f = color_format(r.format);
    // A depth buffer read as a texture.
    const uint32_t hw = r.format & 0x3F;
    if (hw == fmt::k8_24 || hw == fmt::k8_24Float || hw == fmt::k32Float || hw == fmt::k16 ||
        hw == fmt::kX24_8_32Float) {
        const uint32_t depth_address = gx2::is_macro_tiled(r.tile_mode) ? r.base & ~0x700u : r.base;
        if (Target* src = find_target(depth_address, 0, true); src && src->written > src->overwritten) {
            const bool compatible = (hw == fmt::k16) == (src->image.format == VK_FORMAT_D16_UNORM) &&
                                    hw != fmt::kX24_8_32Float;
            if (!compatible) {
                std::fprintf(stderr, "ttt2: gpu: texture format 0x%03X over a depth buffer of format 0x%03X\n",
                             r.format, src->format);
                return;
            }
            if (r.last_level == 0 && r.depth == 1 && r.dim == gx2::kDim2D) {
                note_target_read(src);
                if (view_target(t, *src, r.width, r.height, r.sel)) return;
            }
            if (t.source != src || t.loaded < src->written) {
                copy_depth_to_texture(*src, t, r.width, r.height);
                t.source = src;
                t.loaded = stamp();
                ++side_work_;
                t.dirty = false;
            }
            return;
        }
    }
    // Render targets at the texture's address, written after the CPU last
    // wrote the memory, hold the contents.
    if (load_texture_from_targets(t)) return;
    if (t.replacement >= 0 && t.replacement_generation != gpu::texture_replacements_generation()) {
        t.dirty = true; // shows a replacement whose contents changed
        t.hash = 0;
    }
    if (!t.dirty && t.source == nullptr) return;
    // A replay renders the frame's data again: what the CPU wrote since is the next frame's.
    if (replaying_ && t.loaded != 0) return;

    const gx2::Surface s = surface_of(r);
    if (!guest_memory_committed(s.image, s.image_size) ||
        (s.mip_levels > 1 && !guest_memory_committed(s.mipmaps, s.mipmap_size))) {
        t.dirty = false;
        return;
    }
    uint64_t h = hash_bytes(guest_pointer(s.image), s.image_size);
    if (const char* w = std::getenv("TTT2_WATCH")) {
        if (static_cast<uint32_t>(std::strtoul(w, nullptr, 16)) == s.image) {
            std::fprintf(stderr, "watch: texture load 0x%08X hash %016llx (frame %llu)\n", uint32_t{s.image},
                         static_cast<unsigned long long>(h), static_cast<unsigned long long>(frame_number_));
        }
    }
    if (s.mip_levels > 1) h ^= hash_bytes(guest_pointer(s.mipmaps), s.mipmap_size) * 31;
    t.dirty = false;
    if (h == t.hash && t.source == nullptr && t.loaded != 0 && !t.scale.upscaled()) return;
    if (t.scale.upscaled()) create_texture_image(t, Scale{});
    t.hash = h;
    t.source = nullptr;
    t.loaded = stamp();
    ++side_work_;

    const uint32_t first_non_macro = (s.swizzle >> 16) & 0xFF;
    const uint32_t block = f.compressed ? 4 : 1;
    const auto tiled_level = [&](uint32_t level) {
        const gx2::SurfaceInfo li = gx2::surface_info(s, level);
        uint32_t level_address = level == 0 ? uint32_t{s.image} : s.mipmaps + (level > 1 ? uint32_t{s.mip_level_offset[level - 1]} : 0u);
        const uint32_t swizzle = gx2::is_macro_tiled(li.tile_mode) && level < first_non_macro ? (s.swizzle & 0x700) : 0;
        TiledLevel tl{};
        tl.data = guest_pointer(level_address);
        tl.base256b = (level_address | swizzle) >> 8;
        tl.tile_mode = li.tile_mode;
        tl.bpp = li.bpp;
        tl.pitch = li.pitch;
        tl.height = li.height;
        tl.slices = std::max(li.depth, 1u);
        tl.samples = 1;
        tl.depth = r.depth_tiles;
        return tl;
    };
    // Level 0 in rows, for the replacements and TTT2_TRACE_TEXTURES (which
    // prints the MD5 a replacement names).
    static const bool trace = std::getenv("TTT2_TRACE_TEXTURES") != nullptr;
    std::array<uint8_t, 16> md5{};
    const auto& replacements = gpu::texture_replacements();
    const bool candidate = r.dim == gx2::kDim2D && r.depth == 1 &&
                           std::any_of(replacements.begin(), replacements.end(), [&](const gpu::TextureReplacement& c) {
                               return c.width == r.width && c.height == r.height && c.format == hw;
                           });
    if (candidate || (trace && hw != fmt::k8)) {
        const uint32_t ew = (r.width + block - 1) / block, eh = (r.height + block - 1) / block;
        std::vector<uint8_t> level0(size_t{ew} * eh * f.bytes);
        detile(tiled_level(0), ew, eh, 0, 1, level0.data());
        md5 = host::digest<16>(level0);
        if (trace) {
            static std::set<std::array<uint8_t, 16>> seen;
            if (seen.insert(md5).second) {
                char hex[33];
                for (int i = 0; i < 16; ++i) std::snprintf(hex + 2 * i, 3, "%02x", md5[i]);
                std::fprintf(stderr, "ttt2: texture 0x%08X %ux%u format 0x%03X levels %u md5 %s (frame %llu)\n",
                             uint32_t{s.image}, r.width, r.height, r.format, uint32_t{s.mip_levels}, hex,
                             static_cast<unsigned long long>(frame_number_));
            }
        }
    }
    t.replacement = -1;
    for (size_t i = 0; candidate && i < replacements.size(); ++i) {
        const gpu::TextureReplacement& c = replacements[i];
        if (c.width == r.width && c.height == r.height && c.format == hw && c.md5 == md5) t.replacement = static_cast<int>(i);
    }
    const std::vector<uint8_t>* replaced = nullptr;
    if (t.replacement >= 0) {
        t.replacement_generation = gpu::texture_replacements_generation();
        replaced = replacements[t.replacement].contents();
        if (replaced && replaced->size() != size_t{r.width} * r.height * 4) replaced = nullptr;
    }
    if ((replaced != nullptr) != t.rgba) {
        t.rgba = replaced != nullptr;
        create_texture_image(t, Scale{});
    }
    end_rendering();
    barrier();
    if (replaced) {
        // Level 0 as given, each smaller level the average of the one above.
        std::vector<uint8_t> level(*replaced);
        uint32_t width = r.width, height = r.height;
        for (uint32_t i = 0;; ++i) {
            VkDeviceSize offset = 0;
            std::memcpy(upload(level.size(), 16, offset), level.data(), level.size());
            VkBufferImageCopy region{};
            region.bufferOffset = offset;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
            region.imageExtent = {width, height, 1};
            vkCmdCopyBufferToImage(cmd(), ring_.buffer(), t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            if (i + 1 >= s.mip_levels || (width == 1 && height == 1)) break;
            const uint32_t w = std::max(1u, width / 2), h = std::max(1u, height / 2);
            std::vector<uint8_t> smaller(size_t{w} * h * 4);
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    for (uint32_t k = 0; k < 4; ++k) {
                        uint32_t sum = 0;
                        for (uint32_t dy = 0; dy < 2; ++dy) {
                            for (uint32_t dx = 0; dx < 2; ++dx) {
                                const uint32_t sx = std::min(width - 1, 2 * x + dx), sy = std::min(height - 1, 2 * y + dy);
                                sum += level[(size_t{sy} * width + sx) * 4 + k];
                            }
                        }
                        smaller[(size_t{y} * w + x) * 4 + k] = static_cast<uint8_t>((sum + 2) / 4);
                    }
                }
            }
            level = std::move(smaller);
            width = w;
            height = h;
        }
        barrier();
        profile_mark("texture replaced", uint32_t{s.image}, r.width, r.height);
        return;
    }
    const gpu::PlaneFilter& plane_filter = gpu::plane_filter();
    for (uint32_t level = 0; level < s.mip_levels; ++level) {
        const uint32_t width = std::max(1u, r.width >> level), height = std::max(1u, r.height >> level);
        const uint32_t ew = (width + block - 1) / block, eh = (height + block - 1) / block;
        const uint32_t slices = r.dim == gx2::kDim3D ? std::max(1u, r.depth >> level) : r.depth;
        const VkDeviceSize bytes = VkDeviceSize{ew} * eh * slices * f.bytes;
        // BC decoded: room for the texels after the blocks, in the same
        // allocation (two could overlap when one takes several chunks).
        const bool decoding = f.compressed && (decode_bc_ || t.decoded.image != VK_NULL_HANDLE);
        uint32_t texel_bytes = 0;
        if (decoding) decoded_bc_format(f.format, texel_bytes);
        const VkDeviceSize blocks_room = (bytes + 255) & ~VkDeviceSize{255};
        const VkDeviceSize texels = VkDeviceSize{ew} * 4 * eh * 4 * slices * texel_bytes;
        VkDeviceSize offset = 0;
        uint8_t* staging = upload(decoding ? blocks_room + texels : bytes, 16, offset);
        if (level == 0 && hw == fmt::k8 && slices == 1 && plane_filter) {
            // (Staging memory is slow to read back.)
            std::vector<uint8_t> plane(bytes);
            detile(tiled_level(level), ew, eh, 0, slices, plane.data());
            plane_filter(uint32_t{s.image}, ew, eh, plane.data());
            std::memcpy(staging, plane.data(), plane.size());
        } else {
            detile(tiled_level(level), ew, eh, 0, slices, staging);
        }
        if (hw == fmt::k8_24) { // 24-bit unorm depth in the low bits, as a float
            auto* v = reinterpret_cast<uint32_t*>(staging);
            for (VkDeviceSize i = 0; i < bytes / 4; ++i) {
                const float d = static_cast<float>(v[i] & 0xFFFFFF) / 16777215.0f;
                std::memcpy(&v[i], &d, 4);
            }
        }
        VkBufferImageCopy region{};
        region.bufferOffset = offset;
        region.bufferRowLength = ew * block;
        region.bufferImageHeight = eh * block;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, r.dim == gx2::kDim3D ? 1 : slices};
        region.imageExtent = {width, height, r.dim == gx2::kDim3D ? slices : 1};
        if (decoding) {
            // The blocks decoded (every slice's rows as one), into the image.
            const VkDeviceSize texels_at = offset + blocks_room;
            decode_blocks(ring_.address() + offset, ring_.address() + texels_at, ew, eh * slices, f.format);
            barrier();
            VkBufferImageCopy decoded = region;
            decoded.bufferOffset = texels_at;
            vkCmdCopyBufferToImage(cmd(), ring_.buffer(), decode_bc_ ? t.image.image : t.decoded.image,
                                   VK_IMAGE_LAYOUT_GENERAL, 1, &decoded);
            if (decode_bc_) continue;
        }
        vkCmdCopyBufferToImage(cmd(), ring_.buffer(), t.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    }
    barrier();
    profile_mark("texture upload", uint32_t{s.image}, r.width, r.height);
    // TTT2_DUMP_TEXTURES=<directory>: every texture loaded from memory, as PNG.
    static const char* dump = std::getenv("TTT2_DUMP_TEXTURES");
    if (dump && r.dim == gx2::kDim2D) {
        Image rgba = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, r.width, r.height, 1, 1,
                                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_VIEW_TYPE_2D);
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[1] = {static_cast<int32_t>(r.width), static_cast<int32_t>(r.height), 1};
        blit.dstSubresource = blit.srcSubresource;
        blit.dstOffsets[1] = blit.srcOffsets[1];
        vkCmdBlitImage(cmd(), t.image.image, VK_IMAGE_LAYOUT_GENERAL, rgba.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                       VK_FILTER_NEAREST);
        char name[128];
        std::snprintf(name, sizeof(name), "/tex_%08X_%03X_%ux%u_t%u.png", uint32_t{s.image}, r.format, r.width, r.height,
                      r.tile_mode);
        save_image(rgba, std::string(dump) + name);
        destroy_image(rgba);
    }
}

bool Renderer::dark_border(const uint32_t words[7]) {
    const auto it = textures_.find(hash_words(words, 7));
    if (it == textures_.end() || !it->second) return false;
    Texture& t = *it->second;
    // (Loaded from memory as it is there, not from a render target.)
    if (t.hash == 0 || t.source != nullptr || t.viewed != nullptr || t.replacement >= 0) return false;
    if (t.border_of == t.hash) return t.dark_border;
    t.border_of = t.hash;
    t.dark_border = false;
    const Resource r = decode(t.words.data());
    const FormatInfo f = color_format(r.format);
    const gx2::Surface s = surface_of(r);
    if (r.dim != gx2::kDim2D || f.bytes == 0 || !guest_memory_committed(s.image, s.image_size)) return false;
    const gx2::SurfaceInfo li = gx2::surface_info(s, 0);
    TiledLevel level{};
    level.data = guest_pointer(s.image);
    level.base256b = (uint32_t{s.image} | (gx2::is_macro_tiled(li.tile_mode) && ((s.swizzle >> 16) & 0xFF) > 0
                                              ? (s.swizzle & 0x700)
                                              : 0u)) >> 8;
    level.tile_mode = li.tile_mode;
    level.bpp = li.bpp;
    level.pitch = li.pitch;
    level.height = li.height;
    level.slices = 1;
    level.samples = 1;
    level.depth = r.depth_tiles;
    const uint32_t block = f.compressed ? 4 : 1, ew = (r.width + block - 1) / block, eh = (r.height + block - 1) / block;
    std::vector<uint8_t> level0(size_t{ew} * eh * f.bytes);
    detile(level, ew, eh, 0, 1, level0.data());
    t.dark_border = screen_cover::dark_border(r.format & 0x3F, level0.data(), ew, eh);
    return t.dark_border;
}

void Renderer::mark_textures_dirty(uint32_t address, uint64_t end) {
    if (end - address > (64u << 20)) { // huge: every texture
        for (auto& [key, t] : textures_) {
            for (const auto& range : t->memory) {
                if (range[0] < end && range[1] > address) t->dirty = true;
            }
        }
        return;
    }
    for_pages(address, end, [&](uint32_t page) {
        const auto it = texture_pages_.find(page);
        if (it == texture_pages_.end()) return;
        for (Texture* t : it->second) {
            for (const auto& range : t->memory) {
                if (range[0] < end && range[1] > address) t->dirty = true;
            }
        }
    });
}

void Renderer::invalidate(uint32_t address, uint32_t size, uint32_t coherency_flags) {
    static const uint32_t watch = [] {
        const char* w = std::getenv("TTT2_WATCH");
        return w ? static_cast<uint32_t>(std::strtoul(w, nullptr, 16)) : 0u;
    }();
    if (watch) {
        if (address < uint64_t{watch} + 0x30000 && uint64_t{address} + size > watch) {
            std::fprintf(stderr, "watch: surface sync 0x%08X+0x%X flags 0x%08X (frame %llu)\n", address, size,
                         coherency_flags, static_cast<unsigned long long>(frame_number_));
        }
    }
    // A texture cache invalidation: textures loaded from this memory check
    // whether it changed (the DMA engine or the CPU may have written it).
    if (size == 0 || !(coherency_flags & (1u << 23))) return;
    // Titles flush the whole cache every frame; CPU writes come through
    // cpu_wrote(), so only a ranged invalidation suggests changed data.
    if (size >= 0x80000000u) return;
    mark_textures_dirty(address, uint64_t{address} + size);
}

void Renderer::cpu_wrote(uint32_t address, uint32_t size) {
    if (logging_) forget_snapshots(address, size);
    const uint64_t end = uint64_t{address} + size;
    static const uint32_t watch = [] {
        const char* w = std::getenv("TTT2_WATCH");
        return w ? static_cast<uint32_t>(std::strtoul(w, nullptr, 16)) : 0u;
    }();
    if (watch && address < uint64_t{watch} + 0x30000 && end > watch) {
        std::fprintf(stderr, "watch: cpu wrote 0x%08X-0x%08X (frame %llu)\n", address, static_cast<uint32_t>(end),
                     static_cast<unsigned long long>(frame_number_));
    }
    if (size == 0) return;
    if (!shadows_.empty()) forget_written(address, end);
    mark_textures_dirty(address, end);
    // The CPU's data is newer than a render target over the same memory.
    // (A flush of everything says nothing about render targets.)
    if (size < 0x10000000) {
        uint64_t now = 0;
        for (auto& t : targets_) {
            if (t->address < end && t->end > address) t->overwritten = now ? now : (now = stamp());
        }
    }
    if (end - address > (64u << 20)) {
        programs_.clear();
        program_pages_.clear();
        return;
    }
    for_pages(address, end, [&](uint32_t page) {
        const auto pages = program_pages_.find(page);
        if (pages == program_pages_.end()) return;
        for (uint64_t key : pages->second) {
            const uint32_t p_address = static_cast<uint32_t>(key >> 32), p_size = static_cast<uint32_t>(key);
            if (p_address < end && uint64_t{p_address} + p_size > address) programs_.erase(key);
        }
    });
}

const Image& Renderer::null_texture() {
    if (null_texture_.image == VK_NULL_HANDLE) {
        null_texture_ = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, 1, 1,
                                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_VIEW_TYPE_2D);
        const VkClearColorValue zero{};
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd(), null_texture_.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        barrier();
    }
    return null_texture_;
}

// ------------------------------------------------------------ unused images

// Forgets a target wherever it is named and frees its images.
void Renderer::drop_target(Target* t) {
    for (auto& [key, x] : textures_) {
        if (x->source != t) continue;
        x->source = nullptr; // (loaded again: from guest memory or another target)
        x->dirty = true;
        x->hash = 0;
    }
    for (auto& c : pass_colors_) {
        if (c == t) c = nullptr;
    }
    if (pass_depth_ == t) pass_depth_ = nullptr;
    if (rays_ != nullptr) ray_forget(t);
    if (tv_target_ == t) tv_target_ = nullptr;
    if (gamepad_target_ == t) gamepad_target_ = nullptr;
    std::erase(write_back_targets_, t);
    std::erase(carried_, t);
    std::erase(view_kept_, t);
    change_target(*t);
    for (const auto& [key, view] : t->views) {
        picture_gone(view);
        vkDestroyImageView(ctx_.device, view, nullptr);
    }
    destroy_image(t->image);
    destroy_image(t->start_copy);
    destroy_image(t->end_copy);
    destroy_image(t->view_copy);
}

// Every 60 title frames (renderer.h). A target goes only when its memory
// holds newer data too, the CPU's or that of another target over it
// rendered later: the others hold what only the GPU rendered, which the
// title may sample again (50-120 of them, mostly small mip chains rendered
// at a load).
void Renderer::evict_unused() {
    if (!evict_ || frame_number_ % 60 != 0) return;
    uint64_t done = 0;
    VK_CHECK(vkGetSemaphoreCounterValue(ctx_.device, timeline_, &done));
    const auto unused = [&](uint64_t frame, uint64_t value) {
        return frame_number_ - frame >= kUnusedFrames && value <= done;
    };
    // Targets first: the textures copied from them forget them.
    std::vector<Target*> drop;
    for (const auto& owned : targets_) {
        Target* t = owned.get();
        if (!unused(t->used_frame, t->used_value)) continue;
        bool newer = t->overwritten > t->written;
        for (size_t i = 0; !newer && i < targets_.size(); ++i) {
            const Target* o = targets_[i].get();
            newer = o != t && o->written > t->written && o->address < t->end && o->end > t->address;
        }
        if (newer) drop.push_back(t);
    }
    if (!drop.empty()) {
        for (Target* t : drop) drop_target(t);
        std::erase_if(targets_, [&](const std::unique_ptr<Target>& t) {
            return std::find(drop.begin(), drop.end(), t.get()) != drop.end();
        });
        evicted_targets_ += drop.size();
    }
    for (auto it = textures_.begin(); it != textures_.end();) {
        Texture* t = it->second.get();
        if (!unused(t->used_frame, t->used_value)) {
            ++it;
            continue;
        }
        for (const auto& range : t->memory) {
            if (range[1] <= range[0]) continue;
            for_pages(range[0], range[1], [&](uint32_t page) {
                const auto p = texture_pages_.find(page);
                if (p == texture_pages_.end()) return;
                std::erase(p->second, t);
                if (p->second.empty()) texture_pages_.erase(p);
            });
        }
        picture_gone(t->view);
        vkDestroyImageView(ctx_.device, t->view, nullptr);
        destroy_image(t->image);
        if (t->decoded.image != VK_NULL_HANDLE) {
            vkDestroyImageView(ctx_.device, t->decoded_view, nullptr);
            destroy_image(t->decoded);
        }
        it = textures_.erase(it);
        ++evicted_textures_;
    }
}

// ---------------------------------------------------------------- samplers

VkSampler Renderer::sampler(const uint32_t words[3], const float border[4], bool compare) {
    uint32_t key_words[8] = {words[0], words[1], words[2], compare};
    const uint32_t border_type = (words[0] >> 22) & 3;
    if (border_type == 3) {
        for (int i = 0; i < 4; ++i) std::memcpy(&key_words[4 + i], &border[i], 4);
    }
    const uint64_t key = hash_words(key_words, 8);
    if (auto it = samplers_.find(key); it != samplers_.end()) return it->second;

    const auto address_mode = [](uint32_t clamp) {
        switch (clamp) {
        case 0: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case 1: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case 2: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case 3: case 5: case 7: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        }
    };
    const uint32_t w0 = words[0], w1 = words[1];
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.addressModeU = address_mode(w0 & 7);
    sci.addressModeV = address_mode((w0 >> 3) & 7);
    sci.addressModeW = address_mode((w0 >> 6) & 7);
    const uint32_t mag = (w0 >> 9) & 7, min = (w0 >> 12) & 7, mip = (w0 >> 17) & 3;
    sci.magFilter = (mag & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sci.minFilter = (min & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sci.mipmapMode = mip == 2 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.minLod = (w1 & 0x3FF) / 64.0f;
    sci.maxLod = ((w1 >> 10) & 0x3FF) / 64.0f;
    if (mip == 0) sci.maxLod = sci.minLod; // no mipmapping
    sci.mipLodBias = static_cast<float>(static_cast<int32_t>(w1 << 0) >> 20) / 64.0f;
    const uint32_t aniso = (w0 >> 19) & 7;
    if ((mag >= 2 || min >= 2) && aniso > 0) {
        sci.anisotropyEnable = VK_TRUE;
        sci.maxAnisotropy = std::min<float>(static_cast<float>(1u << std::min(aniso, 4u)),
                                            ctx_.properties.limits.maxSamplerAnisotropy);
    }
    if (compare) {
        sci.compareEnable = VK_TRUE;
        sci.compareOp = static_cast<VkCompareOp>((w0 >> 26) & 7);
    }
    VkSamplerCustomBorderColorCreateInfoEXT custom{VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT};
    switch (border_type) {
    case 0: sci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK; break;
    case 1: sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK; break;
    case 2: sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE; break;
    default:
        if (ctx_.custom_border_color) {
            sci.borderColor = VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
            for (int i = 0; i < 4; ++i) custom.customBorderColor.float32[i] = border[i];
            sci.pNext = &custom;
        } else {
            sci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        }
        break;
    }
    VkSampler s;
    VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &s));
    samplers_[key] = s;
    return s;
}

} // namespace cafe::gpu::vk
