// TTT2_GPU_BENCH=seconds: what a frame costs the GPU, and which part of it.
// Once, at the first frame after that time, the frame is recorded again
// (as its extra frames are: interpolation must be on) for each variant that
// leaves something out, and the GPU given that recording many times in a
// row: the time apiece is the variant's cost with the GPU never idle, which
// timestamps inside a frame cannot tell from its waiting.

#include "gpu/vulkan/renderer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

namespace cafe::gpu::vk {
namespace {

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

bool Renderer::bench_next() {
    static const double at = [] {
        const char* v = std::getenv("TTT2_GPU_BENCH");
        return v ? std::atof(v) * 1000.0 : -1.0;
    }();
    static const double start = now_ms();
    if (at < 0 || bench_.done || !logging_ || now_ms() - start < at) return false;
    using B = Bench;
    if (!bench_.on) {
        bench_ = {};
        bench_.on = true;
        bench_.variants = {{"(warm-up)", 0}, {"whole frame", 0}, {"without draws", B::kNoDraws},
                           {"without draws and clears", B::kNoDraws | B::kNoClears},
                           {"without draws and copies", B::kNoDraws | B::kNoCopies},
                           {"without draws, clears, copies (passes alone)", B::kNoDraws | B::kNoClears | B::kNoCopies},
                           {"without copies", B::kNoCopies}, {"without clears", B::kNoClears},
                           {"one pixel (vertices alone)", B::kOnePixel},
                           {"one pixel, without copies", B::kOnePixel | B::kNoCopies},
                           {"one triangle a draw (what a draw costs by itself)", B::kOneTriangle},
                           {"one triangle a draw, without copies", B::kOneTriangle | B::kNoCopies},
                           {"one triangle a draw, one pixel, without copies", B::kOneTriangle | B::kOnePixel | B::kNoCopies},
                           {"with stream-out draws", B::kStreamOut},
                           {"whole frame", 0},
                           {"as before (copies of targets sampled and shown, clears apart)", B::kOldWays},
                           {"whole frame", 0}};
        // (TTT2_GPU_BENCH_NULL: textures replaced by a null descriptor; Turnip faults on it)
        if (std::getenv("TTT2_GPU_BENCH_NULL")) {
            bench_.variants.insert(bench_.variants.end() - 4, {"null textures", B::kNullTextures});
        }
    } else if (bench_.index == 0 && std::getenv("TTT2_GPU_BENCH_SHORT")) {
        // (TTT2_GPU_BENCH_SHORT: the frame as it is and as before, by turns.)
        bench_.variants.resize(2);
        for (int i = 0; i < 4; ++i) {
            bench_.variants.push_back({"as before (copies of targets sampled and shown, clears apart)", B::kOldWays});
            bench_.variants.push_back({"whole frame", 0});
            bench_.variants.push_back({"with the copy into a presentation image", B::kPresentCopy});
            bench_.variants.push_back({"whole frame", 0});
            bench_.variants.push_back({"no attachment loaded (picture wrong: timing only)", B::kNoLoads});
            bench_.variants.push_back({"no attachment stored (picture wrong: timing only)", B::kNoStores});
            bench_.variants.push_back({"no depth stored (picture wrong: timing only)", B::kNoDepthStores});
            bench_.variants.push_back({"whole frame", 0});
        }
        ++bench_.index;
    } else if (bench_.index == 0) {
        // (The frame's passes and shaders are known now.)
        for (uint32_t i = 0; i < bench_.passes.size(); ++i) {
            if (bench_.passes[i].draws == 0) continue;
            char name[120];
            const Bench::Pass& p = bench_.passes[i];
            std::snprintf(name, sizeof(name), "without pass %u: %08X %ux%u%s, %u draws, %u vertices", i, p.address, p.width,
                          p.height, p.depth ? " +depth" : "", p.draws, p.vertices);
            bench_.variants.push_back({name, B::kSkipPass, i});
        }
        bench_.variants.push_back({"whole frame", 0});
        std::vector<std::pair<uint64_t, Bench::Pass>> shaders(bench_.shaders.begin(), bench_.shaders.end());
        std::sort(shaders.begin(), shaders.end(),
                  [](const auto& a, const auto& b) { return a.second.vertices > b.second.vertices; });
        for (size_t i = 0; i < std::min<size_t>(shaders.size(), 24); ++i) {
            char name[120];
            std::snprintf(name, sizeof(name), "without shader pair vs %016llx ps %016llx, %u draws, %u vertices",
                          static_cast<unsigned long long>(shaders[i].second.vs),
                          static_cast<unsigned long long>(shaders[i].second.ps), shaders[i].second.draws,
                          shaders[i].second.vertices);
            bench_.variants.push_back({name, B::kSkipShader, 0, shaders[i].first});
        }
        bench_.variants.push_back({"whole frame", 0});
        ++bench_.index;
    } else {
        ++bench_.index;
    }
    if (bench_.index >= bench_.variants.size()) {
        bench_.on = false;
        bench_.done = true;
        bench_.flags = 0;
        std::fprintf(stderr, "bench: end\n");
        return false;
    }
    submit(true);
    bench_.replay_start = submitted_;
    bench_.flags = bench_.variants[bench_.index].flags;
    bench_.pass = UINT32_MAX;
    return true;
}

// After the variant's replay: its one command buffer given to the GPU `kTimes` times.
void Renderer::bench_finish() {
    constexpr uint32_t kTimes = 16;
    if (bench_.flags & Bench::kPresentCopy && scan_source_[0].target) {
        const Image& from = scan_source_[0].target->image;
        if (bench_.present_copy.image == VK_NULL_HANDLE) {
            submit(true);
            bench_.replay_start = submitted_;
            bench_.present_copy = create_image(from.format, VK_IMAGE_ASPECT_COLOR_BIT, scan_source_[0].width,
                                               scan_source_[0].height, 1, 1,
                                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                               VK_IMAGE_VIEW_TYPE_2D);
        }
        copy_image(from, bench_.present_copy);
    }
    const uint64_t before = submitted_;
    const bool split = before != bench_.replay_start; // (the ring filled, or an image was made again)
    end_rendering();
    bench_.repeat = kTimes;
    bench_.started = now_ms();
    submit(true);
    const double ms = (now_ms() - bench_.started) / kTimes;
    bench_.repeat = 1;
    const Bench::Variant& v = bench_.variants[bench_.index];
    if (bench_.index == 1) bench_.whole = ms;
    std::fprintf(stderr, "bench: %7.3f ms  %+7.3f  %s%s\n", ms, bench_.index == 0 ? 0.0 : ms - bench_.whole, v.name.c_str(),
                 split || submitted_ != before + 1 ? "  (several submissions: not to be trusted)" : "");
    // TTT2_GPU_BENCH_SAVE=directory: each variant's TV image, bench_NN.png.
    if (const char* dir = std::getenv("TTT2_GPU_BENCH_SAVE")) {
        char name[32];
        std::snprintf(name, sizeof(name), "/bench_%02zu.png", bench_.index);
        save_image(scan_image(0), dir + std::string(name));
    }
}

} // namespace cafe::gpu::vk
