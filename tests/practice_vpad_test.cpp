#include "cafe/input.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>

PPC_FUNC(imp_vpad_VPADRead);

namespace {
using namespace cafe;
using namespace cafe::os;
constexpr uint32_t kStatus = 0x10000, kError = 0x10100;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Sample {
    uint32_t hold, trigger, release;
    float lx, ly, rx, ry;
};

Sample read(GamepadState state) {
    set_gamepad_state(state);
    PPCContext ctx{};
    ctx.r[3] = 0;
    ctx.r[4] = kStatus;
    ctx.r[5] = 1;
    ctx.r[6] = kError;
    auto* base = guest_base();
    imp_vpad_VPADRead(ctx, base);
    check(ctx.r[3] == 1 && ppc::ld32(base, kError) == 0, "VPADRead succeeds");
    auto axis = [&](uint32_t offset) { return ppc::load_single(ppc::ld32(base, kStatus + offset)); };
    return {ppc::ld32(base, kStatus), ppc::ld32(base, kStatus + 4), ppc::ld32(base, kStatus + 8),
            static_cast<float>(axis(12)), static_cast<float>(axis(16)),
            static_cast<float>(axis(20)), static_cast<float>(axis(24))};
}
}

int main() {
    try {
        reserve_guest_memory();
        commit_guest_memory(kStatus, 4096);
        arm_select_chord();
        const auto reset = read({vpad::kMinus | vpad::kB});
        check(reset.hold == vpad::kMinus && reset.trigger == vpad::kMinus &&
                  take_select_chord() && !take_select_chord(),
              "position reset retains Select and consumes only its kick button");
        read({vpad::kMinus | vpad::kB});
        check(!take_select_chord(), "a held kick cannot reset twice");
        read({vpad::kMinus});
        read({vpad::kMinus | vpad::kB});
        check(take_select_chord(), "another kick resets without releasing Select");
        uint32_t previous = vpad::kMinus;
        for (const uint32_t button : {vpad::kA, vpad::kX, vpad::kY, vpad::kL, vpad::kR, vpad::kA}) {
            const auto next = read({vpad::kMinus | button});
            check(next.hold == (vpad::kMinus | button) && next.trigger == button &&
                      next.release == (previous & ~vpad::kMinus),
                  "the game sees held Select and one genuine edge per partner");
            previous = next.hold;
        }
        read({});
        const auto together = read({vpad::kMinus | vpad::kA});
        check(together.hold == (vpad::kMinus | vpad::kA) && together.trigger == together.hold,
              "simultaneous Select and Circle are delivered on the same read");
        disarm_select_chord();
        read({});
        const auto outside = read({vpad::kMinus | vpad::kB});
        check(outside.hold == (vpad::kMinus | vpad::kB) && outside.trigger == outside.hold &&
                  !take_select_chord(), "other modes receive unmodified edges");
        std::puts("VPAD repeatable Practice Select chords passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
