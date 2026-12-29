#pragma once

#include "cafe/input.h"

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cafe::host::padmap {

struct Input { std::string_view id; std::string_view label; std::string_view default_source; };
inline constexpr std::array<Input, 25> kInputs{{
    {"dpad_up", "D-pad Up", "button:dpup"}, {"dpad_down", "D-pad Down", "button:dpdown"},
    {"dpad_left", "D-pad Left", "button:dpleft"}, {"dpad_right", "D-pad Right", "button:dpright"},
    {"face_top", "Face Top (X)", "button:y"}, {"face_bottom", "Face Bottom (B)", "button:a"},
    {"face_left", "Face Left (Y)", "button:x"}, {"face_right", "Face Right (A)", "button:b"},
    {"l", "L", "button:leftshoulder"}, {"r", "R", "button:rightshoulder"},
    {"zl", "ZL", "trigger:lefttrigger"}, {"zr", "ZR", "trigger:righttrigger"},
    {"stick_up", "Left Stick Up", "axis:lefty-"}, {"stick_down", "Left Stick Down", "axis:lefty+"},
    {"stick_left", "Left Stick Left", "axis:leftx-"}, {"stick_right", "Left Stick Right", "axis:leftx+"},
    {"plus", "Plus (+)", "button:start"}, {"minus", "Minus (Select)", "button:back"},
    {"home", "Home", "button:guide"}, {"stick_left_click", "Left Stick Click", "button:leftstick"},
    {"stick_right_click", "Right Stick Click", "button:rightstick"},
    {"right_stick_up", "Right Stick Up", "axis:righty-"}, {"right_stick_down", "Right Stick Down", "axis:righty+"},
    {"right_stick_left", "Right Stick Left", "axis:rightx-"}, {"right_stick_right", "Right Stick Right", "axis:rightx+"},
}};
inline constexpr std::array<std::string_view, 4> kAxes{{"left_x", "left_y", "right_x", "right_y"}};

struct Profile {
    std::array<std::string, kInputs.size()> buttons{};
    std::array<std::string, kAxes.size()> axes{{"leftx", "lefty", "rightx", "righty"}};
    float trigger_threshold = 0.5f;
};
struct Config {
    Profile defaults;
    std::unordered_map<std::string, Profile> profiles; // SDL gamepad GUID
    std::vector<std::string> warnings;
};

Profile default_profile();
bool is_same_axis_source(std::string_view source, std::string_view axis);
os::GamepadState sample(const Profile& profile,
                        const std::function<float(std::string_view)>& source,
                        const std::function<float(std::string_view)>& axis);
Config parse(std::string_view text);
std::string serialize(const Config& config);
std::filesystem::path file_path();

class Watcher {
public:
    explicit Watcher(std::filesystem::path file) : file_(std::move(file)) {}
    std::optional<Config> reload();
private:
    std::filesystem::path file_;
    std::filesystem::file_time_type modified_{};
    uintmax_t size_ = 0;
    bool checked_ = false, existed_ = false;
};

} // namespace cafe::host::padmap
