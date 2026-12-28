#pragma once

// What the graphics card can of the settings that the game's own Options
// offer (title/graphics_menu.cpp), and what of them runs, as far as the
// renderer alone knows it. Any thread; known once the renderer runs.

#include "gpu/dlss5.h"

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

// FSR 4 is chosen and FSR 3 runs in its place: the card has no FSR 4, or its files are not there.
bool fsr3_for_fsr4();

} // namespace cafe::gpu
