// The player's settings changed while the game runs (the game's own Options,
// title/graphics_menu.cpp, through host/display_settings.h's request()).
//
// All of it happens here, on the command processor's thread between two
// frames: the last frame's extra ones are made and handed over, nothing of
// the next has come. The title's pictures, pipelines and memory stay; the
// screen-sized targets are made again at their new size with what they show
// (rescale_targets), the upscaler, frame generation and the traced light
// stop and start as they do at the game's start. What a change costs is a
// halt of the picture, once, which the log says.
//
// TTT2_TEST_SETTINGS=<seconds>:<name>=<value>[,<name>=<value>][;...] makes
// such changes at those times after the start (display.ini's names and
// values; nothing is saved).

#include "gpu/vulkan/renderer.h"

#include "gpu/dlss5.h"
#include "gpu/gpu.h"
#include "gpu/graphics_can.h"
#include "gpu/vulkan/nr.h"
#include "gpu/vulkan/upscale_provider.h"
#include "host/display_settings.h"
#include "host/window.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cafe::gpu {
namespace {
constexpr uint32_t kAmd = 0x1002; // PCI's number of the maker

std::mutex g_mutex;
std::optional<dlss5::Card> g_card; // once the renderer runs
bool g_neural_runs = false;
std::optional<Fsr4> g_fsr4;   // while it is chosen
bool g_fsr4_features = false; // the device has all it needs
bool g_generated_lacks = false;
std::atomic<int64_t> g_battle_at{0}; // when the battle's frame last ran, in milliseconds of the steady clock

int64_t milliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace

void battle_frame_runs() { g_battle_at.store(milliseconds(), std::memory_order_relaxed); }

NeuralCan neural_can() {
    NeuralCan can;
    std::optional<dlss5::Card> card;
    {
        std::lock_guard lock(g_mutex);
        card = g_card;
        can.runs = g_neural_runs;
    }
    if (can.runs) {
        can.card.ok = can.files = true;
        return can;
    }
    if (card) can.card = dlss5::judge(*card);
    if (!can.card.ok) return can;
    const std::filesystem::path folder = dlss5::directory();
    can.files = dlss5::check(folder, TTT2_NR_ABI_VERSION, false).state == dlss5::Folder::State::kReady;
    can.stopped = dlss5::stopped(folder);
    return can;
}

void neural_again() {
    {
        std::lock_guard lock(g_mutex);
        if (g_neural_runs) return; // (the file is this run's own)
    }
    std::error_code error;
    std::filesystem::remove(dlss5::directory() / dlss5::kMarker, error);
}

Fsr4 fsr4_can() {
    {
        std::lock_guard lock(g_mutex);
        if (!g_card) return Fsr4::kCan;
        if (g_fsr4) return *g_fsr4;
        if (g_card->vendor != kAmd) return Fsr4::kCard;
        if (!g_fsr4_features) return Fsr4::kDriver;
    }
    return vk::upscale::amd_files() == vk::upscale::AmdFiles::kMissing ? Fsr4::kMissing : Fsr4::kCan;
}

bool generated_lacks() {
    std::lock_guard lock(g_mutex);
    return g_generated_lacks;
}

} // namespace cafe::gpu

namespace cafe::gpu::vk {
namespace nr {
dlss5::Card card_of(VkPhysicalDevice physical); // (nr.cpp)
}
namespace {

// (See above.)
void test_settings() {
    struct Change {
        double at;
        std::string lines;
    };
    static std::vector<Change> changes = [] {
        std::vector<Change> list;
        const char* v = std::getenv("TTT2_TEST_SETTINGS");
        for (std::string_view rest = v ? v : ""; !rest.empty();) {
            const size_t end = std::min(rest.find(';'), rest.size());
            const std::string item(rest.substr(0, end));
            rest.remove_prefix(std::min(end + 1, rest.size()));
            const size_t colon = item.find(':');
            if (colon == std::string::npos) continue;
            std::string lines = item.substr(colon + 1);
            std::replace(lines.begin(), lines.end(), ',', '\n');
            list.push_back({std::atof(item.c_str()), lines + "\n"});
        }
        return list;
    }();
    if (changes.empty()) return;
    static const auto start = std::chrono::steady_clock::now();
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (now < changes.front().at) return;
    // (Of a name given twice the later line counts.)
    std::string said = changes.front().lines;
    host::display::request(host::display::parse(host::display::format(host::display::chosen()) + said).settings);
    std::replace(said.begin(), said.end(), '\n', ' ');
    std::fprintf(stderr, "ttt2: TTT2_TEST_SETTINGS: %.1f s: %s\n", now, said.c_str());
    changes.erase(changes.begin());
}

} // namespace

// What the game's Options say of it (gpu/graphics_can.h).
void Renderer::tell_settings() {
    std::lock_guard lock(g_mutex);
    if (!g_card) g_card = nr::card_of(ctx_.physical);
    g_neural_runs = nr_.on() && nr::players();
    using host::display::Upscaler;
    g_fsr4_features = ctx_.upscaler_fsr4;
    g_generated_lacks = !ctx_.upscaler_formats;
    g_fsr4.reset();
    if (asked_.upscaler == Upscaler::kFsr4 && upscaling_) {
        g_fsr4 = upscale_kind() == Upscaler::kFsr4 ? Fsr4::kCan : g_card->vendor != kAmd ? Fsr4::kCard : fsr4_failed_;
    }
}

// FSR 3 runs in the place of an FSR 4 whose files were missing, and now they are there: the launcher has got them, by
// itself or for the game (host/get_fsr4.h). Not during a fight. Looked for once a second.
bool Renderer::fsr4_came() {
    using host::display::Upscaler;
    if (asked_.upscaler != Upscaler::kFsr4 || fsr4_failed_ != Fsr4::kMissing || upscale_kind() != Upscaler::kFsr3) return false;
    const int64_t now = milliseconds();
    if (now - fsr4_looked_ < 1000 || now - g_battle_at.load(std::memory_order_relaxed) < 1000) return false;
    fsr4_looked_ = now;
    return upscale::amd_files() == upscale::AmdFiles::kThere;
}

void Renderer::apply_settings() {
    if (!std::exchange(told_, true)) tell_settings();
    test_settings();
    // (Every time: what is left of a light turned off goes some frames later.)
    light_settings(static_cast<int>(host::display::chosen().ray_tracing));
    const std::optional<host::display::Settings> chosen = host::display::take_request();
    if (!chosen) {
        if (fsr4_came()) change_picture(asked_, true);
        return;
    }
    std::vector<std::string> log; // (the environment's values, said at the start)
    const host::display::Active wanted = host::display::resolved(*chosen, log);
    const host::display::Active was = std::exchange(asked_, wanted);
    // What a frame reads anew each time.
    host::display::Active now = host::display::active();
    now.fullscreen = wanted.fullscreen;
    now.input_delay = wanted.input_delay;
    now.async_shaders = async_shaders_ = wanted.async_shaders;
    now.sharpness = wanted.sharpness;
    host::display::set_active(now);
    if (float* sharpness = upscale_sharpness(); sharpness != nullptr && was.sharpness != wanted.sharpness)
        *sharpness = wanted.sharpness;
    // Neural rendering, where the device was made with it: not run, as by its test panel's switch. Without it extra
    // frames can be drawn, and the picture's edges need no upscaler (choose_scales).
    if (const char* forced = std::getenv("TTT2_DLSS5"); nr_.on() && nr::players() && (forced == nullptr || *forced == 0)) {
        nr_set_[nr_panel::kOn] = chosen->dlss5 ? 1.0f : 0.0f;
        // (Turned on again it comes as at the start: run again after some seconds' pause, the instances there were
        // have twice kept the GPU busy for ten seconds a frame. Their memory is free meanwhile.)
        if (!chosen->dlss5) neural_forget();
    }
    // (Also where it stopped by itself since: nr.cpp's neural_off, or a start of it that failed.)
    if (picture_neural_ != player_neural_shown() || was.scale != wanted.scale || was.output_scale != wanted.output_scale || was.upscaler != wanted.upscaler ||
        was.fill != wanted.fill || was.fps != wanted.fps || was.extra_frames != wanted.extra_frames) {
        change_picture(wanted);
    }
}

// The picture's size, its upscaler and the frames shown, as the constructor
// makes them for `wanted`. `anew`: the upscaler too, whatever it was.
void Renderer::change_picture(const host::display::Active& wanted, bool anew) {
    const auto begin = std::chrono::steady_clock::now();
    const host::display::Upscaler upscaler = host::display::active().upscaler;
    const Scale render = screen_scale_, output = output_screen_scale_;
    const bool generated = framegen_wanted_;
    [[maybe_unused]] const uint32_t rows = picture_h_;
    // Nothing recorded, and no picture kept back, of the frames so far.
    finish_frame_presentation();
    end_rendering();
    submit(true);
    framegen_end();

    host::display::set_active(wanted);
    choose_scales(player_neural_shown());
    {
        std::lock_guard lock(present_mutex_);
        picture_aspect_ = host::picture_aspect();
        pending_aspect_ = 0;
        set_picture(picture_aspect_);
    }
    const bool sizes = screen_scale_ != render || output_screen_scale_ != output;
    // (FSR's upscaler has all that generated frames need; else that comes and goes with them.)
    const bool upscale = anew || sizes || host::display::active().upscaler != upscaler ||
                         (upscale_.ffx == nullptr && (generated || framegen_wanted_));
    if (upscale) upscale_end();
    if (sizes) {
        // The TV image at the output scale at once, not from its first copy to the screen on.
        if (split_ && tv_address_ != 0 && !output_target(tv_address_, false)) output_targets_.emplace_back(tv_address_, false);
        rescale_targets(true);
        nr_processed_.clear(); // (by images that are gone)
        neural_forget();       // (of the old sizes)
#if defined(__ANDROID__)
        if (picture_h_ != rows) swapchain_stale_ = true; // (as high as the picture: create_swapchain)
#endif
    }
    if (upscale) upscale_start();
    init_interpolation();
    framegen_start();

    // What was measured was of the old settings; no frame before this one to blend with.
    forget_extra_frame_times();
    spare_seconds_ = 1.0 / 60;
    work_seconds_ = frame_replay_seconds_ = 0;
    replay_ratio_ = 1.0;
    busy_skipping_ = false;
    for (FrameRecord& f : frame_records_) f.clear();
    logging_ = false;
    if (notes_scene()) upscale_begin(0, frame_number_, true);
    // (The halt is not a slow frame.)
    last_swap_ = std::chrono::steady_clock::now();
    std::fprintf(stderr, "ttt2: GPU: the settings changed: rendering at %ux%u, shown at %ux%u, %u frames/s (in %.0f ms)\n",
                 render_w_, render_h_, picture_w_, picture_h_, 60 * frames_per_frame_.load(),
                 std::chrono::duration<double>(last_swap_ - begin).count() * 1000);
    tell_settings();
}

} // namespace cafe::gpu::vk
