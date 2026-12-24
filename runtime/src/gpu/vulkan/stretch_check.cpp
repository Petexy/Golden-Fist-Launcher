// TTT2_STRETCH_CHECK=1 (a test's): looks for the frame in which a fighter is
// stretched over the picture, and writes what it was made of into the log.
//  - each title frame's motion vectors: the picture's and the depth image's
//    size, the scene's viewport, whether the fighters' own vectors are in it.
//    A line where the depth image is not read pixel for pixel, or a frame
//    with fighters has no vectors of theirs.
//  - the fighters' vertices as the GPU reads them for those vectors, this
//    frame's and the last one's: a triangle's edge longer than the same draw's
//    ever was (some meshes have long ones in every frame), a vertex
//    kStep or more from its last place, a number that is none. A compute
//    pass over the draws' indices, read back three frames later.
// TTT2_STRETCH_CHECK=2: a line for each title frame.
// TTT2_STRETCH_PICTURES=<folder>: every picture shown, the generated ones too,
// at 320x180, beside the one before and the one after it, on a thread of its
// own: where one shows what neither neighbour has near that place (a fighter
// drawn out over the picture for one frame; a hit's flash as well), a line and
// the three side by side in the folder, 60 at most. TTT2_STRETCH_ALL=1: all of
// them into <folder>/all.raw as well (each a header of four words: frame,
// battle frame, whether it is a generated one, its number; then its pixels,
// RGBA), 27 MB a second at 120.
// TTT2_STRETCH_WIDTHS=<n>: the title is told that the GPU is slow for n frames,
// then not for n, and so on: its scene's width changes all the time.
#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"

#include "cafe/runtime.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace cafe::gpu::vk {
namespace {

constexpr float kStep = 400.0f;                 // (over 1000 the title takes it as put elsewhere: no blur)
constexpr float kLonger = 1.25f, kLongerBy = 20; // a longest edge is out of place over kLonger times the usual and kLongerBy more
constexpr uint32_t kLearned = 120;              // the frames a draw's usual one is learned in
constexpr uint32_t kSmallW = 320, kSmallH = 180;
constexpr int kNear = 10, kUnlike = 30;    // small pixels, steps of 255
constexpr uint32_t kTop = 26, kMany = 250; // the score display's rows; so many pixels unlike both neighbours
constexpr uint32_t kMostKept = 60;
constexpr uint32_t kDraws = 256;                // a frame's most
constexpr uint32_t kLines = 400;                // the log's most of each kind

constexpr const char* kShader = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 64) in;
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Words { uint w[]; };
struct Draw { uvec4 current, last, misc; mat4 view, last_view, projection, last_projection; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Draws { Draw d[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) buffer Found { uint edge, moved, wrong, first; };
layout(push_constant) uniform Pass {
    uvec2 draws, indices, found; // (indices: 0 where the draw has none)
    uint index, triangles, strip, pad;
    float edge, moved;
} pass;
uint vertex_of(uint i) { return (pass.indices.x | pass.indices.y) == 0u ? i : Words(pass.indices).w[i]; }
vec3 position(uvec4 b, uint vertex) {
    uint o = vertex * b.w;
    if (o + 12u > b.z) return vec3(0.0);
    Words p = Words(uvec2(b.x & ~3u, b.y));
    return uintBitsToFloat(uvec3(p.w[o >> 2u], p.w[(o >> 2u) + 1u], p.w[(o >> 2u) + 2u]));
}
void main() {
    uint t = gl_GlobalInvocationID.x;
    if (t >= pass.triangles) return;
    uint at = pass.strip != 0u ? t : t * 3u;
    uvec3 v = uvec3(vertex_of(at), vertex_of(at + 1u), vertex_of(at + 2u));
    if (any(equal(v, uvec3(0xFFFFFFFFu))) || v.x == v.y || v.y == v.z || v.x == v.z) return;
    Draws draws = Draws(pass.draws);
    uvec4 now = draws.d[pass.index].current, before = draws.d[pass.index].last, misc = draws.d[pass.index].misc;
    vec3 p[3], q[3];
    for (int i = 0; i < 3; ++i) p[i] = position(now, v[i] + misc.x), q[i] = position(before, v[i] + misc.y);
    float edge = max(distance(p[0], p[1]), max(distance(p[1], p[2]), distance(p[2], p[0])));
    float moved = max(distance(p[0], q[0]), max(distance(p[1], q[1]), distance(p[2], q[2])));
    bool none = isnan(edge) || isinf(edge) || isnan(moved) || isinf(moved);
    Found found = Found(pass.found);
    atomicMax(found.edge, floatBitsToUint(none ? 1e30 : edge));
    atomicMax(found.moved, floatBitsToUint(none ? 1e30 : moved));
    if (none || moved > pass.moved) {
        atomicAdd(found.wrong, 1u);
        atomicMin(found.first, t);
    }
}
)";

struct Push {
    uint32_t draws[2], indices[2], found[2];
    uint32_t index, triangles, strip, pad;
    float edge, moved;
};
struct Found {
    float edge, moved;
    uint32_t wrong, first;
};

// Between the title's two clock samples of a frame (`within`) and after them.
void other_widths(bool within) {
    static const int every = [] {
        const char* v = std::getenv("TTT2_STRETCH_WIDTHS");
        return v != nullptr ? std::atoi(v) : 0;
    }();
    static uint64_t frames = 0;
    static bool slow = false, told = false;
    constexpr double kSlower = 0.010;
    if (every <= 0) return;
    if (within) {
        if (frames == 0) gpu::leave_untimed(kSlower); // (what is taken back below)
        slow = ++frames / static_cast<uint64_t>(every) % 2 == 1;
        if (slow && !told) gpu::leave_untimed(-kSlower), told = true;
    } else if (told) {
        gpu::leave_untimed(kSlower);
        told = false;
    }
}

void words(uint32_t* out, VkDeviceAddress a) { out[0] = static_cast<uint32_t>(a), out[1] = static_cast<uint32_t>(a >> 32); }

struct Small {
    uint32_t frame, battle, generated, number;
    std::vector<uint8_t> pixels; // RGBA
};

// Looks at the pictures one after the other (its own thread; never taken down).
class Watcher {
public:
    explicit Watcher(std::string folder) : folder_(std::move(folder)) {
        const char* all = std::getenv("TTT2_STRETCH_ALL");
        if (all != nullptr && *all == '1') all_ = std::fopen((folder_ + "/all.raw").c_str(), "wb");
        std::thread([this] { run(); }).detach();
    }
    void take(Small&& s) {
        std::lock_guard lock(mutex_);
        if (queue_.size() >= 32) return; // (behind: a gap, seen by the numbers)
        queue_.push_back(std::move(s));
        more_.notify_one();
    }

private:
    void run() {
        for (;;) {
            Small s;
            {
                std::unique_lock lock(mutex_);
                more_.wait(lock, [&] { return !queue_.empty(); });
                s = std::move(queue_.front());
                queue_.pop_front();
            }
            if (all_ != nullptr) {
                const uint32_t header[4] = {s.frame, s.battle, s.generated, s.number};
                std::fwrite(header, sizeof header, 1, all_);
                std::fwrite(s.pixels.data(), s.pixels.size(), 1, all_);
            }
            std::move(last_ + 1, last_ + kLast, last_);
            last_[kLast - 1] = std::move(s);
            if (last_[0].pixels.empty() || last_[0].number + kLast - 1 != last_[kLast - 1].number) continue;
            // (A drawn one among generated ones: beside the drawn ones, as those between are made of it.)
            const bool among = last_[2].generated == 0 && last_[1].generated != 0 && last_[3].generated != 0;
            look(last_[among ? 0 : 1], last_[2], last_[among ? 4 : 3]);
        }
    }

    // The least or the most of each channel within kNear pixels, along lines of `length` pixels `along` bytes apart.
    static std::vector<uint8_t> within(const std::vector<uint8_t>& in, bool most, int along, int length, int lines, int line) {
        std::vector<uint8_t> out(in.size());
        for (int l = 0; l < lines; ++l) {
            for (int i = 0; i < length; ++i) {
                const int from = std::max(0, i - kNear), to = std::min(length - 1, i + kNear);
                for (int c = 0; c < 3; ++c) {
                    uint8_t v = in[static_cast<size_t>(l * line + from * along + c)];
                    for (int k = from + 1; k <= to; ++k) {
                        const uint8_t w = in[static_cast<size_t>(l * line + k * along + c)];
                        v = most ? std::max(v, w) : std::min(v, w);
                    }
                    out[static_cast<size_t>(l * line + i * along + c)] = v;
                }
            }
        }
        return out;
    }
    static std::vector<uint8_t> near(const std::vector<uint8_t>& p, bool most) {
        return within(within(p, most, 4, kSmallW, kSmallH, 4 * kSmallW), most, 4 * kSmallW, kSmallH, kSmallW, 4);
    }

    void look(const Small& before, const Small& it, const Small& after) {
        const std::vector<uint8_t>&a = before.pixels, &x = it.pixels, &b = after.pixels;
        const auto unlike = [&](const std::vector<uint8_t>& lo0, const std::vector<uint8_t>& lo1, const std::vector<uint8_t>& hi0,
                                const std::vector<uint8_t>& hi1) {
            uint32_t n = 0;
            for (size_t i = size_t{4} * kTop * kSmallW; i < x.size(); i += 4) {
                int over = 0;
                for (size_t c = i; c < i + 3; ++c) over = std::max({over, std::min(lo0[c], lo1[c]) - x[c], x[c] - std::max(hi0[c], hi1[c])});
                n += over > kUnlike;
            }
            return n;
        };
        if (unlike(a, b, a, b) < kMany) return; // (at the very places: most pictures end here)
        const uint32_t many = unlike(near(a, false), near(b, false), near(a, true), near(b, true));
        if (many < kMany || kept_ >= kMostKept) return;
        ++kept_;
        const char* const kind = it.generated != 0 ? "generated" : "drawn";
        char name[96];
        std::snprintf(name, sizeof name, "/%06u_%u_%s.ppm", it.number, it.battle, kind);
        std::fprintf(stderr, "ttt2: stretch check: frame %u, battle %u: A PICTURE UNLIKE BOTH NEIGHBOURS (%s, %u of %u pixels): %s\n", it.frame,
                     it.battle, kind, many, kSmallW * kSmallH, name + 1);
        std::FILE* f = std::fopen((folder_ + name).c_str(), "wb");
        if (f == nullptr) return;
        std::fprintf(f, "P6\n%u %u\n255\n", 3 * kSmallW, kSmallH);
        for (uint32_t y = 0; y < kSmallH; ++y) {
            for (const Small* s : {&before, &it, &after}) {
                for (uint32_t i = 0; i < kSmallW; ++i) std::fwrite(&s->pixels[size_t{4} * (y * kSmallW + i)], 3, 1, f);
            }
        }
        std::fclose(f);
    }

    std::string folder_;
    std::FILE* all_ = nullptr;
    std::mutex mutex_;
    std::condition_variable more_;
    std::deque<Small> queue_;
    static constexpr int kLast = 5;
    Small last_[kLast];
    uint32_t kept_ = 0;
};

} // namespace

struct Renderer::StretchCheck {
    int level = 0;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    struct Slot {
        Buffer found;
        uint64_t value = 0, frame = 0; // value: the submission that fills it (0: none)
        uint32_t battle = 0;
        std::vector<UpscaleMotionDraw> draws;
    } slots[4];
    uint32_t next = 0;
    uint32_t last_width = 0;
    uint32_t fit_lines = 0, vertex_lines = 0;
    // The statistics' ten seconds.
    uint64_t frames = 0, widths = 0, stretched = 0, without = 0, looked = 0, wrong = 0;
    float edge = 0, moved = 0;
    struct Usual {
        float edge = 0;
        uint32_t seen = 0;
    };
    std::map<uint32_t, Usual> usual; // by the draw's number of indices
    // The small pictures.
    Watcher* watcher = nullptr;
    Image small;
    struct Taken {
        Buffer pixels;
        uint64_t value = 0;
        uint32_t header[4] = {};
    } smalls[8];
    uint32_t shown = 0;
};

// A picture about to be shown (present.cpp), small, to the watcher.
void Renderer::stretch_picture(const Image& picture, bool generated) {
    if (!generated) other_widths(false);
    static const char* const path = std::getenv("TTT2_STRETCH_PICTURES");
    if (path == nullptr || gpu::shown_fight_frame() == 0) return;
    if (stretch_ == nullptr) stretch_ = new StretchCheck;
    StretchCheck& x = *stretch_;
    if (x.watcher == nullptr) {
        x.watcher = new Watcher(path);
        x.small = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, kSmallW, kSmallH, 1, 1,
                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_VIEW_TYPE_2D);
        for (auto& s : x.smalls) {
            s.pixels = ctx_.create_buffer(kSmallW * kSmallH * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        }
    }
    auto& s = x.smalls[x.shown % 8];
    if (s.value != 0) {
        wait_value(s.value);
        x.watcher->take({s.header[0], s.header[1], s.header[2], s.header[3], {s.pixels.mapped, s.pixels.mapped + kSmallW * kSmallH * 4}});
    }
    const uint32_t header[4] = {static_cast<uint32_t>(frame_number_), gpu::shown_fight_frame(), generated ? 1u : 0u, x.shown++};
    std::memcpy(s.header, header, sizeof header);
    VkImageBlit blit{};
    blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {static_cast<int32_t>(picture.width), static_cast<int32_t>(picture.height), 1};
    blit.dstOffsets[1] = {kSmallW, kSmallH, 1};
    vkCmdBlitImage(cmd(), picture.image, VK_IMAGE_LAYOUT_GENERAL, x.small.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
    barrier();
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {kSmallW, kSmallH, 1};
    vkCmdCopyImageToBuffer(cmd(), x.small.image, VK_IMAGE_LAYOUT_GENERAL, s.pixels.buffer, 1, &region);
    barrier();
    s.value = submitted_ + 1; // (sent right after: copy_scan_to_present_image)
}

void Renderer::stretch_check(uint32_t w, uint32_t h, const Target* depth, float kx, float ky, bool fighters, const UpscaleFrame& frame,
                             bool cut) {
    other_widths(true);
    static const char* const asked = std::getenv("TTT2_STRETCH_CHECK");
    if (asked == nullptr || std::atoi(asked) <= 0) return;
    if (stretch_ == nullptr) stretch_ = new StretchCheck;
    if (stretch_->level == 0) {
        stretch_->level = std::atoi(asked);
        std::fprintf(stderr, "ttt2: stretch check: on\n");
    }
    StretchCheck& x = *stretch_;
    ++x.frames;
    const bool other = x.last_width != 0 && x.last_width != w, stretched = kx != 1.0f || ky != 1.0f;
    const bool without = !fighters && !upscale_mv_.draws.empty();
    x.last_width = w;
    x.widths += other, x.stretched += stretched, x.without += without;
    if (x.level < 2 && (!(stretched || without) || x.fit_lines >= kLines)) return;
    ++x.fit_lines;
    std::fprintf(stderr, "ttt2: stretch check: frame %llu, battle %u: %s%s%spicture %ux%u, depth %ux%u, viewport %.3f %.3f %.3f %.3f, "
                         "read x %.4f %.4f, %zu draws of fighters%s, jitter %.3f %.3f%s\n",
                 static_cast<unsigned long long>(frame_number_), gpu::shown_fight_frame(), stretched ? "STRETCHED " : "",
                 without ? "WITHOUT THE FIGHTERS " : "", other ? "(another width) " : "", w, h, depth != nullptr ? depth->image.width : 0,
                 depth != nullptr ? depth->image.height : 0, static_cast<double>(upscale_mv_.viewport[0]),
                 static_cast<double>(upscale_mv_.viewport[1]), static_cast<double>(upscale_mv_.viewport[2]),
                 static_cast<double>(upscale_mv_.viewport[3]), static_cast<double>(kx), static_cast<double>(ky), upscale_mv_.draws.size(),
                 fighters ? "" : " left out", static_cast<double>(frame.jitter[0]), static_cast<double>(frame.jitter[1]), cut ? ", a cut" : "");
}

// After end_rendering(), the draws' records at `records` in the ring.
void Renderer::stretch_check_draws(VkDeviceSize records) {
    if (stretch_ == nullptr || stretch_->level == 0) return;
    StretchCheck& x = *stretch_;
    if (x.pipeline == VK_NULL_HANDLE) {
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &x.layout));
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result =
            shaderc_compile_into_spv(compiler_, kShader, std::strlen(kShader), shaderc_compute_shader, "stretch_check", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: the stretch check's shader does not compile: %s", shaderc_result_get_error_message(result));
        }
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = shaderc_result_get_length(result);
        mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        VkShaderModule module;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &module));
        shaderc_result_release(result);
        VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
        cpi.layout = x.layout;
        VK_CHECK(vkCreateComputePipelines(ctx_.device, pipeline_cache_, 1, &cpi, nullptr, &x.pipeline));
        vkDestroyShaderModule(ctx_.device, module, nullptr);
        for (auto& s : x.slots) {
            s.found = ctx_.create_buffer(sizeof(Found) * kDraws, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        }
    }
    StretchCheck::Slot& s = x.slots[x.next];
    x.next = (x.next + 1) % 4;
    Found* const found = reinterpret_cast<Found*>(s.found.mapped);
    if (s.value != 0) {
        if (s.value > submitted_) return; // (nothing sent for four frames: this one is left out)
        wait_value(s.value);
        bool wrong = false;
        for (size_t i = 0; i < s.draws.size(); ++i) {
            const Found f = found[i];
            const UpscaleMotionDraw& d = s.draws[i];
            x.edge = std::max(x.edge, f.edge), x.moved = std::max(x.moved, f.moved);
            auto& usual = x.usual[d.count];
            const bool longer = usual.seen >= kLearned && f.edge > kLonger * usual.edge && f.edge > usual.edge + kLongerBy;
            if (usual.seen < kLearned || !longer) usual.edge = std::max(usual.edge, f.edge < 1e29f ? f.edge : 0.0f), ++usual.seen;
            const bool drawn_out = f.wrong != 0 && (f.moved < 1000 || f.moved > 1e29f);
            if (!drawn_out && !longer) continue;
            wrong = true;
            if (x.vertex_lines++ >= kLines) continue;
            std::fprintf(stderr, "ttt2: stretch check: frame %llu, battle %u: VERTICES: draw %zu of %zu, %u indices: %u triangles moved, the first %u; "
                                 "longest edge %.4g (usual %.4g), moved %.4g; now %08x%08x + %u of %u, last %08x%08x + %u of %u\n",
                         static_cast<unsigned long long>(s.frame), s.battle, i, s.draws.size(), d.count, f.wrong, f.first,
                         static_cast<double>(f.edge), static_cast<double>(usual.edge), static_cast<double>(f.moved), d.current[1], d.current[0], d.base_vertex, d.current[2],
                         d.last[1], d.last[0], d.last_base_vertex, d.last[2]);
        }
        ++x.looked;
        x.wrong += wrong;
    }
    s.draws = upscale_mv_.draws;
    if (s.draws.size() > kDraws) s.draws.resize(kDraws);
    s.frame = frame_number_;
    s.battle = gpu::shown_fight_frame();
    for (size_t i = 0; i < kDraws; ++i) found[i] = {0, 0, 0, UINT32_MAX};
    const VkCommandBuffer c = cmd();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.pipeline);
    for (size_t i = 0; i < s.draws.size(); ++i) {
        const UpscaleMotionDraw& d = s.draws[i];
        const bool strip = d.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        if (d.stage || d.changed || d.count < 3 || (!strip && d.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)) continue;
        if (d.indexed && ring_turns_[d.first / ring_.chunk_size()] != d.turn) continue;
        if ((d.current[0] | d.current[3] | d.last[0] | d.last[3]) & 3) continue; // (skinned vertices are whole words)
        Push p{};
        words(p.draws, ring_.address() + records);
        if (d.indexed) words(p.indices, ring_.address() + d.first);
        words(p.found, s.found.address + i * sizeof(Found));
        p.index = static_cast<uint32_t>(i);
        p.triangles = strip ? d.count - 2 : d.count / 3;
        p.strip = strip;
        p.moved = kStep;
        vkCmdPushConstants(c, x.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
        vkCmdDispatch(c, (p.triangles + 63) / 64, 1, 1);
    }
    barrier();
    s.value = submitted_ + 1;
}

void Renderer::stretch_check_report() {
    if (stretch_ == nullptr || stretch_->frames == 0) return;
    StretchCheck& x = *stretch_;
    std::fprintf(stderr, "ttt2: stretch check: %llu frames, %llu changes of the width; %llu read stretched, %llu without the fighters' "
                         "vectors; vertices of %llu looked at, %llu with one out of place; longest edge %.1f, step %.1f\n",
                 static_cast<unsigned long long>(x.frames), static_cast<unsigned long long>(x.widths),
                 static_cast<unsigned long long>(x.stretched), static_cast<unsigned long long>(x.without),
                 static_cast<unsigned long long>(x.looked), static_cast<unsigned long long>(x.wrong), static_cast<double>(x.edge),
                 static_cast<double>(x.moved));
    x.frames = x.widths = x.stretched = x.without = x.looked = x.wrong = 0;
    x.edge = x.moved = 0;
}

} // namespace cafe::gpu::vk
