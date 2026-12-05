#include "cafe/input.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>

PPC_FUNC(imp_vpad_VPADRead);
PPC_FUNC(imp_padscore_KPADReadEx);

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

Sample read(GamepadState state, bool pro = false) {
    if (pro) set_pro_controller_states({state});
    else set_gamepad_state(state);
    PPCContext ctx{};
    ctx.r[3] = 0;
    ctx.r[4] = kStatus;
    ctx.r[5] = 1;
    ctx.r[6] = kError;
    auto* base = guest_base();
    if (pro) imp_padscore_KPADReadEx(ctx, base);
    else imp_vpad_VPADRead(ctx, base);
    check(ctx.r[3] == 1 && ppc::ld32(base, kError) == 0, "controller read succeeds");
    const uint32_t buttons = kStatus + (pro ? 0x60 : 0);
    auto axis = [&](uint32_t offset) { return ppc::load_single(ppc::ld32(base, buttons + offset)); };
    return {ppc::ld32(base, buttons), ppc::ld32(base, buttons + 4), ppc::ld32(base, buttons + 8),
            static_cast<float>(axis(12)), static_cast<float>(axis(16)),
            static_cast<float>(axis(20)), static_cast<float>(axis(24))};
}
}

int main() {
    try {
        reserve_guest_memory();
        commit_guest_memory(kStatus, 4096);
        // The GamePad exposes a digital hat and a left stick independently.
        struct Direction { uint32_t button, emulation; float x, y; };
        constexpr std::array directions{
            Direction{vpad::kLeft, 0x40000000, -1, 0},
            Direction{vpad::kRight, 0x20000000, 1, 0},
            Direction{vpad::kUp, 0x10000000, 0, 1},
            Direction{vpad::kDown, 0x08000000, 0, -1},
            Direction{vpad::kLeft | vpad::kUp, 0x50000000, -1, 1},
            Direction{vpad::kRight | vpad::kUp, 0x30000000, 1, 1},
            Direction{vpad::kLeft | vpad::kDown, 0x48000000, -1, -1},
            Direction{vpad::kRight | vpad::kDown, 0x28000000, 1, -1},
        };
        constexpr uint32_t attacks = vpad::kA | vpad::kB | vpad::kX | vpad::kY;
        for (const auto& d : directions) {
            read({});
            const uint32_t expected = d.button | attacks;
            const auto dp = read({d.button | attacks});
            check(dp.lx == 0 && dp.ly == 0, "D-pad leaves both stick axes neutral");
            check(dp.hold == expected && dp.trigger == expected && dp.release == 0,
                  "D-pad directions and attacks have only digital button flags");
            const auto held = read({d.button | attacks});
            check(held.hold == expected && held.trigger == 0 && held.release == 0, "holding does not retrigger");
            const auto released = read({});
            check(released.hold == 0 && released.release == expected && released.lx == 0 && released.ly == 0,
                  "releasing clears movement and emits release flags");
            const auto ls = read({attacks, d.x, d.y});
            const uint32_t expected_stick = d.emulation | attacks;
            check(ls.lx == d.x && ls.ly == d.y && ls.hold == expected_stick && ls.trigger == expected_stick,
                  "stick axes and Wii U stick flags do not set D-pad bits");
            const auto ls_released = read({});
            check(ls_released.hold == 0 && ls_released.release == expected_stick,
                  "releasing the stick does not emit D-pad releases");
        }
        const auto opposite = read({vpad::kLeft | vpad::kRight | vpad::kUp | vpad::kDown | attacks});
        check(opposite.hold == attacks && opposite.lx == 0 && opposite.ly == 0,
              "simultaneous opposite digital directions are neutral");
        const auto diagonal = read({vpad::kLeft | vpad::kRight | vpad::kDown});
        check(diagonal.lx == 0 && diagonal.ly == 0 && diagonal.hold == vpad::kDown,
              "horizontal opposites preserve vertical movement");
        const auto analog = read({vpad::kStickL | vpad::kStickR, 0.25f, -0.75f, -0.8f, 0.9f});
        check(analog.lx == 0.25f && analog.ly == -0.75f && analog.rx == -0.8f && analog.ry == 0.9f,
              "analog precision and the right stick are preserved");
        check(analog.hold == (vpad::kStickL | vpad::kStickR | vpad::kStickLDown | vpad::kStickRLeft | vpad::kStickRUp),
              "both sticks have independent direction flags and thumb clicks");
        const auto neutral = read({0, 0.1f, -0.1f, 0.1f, -0.1f});
        check(neutral.hold == 0, "small analog movement does not emit digital direction flags");
        const auto right_only = read({0, 0, 0, 1, -1});
        check((right_only.hold & (vpad::kLeft | vpad::kRight | vpad::kUp | vpad::kDown)) == 0,
              "the right stick does not move the fighter");
        read({});
        const auto mixed = read({vpad::kRight | vpad::kUp, -0.75f, -0.25f});
        check(mixed.lx == -0.75f && mixed.ly == -0.25f &&
                  mixed.hold == (vpad::kRight | vpad::kUp | vpad::kStickLLeft) && mixed.trigger == mixed.hold,
              "simultaneous D-pad diagonal and opposite stick retain separate states");
        const auto mixed_released = read({0, -0.75f, -0.25f});
        check(mixed_released.release == (vpad::kRight | vpad::kUp) &&
                  mixed_released.hold == vpad::kStickLLeft && mixed_released.lx == -0.75f,
              "releasing D-pad does not release the still held stick");

        for (int i = 0; i < 4; ++i) read({}, true); // finish Pro Controller connection settling
        constexpr uint32_t pro_up_right = 0x0001 | 0x8000;
        const auto pro_dpad = read({vpad::kUp | vpad::kRight}, true);
        check(pro_dpad.hold == pro_up_right && pro_dpad.trigger == pro_up_right &&
                  pro_dpad.lx == 0 && pro_dpad.ly == 0, "Pro D-pad diagonal leaves stick neutral");
        const auto pro_both = read({vpad::kUp | vpad::kRight, -0.8f, -0.6f}, true);
        check(pro_both.hold == pro_up_right && pro_both.trigger == 0 &&
                  pro_both.lx == -0.8f && pro_both.ly == -0.6f, "Pro stick and D-pad coexist");
        const auto pro_stick = read({0, -0.8f, -0.6f}, true);
        check(pro_stick.hold == 0 && pro_stick.release == pro_up_right &&
                  pro_stick.lx == -0.8f && pro_stick.ly == -0.6f, "Pro stick does not set D-pad flags");
        read({});
        arm_select_chord(true);
        const auto chord = read({vpad::kMinus | vpad::kB, -1, 0});
        check(!(chord.hold & vpad::kMinus) && (chord.hold & vpad::kStickLLeft),
              "practice Select chord is consumed while leverless movement remains available");
        check(take_select_chord() && !take_select_chord(), "practice chord is delivered exactly once");
        read({});
        const auto start = read({vpad::kPlus, 1, 0});
        check((start.hold & vpad::kPlus) && (start.hold & vpad::kStickLRight),
              "Start remains available alongside leverless movement");
        std::puts("VPAD and KPAD keep D-pad directions and analog axes independent");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
