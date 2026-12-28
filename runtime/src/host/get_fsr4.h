#pragma once

// FSR 4's files got while the game runs, on Linux on x86-64: by the launcher's own Get FSR 4 (AMD's files and
// ffx-vk-linux downloaded, checked and built: tools/characters/get_fsr4.py), which `<launcher> --get-fsr4` runs
// without a window, whether a launcher is open or not. Where the launcher is it has recorded at its last start
// (launcher-program beside display.ini). The files come as a whole or not at all, and the renderer sees them come
// (gpu/vulkan/live_settings.cpp); the game ending ends it too.

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace cafe::host::get_fsr4 {

struct State {
    enum class Step : uint8_t { kNone, kDownload, kBuild, kReady, kFailed } step = Step::kNone;
    int percent = 0;                                                      // of kDownload and kBuild
    enum class Why : uint8_t { kOther, kTools, kInternet } why = Why::kOther; // kFailed: what the PC lacks to build it, ...
    bool runs() const { return step == Step::kDownload || step == Step::kBuild; }
    bool operator==(const State&) const = default;
};
State state(); // any thread

// The launcher that can get them; empty: none is known, or it is not there any more.
std::filesystem::path launcher();

// Starts it; nothing while it runs. stop(): ends it, and forgets how the last one ended.
void start();
void stop();

// A line get_fsr4.py --progress says, taken into `state`.
void read_line(std::string_view line, State& state);

} // namespace cafe::host::get_fsr4
