#pragma once
// The coming fight's models drawn once unseen, while the load screen stands (unseen.cpp).
#include "cafe/ppc_context.h"

#include <cstdint>

namespace cafe::title::unseen {

bool holds(double now_ms); // the load screen would end: is it to stay for this?
void next_match();  // another match is set up
void scene(PPCContext& ctx, uint8_t* base, uint32_t scene); // before the title draws its scene

} // namespace cafe::title::unseen
