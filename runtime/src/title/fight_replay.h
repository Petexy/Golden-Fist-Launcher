#pragma once

// Tests of a setting that must not change a fight (title/fight_replay.cpp):
// the fighters' frames counted for frame-locked presses (TTT2_FIGHT_INPUT,
// os/input.cpp), and the fighters' state written each frame
// (TTT2_FIGHT_LOG), to compare two runs with the same presses.

#include <cstdint>

namespace cafe::title::fight_replay {

// After the fighters' frame (sub_03ADB118) the battle state ran, with the
// fighters in play.
void fighters_frame(uint8_t* base, const uint32_t fighters[2]);

} // namespace cafe::title::fight_replay
