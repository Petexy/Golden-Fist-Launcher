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
    static const bool ab = std::getenv("TTT2_GPU_AB") != nullptr;
    if (ab) return ab_next();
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
                           {"whole frame", 0},
                           {"with the GamePad's own picture", B::kGamepadView},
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
    if (std::getenv("TTT2_GPU_AB")) return ab_finish();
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

// TTT2_GPU_AB=start[,interval[,rounds]]: from `start` seconds on, every
// `interval` (default 10) seconds, `rounds` times (default: to the end), the
// frame is rendered again (as its extra frames are: interpolation must be
// on, TTT2_FPS=120) the native way, with the GamePad's own picture drawn
// (gpu::gamepad_view: it must not change the TV's), then with each way around a missing
// feature that the device does not need (descriptor sets for pushed ones,
// BC textures decoded by our shader; the stream-out written again, by the
// vertex shaders and by compute, what it writes filled with ones before),
// then the native way again; each TV
// image is saved as ab_<round>_<n>_<way>.png in TTT2_GPU_AB_SAVE, else
// TTT2_CAPTURE. The same frame, the same data: the images should match.
bool Renderer::ab_next() {
    static const double start = now_ms();
    static double interval = 10000;
    static uint32_t rounds = UINT32_MAX;
    if (ab_at_ < 0) {
        const char* v = std::getenv("TTT2_GPU_AB");
        double a = 0, b = 10;
        unsigned n = 0;
        const int got = std::sscanf(v, "%lf,%lf,%u", &a, &b, &n);
        ab_at_ = a * 1000.0;
        interval = b * 1000.0;
        if (got >= 3) rounds = n;
    }
    if (!logging_) return false;
    using B = Bench;
    if (!bench_.on) {
        if (ab_round_ >= rounds || now_ms() - start < ab_at_) return false;
        bench_ = {};
        bench_.on = true;
        bench_.variants = {{"native", 0}, {"gamepad-view", B::kGamepadView}};
        if (ctx_.push_descriptors) bench_.variants.push_back({"sets", B::kSets});
        if (ab_bc_) bench_.variants.push_back({"bc", B::kDecoded});
        if (ctx_.push_descriptors && ab_bc_) bench_.variants.push_back({"sets+bc", B::kSets | B::kDecoded});
        bench_.variants.push_back({"native-again", 0});
        // (The stream-out data itself: compute's and the vertex shaders',
        // word by word, TTT2_SHADOWS=0. The frame's is gone after it.)
        if (ctx_.vertex_stores) bench_.variants.push_back({"so-check", B::kStreamOut | B::kSoCheck});
        // Stream-out written again (the frame's skinning), what it writes
        // filled with ones first: by the vertex shaders, then by compute.
        // (Last: the frame's own output is gone after them.)
        if (ctx_.vertex_stores) bench_.variants.push_back({"so", B::kStreamOut | B::kPoison});
        bench_.variants.push_back({"so-compute", B::kStreamOut | B::kPoison | B::kSoCompute});
        // (The control: filled, not written again. Where it differs from
        // the native frame, the two above are a test. Then written again,
        // for the frames after.)
        bench_.variants.push_back({"so-filled-only", B::kStreamOut | B::kPoison | B::kSoCompute | B::kPoisonOnly});
        bench_.variants.push_back({"so-written-back", B::kStreamOut});
    } else {
        ++bench_.index;
    }
    if (bench_.index >= bench_.variants.size()) {
        bench_.on = false;
        bench_.flags = 0;
        draw_sets_ = draw_decoded_ = draw_fresh_ = false;
        ab_at_ += interval;
        ++ab_round_;
        return false;
    }
    submit(true);
    bench_.replay_start = submitted_;
    bench_.flags = bench_.variants[bench_.index].flags;
    bench_.pass = UINT32_MAX;
    draw_sets_ = bench_.flags & B::kSets;
    draw_decoded_ = bench_.flags & B::kDecoded;
    draw_fresh_ = true; // (every way makes its pipelines from the registers)
    return true;
}

void Renderer::ab_finish() {
    end_rendering();
    submit(true);
    if (bench_.flags & Bench::kSoCheck) stream_out_check_report();
    const char* dir = std::getenv("TTT2_GPU_AB_SAVE");
    if (dir == nullptr) dir = std::getenv("TTT2_CAPTURE");
    const Bench::Variant& v = bench_.variants[bench_.index];
    if (dir != nullptr && *dir != '\0') {
        char name[96];
        std::snprintf(name, sizeof(name), "/ab_%03u_%zu_%s.png", ab_round_, bench_.index, v.name.c_str());
        save_image(scan_image(0), dir + std::string(name));
    }
    std::fprintf(stderr, "ab: round %u, frame %llu: %s rendered, %llu draws skipped so far\n", ab_round_,
                 static_cast<unsigned long long>(frame_number_), v.name.c_str(),
                 static_cast<unsigned long long>(skipped_draws_));
}

} // namespace cafe::gpu::vk
