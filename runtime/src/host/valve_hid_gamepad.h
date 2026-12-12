#pragma once

// A Valve HID pad's state (host/valve_hid.h) as the title's, as
// host/window.cpp takes SDL's gamepads: buttons by position (the Wii U's A
// on the right, B at the bottom; the triggers are ZL and ZR past half way,
// or at their click), sticks with 0.15 of dead zone.

#include "cafe/input.h"
#include "host/valve_hid.h"

#include <algorithm>
#include <cmath>

namespace cafe::host::valve_hid {

inline os::GamepadState to_gamepad(const State& s) {
    struct Map {
        uint32_t deck, vpad;
    };
    constexpr Map kMap[] = {
        {button::kB, os::vpad::kA},         {button::kA, os::vpad::kB},         {button::kY, os::vpad::kX},
        {button::kX, os::vpad::kY},         {button::kUp, os::vpad::kUp},       {button::kDown, os::vpad::kDown},
        {button::kLeft, os::vpad::kLeft},   {button::kRight, os::vpad::kRight}, {button::kL, os::vpad::kL},
        {button::kR, os::vpad::kR},         {button::kL2, os::vpad::kZL},       {button::kR2, os::vpad::kZR},
        {button::kMenu, os::vpad::kPlus},   {button::kView, os::vpad::kMinus},  {button::kSteam, os::vpad::kHome},
        {button::kL3, os::vpad::kStickL},   {button::kR3, os::vpad::kStickR},
    };
    const auto stick = [](int16_t raw) {
        const float v = raw / 32767.0f;
        return std::fabs(v) < 0.15f ? 0.0f : std::clamp(v, -1.0f, 1.0f);
    };
    os::GamepadState g{};
    for (const Map& m : kMap) {
        if (s.buttons & m.deck) g.buttons |= m.vpad;
    }
    if (s.trigger_left > 32767 / 2) g.buttons |= os::vpad::kZL;
    if (s.trigger_right > 32767 / 2) g.buttons |= os::vpad::kZR;
    g.left_x = stick(s.left_x);
    g.left_y = stick(s.left_y);
    g.right_x = stick(s.right_x);
    g.right_y = stick(s.right_y);
    return g;
}

} // namespace cafe::host::valve_hid
