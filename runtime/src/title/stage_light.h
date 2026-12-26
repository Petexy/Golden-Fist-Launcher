#pragma once

// Which stage the next fight has, said to the renderer as soon as the title
// has decided it (stage_light.cpp).

#include "cafe/ppc_ops.h"

namespace cafe::title {
// The stage screen (sub_033E51A8, run every frame) just returned: 1 in r3 when a stage was confirmed.
void stage_screen_done(PPCContext& ctx, uint8_t* base);
} // namespace cafe::title
