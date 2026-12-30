#pragma once

// The rows of the port's settings in the main menu's OPTIONS: GRAPHICS' and
// those in DISPLAY SETTINGS (title/menudata.h puts them into the menus'
// file, title/graphics_menu.cpp runs them). What each shows, offers and
// means for display.ini's settings (host/display_settings.h), in the
// language set; no game and no renderer here (tests/graphics_rows_test.cpp).

#include "gpu/graphics_can.h"
#include "host/display_settings.h"
#include "host/get_fsr4.h"
#include "title/menudata.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cafe::title::graphics {

enum class Row : uint8_t {
    kFullscreen, kResolution, kPicture, kSelectModels, // DISPLAY SETTINGS'
    kUpscaler, kUpscaleTo, kSharpness, kFrameRate, kExtraFrames, kRayTracing, kNeuralRendering, kFighterDetail, kDeepSnow,
};

// What this computer has, as far as the rows go by it.
struct Facts {
    float hz = 0;          // the display's (0: not known)
    std::string rays_lack; // what the graphics card or its driver lacks for the light by rays; empty: nothing
    bool rays_now = true;  // it can be turned on while the game runs
    enum class Neural : uint8_t { kCan, kCard, kDriver, kLacks, kNoFiles } neural = Neural::kCan;
    std::string neural_need;   // kDriver: the version it takes; kLacks: what is missing
    bool neural_runs = false;  // on since the start: it goes off and on at once
    bool neural_later = true;  // (else:) the next start will have it as chosen; false: the last one with it did not end well
    gpu::Fsr4 fsr4 = gpu::Fsr4::kCan;
    // Its files missing: how they come. By the launcher, from here (kNone: not, or not yet) ...
    host::get_fsr4::State getting;
    enum class Gets : uint8_t { kLauncher, kLauncherUpdate, kHere } gets_fsr4 = Gets::kLauncher; // kHere: choosing FSR 4 starts it
    bool generated_lacks = false; // generated extra frames cannot run here
    bool improved_now = false;    // added fighters are drawn from their improved models since the start, or not at all
    std::vector<std::pair<Row, std::string>> variables; // the environment's that count in place of a row's setting
    // ... and what they set, where other rows go by it.
    std::optional<host::display::Upscaler> upscaler;
    std::optional<uint32_t> frame_rate;
};

// Which rows this program has, in their order.
std::vector<Row> rows(menudata::SettingsScreen screen);
// Their values' numbers go by these lists: they are made once, when the menus' file is (`start`: the settings then,
// whose values not usually offered are in the lists too).
struct Choices {
    explicit Choices(const host::display::Settings& start);
    std::vector<host::display::Upscaler> upscalers;
    std::vector<uint32_t> sharpness;
};

// A row's values as shown ("#<group>,<number>": the title's own text), the number of `settings`' one, and `settings`
// with another.
std::vector<std::string> values(Row row, const Choices& choices);
size_t value_of(Row row, const Choices& choices, const host::display::Settings& settings);
void choose(Row row, const Choices& choices, size_t value, host::display::Settings& settings);
// Whether `value` can be chosen beside the others (the size an upscaler makes is never below the game's own).
bool offered(Row row, const Choices& choices, size_t value, const host::display::Settings& settings);

// The line under a row's name, and whether the row is locked, which the line then explains.
struct State {
    bool locked = false;
    std::string line;
    bool operator==(const State&) const = default;
};
State state(Row row, const host::display::Settings& settings, const Facts& facts);
// The line for a row whose change could not be saved.
std::string not_saved();

// Everything the menus' file needs.
menudata::SettingsMenu menu(const Choices& choices);

} // namespace cafe::title::graphics
