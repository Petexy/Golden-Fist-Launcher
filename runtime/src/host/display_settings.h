#pragma once

// The player's display settings: $XDG_CONFIG_HOME/ttt2/display.ini, which
// the launcher's Settings write and the game reads when it starts (the
// render size and the frame rate are fixed for a run). Lines are
// `name = value`, `#` starts a comment (at the start of a line or after a
// space):
//
//   fullscreen    = yes | no     start fullscreen (F11 still switches); no
//   resolution    = auto | 1280x720 | 1920x1080 | 2560x1440 | 3840x2160 |
//                   5120x2880    the size the game draws at; auto
//                   (Android: also 640x360 and 960x540)
//   interpolation = yes | no     120 frames per second on displays of 100 Hz
//                                and more (60 below); yes
//   input_delay   = yes | no     the Wii U game's two frames between a button
//                                press and the game acting on it; no
//   async_shaders = yes | no     compile shaders in the background: what is
//                                seen for the first time may appear a few
//                                frames late, in place of the game stopping
//                                for a moment; no
//   precompile_shaders = yes | no  the launcher, before it starts the game,
//                                makes ready the shaders the game has used on
//                                this computer (`ttt2 --precompile`); yes.
//                                The game itself does not use it.
//   picture       = fill | 16:9  on a screen that is not 16:9 (ultrawide,
//                                16:10, a phone): fill draws the game's 3D
//                                picture across it (the HUD and menus stay
//                                16:9 in its middle), 16:9 shows the 16:9
//                                picture with black bars; fill
//   fighter_detail = full | reduced  added fighters drawn with all their
//                                vertices, or with about half of them
//                                (title/fighter_detail.h: a GPU's work for
//                                them nearer a stock fighter's); full
//                                (Android: reduced)
//   deep_snow     = yes | no     Arctic Dream's deep snow, which the
//                                fighters push through
//                                (title/snow_field.cpp); no: the stage's
//                                flat snow, as the Wii U game has it; yes
//                                (Android: no)
//
// The environment's TTT2_FULLSCREEN, TTT2_SCALE, TTT2_FPS, TTT2_INPUT_DELAY,
// TTT2_ASYNC_SHADERS, TTT2_PICTURE, TTT2_FIGHTER_DETAIL and TTT2_DEEP_SNOW
// still win.
// No SDL here: the launcher builds this file too, so that what it writes
// is what the game reads.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cafe::host::display {

// The render resolution: the title's 1280x720 times a scale.
#if !defined(__ANDROID__)
enum class Resolution : uint8_t { kAuto, k720, k1080, k1440, k2160, k2880 };
inline constexpr Resolution kResolutions[] = {Resolution::kAuto,  Resolution::k720,  Resolution::k1080,
                                              Resolution::k1440, Resolution::k2160, Resolution::k2880};
#else
// Phones also draw at less than the title's size, where most of their GPUs
// spend 20 ms or more on a fight's frame at 1280x720 (the picture is
// scaled up to the screen), and never at more than a phone's screen has.
enum class Resolution : uint8_t { kAuto, k720, k1080, k1440, k2160, k2880, k360, k540 };
inline constexpr Resolution kResolutions[] = {Resolution::kAuto, Resolution::k360,  Resolution::k540,
                                              Resolution::k720,  Resolution::k1080, Resolution::k1440};
#endif

// The picture's shape on a screen that is not 16:9.
enum class Picture : uint8_t { kFill, k16x9 };
inline constexpr Picture kPictures[] = {Picture::kFill, Picture::k16x9};

// How added fighters are drawn: with all their vertices, or reduced. Phones
// reduce them unless told otherwise: an added fighter's 2-4 times a stock
// fighter's vertices cost a phone's GPU most (title/fighter_detail.h).
enum class FighterDetail : uint8_t { kFull, kReduced };
inline constexpr FighterDetail kFighterDetails[] = {FighterDetail::kFull, FighterDetail::kReduced};
#if defined(__ANDROID__)
inline constexpr FighterDetail kDefaultFighterDetail = FighterDetail::kReduced;
#else
inline constexpr FighterDetail kDefaultFighterDetail = FighterDetail::kFull;
#endif

// Arctic Dream's deep snow: on, but on phones (the launcher's High graphics
// turn it on there).
#if defined(__ANDROID__)
inline constexpr bool kDefaultDeepSnow = false;
#else
inline constexpr bool kDefaultDeepSnow = true;
#endif

struct Settings {
    bool fullscreen = false;
    Resolution resolution = Resolution::kAuto;
    bool interpolation = true;
    bool input_delay = false;
    bool async_shaders = false;
    bool precompile_shaders = true; // (the launcher's: it runs `ttt2 --precompile` before the game)
    Picture picture = Picture::kFill;
    FighterDetail fighter_detail = kDefaultFighterDetail;
    bool deep_snow = kDefaultDeepSnow;
    bool operator==(const Settings&) const = default;
};

// 0 for kAuto, else 1, 1.5, 2, 3 or 4 (Android: also 0.5 and 0.75).
float scale_of(Resolution resolution);
// Its value in the file: "auto", "1280x720", ...
std::string_view name_of(Resolution resolution);
// A value of the file (letters in either case), nullopt for none.
std::optional<Resolution> resolution_named(std::string_view name);
// TTT2_SCALE's value: 1, 1.5, 2, 3 or 4 ("2.0" too; Android: also 0.5 and
// 0.75); nullopt otherwise.
std::optional<Resolution> resolution_of_scale(std::string_view text);
// The picture's value in the file: "fill", "16:9"; and back (either case;
// nullopt for none).
std::string_view name_of(Picture picture);
std::optional<Picture> picture_named(std::string_view name);
// The fighters' detail's value in the file: "full", "reduced"; and back (either case; nullopt for none).
std::string_view name_of(FighterDetail detail);
std::optional<FighterDetail> fighter_detail_named(std::string_view name);

// TTT2_ASPECT's value, a screen's shape: "20:9", "2400x1080" or "2.222"
// (width over height, more than 0); nullopt otherwise.
std::optional<float> aspect_of(std::string_view text);

// Automatic: enough to cover a display that many pixels high (2 on 1080p
// and 1440p, 3 on 4K), at most 4. Android: the screen's size at most (1.5
// on a screen 1080 pixels high or more, else 1): a phone's GPU is far
// slower than a PC's, and its screen is small.
float auto_scale(uint32_t display_height);

// Interpolation (120 frames per second) needs a display that refreshes at
// least this often, in Hz, exactly (a 99.98 Hz display gets 60); the
// launcher's note goes by the same rule.
inline constexpr float kInterpolationHz = 100.0f;

// The window's size in the desktop's units (SDL sizes windows in them; a
// unit is `density` pixels): the render size when the scale is chosen
// (not 0) and that fits on the desktop with room to spare (64 units
// across, 128 down: panels, the title bar), else the largest multiple of
// 640x360 that fits so (640x360 at least).
std::pair<int, int> window_size(int desktop_width, int desktop_height, float density, float scale);

// A line left out, and why.
struct Warning {
    size_t line; // from 1
    std::string text;
};

struct Parsed {
    Settings settings;
    size_t given = 0; // the settings the text gave a usable value
    std::vector<Warning> warnings;
};

// Unknown names and bad values are left out with a warning (that setting
// keeps its default); of a name given twice the earlier line is left out.
Parsed parse(std::string_view text);

// The file's text for `settings`: every name, each with a comment on its
// values, under a header saying what the file is.
std::string format(const Settings& settings);

// $XDG_CONFIG_HOME/ttt2/display.ini (only an absolute XDG_CONFIG_HOME
// counts, else ~/.config), as keyboard.ini.
std::filesystem::path file_path();

struct Loaded {
    Settings settings;
    std::vector<std::string> log; // the warnings, then a summary ("display: ...")
    std::string error;            // why a file that is there cannot be read; empty otherwise
};

// The settings from `file`; all defaults when it is missing or unreadable.
Loaded load(const std::filesystem::path& file);

// What this run uses, the environment applied.
struct Active {
    bool fullscreen = false;
    float scale = 0;  // 0: automatic, auto_scale() of the display
    uint32_t fps = 0; // 0: 120 on displays of 100 Hz and more, else 60
    std::optional<uint32_t> input_delay = 0; // frames in place of the title's own 2; nullopt: its own
    bool async_shaders = false;              // shaders compile in the background
    bool fill = true;                        // the picture fills a screen that is not 16:9
    bool operator==(const Active&) const = default;
};

// The most frames TTT2_INPUT_DELAY gives (the most Practice's Input Delay
// setting gives).
inline constexpr uint32_t kMaxInputDelay = 15;

// `settings` with the environment's values (nullptr or empty: not set):
// TTT2_FULLSCREEN=1 fullscreen (another value windowed), TTT2_SCALE=1, 1.5,
// 2, 3 or 4, TTT2_FPS a frame rate (60, 120, 180, 240), TTT2_INPUT_DELAY
// frames (0 to kMaxInputDelay), TTT2_ASYNC_SHADERS=1 or 0, TTT2_PICTURE=fill
// or 16:9. Values that are not used get a line in `log`.
Active resolve(const Settings& settings, const char* fullscreen, const char* scale, const char* fps,
               const char* input_delay, const char* async_shaders, std::vector<std::string>& log,
               const char* picture = nullptr);

// The window sets these before the renderer starts (defaults until then).
const Active& active();
void set_active(const Active& active);

} // namespace cafe::host::display
