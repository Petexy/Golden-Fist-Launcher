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

// What the title draws from here on is not to be seen, only got ready for
// (title/unseen.cpp). As 1: in the intros' light, 2: in the coming fight's;
// 0: it is seen again (gpu::unseen_through() says `token` once that is read).
void send_unseen(uint32_t as, uint32_t token);

// Asked at each swap: whether the next picture is the select screen's, with its fighters as models. What it says goes to the
// renderer with the frame's commands (gpu::select_screen()). (Set by title/select_light.cpp; null: never.)
using SelectHook = bool (*)();
void set_select_hook(SelectHook hook);

// A cube map of the port's own in a pixel shader's texture slot, until something else is put there: six faces of kCubeSize x
// kCubeSize, RGBA8, one after another, row by row, at a guest address on a 4 KiB border. By the thread that draws.
constexpr uint32_t kCubeSize = 64; // (as wide as a picture in plain rows has to be)
void set_pixel_cube(uint32_t slot, uint32_t image);

} // namespace cafe::gx2
