#include "app.h"
#include "files.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

namespace launcher::app {
using namespace ttt2::ui;
namespace padmap = cafe::host::padmap;
namespace {

struct Controller {
    SDL_JoystickID id;
    std::string name;
};

std::vector<Controller> controllers() {
    std::vector<Controller> out{{0, tr("gamepad.default", "Default profile")}};
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) {
        const char* name = SDL_GetGamepadNameForID(ids[i]);
        out.push_back({ids[i], name ? name : std::to_string(ids[i])});
    }
    SDL_free(ids);
    return out;
}

std::string guid(SDL_JoystickID id) {
    char text[33]{};
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), text, sizeof text);
    return text;
}

constexpr int button_count = static_cast<int>(padmap::kInputs.size());
constexpr int binding_count = button_count + static_cast<int>(padmap::kAxes.size());

std::string binding_id(int index) {
    return "pad:" + std::string(index < button_count ? padmap::kInputs[index].id : padmap::kAxes[index - button_count]);
}

int binding_index(const std::string& id) {
    if (!id.starts_with("pad:")) return -1;
    for (int i = 0; i < binding_count; ++i)
        if (id == binding_id(i)) return i;
    return -1;
}

std::string binding_label(int index) {
    const bool button = index < button_count;
    const auto id = button ? padmap::kInputs[index].id : padmap::kAxes[index - button_count];
    if (id == "dpad_up") return tr("input.dpad_up", "D-pad Up");
    if (id == "dpad_down") return tr("input.dpad_down", "D-pad Down");
    if (id == "dpad_left") return tr("input.dpad_left", "D-pad Left");
    if (id == "dpad_right") return tr("input.dpad_right", "D-pad Right");
    if (id == "face_top") return tr("input.face_top", "Top face button (X)");
    if (id == "face_bottom") return tr("input.face_bottom", "Bottom face button (B)");
    if (id == "face_left") return tr("input.face_left", "Left face button (Y)");
    if (id == "face_right") return tr("input.face_right", "Right face button (A)");
    if (id == "stick_up") return tr("input.stick_up", "Left stick Up");
    if (id == "stick_down") return tr("input.stick_down", "Left stick Down");
    if (id == "stick_left") return tr("input.stick_left", "Left stick Left");
    if (id == "stick_right") return tr("input.stick_right", "Left stick Right");
    if (id == "plus") return tr("input.plus", "+ (Start)");
    if (id == "minus") return tr("input.minus", "− (Select)");
    if (id == "stick_left_click") return tr("input.stick_left_click", "Left stick click");
    if (id == "stick_right_click") return tr("input.stick_right_click", "Right stick click");
    if (id == "right_stick_up") return tr("input.right_stick_up", "Right stick Up");
    if (id == "right_stick_down") return tr("input.right_stick_down", "Right stick Down");
    if (id == "right_stick_left") return tr("input.right_stick_left", "Right stick Left");
    if (id == "right_stick_right") return tr("input.right_stick_right", "Right stick Right");
    if (id == "left_x") return tr("input.left_x", "Left stick X axis");
    if (id == "left_y") return tr("input.left_y", "Left stick Y axis");
    if (id == "right_x") return tr("input.right_x", "Right stick X axis");
    if (id == "right_y") return tr("input.right_y", "Right stick Y axis");
    return std::string(button ? padmap::kInputs[index].label : id);
}

std::string& binding(padmap::Profile& profile, int index) {
    return index < button_count ? profile.buttons[index] : profile.axes[index - button_count];
}

std::string binding_value(const std::string& source) {
    if (source == "unbound") return tr("gamepad.unbound", "Unbound");
    const auto colon = source.find(':');
    return colon == source.npos ? source : source.substr(colon + 1);
}

Box fitted(SeamFit fit) {
    Box box;
    box.fit = fit;
    return box;
}

} // namespace

void App::gamepad_rows(const std::string& up) {
    if (!gamepad_file_) gamepad_file_.emplace(keyboard_file_.parent_path() / "gamepad.ini");
    if (auto latest = gamepad_file_->reload()) gamepad_profiles_ = std::move(*latest);
    const auto pads = controllers();
    const auto selected = std::find_if(pads.begin(), pads.end(), [&](const Controller& pad) {
        return pad.id == gamepad_selection_;
    });
    if (selected == pads.end()) {
        gamepad_selection_ = 0;
        gamepad_capture_ = -1;
    }
    const auto custom = gamepad_profiles_.profiles.find(guid(gamepad_selection_));
    auto profile = custom == gamepad_profiles_.profiles.end() ? gamepad_profiles_.defaults : custom->second;

    auto row = [&](const std::string& id, const std::string& title, const std::string& value,
                   const std::vector<std::string>& choices = {}, bool first = false) {
        SettingRowSpec spec;
        spec.title = title;
        spec.value = value;
        spec.values = choices;
        spec.chevron = value.empty();
        spec.slide = settings_slide_;
        Focus focus;
        focus.group = -1;
        focus.is_default = first;
        if (first) focus.up = up;
        setting_row(*ui_, id, spec, focus, fitted(SeamFit::CrimsonSkewed));
    };
    std::vector<std::string> names;
    for (const auto& device : pads) names.push_back(device.name);
    row("pad:profile", tr("gamepad.profile", "Controller profile"),
        selected == pads.end() ? names.front() : selected->name, names, true);
    row("pad:reset", tr("gamepad.reset", "Reset Defaults"), {});
    auto percent = [](int steps) { return std::to_string(steps * 5) + "%"; };
    std::vector<std::string> thresholds;
    for (int step = 0; step <= 20; ++step) thresholds.push_back(percent(step));
    row("pad:threshold", tr("gamepad.threshold", "Trigger threshold"),
        std::to_string(static_cast<int>(std::lround(profile.trigger_threshold * 100))) + "%", thresholds);
    for (int i = 0; i < binding_count; ++i) {
        Focus focus;
        focus.group = -1;
        key_row(*ui_, binding_id(i), {.name = binding_label(i), .key = binding_value(binding(profile, i)),
                                    .capturing = gamepad_capture_ == i},
                focus, fitted(SeamFit::CrimsonSkewed));
    }
}

void App::gamepad_description() {
    const std::string id = ui_->focused();
    const int index = gamepad_capture_ >= 0 ? gamepad_capture_ : binding_index(id);
    std::string title = tr("gamepad.profile", "Controller profile");
    std::string about = tr("gamepad.profile_about",
        "Choose a connected controller to edit its profile. Controllers without their own profile use the default profile.");
    if (index >= 0) {
        title = binding_label(index);
        if (gamepad_capture_ < 0)
            about = tr("gamepad.bind_about", "Choose the input that the game receives from this controller.");
        else if (index >= button_count)
            about = tr("gamepad.capture_axis", "Move an analog axis. Esc or right-click cancels.");
        else
            about = tr("gamepad.capture", "Press a controller button or move a stick. Esc or right-click cancels.");
    } else if (id == "pad:threshold") {
        title = tr("gamepad.threshold", "Trigger threshold");
        about = tr("gamepad.threshold_about", "How far a trigger must travel to count as a press.");
    } else if (id == "pad:reset") {
        title = tr("gamepad.reset", "Reset Defaults");
        about = tr("gamepad.reset_about", "Restore the stock Wii U layout and trigger threshold for this profile.");
    }
    const Box box = fitted(SeamFit::BlueRect);
    section_label(*ui_, "pad/label", tr("settings.gamepad", "Gamepad"), Half::Blue, {}, box);
    text(*ui_, "pad/title", TextSpec{.text = title, .style = theme::text::kBig, .chroma = 3, .autofit_min = 26}, box);
    text(*ui_, "pad/about", TextSpec{.text = about, .style = theme::text::kPara, .color = theme::color::kBlueDim,
                                  .wrap = true}, box);
    if (index >= 0 && gamepad_capture_ < 0)
        text(*ui_, "pad/hint", TextSpec{.text = tr("gamepad.clear_hint",
                "Left-click or confirm to bind. Right-click, F, or the controller’s X (left face button) clears the binding."),
            .style = theme::text::kParaSmall, .color = theme::color::kBlueFaint, .wrap = true}, box);
}

bool App::gamepad_change(const std::string& id, int delta) {
    if (id == "pad:profile") {
        const auto pads = controllers();
        const auto selected = std::find_if(pads.begin(), pads.end(), [&](const Controller& pad) {
            return pad.id == gamepad_selection_;
        });
        const int count = static_cast<int>(pads.size());
        const int position = selected == pads.end() ? 0 : static_cast<int>(selected - pads.begin());
        gamepad_selection_ = pads[(position + delta % count + count) % count].id;
        gamepad_capture_ = -1;
    } else if (id == "pad:threshold") {
        gamepad_save(-1, {}, false, delta);
    } else return false;
    settings_slide_ = delta < 0 ? -1 : 1;
    cue(ttt2::app::Cue::Toggle);
    return true;
}

bool App::gamepad_activate(const std::string& id) {
    if (gamepad_change(id, 1)) return true;
    if (id == "pad:reset") {
        gamepad_save(-1, {}, true);
        return true;
    }
    const int index = binding_index(id);
    if (index < 0) return false;
    const auto pads = controllers();
    gamepad_neutral_.clear();
    static_assert(SDL_GAMEPAD_AXIS_COUNT == 6);
    for (const auto& device : pads) {
        if (!device.id || (gamepad_selection_ && device.id != gamepad_selection_)) continue;
        if (auto* handle = SDL_GetGamepadFromID(device.id)) {
            auto& neutral = gamepad_neutral_[device.id];
            for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; ++axis)
                neutral[axis] = std::abs(SDL_GetGamepadAxis(handle, static_cast<SDL_GamepadAxis>(axis))) < 8192;
        }
    }
    if (!gamepad_neutral_.empty()) {
        gamepad_capture_ = index;
        gamepad_capture_until_ = now() + 10;
        router_.release_all();
    } else {
        toast(tr("settings.gamepad", "Gamepad"),
              tr("gamepad.connect", "Connect a controller to capture an input."), true);
    }
    return true;
}

bool App::gamepad_input(const RawEvent& raw) {
    if (gamepad_capture_ < 0 || screen_ != Screen::kSettings || settings_section_ != "gamepad") return false;
    if ((raw.kind == RawEvent::KeyDown && raw.code == SDL_SCANCODE_ESCAPE) ||
        (raw.kind == RawEvent::MouseDown && raw.code == SDL_BUTTON_RIGHT)) {
        gamepad_capture_ = -1;
        cue(ttt2::app::Cue::Back);
        return true;
    }
    std::string source;
    const bool axis_binding = gamepad_capture_ >= button_count;
    if (const auto device = gamepad_neutral_.find(raw.device_id);
        raw.device == Device::Gamepad && device != gamepad_neutral_.end()) {
        if (!axis_binding && raw.kind == RawEvent::ButtonDown) {
            if (const char* name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(raw.code)))
                source = std::string("button:") + name;
        } else if (raw.kind == RawEvent::AxisMotion && raw.code >= 0 && raw.code < SDL_GAMEPAD_AXIS_COUNT) {
            bool& neutral = device->second[raw.code];
            if (std::abs(raw.value) < .25f) neutral = true;
            if (neutral && std::abs(raw.value) >= .65f) {
                if (const char* name = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(raw.code))) {
                    if (axis_binding) source = name;
                    else if (raw.code >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER) source = std::string("trigger:") + name;
                    else source = std::string("axis:") + name + (raw.value < 0 ? "-" : "+");
                }
            }
        }
    }
    if (!source.empty()) {
        const int index = gamepad_capture_;
        gamepad_capture_ = -1;
        gamepad_save(index, source);
        cue(ttt2::app::Cue::Accept);
    }
    return true;
}

void App::gamepad_clear(const std::string& id) {
    const int index = binding_index(id);
    if (index < 0) return;
    gamepad_capture_ = -1;
    gamepad_save(index, "unbound");
}

void App::gamepad_save(int index, const std::string& source, bool reset, int threshold_delta) {
    const auto file = keyboard_file_.parent_path() / "gamepad.ini";
    if (gamepad_selection_ && !SDL_IsGamepad(gamepad_selection_)) return;
    if (gamepad_file_) {
        if (auto latest = gamepad_file_->reload()) gamepad_profiles_ = std::move(*latest);
    }
    auto config = gamepad_profiles_;
    auto& profile = gamepad_selection_ ? config.profiles.try_emplace(guid(gamepad_selection_), config.defaults).first->second
                                       : config.defaults;
    if (reset) profile = padmap::default_profile();
    else if (index >= 0) binding(profile, index) = source;
    else profile.trigger_threshold = std::clamp(profile.trigger_threshold + threshold_delta * .05f, 0.f, 1.f);
    std::string error;
    if (replace_file(file, padmap::serialize(config), &error)) gamepad_profiles_ = std::move(config);
    else toast(tr("gamepad.save_failed", "Could not save gamepad settings"), error, true);
}

} // namespace launcher::app
