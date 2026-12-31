#pragma once

// The picked fighters as models on the select screen (title/select_models.cpp).

#include "cafe/ppc_ops.h"

#include <cstdint>

namespace cafe::title::select_models {

// Whether the select screen draws its 3D scene now: read by the renderer's
// side as well (the backdrop, the light).
bool scene_on();

// Not 0: this picture is one of a fighter as he will stand there, for his
// shaders' sake; it is not shown (gpu::kUnseenSelect, title/unseen.cpp).
uint32_t trying();
void tried(uint32_t number); // it was drawn as such a one (else the next asks again)

// After the title placed the four big arts for this picture (roster.cpp):
// those of the fighters who stand there as models are taken away.
void arts_placed(PPCContext& ctx);

// The title asks for a slot's files (sub_044BE1EC: loader r3, slot r4, record
// r5, r6 whether for a fight). Mokujin and Combot have no moves of their own:
// a fight gets them another fighter's when it asks. For the select screen
// they are asked for here, once for each time they are picked. True: that is
// done, nothing left to ask (r3: 0).
bool lends_moves(PPCContext& ctx);

} // namespace cafe::title::select_models
