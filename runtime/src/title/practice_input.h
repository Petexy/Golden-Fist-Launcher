#pragma once

#include "cafe/input.h"

namespace cafe::title::practice {

struct CombatInput {
    uint32_t hold;
    uint32_t pressed;
};

// This sample belongs to one invocation of the game's fighter-input
// routine. It cannot buffer a press for a later fighter or pad.
struct FighterPad {
    uint32_t fighter = 0;
    uint32_t held = 0;

    CombatInput combat(uint32_t player, uint32_t hold, uint32_t pressed) const {
        using namespace os::vpad;
        constexpr uint32_t actions = kA | kB | kX | kY | kL | kR | kZL | kZR;
        const uint32_t blocked = fighter && player == fighter && (held & kMinus) ? actions : 0;
        return {hold & ~blocked, pressed & ~blocked};
    }
};

CombatInput combat_input(uint32_t fighter, uint32_t hold, uint32_t pressed);

} // namespace cafe::title::practice
