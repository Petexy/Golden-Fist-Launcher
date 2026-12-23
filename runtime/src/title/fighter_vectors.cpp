// The fighters' motion for the upscaler (gpu/vulkan/upscale_motion.cpp),
// also where the game does not reach 60 frames/s.
//
// Each frame the title measures how much of a 60 Hz frame its main thread
// and the GPU worked (sub_03506D74): from 95 % of it for either it leaves
// its motion blur out, below 80 % for both it draws it again. The answer is
// the word at the start of the blur's state, asked only by the frame's
// set-up of its picture effects (sub_03507258, for sub_08791A6C), so only
// what is drawn depends on it. The blur's first pass is the velocity pass,
// which says where each point of a fighter was in the last frame: without
// it the upscaler takes the fighters as standing still, and their hands and
// faces smear, on just the slow computers an upscaler is for.
//
// While the renderer's upscaler runs, the answer stays yes, unless the title
// says no for another reason: the blur turned off (the word at +8), or a
// frame in which it holds its count at +92 at zero. Without an upscaler
// nothing changes. What else the title saves when it is slow (it
// draws the scene in fewer pixels) it still does.

#include "cafe/ppc_ops.h"
#include "gpu/gpu.h"
#include "title/fighter_heads.h"

#include <cstdint>

namespace {
constexpr uint32_t kTurnedOff = 8, kFrames = 92;
}

PPC_FUNC(sub_03507258_orig);
PPC_FUNC(sub_03507258) {
    const uint32_t blur = ctx.r[3];
    if (cafe::gpu::fighter_heads_wanted()) cafe::title::send_fighter_heads(base);
    sub_03507258_orig(ctx, base);
    if (ctx.r[3] != 0 || !cafe::gpu::upscaling()) return;
    if (cafe::ppc::ld32(base, blur + kFrames) != 0 && cafe::ppc::ld32(base, blur + kTurnedOff) == 0) ctx.r[3] = 1;
}
