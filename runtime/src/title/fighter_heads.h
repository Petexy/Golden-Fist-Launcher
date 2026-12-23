#pragma once

#include <cstdint>

namespace cafe::title {
// The four fighters' heads into the frame's commands (gpu/gpu.h: FighterHeads).
void send_fighter_heads(uint8_t* base);
} // namespace cafe::title
