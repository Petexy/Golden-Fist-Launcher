#pragma once

// The game's display settings as the launcher's Settings change them:
// $XDG_CONFIG_HOME/ttt2/display.ini (Places::display()), read and written
// by the game's own code for it (runtime/src/host/display_settings.h), so
// that what the launcher writes is what the game reads when it starts.

#include "paths.h"

#include "host/display_settings.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace launcher {

namespace display = cafe::host::display;

// The file's text for `settings` (display::format), all of it at once (as
// replace_file writes it).
bool save_display(const fs::path& file, const display::Settings& settings, std::string* error = nullptr);

// As the Settings page names it: "Automatic", "854 × 480", "1280 × 720", ...
std::string resolution_label(display::Resolution resolution);
// What Automatic draws at on a display that many pixels high: "2560 × 1440".
std::string automatic_size(uint32_t display_height);

// A monitor of the desktop: its height in pixels and its refresh rate in
// millihertz, each 0 when it is not known.
struct Monitor {
    uint32_t height = 0;
    int refresh = 0;
};

// The game goes by its primary display (Automatic covers that one; it
// shows the frame rate chosen as far as that display or its window's is fast
// enough: display::fitted_rate), which Wayland does not name. So the notes
// say only what is sure: with one monitor, that one's figures; with more, no
// size, and what the fastest of them allows at most.
//
// Under Resolution: "Automatic: enough to cover the display (2560 × 1440 on
// this one).", or "... the main display." when there are more.
std::string automatic_note(const std::vector<Monitor>& monitors);
// Under Frame rate, with `frame_rate` chosen: "This display refreshes at 144
// Hz: the game stays at 120 fps there." ("These displays refresh at ...: the
// game stays at 60 fps." with more); where the game makes more pictures than
// the display shows (180 fps at 165 Hz), that; empty when the display shows
// them all, or its rate is not known. With 60 chosen: whether more would be
// shown (what the note says with 120).
std::string refresh_note(const std::vector<Monitor>& monitors, uint32_t frame_rate);
// A refresh rate as the note says it, in Hz: "60", or with up to two
// decimals where the whole number would read as fast enough for a frame rate
// although the rate is not ("99.98", display::least_refresh).
std::string hertz_text(int millihertz);

// As Settings names it: "60 fps", "120 fps", ...
std::string frame_rate_label(uint32_t frame_rate);
// How the frames between are made (display.ini's extra_frames): "Drawn", "Generated" (by FSR 3).
std::string extra_frames_label(display::ExtraFrames frames);

// ---- Upscaling: display.ini's upscaler and upscale_to.

// As Settings names it: "Off", "Snapdragon GSR 1", "FSR 3", "FSR 4" ("Bilinear", which only the file can choose).
std::string upscaler_label(display::Upscaler upscaler);
// Upscaling's choices: Off, and those this launcher offers (model::Caps
// says which; PCs: no GSR 1, which only the file can choose there) or the
// one the file has already (what is shown is what the game reads; the game
// uses FSR 3 where FSR 4 cannot run).
struct UpscalersOffered {
    bool gsr1 = false, fsr3 = true, fsr4 = false;
};
std::vector<display::Upscaler> upscaler_choices(UpscalersOffered offered, display::Upscaler current);
// Upscale to's choices with `resolution` drawn: Automatic, then every
// target at least as large (FSR never makes a smaller picture than it is
// given); a smaller `current` (a file written by hand) stays among them in
// its place, so that what is shown is what the file has.
std::vector<display::Resolution> upscale_target_choices(display::Resolution resolution, display::Resolution current);
// The target once Resolution is `resolution`: `target`, or where that is
// smaller than `resolution` the smallest target at least as large (an
// Automatic one or an Automatic resolution never moves).
display::Resolution target_for(display::Resolution resolution, display::Resolution target);
// Under Resolution while an upscaler is on, in place of automatic_note:
// "With upscaling, Automatic draws at half of Upscale to's size (1280 × 720
// here)." (no size where the target is Automatic and the display not known).
std::string upscaled_automatic_note(const display::Settings& settings, const std::vector<Monitor>& monitors);
// Under Upscale to: "Automatic on this display: 2560 × 1440." ("Automatic
// goes by the main display." with more; empty when none is known).
std::string upscale_target_note(const std::vector<Monitor>& monitors);

// Sharpening's steps in percent: 0, 25, 50, 75, 100, and `current` in its
// place among them where the file has another (written by hand).
std::vector<uint32_t> sharpness_choices(uint32_t current);
// As Settings names it: "Off", "25 %", ...
std::string sharpness_label(uint32_t percent);

// How much a phone's GPU can draw, from the device its GPU check names
// ("Device: Adreno (TM) 618", Turnip's "Turnip Adreno (TM) 618"): Android
// chooses its first graphics settings by it (Low, Medium, High). Measured on
// an Adreno 618, a fight at 1280 x 720 takes its GPU 22 ms a frame; the
// Adreno numbers (5xx, 6xx, 7xx, 8xx: generation, then rank) place the
// others by it. Unknown GPUs are Medium.
enum class GpuTier : uint8_t { kLow, kMedium, kHigh };
GpuTier gpu_tier(std::string_view gpu_check_report);
// Android's Graphics: Low = 960 x 540 and Medium = 1280 x 720, both at 60
// fps; High = Automatic (the screen's size, 1920 x 1080 at most) with 120
// fps; each with added fighters reduced (title/fighter_detail.h: Kazumi and
// Master Raven skin 3.5 times the vertices of Asuka and Law, Clive and Miary
// Zo 5 times; a user's Galaxy S24 at High lost much of its frame rate with
// them); Arctic Dream's deep snow at High only. The other settings stay: Ray
// tracing is never part of one, not even of High. (On an Adreno 618 a fight ran at 50 fps at
// 960 x 540, 52 at 640 x 360, 42 at 1280 x 720: below 1280 x 720 the
// title's own thread is the limit, so Low keeps the sharper of the two;
// 640 x 360 stays in Resolution's list.)
display::Settings with_graphics(display::Settings settings, GpuTier tier);
// The one `settings` are, if any (whatever their fighters' detail and deep snow,
// and Ray tracing).
std::optional<GpuTier> graphics_of(const display::Settings& settings);

// Why display::load could not read `file` (its Loaded::error), said without
// the file's path, which the page names: "Permission denied", "it is not a
// file".
std::string unreadable_reason(const std::string& error, const fs::path& file);

} // namespace launcher
