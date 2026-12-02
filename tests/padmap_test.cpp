#include "host/padmap.h"
#include "host/keymap.h"
#include <SDL3/SDL_gamepad.h>

#include <cstdio>
#include <stdexcept>

int main() {
    using namespace cafe::host::padmap;
    const Config defaults = parse("");
    if (kInputs.size() != 25 || defaults.defaults.buttons[7] != "button:b" ||
        defaults.defaults.buttons[19] != "button:leftstick" || defaults.profiles.size() != 0)
        throw std::runtime_error("SDL default layout changed");
    const std::array<std::string, 4> xbox_faces{"button:y", "button:a", "button:x", "button:b"};
    const std::array<uint32_t, 4> vpad_faces{cafe::os::vpad::kX, cafe::os::vpad::kB,
                                              cafe::os::vpad::kY, cafe::os::vpad::kA};
    for (size_t i = 0; i < xbox_faces.size(); ++i) {
        if (defaults.defaults.buttons[4 + i] != xbox_faces[i] ||
            cafe::host::keymap::kInputs[4 + i].button != vpad_faces[i])
            throw std::runtime_error("Xbox face position is not mapped once to the virtual GamePad");
    }
    if (!is_same_axis_source(defaults.defaults.buttons[12], defaults.defaults.axes[1]) ||
        is_same_axis_source("button:leftstick", defaults.defaults.axes[1]))
        throw std::runtime_error("stick directions are not matched against their analog axis");
    for (const auto& source : defaults.defaults.buttons) {
        const auto separator = source.find(':');
        const auto kind = source.substr(0, separator), value = source.substr(separator + 1);
        if (kind == "button" && SDL_GetGamepadButtonFromString(value.c_str()) == SDL_GAMEPAD_BUTTON_INVALID)
            throw std::runtime_error("default SDL button name is invalid: " + value);
        if ((kind == "axis" || kind == "trigger") &&
            SDL_GetGamepadAxisFromString(std::string(value.substr(0, value.size() - (kind == "axis" ? 1 : 0))).c_str())
                == SDL_GAMEPAD_AXIS_INVALID)
            throw std::runtime_error("default SDL axis name is invalid: " + value);
    }
    const Config custom = parse("[default]\nl = button:west\nleft_deadzone = 0.25\ntrigger_threshold = 0.7\n"
                                "[guid:03000000abcd]\nr = trigger:lefttrigger\nright_x = righty\n");
    if (custom.defaults.buttons[8] != "button:west" || custom.defaults.trigger_threshold != .7f ||
        custom.profiles.at("03000000abcd").buttons[9] != "trigger:lefttrigger" ||
        custom.profiles.at("03000000abcd").buttons[8] != "button:west" ||
        custom.profiles.at("03000000abcd").axes[2] != "righty")
        throw std::runtime_error("gamepad profile did not parse");
    if (serialize(custom).find("left_deadzone") != std::string::npos ||
        serialize(custom).find("right_deadzone") != std::string::npos)
        throw std::runtime_error("deprecated deadzone controls are still written");
    const Config roundtrip = parse(serialize(custom));
    if (roundtrip.defaults.buttons != custom.defaults.buttons || roundtrip.profiles.at("03000000abcd").buttons !=
            custom.profiles.at("03000000abcd").buttons || roundtrip.profiles.at("03000000abcd").axes !=
            custom.profiles.at("03000000abcd").axes)
        throw std::runtime_error("gamepad profile did not roundtrip");
    const Config legacy = parse("a = south\nl = left_shoulder\nzl = left_trigger\n"
                                "left_stick_left = left_stick_click\nright_stick_left = right_stick_click\n"
                                "right_x = rightx\n");
    if (legacy.defaults.buttons[7] != "button:a" || legacy.defaults.buttons[8] != "button:leftshoulder" ||
        legacy.defaults.buttons[10] != "trigger:lefttrigger" || legacy.defaults.buttons[14] != "button:leftstick" ||
        legacy.defaults.buttons[23] != "button:rightstick" || legacy.defaults.axes[2] != "rightx")
        throw std::runtime_error("legacy gamepad.ini layout was not preserved");
    const Config cleared = parse("[guid:03000000abcd]\nface_right = unbound\nleft_x = unbound\n");
    const Config cleared_roundtrip = parse(serialize(cleared));
    if (cleared_roundtrip.profiles.at("03000000abcd").buttons[7] != "unbound" ||
        cleared_roundtrip.profiles.at("03000000abcd").axes[0] != "unbound")
        throw std::runtime_error("cleared mappings did not survive file roundtrip");
    const Config malformed = parse("l = not-a-source\nleft_deadzone = 2\nunknown = button:south\n");
    if (malformed.defaults.buttons[8] != "button:leftshoulder" || malformed.warnings.size() != 2)
        throw std::runtime_error("invalid gamepad settings were not ignored safely");
    using namespace cafe::os::vpad;
    const Config hitbox = parse(
        "[guid:03000000abcd]\n"
        "stick_up=button:leftstick\nstick_down=button:leftstick\n"
        "stick_left=button:leftstick\nstick_right=button:leftstick\n"
        "right_stick_up=button:rightstick\nright_stick_down=button:rightstick\n"
        "right_stick_left=button:rightstick\nright_stick_right=button:rightstick\n");
    const auto sample_button = [](const Profile& p, std::string_view button) {
        return sample(p, [&](std::string_view source) { return source == button ? 1.0f : 0.0f; },
                      [](std::string_view) { return 0.0f; });
    };
    const auto& hitbox_profile = hitbox.profiles.at("03000000abcd");
    for (const auto& [button, click] : {std::pair{"button:leftstick", kStickL}, {"button:rightstick", kStickR}}) {
        const auto input = sample_button(hitbox_profile, button);
        if (input.buttons != click || input.left_x || input.left_y || input.right_x || input.right_y)
            throw std::runtime_error("opposing directions should cancel without emitting a shoulder button");
        if (sample_button(defaults.defaults, button).buttons != click)
            throw std::runtime_error("an ordinary stick click should send only its click bit");
    }
    const Config digital_sticks = parse("stick_right=button:leftstick\nright_stick_left=button:rightstick\n"
                                        "stick_left_click=unbound\nstick_right_click=unbound\n");
    const auto left = sample_button(digital_sticks.defaults, "button:leftstick");
    const auto right = sample_button(digital_sticks.defaults, "button:rightstick");
    if (left.buttons || left.left_x != 1 || left.left_y || left.right_x || left.right_y ||
        right.buttons || right.left_x || right.left_y || right.right_x != -1 || right.right_y)
        throw std::runtime_error("a digital stick binding should only send the configured axis");
    const auto dpad = sample_button(hitbox_profile, "button:dpright");
    if (dpad.buttons != kRight || dpad.left_x || dpad.left_y || dpad.right_x || dpad.right_y)
        throw std::runtime_error("D-pad changes must not emit a shoulder button or affect stick axes");
    const auto diagonal = sample_button(parse("stick_up=button:y\nstick_left=button:y\n").defaults, "button:y");
    if (diagonal.left_x != -1 || diagonal.left_y != 1 || (diagonal.buttons & (kR | kLeft | kUp)))
        throw std::runtime_error("a shared source on two orthogonal stick directions should make a diagonal");
    std::puts("Gamepad profile defaults, parsing, serialization and invalid values passed");
}
