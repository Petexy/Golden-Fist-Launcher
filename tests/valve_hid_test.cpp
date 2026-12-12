// Valve controllers in the Steam Deck's report format (host/valve_hid.h): a
// state report's fields, as the title's buttons and sticks
// (host/valve_hid_gamepad.h), reports of other formats refused, and which
// devices are left to SDL or Steam.

#include "host/valve_hid.h"
#include "host/valve_hid_gamepad.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <utility>
#include <vector>

namespace {
using namespace cafe::host::valve_hid;
namespace vpad = cafe::os::vpad;

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool near(float a, float b) { return std::fabs(a - b) <= 1e-4f; }

// A state report as InputPlumber's Steam Deck sends it: version 1, type 9,
// length 64, then the state (the motion fields as one was seen at rest).
std::array<uint8_t, 64> report(uint32_t buttons = 0) {
    std::array<uint8_t, 64> r{};
    r[0] = 0x01, r[1] = 0x00, r[2] = 0x09, r[3] = 0x40;
    r[4] = 0xa0, r[5] = 0xc4, r[6] = 0x1a; // the packet's number
    for (int i = 0; i < 4; ++i) r[8 + i] = static_cast<uint8_t>(buttons >> (8 * i));
    r[24] = 0x37, r[25] = 0x05, r[26] = 0x24, r[27] = 0x0d, r[28] = 0xe6, r[29] = 0x43; // accelerometer
    return r;
}

void put16(std::array<uint8_t, 64>& r, size_t at, int value) {
    r[at] = static_cast<uint8_t>(value & 0xff);
    r[at + 1] = static_cast<uint8_t>((value >> 8) & 0xff);
}

cafe::os::GamepadState read(const std::array<uint8_t, 64>& r, bool* ok = nullptr) {
    State raw;
    raw.buttons = 0xdeadbeef;
    const bool read_it = read_state_report(r.data(), r.size(), raw);
    if (ok) *ok = read_it;
    return read_it ? to_gamepad(raw) : cafe::os::GamepadState{0xdeadbeef, 9, 9, 9, 9};
}

void fields() {
    auto r = report(0x12345678);
    put16(r, 44, 1000);
    put16(r, 46, 32767);
    put16(r, 48, -2);
    put16(r, 50, 300);
    put16(r, 52, -32768);
    put16(r, 54, 32767);
    State s;
    check(read_state_report(r.data(), r.size(), s), "fields: read");
    check(s.buttons == 0x12345678 && s.trigger_left == 1000 && s.trigger_right == 32767, "fields: buttons, triggers");
    check(s.left_x == -2 && s.left_y == 300 && s.right_x == -32768 && s.right_y == 32767, "fields: sticks");
}

void at_rest() {
    bool ok = false;
    auto r = report();
    put16(r, 44, 2808); // the left trigger rests a little in (seen on an AYN Thor)
    put16(r, 46, 528);
    put16(r, 54, 1070); // and the right stick a little up
    const auto s = read(r, &ok);
    check(ok, "a state report is read");
    check(s.buttons == 0, "at rest: no buttons");
    check(s.left_x == 0 && s.left_y == 0 && s.right_x == 0 && s.right_y == 0, "at rest: sticks in the dead zone");
}

void buttons_by_position() {
    struct Case {
        uint32_t deck;
        uint32_t vpad;
        const char* what;
    };
    const Case cases[] = {
        {1u << 7, vpad::kB, "A (bottom) is the Wii U's B"},   {1u << 5, vpad::kA, "B (right) is the Wii U's A"},
        {1u << 6, vpad::kY, "X (left) is the Wii U's Y"},     {1u << 4, vpad::kX, "Y (top) is the Wii U's X"},
        {1u << 8, vpad::kUp, "up"},                           {1u << 11, vpad::kDown, "down"},
        {1u << 10, vpad::kLeft, "left"},                      {1u << 9, vpad::kRight, "right"},
        {1u << 3, vpad::kL, "L"},                             {1u << 2, vpad::kR, "R"},
        {1u << 1, vpad::kZL, "L2's click"},                   {1u << 0, vpad::kZR, "R2's click"},
        {1u << 14, vpad::kPlus, "Menu is +"},                 {1u << 12, vpad::kMinus, "View is -"},
        {1u << 13, vpad::kHome, "Steam is HOME"},             {1u << 22, vpad::kStickL, "L3"},
        {1u << 26, vpad::kStickR, "R3"},
    };
    for (const Case& c : cases) check(read(report(c.deck)).buttons == c.vpad, c.what);
    check(read(report(1u << 15 | 1u << 16 | 1u << 17 | 1u << 18 | 1u << 19 | 1u << 20)).buttons == 0,
          "back buttons, pad clicks and touches: none of the title's");
    check(read(report(1u << 7 | 1u << 14)).buttons == (vpad::kB | vpad::kPlus), "two at once");
}

void triggers_and_sticks() {
    auto r = report();
    put16(r, 44, 16000);
    put16(r, 46, 20000);
    check(read(r).buttons == vpad::kZR, "triggers: ZR past half way, ZL not");
    r = report();
    put16(r, 48, 32767);   // left stick right
    put16(r, 50, 32767);   // and up
    put16(r, 52, -32768);  // right stick left
    put16(r, 54, -16384);  // and half down
    const auto s = read(r);
    check(near(s.left_x, 1) && near(s.left_y, 1), "left stick: right and up");
    check(near(s.right_x, -1) && near(s.right_y, -16384 / 32767.0f), "right stick: left (clamped), half down");
    r = report();
    put16(r, 48, 4000); // 0.12: in the dead zone
    put16(r, 50, -5500); // 0.17: out of it
    check(read(r).left_x == 0 && near(read(r).left_y, -5500 / 32767.0f), "dead zone 0.15");
}

void other_reports() {
    bool ok = true;
    auto r = report(1u << 7);
    r[2] = 0x01; // the Steam Controller's state
    const auto s = read(r, &ok);
    check(!ok && s.buttons == 0xdeadbeef, "the first Steam Controller's state: not read");
    r = report(1u << 7);
    r[0] = 0x42; // the Steam Controller 2's state (report id 0x42)
    check(!(read(r, &ok), ok), "the Steam Controller 2's state: not read");
    r = report(1u << 7);
    r[1] = 0x01;
    check(!(read(r, &ok), ok), "another format's version: not read");
    State t;
    check(!read_state_report(report().data(), 55, t), "too short: not read");
}

void lists() {
    check(!listed(nullptr, 0x28de, 0x12f0), "no list");
    check(!listed("", 0x28de, 0x12f0), "empty list");
    check(listed("0x28DE/0x12F0", 0x28de, 0x12f0), "one device");
    check(listed("0x045e/0x028e, 0x28de/0x12f0", 0x28de, 0x12f0), "the second of two, after a space");
    check(listed("0x045e/0x028e,0x28de/0x12f0,", 0x28de, 0x12f0), "no spaces, a comma at the end");
    check(!listed("0x28de/0x1205,0x28de/0x11ff", 0x28de, 0x12f0), "other products of the vendor");
    check(!listed("garbage, 0x28de", 0x28de, 0x12f0), "no product: not listed");
}

void leaving() {
    using Ids = std::vector<std::pair<uint16_t, uint16_t>>;
    check(!leave(0x28de, 0x12f0, {}, nullptr, nullptr), "nothing else: read it");
    check(!leave(0x28de, 0x12f0, Ids{{0x045e, 0x028e}}, nullptr, nullptr), "another pad of SDL's: read it");
    check(leave(0x28de, 0x1205, Ids{{0x28de, 0x1205}}, nullptr, nullptr), "SDL drives one of its kind: leave it");
    check(leave(0x28de, 0x12f0, Ids{{0x28de, 0x11ff}}, nullptr, nullptr), "Steam's virtual gamepad: leave it");
    check(leave(0x28de, 0x12f0, {}, "0x28de/0x12f0", nullptr), "SDL's ignore list names it");
    check(leave(0x28de, 0x12f0, {}, nullptr, "0x045e/0x028e"), "SDL's list of the only ones leaves it out");
    check(!leave(0x28de, 0x12f0, {}, nullptr, "0x28de/0x12f0"), "SDL's list of the only ones names it");
    check(!leave(0x28de, 0x12f0, {}, "", ""), "empty lists");
}

} // namespace

int main() {
    fields();
    at_rest();
    buttons_by_position();
    triggers_and_sticks();
    other_reports();
    lists();
    leaving();
    if (g_failures == 0) std::puts("valve_hid_test: all passed");
    return g_failures == 0 ? 0 : 1;
}
