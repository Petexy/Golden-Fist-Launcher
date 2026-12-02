#include "title/practice_input.h"

#include <cstdio>
#include <stdexcept>

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

int main() {
    try {
        using namespace cafe::os::vpad;
        using cafe::title::practice::FighterPad;
        constexpr uint32_t p1 = 0x10884B50, p2 = 0x108874B0;
        for (const auto attack : {kA, kB, kX, kY, kL, kR, kA}) {
            const FighterPad sample{p1, kMinus | attack};
            const auto input = sample.combat(p1, kRight | attack, attack); // native input already stripped Select
            check(input.hold == kRight && input.pressed == 0, "Select actions must never reach the fighter");
            const auto opponent = sample.combat(p2, 0, 0);
            check(opponent.hold == 0 && opponent.pressed == 0, "no Player 1 edge may be replayed to Player 2");
        }
        const FighterPad ordinary{p1, kRight | kR};
        const auto tag = ordinary.combat(p1, kRight | kR, kR);
        check(tag.hold == (kRight | kR) && tag.pressed == kR, "ordinary Tag has no extra delay");
        const auto recorded = FighterPad{p1, kMinus}.combat(p2, kR, kR);
        check(recorded.hold == kR && recorded.pressed == kR, "other fighter keeps its own input");
        std::puts("Practice Select filtering is restricted to the sampled fighter and never replays input");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
