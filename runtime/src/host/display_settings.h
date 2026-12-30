#pragma once

// The player's display settings: $XDG_CONFIG_HOME/ttt2/display.ini, which
// the launcher's Settings and the game's own Options (title/graphics_menu.h)
// write. The game reads it when it starts; what its Options change is in use
// at once (chosen(), request()). Lines are
// `name = value`, `#` starts a comment (at the start of a line or after a
// space):
//
//   fullscreen    = yes | no     start fullscreen (F11 still switches); no
//   resolution    = auto | 640x360 | 854x480 | 960x540 | 1280x720 |
//                   1920x1080 | 2560x1440 | 3840x2160 | 5120x2880
//                                the size the game draws at; auto (with an
//                                upscaler: half of upscale_to's)
//   upscaler      = off | bilinear | gsr1 | gsr2 | fsr3 | fsr4  draw at the
//                                resolution and scale the picture up to
//                                upscale_to: smoothly, with Snapdragon GSR 1,
//                                or with AMD FSR 3 or FSR 4 (computers only:
//                                on Android off); off
//   upscale_to    = auto | 1280x720 | 1920x1080 | 2560x1440 | 3840x2160 |
//                   5120x2880    the size the upscaler makes (the window's
//                                size too); auto: the display's height (1.5
//                                times the title's 720 lines on 1080p). Only
//                                read with an upscaler; a resolution above it
//                                draws at it
//   sharpness     = 0 to 100     how much FSR sharpens its picture, in
//                                percent (0: not at all); 50
//   frame_rate    = 60 | 120 | 180 | 240  pictures shown a second: the
//                                title's 60, or 1 to 3 extra frames after
//                                each; on a display too slow for it the most
//                                it can show (fitted_rate); 60 (Android: 60
//                                or 120; 120)
//   interpolation = yes | no     frame_rate for games before 0.11.0: yes is
//                                120, no 60. Written beside it for them, read
//                                only where there is no frame_rate
//   extra_frames  = drawn | fsr  how the frames between the title's 60 are
//                                made: drawn, the title's frame drawn again
//                                with the camera and the stage on their way;
//                                fsr, AMD's FSR 3 frame generation from the
//                                finished pictures (the fighters move too, a
//                                rougher picture); drawn (Android: always)
//   dlss5         = on | off     DLSS 5's neural rendering, on RDNA 4 (AMD
//                                Radeon RX 9000 series) with what the launcher's
//                                Get Neural Rendering made (gpu/dlss5.h;
//                                computers only). Without an
//                                upscaler FSR 3 then smooths the edges at the
//                                drawn size; no extra frames but fsr's; off
//   ray_tracing   = off | low | high  the fights lit by rays from the lamps
//                                each stage shows, in place of the title's own
//                                light (gpu/vulkan/ray_light.cpp), on a
//                                graphics card with ray queries; high has rays
//                                for more lamps and for the shade where things
//                                meet; off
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
//   fighter_detail = reduced | standard | improved  added fighters drawn with
//                                about half of their vertices
//                                (title/fighter_detail.h: a GPU's work for
//                                them nearer a stock fighter's), with all of
//                                them, or from the sharper models their packs
//                                hold beside those (title/improved_models.h:
//                                more graphics memory; from the game's next
//                                start); standard (Android: reduced). Before
//                                0.12.0 standard was called full, which is
//                                still read
//   deep_snow     = yes | no     Arctic Dream's deep snow, which the
//                                fighters push through
//                                (title/snow_field.cpp); no: the stage's
//                                flat snow, as the Wii U game has it; yes
//                                (Android: no)
//   select_models = yes | no     the fighters picked on the select screen
//                                stand there as 3D models
//                                (title/select_models.cpp); no: their
//                                pictures only, as on the Wii U; yes
//
// The environment's TTT2_FULLSCREEN, TTT2_SCALE, TTT2_UPSCALER,
// TTT2_UPSCALE_TO, TTT2_UPSCALE_SHARPNESS, TTT2_FPS, TTT2_EXTRA_FRAMES, TTT2_INPUT_DELAY, TTT2_ASYNC_SHADERS,
// TTT2_PICTURE, TTT2_FIGHTER_DETAIL, TTT2_DEEP_SNOW, TTT2_SELECT_MODELS, TTT2_DLSS5 (1 or 0) and
// TTT2_RT_LIGHT (0 off, 1 low, 2 high) still win.
// No SDL here: the launcher builds this file too, so that what it writes
// is what the game reads.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cafe::host::display {

// The render resolution: the title's 1280x720 times a scale. (The numbers
// are only this program's: the file has the names.)
enum class Resolution : uint8_t { kAuto, k720, k1080, k1440, k2160, k2880, k360, k540, k480 };
#if !defined(__ANDROID__)
// Below the title's size a computer draws for an upscaler (or a slow GPU).
inline constexpr Resolution kResolutions[] = {Resolution::kAuto, Resolution::k360,  Resolution::k480,
                                              Resolution::k540,  Resolution::k720,  Resolution::k1080,
                                              Resolution::k1440, Resolution::k2160, Resolution::k2880};
#else
// Phones also draw at less than the title's size, where most of their GPUs
// spend 20 ms or more on a fight's frame at 1280x720 (the picture is
// scaled up to the screen), and never at more than a phone's screen has.
inline constexpr Resolution kResolutions[] = {Resolution::kAuto, Resolution::k360,  Resolution::k540,
                                              Resolution::k720,  Resolution::k1080, Resolution::k1440};
#endif

// What draws the picture at the size the player sees from the smaller one
// the game draws: nothing (the picture is scaled to the window as it is),
// AMD FSR 3 (our own build of FSR 3.1, on every computer) or FSR 4 (AMD's
// own, where the GPU and system have it; else FSR 3); on every system
// Qualcomm's Snapdragon GSR 2 (from several frames as FSR, at a third of its
// cost: for phones and handhelds); or, from the one picture alone, a smooth
// stretch or Snapdragon GSR 1. All of them leave the HUD at the full size. (The launcher offers what suits the system.)
enum class Upscaler : uint8_t { kOff, kFsr3, kFsr4, kBilinear, kGsr1, kGsr2 };
inline constexpr Upscaler kUpscalers[] = {Upscaler::kOff, Upscaler::kFsr3, Upscaler::kFsr4, Upscaler::kBilinear,
                                          Upscaler::kGsr1, Upscaler::kGsr2};
// AMD's: optional features of the GPU, a sharpening of their own.
constexpr bool is_fsr(Upscaler upscaler) { return upscaler == Upscaler::kFsr3 || upscaler == Upscaler::kFsr4; }
// Those that follow the picture from frame to frame (jitter, motion vectors)
// and so smooth its edges. The others look at one picture.
constexpr bool follows_frames(Upscaler upscaler) { return is_fsr(upscaler) || upscaler == Upscaler::kGsr2; }
// The sizes an upscaler makes (kAuto: the display's).
inline constexpr Resolution kUpscaleTargets[] = {Resolution::kAuto,  Resolution::k720,  Resolution::k1080,
                                                 Resolution::k1440, Resolution::k2160, Resolution::k2880};

// The picture's shape on a screen that is not 16:9.
enum class Picture : uint8_t { kFill, k16x9 };
inline constexpr Picture kPictures[] = {Picture::kFill, Picture::k16x9};

// How added fighters are drawn: reduced, with all their vertices, or from
// their sharper models. Phones reduce them unless told otherwise: an added
// fighter's 2-4 times a stock fighter's vertices cost a phone's GPU most
// (title/fighter_detail.h).
enum class FighterDetail : uint8_t { kReduced, kStandard, kImproved };
inline constexpr FighterDetail kFighterDetails[] = {FighterDetail::kReduced, FighterDetail::kStandard,
                                                    FighterDetail::kImproved};
#if defined(__ANDROID__)
inline constexpr FighterDetail kDefaultFighterDetail = FighterDetail::kReduced;
#else
inline constexpr FighterDetail kDefaultFighterDetail = FighterDetail::kStandard;
#endif

// Arctic Dream's deep snow: on, but on phones (the launcher's High graphics
// turn it on there).
#if defined(__ANDROID__)
inline constexpr bool kDefaultDeepSnow = false;
#else
inline constexpr bool kDefaultDeepSnow = true;
#endif

// How the frames between the title's 60 a second are made.
enum class ExtraFrames : uint8_t { kDrawn, kFsr };
inline constexpr ExtraFrames kExtraFrames[] = {ExtraFrames::kDrawn, ExtraFrames::kFsr};

// Light by rays in place of the title's own.
enum class RayTracing : uint8_t { kOff, kLow, kHigh };
inline constexpr RayTracing kRayTracings[] = {RayTracing::kOff, RayTracing::kLow, RayTracing::kHigh};

// The frame rates a player can choose. More than the title's own 60 are for
// the player to turn on; phones have at most 120 (their High graphics).
#if defined(__ANDROID__)
inline constexpr uint32_t kFrameRates[] = {60, 120};
inline constexpr uint32_t kDefaultFrameRate = 120;
#else
inline constexpr uint32_t kFrameRates[] = {60, 120, 180, 240};
inline constexpr uint32_t kDefaultFrameRate = 60;
#endif

// The upscaler's sharpening, in percent.
inline constexpr uint32_t kDefaultSharpness = 50;

struct Settings {
    bool fullscreen = false;
    Resolution resolution = Resolution::kAuto;
    uint32_t frame_rate = kDefaultFrameRate; // one of kFrameRates
    bool input_delay = false;
    bool async_shaders = false;
    bool precompile_shaders = true; // (the launcher's: it runs `ttt2 --precompile` before the game)
    Picture picture = Picture::kFill;
    FighterDetail fighter_detail = kDefaultFighterDetail;
    bool deep_snow = kDefaultDeepSnow;
    bool select_models = true;
    Upscaler upscaler = Upscaler::kOff;
    Resolution upscale_to = Resolution::kAuto; // one of kUpscaleTargets
    ExtraFrames extra_frames = ExtraFrames::kDrawn;
    uint32_t sharpness = kDefaultSharpness; // 0 to 100
    bool dlss5 = false;
    RayTracing ray_tracing = RayTracing::kOff;
    bool operator==(const Settings&) const = default;
};

// The target once the resolution is `resolution`: `target`, or where that is
// smaller than `resolution` the smallest target at least as large (an
// automatic one or an automatic resolution never moves). The launcher and
// the game's Options go by it.
Resolution target_for(Resolution resolution, Resolution target);

// 0 for kAuto, else 0.5, 2/3, 0.75, 1, 1.5, 2, 3 or 4 (2.0f / 3 for
// 854x480: the renderer fits it so that the title's 720 lines are 480).
float scale_of(Resolution resolution);
// Its value in the file: "auto", "1280x720", ...
std::string_view name_of(Resolution resolution);
// A value of the file (letters in either case), nullopt for none.
std::optional<Resolution> resolution_named(std::string_view name);
// TTT2_SCALE's value: 0.5, 0.667 (2/3, to three places or more), 0.75, 1,
// 1.5, 2, 3 or 4 ("2.0" too); nullopt otherwise.
std::optional<Resolution> resolution_of_scale(std::string_view text);
// The upscaler's value in the file: "off", "bilinear", "gsr1", "gsr2", "fsr3", "fsr4"; and back (either
// case; nullopt for none).
std::string_view name_of(Upscaler upscaler);
std::optional<Upscaler> upscaler_named(std::string_view name);
// The extra frames' value in the file: "drawn", "fsr"; and back (either
// case; nullopt for none).
std::string_view name_of(ExtraFrames frames);
std::optional<ExtraFrames> extra_frames_named(std::string_view name);
// upscale_to's value (letters in either case): one of kUpscaleTargets' names;
// nullopt otherwise.
std::optional<Resolution> upscale_target_named(std::string_view name);
// TTT2_UPSCALE_TO's value: "auto", a name of kUpscaleTargets or its scale
// as TTT2_SCALE's (1, 1.5, 2, 3 or 4); nullopt otherwise.
std::optional<Resolution> upscale_target_of(std::string_view text);
// The picture's value in the file: "fill", "16:9"; and back (either case;
// nullopt for none).
std::string_view name_of(Picture picture);
std::optional<Picture> picture_named(std::string_view name);
std::string_view name_of(RayTracing rays);
std::optional<RayTracing> ray_tracing_named(std::string_view name);
// The fighters' detail's value in the file: "reduced", "standard", "improved"; and back (either case; "full", as
// standard was called before 0.12.0, too; nullopt for none).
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

// A frame rate above 60 needs a display that refreshes at least this often,
// in Hz, exactly: 5/6 of it, 100 Hz for 120 (a 99.98 Hz display gets 60),
// 150 Hz for 180, 200 Hz for 240.
constexpr float least_refresh(uint32_t frame_rate) { return static_cast<float>(frame_rate) * 5 / 6; }
// The rate the game shows on a display of `hz` (0: not known) when
// `frame_rate` is chosen: it, or the most of 180, 120 and 60 that the display
// is fast enough for. The launcher's note goes by it.
uint32_t fitted_rate(uint32_t frame_rate, float hz);

// The window's size in the desktop's units (SDL sizes windows in them; a
// unit is `density` pixels): the size the player sees (Active's
// output_scale: the render size, or with an upscaler the size it makes)
// when that is chosen (not 0) and fits on the desktop with room to spare
// (64 units across, 128 down: panels, the title bar), else the largest
// multiple of 640x360 that fits so (640x360 at least).
std::pair<int, int> window_size(int desktop_width, int desktop_height, float density, float output_scale);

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

// `file`'s new text all at once: written beside it, then renamed over it, so
// that nobody reads half of it. A link is followed: the file it leads to is
// replaced, and keeps its mode (a new one gets the umask's). The folder is
// made when it is missing. False: `error` (UTF-8) says why.
bool replace_file(const std::filesystem::path& file, std::string_view text, std::string* error = nullptr);

// Changes the settings in `file`, and nothing else in them: read again
// first, as the launcher and the game can both be open. Nothing is written
// where `edit` changes nothing, or over a file that is there and cannot be
// read (`error` then says so). -> the settings the file has now.
std::optional<Settings> change_file(const std::filesystem::path& file, const std::function<void(Settings&)>& edit,
                                    std::string* error = nullptr);

// What this run uses, the environment applied.
struct Active {
    bool fullscreen = false;
    float scale = 0;  // the render scale; 0: automatic (scales() says which)
    uint32_t fps = kDefaultFrameRate; // pictures a second, fitted to the display (fitted_rate) unless fps_forced
    std::optional<uint32_t> input_delay = 0; // frames in place of the title's own 2; nullopt: its own
    bool async_shaders = false;              // shaders compile in the background
    bool fill = true;                        // the picture fills a screen that is not 16:9
    // The scale of what the player sees: the TV image the upscaler writes, the
    // window. Upscaler off: always `scale` (the game as before). On: upscale_to's,
    // 0 automatic; `scale` is then never above it when both are chosen.
    float output_scale = 0;
    Upscaler upscaler = Upscaler::kOff;
    ExtraFrames extra_frames = ExtraFrames::kDrawn;
    bool fps_forced = false; // TTT2_FPS: whatever the display
    float sharpness = kDefaultSharpness / 100.0f; // FSR's sharpening, 0 to 1
    bool operator==(const Active&) const = default;
};

// A run's scales on a display `display_height` pixels high (0: not known),
// the automatic ones decided. Upscaler off: both the render scale (`scale`,
// else auto_scale()). On: output = output_scale, else the display's height
// over 720 exactly (1.5 on 1080p, 2 on 1440p, 3 on 4K; 1 to 4; Android: 1.5
// at most, as auto_scale()); render = `scale`, else half the output (FSR's
// Performance), at most the output (at the output FSR only smooths edges).
struct Scales {
    float render = 1;
    float output = 1;
    bool operator==(const Scales&) const = default;
};
Scales scales(const Active& active, uint32_t display_height);

// The most frames TTT2_INPUT_DELAY gives (the most Practice's Input Delay
// setting gives).
inline constexpr uint32_t kMaxInputDelay = 15;

// `settings` with the environment's values (nullptr or empty: not set):
// TTT2_FULLSCREEN=1 fullscreen (another value windowed), TTT2_SCALE a
// render scale (resolution_of_scale), TTT2_FPS a frame rate (60, 120, 180,
// 240), TTT2_INPUT_DELAY frames (0 to kMaxInputDelay), TTT2_ASYNC_SHADERS=1
// or 0, TTT2_PICTURE=fill or 16:9, TTT2_UPSCALER=one of kUpscalers' names,
// TTT2_UPSCALE_TO an upscale target (upscale_target_of),
// TTT2_EXTRA_FRAMES=drawn or fsr. Values that are not used get a line in `log`.
Active resolve(const Settings& settings, const char* fullscreen, const char* scale, const char* fps,
               const char* input_delay, const char* async_shaders, std::vector<std::string>& log,
               const char* picture = nullptr, const char* upscaler = nullptr, const char* upscale_to = nullptr,
               const char* extra_frames = nullptr);

// The same, with the environment's own values.
Active resolved(const Settings& settings, std::vector<std::string>& log);

// What the run uses: the window sets it before the renderer starts (defaults
// until then), the renderer when it takes a change. Any thread.
Active active();
void set_active(const Active& active);

// ---- Changing them while the game runs (title/graphics_menu.cpp). Any
// thread.
//
// What the player has chosen: display.ini's at the start (read at the first
// call), then what the game's Options set. The environment's values, where
// a setting has one, are laid over it where it is used.
Settings chosen();
// chosen() from here on. The renderer takes it between two frames
// (gpu::Backend::apply_settings): of several, the newest.
void request(const Settings& settings);
std::optional<Settings> take_request();

} // namespace cafe::host::display
