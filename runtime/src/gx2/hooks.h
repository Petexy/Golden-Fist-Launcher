#pragma once

// Hooks the layers above GX2 may set at start-up. Unset (null), GX2 behaves
// as the console's.

#include <cstdint>

namespace cafe::gx2 {

// GX2SetAlphaTestReg's reference (its float's bits) -> the one the draw
// takes. Null: the reference as given.
using AlphaRefHook = uint32_t (*)(uint32_t ref);
void set_alpha_ref_hook(AlphaRefHook hook);

// The fighters' heads with the frame's commands (gpu/gpu.h: FighterHeads):
// five floats each, 20 in all. A guest thread that draws.
void send_heads(const float (&heads)[20]);
// Asked at a swap for the next frame's heads, when none came with this one's
// commands: the title does not set up its picture effects in every scene (an
// intro). (Set by title/fighter_heads.cpp; null: none.)
using HeadsHook = void (*)(uint8_t* base);
void set_heads_hook(HeadsHook hook);

} // namespace cafe::gx2
