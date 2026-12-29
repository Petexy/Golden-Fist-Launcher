#include "host/padmap.h"
#include "host/keymap.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace cafe::host::padmap {
namespace {
std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}
std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}
std::optional<size_t> input_index(std::string_view id) {
    for (size_t i = 0; i < kInputs.size(); ++i) if (kInputs[i].id == id) return i;
    return std::nullopt;
}
std::optional<size_t> axis_index(std::string_view id) {
    for (size_t i = 0; i < kAxes.size(); ++i) if (kAxes[i] == id) return i;
    return std::nullopt;
}
std::string legacy_id(std::string_view id) {
    if (id == "a") return "face_right"; if (id == "b") return "face_bottom";
    if (id == "x") return "face_top"; if (id == "y") return "face_left";
    if (id == "l3") return "stick_left_click"; if (id == "r3") return "stick_right_click";
    if (id == "left_stick_up") return "stick_up"; if (id == "left_stick_down") return "stick_down";
    if (id == "left_stick_left") return "stick_left"; if (id == "left_stick_right") return "stick_right";
    return std::string(id);
}
std::string legacy_source(std::string_view source) {
    if (source == "unbound") return std::string(source);
    if (source == "left_trigger") return "trigger:lefttrigger";
    if (source == "right_trigger") return "trigger:righttrigger";
    if (source == "left_shoulder") return "button:leftshoulder";
    if (source == "right_shoulder") return "button:rightshoulder";
    if (source == "south") return "button:a"; if (source == "east") return "button:b";
    if (source == "west") return "button:x"; if (source == "north") return "button:y";
    if (source == "left_stick_click") return "button:leftstick";
    if (source == "right_stick_click") return "button:rightstick";
    if (source == "dpad_up") return "button:dpup"; if (source == "dpad_down") return "button:dpdown";
    if (source == "dpad_left") return "button:dpleft"; if (source == "dpad_right") return "button:dpright";
    if (source == "start") return "button:start"; if (source == "back") return "button:back";
    if (source == "guide") return "button:guide";
    const size_t split = source.rfind('_');
    if (split != source.npos) {
        const auto axis_name = source.substr(0, split), direction = source.substr(split + 1);
        if ((axis_name == "left_x" || axis_name == "left_y" || axis_name == "right_x" || axis_name == "right_y") &&
            (direction == "left" || direction == "right" || direction == "up" || direction == "down")) {
            std::string out = "axis:";
            out += axis_name == "left_x" ? "leftx" : axis_name == "left_y" ? "lefty" :
                   axis_name == "right_x" ? "rightx" : "righty";
            out += direction == "left" || direction == "up" ? '-' : '+';
            return out;
        }
    }
    if (source.starts_with("button:") || source.starts_with("axis:") || source.starts_with("trigger:")) return std::string(source);
    return "button:" + std::string(source);
}
bool valid_source(std::string_view source) {
    if (source == "unbound") return true;
    const size_t colon = source.find(':');
    if (colon == source.npos || colon + 1 == source.size()) return false;
    const auto kind = source.substr(0, colon), value = source.substr(colon + 1);
    if (kind == "button" || kind == "trigger") return value.find_first_of("+-") == value.npos;
    if (kind == "axis") return (value.back() == '+' || value.back() == '-') && value.size() > 1;
    return false;
}
bool number(std::string_view text, float& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() && value >= 0.0f && value <= 1.0f;
}
}

Profile default_profile() {
    Profile p;
    for (size_t i = 0; i < kInputs.size(); ++i) p.buttons[i] = kInputs[i].default_source;
    return p;
}

bool is_same_axis_source(std::string_view source, std::string_view axis) {
    if (!source.starts_with("axis:") || source.size() <= 6 || (source.back() != '+' && source.back() != '-')) return false;
    return source.substr(5, source.size() - 6) == axis;
}

os::GamepadState sample(const Profile& profile,
                        const std::function<float(std::string_view)>& source,
                        const std::function<float(std::string_view)>& axis) {
    using namespace os::vpad;
    os::GamepadState state{};
    const auto& bindings = profile.buttons;
    for (size_t i = 0; i < keymap::kInputs.size(); ++i) {
        if (keymap::kInputs[i].button && source(bindings[i]) > 0.5f)
            state.buttons |= keymap::kInputs[i].button;
    }

    if (source(bindings[19]) > 0.5f) state.buttons |= kStickL;
    if (source(bindings[20]) > 0.5f) state.buttons |= kStickR;

    // Directions assigned to buttons can share a source. Orthogonal
    // directions make a diagonal and opposing directions cancel per axis.
    constexpr size_t negative[] = {14, 13, 23, 22}, positive[] = {15, 12, 24, 21};
    float* axes[] = {&state.left_x, &state.left_y, &state.right_x, &state.right_y};
    for (size_t i = 0; i < profile.axes.size(); ++i) {
        const auto magnitude = [&](size_t direction) {
            const auto& binding = bindings[direction];
            return is_same_axis_source(binding, profile.axes[i]) ? 0.0f : source(binding);
        };
        const float raw = axis(profile.axes[i]) * (i % 2 ? -1.0f : 1.0f);
        const float value = std::clamp(raw + magnitude(positive[i]) - magnitude(negative[i]), -1.0f, 1.0f);
        constexpr float deadzone = 0.15f;
        *axes[i] = std::fabs(value) < deadzone ? 0.0f : value;
    }
    return state;
}

Config parse(std::string_view text) {
    Config result{default_profile(), {}, {}};
    Profile* current = &result.defaults;
    size_t line_no = 0;
    while (!text.empty()) {
        ++line_no;
        const size_t end = text.find('\n');
        auto line = trim(text.substr(0, end));
        text = end == text.npos ? std::string_view{} : text.substr(end + 1);
        if (const size_t comment = line.find('#'); comment != line.npos) line = trim(line.substr(0, comment));
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            std::string id = lower(trim(line.substr(1, line.size() - 2)));
            if (id == "default") current = &result.defaults;
            else {
                if (id.starts_with("guid:")) id.erase(0, 5);
                if (id.empty() || id.size() > 64) { result.warnings.push_back("line " + std::to_string(line_no) + ": invalid profile id"); current = &result.defaults; }
                else current = &result.profiles.try_emplace(id, result.defaults).first->second;
            }
            continue;
        }
        const size_t equal = line.find('=');
        if (equal == line.npos) { result.warnings.push_back("line " + std::to_string(line_no) + ": expected name = value"); continue; }
        std::string key = lower(trim(line.substr(0, equal)));
        std::string value = lower(trim(line.substr(equal + 1)));
        // Read the original gamepad.ini names so users keep existing layouts.
        if (key.starts_with("right_stick_")) {
            if (const auto i = input_index(key)) {
                const std::string source = legacy_source(value);
                if (valid_source(source)) current->buttons[*i] = source;
                else result.warnings.push_back("line " + std::to_string(line_no) + ": invalid source for " + key);
            }
            continue;
        }
        key = legacy_id(key);
        if (input_index(key)) value = legacy_source(value);
        if (const auto i = input_index(key)) {
            if (!valid_source(value)) { result.warnings.push_back("line " + std::to_string(line_no) + ": invalid source for " + key); continue; }
            current->buttons[*i] = value;
        } else if (const auto i = axis_index(key)) {
            if (value.empty() || value.find_first_of("+-:") != value.npos) { result.warnings.push_back("line " + std::to_string(line_no) + ": invalid axis for " + key); continue; }
            current->axes[*i] = value;
        } else if (key == "left_deadzone" || key == "right_deadzone") {
            // Older launcher builds wrote user-adjustable deadzones. Keep
            // reading those files, but use the fixed fighting-game default.
            continue;
        } else if (key == "trigger_threshold") {
            float parsed = 0;
            if (!number(value, parsed)) { result.warnings.push_back("line " + std::to_string(line_no) + ": value must be from 0 to 1"); continue; }
            current->trigger_threshold = parsed;
        } else result.warnings.push_back("line " + std::to_string(line_no) + ": unknown setting " + key);
    }
    return result;
}

std::string serialize(const Config& config) {
    std::string out = "# Written by Ultimate Launcher. Gamepad profiles are keyed by SDL GUID.\n";
    auto write = [&](const char* section, const Profile& p) {
        out += "\n["; out += section; out += "]\n";
        for (size_t i = 0; i < kInputs.size(); ++i) { out += kInputs[i].id; out += " = "; out += p.buttons[i]; out += '\n'; }
        for (size_t i = 0; i < kAxes.size(); ++i) { out += kAxes[i]; out += " = "; out += p.axes[i]; out += '\n'; }
        out += "trigger_threshold = " + std::to_string(p.trigger_threshold) + '\n';
    };
    write("default", config.defaults);
    std::vector<std::string> ids;
    for (const auto& [id, _] : config.profiles) ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    for (const auto& id : ids) write(("guid:" + id).c_str(), config.profiles.at(id));
    return out;
}

std::filesystem::path file_path() {
#ifdef _WIN32
    if (const char* data = std::getenv("LOCALAPPDATA"); data && *data) return std::filesystem::path(data) / "TTT2Ultimate/config/gamepad.ini";
#endif
    if (const char* config = std::getenv("XDG_CONFIG_HOME"); config && *config == '/')
        return std::filesystem::path(config) / "ttt2/gamepad.ini";
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home && *home ? home : "/") / ".config/ttt2/gamepad.ini";
}

std::optional<Config> Watcher::reload() {
    std::error_code ec;
    const bool exists = std::filesystem::is_regular_file(file_, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) return std::nullopt;
    ec.clear();
    const auto size = exists ? std::filesystem::file_size(file_, ec) : 0;
    const auto modified = exists ? std::filesystem::last_write_time(file_, ec) : std::filesystem::file_time_type{};
    if (ec) return std::nullopt;
    if (checked_ && existed_ == exists && size_ == size && modified_ == modified) return std::nullopt;
    checked_ = true; existed_ = exists; size_ = size; modified_ = modified;
    if (!exists) return Config{default_profile(), {}, {}};
    if (size > 64 * 1024) return Config{default_profile(), {}, {"gamepad: defaults (gamepad.ini is larger than 64 KiB)"}};
    std::ifstream in(file_, std::ios::binary);
    if (!in) return Config{default_profile(), {}, {"gamepad: defaults (cannot read gamepad.ini)"}};
    std::string text((std::istreambuf_iterator<char>(in)), {});
    Config config = parse(text);
    for (std::string& warning : config.warnings) warning = "gamepad: " + warning;
    return config;
}

} // namespace cafe::host::padmap
