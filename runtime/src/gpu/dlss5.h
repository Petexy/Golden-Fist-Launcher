#pragma once

// DLSS 5's neural rendering (gpu/vulkan/nr.h) as the player has it: which
// graphics cards can, the folder the launcher's Get Neural Rendering made, and the
// file that keeps it off after a start that crashed. No Vulkan and no
// renderer here (tests/dlss5_test.cpp).
//
// The folder (directory(); beside FSR 4's): our plugin, built on this PC from
// the source of DLSSNR-AMD, root/ (its SPIR-V and tables), model/ (the
// network's model files, made from the player's own nvngx_dlssnr.dll) and
// dlss5.json, which names each file with its size and SHA-256. Nothing of
// it is in this program or its releases. All of it is checked before
// anything of it is loaded.
//
// starting.txt in the folder is this program's own: written before the
// plugin is loaded, gone once the network has run kGoodFrames frames, at a
// normal end before that, and when the network went off for a reason. Found
// at a start, the start before crashed (a driver may take the whole program
// with it): the network stays off until the launcher, or the player,
// deletes it.

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cafe::gpu::dlss5 {

// ---- the graphics card

struct Card {
    uint32_t vendor = 0, device = 0; // PCI's
    std::string name;
    enum class Driver : uint8_t { kOther, kMesa, kAmd, kNvidia } kind = Driver::kOther; // (kAmd: AMD Software's own, Windows; kNvidia: NVIDIA's own)
    std::string driver;  // its version as it calls itself: "Mesa 26.3.1", "26.12.1 (LLPC)"
    std::string missing; // a Vulkan extension the network needs that the driver lacks, asked only of a card that passes()
};

// Which plugin a card takes: plugins/nr (RDNA 4) or plugins/nr-nvidia (Ada and newer, Linux only).
enum class Backend : uint8_t { kAmd, kNvidia };
Backend backend_of(const Card& card);

struct Verdict {
    bool ok = false;
    const char* reason = ""; // the launcher's words go by it: ok, vendor, architecture, driver, feature, system
    std::string need;        // reason driver: the first version that will do
    std::string text;        // for the log
};

// Whether the vendor and the architecture are right (RDNA 4; Ada or newer), by PCI's
// numbers and the card's name alone: before anything is asked of the driver.
Verdict passes(const Card& card);
// The whole answer.
Verdict judge(const Card& card);
// The first version number in a driver's text ("26.12.1 (LLPC)" -> 26, 12, 1).
bool version_of(std::string_view text, int (&version)[3]);

// ---- the folder

inline constexpr const char* kManifest = "dlss5.json";
inline constexpr const char* kMarker = "starting.txt";
inline constexpr const char* kLargeModel = "model/CC_SILVER_AARDWOLD.bin"; // the look's
inline constexpr const char* kSmallModel = "model/CC_SMALL_FP8.bin";       // the speed guard's; may be missing
inline constexpr const char* kNvidiaModel = "model/manifest.json";          // tools/extract_weights.py's pair
inline constexpr const char* kNvidiaWeights = "model/model/stage0.bin";
#ifdef _WIN32
inline constexpr const char* kSystem = "windows-x86_64";
#else
inline constexpr const char* kSystem = "linux-x86_64";
#endif

// $TTT2_DLSS5_DIR, else $XDG_DATA_HOME/ttt2/dlss5 or ~/.local/share/ttt2/dlss5;
// Windows: %LOCALAPPDATA%\TTT2Ultimate\dlss5. Empty: no such place.
std::filesystem::path directory();
// Where the plugin keeps what it makes (pipelines): nr/ in the game's cache folder.
std::filesystem::path cache_directory();

struct Folder {
    enum class State : uint8_t { kMissing, kReady, kBroken, kInterface } state = State::kMissing;
    std::string why; // not kReady
    std::filesystem::path plugin, root, large_model, small_model; // (small_model may be empty)
    std::string engine; // the source's commit
};
// The manifest read; with `files`, every file's size and SHA-256 compared
// (some 0.2 s), else only whether each is there with its size.
Folder check(const std::filesystem::path& directory, uint32_t interface_version, bool files, Backend backend = Backend::kAmd);

// A path in UTF-8, for the log and the plugin (path::string() throws on
// Windows for letters outside the PC's code page), and back.
std::string utf8(const std::filesystem::path& path);
std::filesystem::path from_utf8(std::string_view text);
// An environment variable that holds a path; empty: not set.
std::filesystem::path path_variable(const char* name);

// ---- the marker file

inline constexpr uint64_t kGoodFrames = 300;
bool stopped(const std::filesystem::path& directory); // the marker file is there
bool starting(const std::filesystem::path& directory, std::string_view text); // writes it; false: it cannot be written
void started(); // removes the one this run wrote, if it did (any thread; also at the program's normal end)

// ---- `ttt2 --dlss5-check`: one line of JSON on standard output (nr.cpp; the launcher reads it). The exit code.
int check_command();
// ---- `ttt2 --dlss5-prepare`: the network made once without the game, so that
// the driver's work on its shaders (a quarter of a minute the first time) is
// not a black window at the next start; and a driver that cannot says so here.
// The launchers' task lines on standard output; the exit code.
int prepare_command();
// `rays_lack`: what the card misses for the ray traced light (vk::ray_light_lacks; the launcher's Ray tracing asks here too).
std::string check_line(const Card& card, const Verdict& verdict, std::string_view folder, std::string_view text, std::string_view rays_lack);

} // namespace cafe::gpu::dlss5
