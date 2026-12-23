#pragma once

// The test panel of neural rendering (gpu/vulkan/nr.h): a plain list of its
// settings over the shown picture, changed while the game runs. F10 opens
// and closes it, Up and Down pick a row, Left and Right change it; while it
// is open those four go to it alone (host/window.cpp). Drawn in the overlay
// (gpu/overlay.h), after the network and the upscaler.
//
// The window's thread changes the values, the renderer takes a copy of them
// all once a frame (values()). It works only once the renderer has given it
// what the run started with (start()): without the network there is none.
// Closed, it prints what is set, in the words of a test script's switches,
// and writes that into TTT2_NR_PANEL_FILE.

#include <array>
#include <cstdint>
#include <string>

namespace cafe::gpu::nr_panel {

enum Row {
    kOn, kSplit, kHeads, kStage, kStageStrength, kStageEvery, kBody, kLook, kIntensity, kTone, kStructure, kSharpness,
    kReset, // (not a value: puts all others back)
    kRows
};
using Values = std::array<float, kReset>;

// The look (nr.h).
constexpr Values kDefaults{1, 0, 1, 1, 1, 2, 1, 0, 1, 1, 1, 0.5f};

enum class Key { kUp, kDown, kLeft, kRight };

// ---- the values (no state: tests/nr_panel_test.cpp)
// `values` with `row` moved a step left or right.
void change(Values& values, Row row, bool right);
bool slider(Row row);
// The settings as a test script takes them: "HEADS=0 BODY=0.7 "; "" at the defaults.
std::string settings_of(const Values& values);

// ---- the renderer's side
void start(const Values& now, bool sharpens); // `sharpens`: an upscaler runs, its row counts
Values values();
// A frame of the title's: its time and the GPU's (seconds), for the panel's first line.
void frame(double seconds, double gpu_seconds);

// ---- the window's side
bool ready();
bool open();
void toggle();
void press(Key key);
void release(Key key);
void release_all();
void tick(); // often: a held key goes on, the figures change
void close(); // (as toggle, if it is open: the window closes)

} // namespace cafe::gpu::nr_panel
