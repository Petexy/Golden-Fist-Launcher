#pragma once

// What the graphics card can of the settings that the game's own Options
// offer (title/graphics_menu.cpp), and what of them runs, as far as the
// renderer alone knows it. Any thread; known once the renderer runs.

#include "gpu/dlss5.h"

#include <cstdint>
#include <string>

namespace cafe::gpu {

// The light by rays (gpu/vulkan/ray_light.cpp).
struct RaysCan {
    // It can be turned on while the game runs: the device was made for it.
    // False with nothing lacking: only from the game's next start.
    bool now = false;
    std::string lacks; // what the card or its driver lacks for it, by its name in Vulkan; empty: nothing
    bool forced = false; // TTT2_RT_LIGHT is set: whatever is chosen, that counts
    std::string gpu;     // the card's name
};
RaysCan rays_can();

// Neural rendering (gpu/dlss5.h; gpu/vulkan/live_settings.cpp).
struct NeuralCan {
    bool runs = false;    // the device was made with it: it goes off and on at once. Else a change counts from the next start.
    dlss5::Verdict card;  // whether the card and its driver can
    bool files = false;   // the folder is there and complete
    bool stopped = false; // the last start with it did not end well: it stays off until it is chosen again
};
NeuralCan neural_can();
// It is chosen again: the next start tries it.
void neural_again();

// FSR 4 runs on AMD's cards alone, from AMD's own files. Where it cannot, FSR 3 runs in its place.
enum class Fsr4 : uint8_t {
    kCan,     // (or not known yet)
    kCard,    // another make of card, or one that AMD has no FSR 4 for
    kDriver,  // the card or its driver lacks something, or it did not start
    kMissing, // its files are not there: the launcher gets them
    kBroken,  // they are there and do not load
};
// While it is chosen: what came of it. Else what would, as far as that is known before.
Fsr4 fsr4_can();
// The battle's frame runs now: no halt of the picture that the player has not asked for. The title says it each time.
void battle_frame_runs();

// The driver lacks what generated extra frames need: drawn ones are shown in their place.
bool generated_lacks();

} // namespace cafe::gpu
