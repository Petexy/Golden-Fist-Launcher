// The launcher's test actions (see test_actions.h).

#include "test_actions.h"

#include "display.h"
#include "keymap.h"

#include "host/game_settings.h"

#include <algorithm>
#include <cstdlib>

namespace launcher {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\n' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\n' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

std::vector<std::string> split(std::string_view s, char by) {
    std::vector<std::string> out;
    for (;;) {
        const size_t at = s.find(by);
        if (const std::string_view part = trim(s.substr(0, at)); !part.empty()) out.emplace_back(part);
        if (at == std::string_view::npos) return out;
        s.remove_prefix(at + 1);
    }
}

} // namespace

std::string TestAction::label() const {
    std::string out = name;
    if (name != "install" && name != "wait") {
        for (const std::string& a : args) {
            out += '-';
            for (char c : a) out += (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ? c : '_';
        }
    }
    return out;
}

std::optional<std::vector<TestAction>> parse_test_actions(std::string_view text, std::string* error) {
    std::vector<TestAction> actions;
    for (const std::string& item : split(text, ';')) {
        TestAction a;
        a.text = item;
        const size_t colon = item.find(':');
        a.name = item.substr(0, colon);
        const std::string rest = colon == std::string::npos ? "" : item.substr(colon + 1);
        bool ok = true;
        if (a.name == "install") {
            const size_t last = rest.rfind(':');
            ok = last != std::string::npos && last > 0 && last + 1 < rest.size();
            if (ok) a.args = {rest.substr(0, last), rest.substr(last + 1)};
        } else if (a.name == "add") {
            a.args = split(rest, ',');
            ok = !a.args.empty();
        } else if (a.name == "remove") {
            a.args = split(rest, ',');
            ok = !a.args.empty();
        } else if (a.name == "uninstall") {
            a.args = {rest};
            ok = rest == "keep" || rest == "all";
        } else if (a.name == "focus" || a.name == "toggle") {
            a.args = {rest};
            ok = !rest.empty();
        } else if (a.name == "add-all" || a.name == "remove-all") {
            a.args = {rest};
            ok = rest == "tekken7" || rest == "tekken8";
        } else if (a.name == "add-all-owned" && colon != std::string::npos) {
            a.args = {rest};
            ok = rest == "tekken7" || rest == "tekken8" || rest == "all";
        } else if (a.name == "bind") {
            // bind:<input>:<XKB keycode>[+<XKB keycode>...]
            const size_t at = rest.find(':');
            const std::string keycodes = at == std::string::npos ? "" : rest.substr(at + 1);
            a.args = {rest.substr(0, at), keycodes};
            ok = input_index(a.args[0]) >= 0 && !keycodes.empty();
            for (size_t from = 0; ok && from <= keycodes.size();) {
                const size_t plus = std::min(keycodes.find('+', from), keycodes.size());
                const std::string code = keycodes.substr(from, plus - from);
                char* end = nullptr;
                const long number = std::strtol(code.c_str(), &end, 10);
                ok = !code.empty() && code[0] != '-' && code[0] != '+' && end && *end == '\0' && number > 0 &&
                     number < 1024;
                from = plus + 1;
            }
        } else if (a.name == "fullscreen" || a.name == "input-delay" ||
                   a.name == "async-shaders" || a.name == "precompile-shaders" || a.name == "tag-transforms") {
            a.args = {rest};
            ok = rest == "yes" || rest == "no";
        } else if (a.name == "player-name") {
            // player-name:<name> (empty: none): Settings > Game's name set, which saves game.ini, then read back.
            a.args = {rest};
            ok = colon != std::string::npos;
        } else if (a.name == "language") {
            // language:<code> (a code of the game's languages, any case): Settings > Game's Language chosen, which
            // saves game.ini, then read back.
            const cafe::host::game::Language* language = cafe::host::game::find_language(rest);
            ok = language != nullptr;
            if (ok) a.args = {std::string(language->code)};
        } else if (a.name == "touch-gamepad") {
            // touch-gamepad:auto|always|off: Settings > Game's On-screen gamepad set, which saves game.ini, then read
            // back.
            a.args = {rest};
            ok = rest == "auto" || rest == "always" || rest == "off";
        } else if (a.name == "type") {
            // type:<text>: typed as the keyboard's text input gives it (the name being edited).
            a.args = {rest};
            ok = !rest.empty();
        } else if (a.name == "resolution") {
            // (As the file names it, whatever the case given.)
            const auto resolution = display::resolution_named(rest);
            ok = resolution.has_value();
            if (ok) a.args = {std::string(display::name_of(*resolution))};
        } else if (a.name == "picture") {
            // picture:fill|16:9 (as the file names it, whatever the case given).
            const auto picture = display::picture_named(rest);
            ok = picture.has_value();
            if (ok) a.args = {std::string(display::name_of(*picture))};
        } else if (a.name == "frame-rate") {
            // frame-rate:60|120|180|240.
            a.args = {rest};
            ok = rest == "60" || rest == "120" || rest == "180" || rest == "240";
        } else if (a.name == "sharpness") {
            // sharpness:0|25|50|75|100 (percent).
            a.args = {rest};
            ok = rest == "0" || rest == "25" || rest == "50" || rest == "75" || rest == "100";
        } else if (a.name == "extra-frames") {
            // extra-frames:drawn|fsr (as the file names it, whatever the case given).
            const auto frames = display::extra_frames_named(rest);
            ok = frames.has_value();
            if (ok) a.args = {std::string(display::name_of(*frames))};
        } else if (a.name == "upscaler") {
            // upscaler:off|bilinear|gsr1|fsr3|fsr4 (as the file names it, whatever the case given).
            const auto upscaler = display::upscaler_named(rest);
            ok = upscaler.has_value();
            if (ok) a.args = {std::string(display::name_of(*upscaler))};
        } else if (a.name == "upscale-to") {
            // upscale-to:auto|1280x720|...|5120x2880 (as the file names it, whatever the case given).
            const auto target = display::upscale_target_named(rest);
            ok = target.has_value();
            if (ok) a.args = {std::string(display::name_of(*target))};
        } else if (a.name == "ray-tracing") {
            // ray-tracing:off|low|high (as the file names it, whatever the case given).
            const auto rays = display::ray_tracing_named(rest);
            ok = rays.has_value();
            if (ok) a.args = {std::string(display::name_of(*rays))};
        } else if (a.name == "dlss5") {
            // dlss5:on|off (as the file names it).
            a.args = {rest};
            ok = rest == "on" || rest == "off";
        } else if (a.name == "get-dlss5") {
            // get-dlss5[:<DLL>]: with the player's DLL, or without (an update of the plugin).
            if (colon != std::string::npos) a.args = {rest};
            ok = colon == std::string::npos || !rest.empty();
        } else if (a.name == "press" || a.name == "pad" || a.name == "steam" || a.name == "steam-key" ||
                   a.name == "click" || a.name == "right-click" || a.name == "hover" || a.name == "tab") {
            // Input as the devices give it (the SDL launcher): press:<SDL key name>, pad:<button>, steam:<button>
            // (the pad's button and the key Steam types for it at once), steam-key:<button> (the same, the key
            // arriving first and the pad's report after the key's frame), click:<id>, hover:<id>, tab:<next|prev|
            // home|fighters|settings>.
            a.args = {rest};
            ok = !rest.empty();
            if (a.name == "tab")
                ok = rest == "next" || rest == "prev" || rest == "home" || rest == "fighters" || rest == "settings";
        } else if (a.name == "tap" || a.name == "drag" || a.name == "double-tap") {
            // A finger (the SDL launcher, as a touch screen's): tap:<id>[@<points>] lifts where it landed, on the
            // item's centre or that many points left of its right edge (a selector's arrows); double-tap:<id>[@...]
            // two such taps 0.15 s apart; drag:<id>@<points> lands on its centre and moves that far down (up:
            // negative) before it lifts.
            a.args = {rest};
            const size_t at = rest.rfind('@');
            const std::string number = at == std::string::npos ? "" : rest.substr(at + 1);
            char* end = nullptr;
            std::strtod(number.c_str(), &end);
            ok = !rest.empty() && at != 0 && (a.name != "drag" ? at == std::string::npos || (!number.empty() && end && *end == '\0')
                                                              : at != std::string::npos && !number.empty() && end && *end == '\0');
        } else if (a.name == "same-line") {
            // same-line:<id>,<id>: two items laid out on one line (their tops level), both in view.
            a.args = split(rest, ',');
            ok = a.args.size() == 2;
        } else if (a.name == "in-view") {
            // in-view:<id>: an item wholly inside the view of its half (not scrolled away, not cut).
            a.args = {rest};
            ok = !rest.empty();
        } else if (a.name == "rows") {
            // rows:<id prefix>:<points>: the rows of a list (ids with that prefix) in view, each at least that wide.
            const size_t last = rest.rfind(':');
            char* end = nullptr;
            const std::string width = last == std::string::npos ? "" : rest.substr(last + 1);
            const double points = std::strtod(width.c_str(), &end);
            ok = last != std::string::npos && last > 0 && !width.empty() && end && *end == '\0' && points >= 0;
            if (ok) a.args = {rest.substr(0, last), width};
        } else if (a.name == "wait") {
            char* end = nullptr;
            const double seconds = std::strtod(rest.c_str(), &end);
            a.args = {rest};
            ok = !rest.empty() && end && *end == '\0' && seconds >= 0;
        } else {
            ok = colon == std::string::npos &&
                 (a.name == "update" || a.name == "add-all-base" || a.name == "add-all-owned" || a.name == "play" ||
                  a.name == "quit" || a.name == "expand-dlc" || a.name == "expand-log" || a.name == "show-uninstall" ||
                  a.name == "refresh" || a.name == "settings" || a.name == "back" || a.name == "reset-keys" ||
                  a.name == "update-launcher" || a.name == "get-packages" || a.name == "get-fsr4" ||
                  a.name == "remove-fsr4" || a.name == "remove-dlss5" ||
                  a.name == "update-everything" ||
                  a.name == "update-continued" || a.name == "ids" || a.name == "focused");
        }
        if (!ok) {
            if (error) *error = "not a test action: " + item;
            return std::nullopt;
        }
        actions.push_back(std::move(a));
    }
    return actions;
}

} // namespace launcher
