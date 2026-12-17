#pragma once

// Valve controllers in the Steam Deck's report format that SDL does not
// open. A handheld's built-in controller, as InputPlumber presents it when
// the distribution's controller type is "Steam Deck", is one: Valve's vendor
// id with a product id of InputPlumber's own (0x12F0), where SDL knows only
// the Deck's (0x1205) and so sees no controller at all; Steam reads it, but
// a program started outside Steam gets nothing. Read here from the HID
// devices (/dev/hidraw*) on Linux; elsewhere there are none. Used by the
// game (host/window.cpp, as host/valve_hid_gamepad.h maps them) and by the
// launcher (launcher/ui/src/window.cpp, as SDL virtual gamepads); no SDL here.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace cafe::host::valve_hid {

constexpr uint16_t kValve = 0x28DE;
constexpr uint16_t kSteamVirtualGamepad = 0x11FF; // Steam Input's gamepad, for a program Steam runs

// The buttons of a state report (its first word of them; the second holds
// the back buttons and touches, left out).
namespace button {
constexpr uint32_t kR2 = 1u << 0, kL2 = 1u << 1, kR = 1u << 2, kL = 1u << 3;
constexpr uint32_t kY = 1u << 4, kB = 1u << 5, kX = 1u << 6, kA = 1u << 7; // A at the bottom, B on the right
constexpr uint32_t kUp = 1u << 8, kRight = 1u << 9, kLeft = 1u << 10, kDown = 1u << 11;
constexpr uint32_t kView = 1u << 12, kSteam = 1u << 13, kMenu = 1u << 14;
constexpr uint32_t kL3 = 1u << 22, kR3 = 1u << 26;
} // namespace button

struct State {
    uint32_t buttons = 0;                      // button::
    uint16_t trigger_left = 0, trigger_right = 0; // 0 to 32767
    int16_t left_x = 0, left_y = 0;            // -32768 to 32767, up positive
    int16_t right_x = 0, right_y = 0;
};

// One of the Deck's state reports. False when the bytes are not one: a
// header of the format's version 1 and type 9 (the controller's state), then
// the state's fields.
bool read_state_report(const uint8_t* data, size_t size, State& state);

// Whether a list as SDL's SDL_GAMECONTROLLER_IGNORE_DEVICES takes it
// ("0x28DE/0x12F0, 0x045E/0x028E") names the device. nullptr: no list.
bool listed(const char* list, uint16_t vendor, uint16_t product);

// Whether to leave a Valve HID device to SDL or to Steam: SDL drives one of
// its kind (`sdl`: the vendor and product ids of SDL's joysticks, its virtual
// ones left out), Steam stands in with its virtual gamepad (in a program
// Steam runs: the same controller twice otherwise), or SDL's lists, which
// Steam sets, leave it out (`ignore`, `only`: SDL_GAMECONTROLLER_IGNORE_DEVICES
// and its _EXCEPT; nullptr when not set).
bool leave(uint16_t vendor, uint16_t product, const std::vector<std::pair<uint16_t, uint16_t>>& sdl,
           const char* ignore, const char* only);

struct Pad {
    uint32_t number;  // the same while the device stays
    State state;      // as its latest state report
    bool added;       // its first state report came in this poll
    bool pressed;     // a button went down, or a stick or trigger past half way, since the last poll
};

// The pads and their states, read since the last poll. Valve HID devices are
// looked for every 2 seconds; one that sends no state report in its first 2
// seconds is closed and left alone while it stays (other Valve controllers:
// the Steam Controllers, a dongle's other parts). leave(vendor, product):
// leave such a device alone (asked when looking, for the devices open too).
std::vector<Pad> poll(const std::function<bool(uint16_t vendor, uint16_t product)>& leave);

// Closes the devices (the launcher, while its gamepads are off); poll opens
// them again.
void close_all();

} // namespace cafe::host::valve_hid
