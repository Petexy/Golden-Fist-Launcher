#pragma once

// The voices of the taunts on the character select screen (title/select_voice.cpp).

#include "cafe/ppc_ops.h"

#include <cstdint>

namespace cafe::title::select_voice {

// Each frame of the select screen with models, before anything else of them: the records of who is picked, by slot (`none`: nobody).
void frame(PPCContext& ctx, const uint32_t (&records)[4], uint32_t none);

// The fighter of a slot begins to show himself with this taunt, now at the frame `at` of it (below 1: not to be seen yet).
void taunt(uint32_t slot, uint32_t move, int at);

} // namespace cafe::title::select_voice
