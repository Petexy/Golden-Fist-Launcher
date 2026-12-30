#include "settings.h"

#include "builders.h"
#include "host/game_settings.h"
#include "utf8_path.h"

#include <algorithm>
#include <iterator>

namespace launcher::model {

// ---------------------------------------------------------------- game.ini

namespace {

// The next and the previous character's start in UTF-8 text (a name read from a file may have any).
size_t next_char(const std::string& s, size_t at) {
    if (at >= s.size()) return s.size();
    ++at;
    while (at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) ++at;
    return at;
}

size_t previous_char(const std::string& s, size_t at) {
    if (at == 0) return 0;
    --at;
    while (at > 0 && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) --at;
    return at;
}

size_t char_count(const std::string& s) {
    size_t n = 0;
    for (size_t at = 0; at < s.size(); at = next_char(s, at)) ++n;
    return n;
}

// The GamePad inputs' words (keymap.h's Input: group, name, full) in the launcher's language; the buttons' own names
// (L, ZR, HOME) as they are.
std::string input_text(std::string_view english) {
    if (english == "D-pad") return tr("input.dpad", "D-pad");
    if (english == "Face buttons") return tr("input.face_buttons", "Face buttons");
    if (english == "Shoulders") return tr("input.shoulders", "Shoulders");
    if (english == "Left stick") return tr("input.left_stick", "Left stick");
    if (english == "System") return tr("input.system", "System");
    if (english == "Up") return tr("input.up", "Up");
    if (english == "Down") return tr("input.down", "Down");
    if (english == "Left") return tr("input.left", "Left");
    if (english == "Right") return tr("input.right", "Right");
    if (english == "Top button") return tr("input.top_button", "Top button");
    if (english == "Bottom button") return tr("input.bottom_button", "Bottom button");
    if (english == "Left button") return tr("input.left_button", "Left button");
    if (english == "Right button") return tr("input.right_button", "Right button");
    if (english == "+ (Start)") return tr("input.plus", "+ (Start)");
    if (english == "\u2212 (Select)") return tr("input.minus", "\u2212 (Select)");
    if (english == "D-pad Up") return tr("input.dpad_up", "D-pad Up");
    if (english == "D-pad Down") return tr("input.dpad_down", "D-pad Down");
    if (english == "D-pad Left") return tr("input.dpad_left", "D-pad Left");
    if (english == "D-pad Right") return tr("input.dpad_right", "D-pad Right");
    if (english == "Left stick Up") return tr("input.stick_up", "Left stick Up");
    if (english == "Left stick Down") return tr("input.stick_down", "Left stick Down");
    if (english == "Left stick Left") return tr("input.stick_left", "Left stick Left");
    if (english == "Left stick Right") return tr("input.stick_right", "Left stick Right");
    return std::string(english);
}

std::string input_full(const Input& input) { return input_text(input.full); }

// Why a key cannot be chosen (keymap.cpp's Bound::why) in the launcher's language.
std::string key_refusal(int usage, const std::string& why) {
#if defined(__ANDROID__)
    // (On a phone: F11 shows or hides the system bars in the game; Super's shortcuts are Android's.)
    if (usage == 68) return tr("keys.f11_android", "F11 shows or hides the system bars in the game");
    if (usage == kEscape) return tr("keys.esc", "Esc stops choosing a key");
    if (usage == 227 || usage == 231) return tr("keys.super_android", "Super is Android's key");
#else
    if (usage == 68) return tr("keys.f11", "F11 toggles full screen");
    if (usage == kEscape) return tr("keys.esc", "Esc stops choosing a key");
    if (usage == 227 || usage == 231) return tr("keys.super", "Super is the desktop's key");
#endif
    if (why == "This key cannot be used") return tr("keys.unusable", "This key cannot be used");
    return why;
}

} // namespace

void GameController::load() {
    const game_ini::Loaded loaded = game_ini::load(file_);
    log_ = loaded.log;
    settings_ = loaded.settings;
    shown_.clear();
    language_ = std::string(cafe::host::game::kLanguages[0].code);
    tag_transforms_ = false;
    touch_gamepad_ = kTouchGamepadDefault;
    error_.clear();
    note_.clear();
    language_note_.clear();
    unreadable_ = !loaded.error.empty();
    if (unreadable_) {
        note_ = tr("settings.game_ini_unreadable",
                   "game.ini cannot be read ({why}): the game shows its own name (Player in English) and its texts in "
                   "English. Saving a name or choosing a language here writes it anew.",
                   {{"why", unreadable_reason(loaded.error, file_)}});
        return;
    }
    // (What the game makes of the file: its own reader's, so what is shown here is what it shows.)
    const cafe::host::game::Settings game = cafe::host::game::parse(loaded.text).settings;
    shown_ = game.player_name;
    language_ = std::string(cafe::host::game::language_of(game).code);
    tag_transforms_ = game.tag_transforms;
    using cafe::host::game::TouchGamepad;
    touch_gamepad_ = game.touch_gamepad == TouchGamepad::kAuto     ? kTouchAuto
                     : game.touch_gamepad == TouchGamepad::kAlways ? kTouchAlways
                     : game.touch_gamepad == TouchGamepad::kOff    ? kTouchOff
                                                                   : kTouchGamepadDefault;
    if (!settings_.player_name.empty() && shown_ != settings_.player_name)
        note_ = shown_.empty()
                    ? tr("settings.name_shows_own", "game.ini's player name “{name}” shows in the game as its own "
                                                    "name. Saving a name here replaces it.",
                         {{"name", settings_.player_name}})
                    : tr("settings.name_shows_as", "game.ini's player name “{name}” shows in the game as “{shown}”. "
                                                   "Saving a name here replaces it.",
                         {{"name", settings_.player_name}, {"shown", shown_}});
    if (!settings_.language.empty() && !cafe::host::game::find_language(settings_.language))
        language_note_ = tr("settings.language_unknown", "game.ini's language “{code}” is not one the game has: the "
                                                         "game shows English. Choosing one here replaces it.",
                            {{"code", settings_.language}});
}

bool GameController::set_name(std::string_view name) {
    const std::string tidy = game_ini::tidy_name(name);
    std::string error;
    if (!game_ini::save_name(file_, tidy, &error)) {
        // (What is shown is what the game reads.)
        error_ = tr("settings.name_not_saved", "The player name cannot be saved: {error}", {{"error", error}});
        return false;
    }
    settings_.player_name = tidy;
    shown_ = cafe::host::game::clean_name(tidy);
    error_.clear();
    note_.clear(); // (the file is what is shown now)
    if (unreadable_) {
        // (Written anew: its language is the game's own now, and it has no tag_transforms, as while unread.)
        unreadable_ = false;
        settings_.language.clear();
        language_ = std::string(cafe::host::game::kLanguages[0].code);
    }
    return true;
}

bool GameController::set_language(std::string_view code) {
    const cafe::host::game::Language* language = cafe::host::game::find_language(code);
    if (!language) {
        error_ = tr("settings.no_such_language", "The language cannot be saved: the game has no language “{code}”.",
                    {{"code", std::string(code)}});
        return false;
    }
    std::string error;
    if (!game_ini::save_language(file_, language->code, &error)) {
        // (What is shown is what the game reads.)
        error_ = tr("settings.language_not_saved", "The language cannot be saved: {error}", {{"error", error}});
        return false;
    }
    if (unreadable_) {
        // (Written anew: no name in it now.)
        unreadable_ = false;
        note_.clear();
        settings_.player_name.clear();
        shown_.clear();
    }
    settings_.language = std::string(language->code);
    language_ = settings_.language;
    error_.clear();
    language_note_.clear(); // (the file is what is shown now)
    return true;
}

bool GameController::set_tag_transforms(bool on) {
    std::string error;
    if (!game_ini::save_tag_transforms(file_, on, &error)) {
        // (What is shown is what the game reads.)
        error_ = tr("settings.tag_transforms_not_saved", "This setting cannot be saved: {error}", {{"error", error}});
        return false;
    }
    if (unreadable_) {
        // (Written anew: no name and no language in it now, as while unread.)
        unreadable_ = false;
        note_.clear();
        settings_.player_name.clear();
        settings_.language.clear();
    }
    settings_.tag_transforms = on ? "yes" : "no";
    tag_transforms_ = on;
    error_.clear();
    return true;
}

bool GameController::set_touch_gamepad(int choice) {
    if (choice < 0 || choice > kTouchOff) {
        error_ = "no such choice";
        return false;
    }
    std::string error;
    if (!game_ini::save_touch_gamepad(file_, kTouchGamepadValues[choice], &error)) {
        // (What is shown is what the game reads.)
        error_ = tr("settings.tag_transforms_not_saved", "This setting cannot be saved: {error}", {{"error", error}});
        return false;
    }
    if (unreadable_) {
        // (Written anew: no name and no language in it now, as while unread.)
        unreadable_ = false;
        note_.clear();
        settings_.player_name.clear();
        settings_.language.clear();
    }
    settings_.touch_gamepad = kTouchGamepadValues[choice];
    touch_gamepad_ = choice;
    error_.clear();
    return true;
}

std::string game_summary(const game_ini::Settings& s) {
    return s.player_name.empty() ? std::string("game.ini: no player name")
                                 : "game.ini: player name " + s.player_name;
}

std::string language_summary(const game_ini::Settings& s) {
    return s.language.empty() ? std::string("game.ini: no language") : "game.ini: language " + s.language;
}

std::string touch_gamepad_summary(const game_ini::Settings& s) {
    return s.touch_gamepad.empty() ? std::string("game.ini: no touch_gamepad")
                                   : "game.ini: touch_gamepad " + s.touch_gamepad;
}

std::string tag_transforms_summary(const game_ini::Settings& s) {
    return s.tag_transforms.empty() ? std::string("game.ini: no tag_transforms")
                                    : "game.ini: tag_transforms " + s.tag_transforms;
}

void NameEditor::begin(std::string_view name, double now) {
    (void)now;
    editing_ = true;
    draft_ = std::string(name);
    caret_ = draft_.size();
    refusal_.clear();
    edited();
}

void NameEditor::stop() {
    editing_ = false;
    refusal_.clear();
}

void NameEditor::type(std::string_view text, double now) {
    const std::string in(text);
    bool changed = false;
    for (size_t at = 0; at < in.size();) {
        const size_t to = next_char(in, at);
        const std::string one = in.substr(at, to - at);
        at = to;
        if (!game_ini::first_refused(one).empty()) {
            const auto b = static_cast<unsigned char>(one[0]);
            refuse(b < 0x20 || b == 0x7F
                       ? tr("settings.name_control", "A control character cannot be in a name.")
                       : tr("settings.name_refused", "“{character}” cannot be in a name.", {{"character", one}}),
                   now);
            continue;
        }
        if (char_count(draft_) >= game_ini::kNameMost) {
            refuse(trn("settings.name_most", static_cast<long long>(game_ini::kNameMost),
                       "A name has {n} character at most.", "A name has {n} characters at most."),
                   now);
            break;
        }
        draft_.insert(caret_, one);
        caret_ += one.size();
        changed = true;
    }
    if (changed) edited();
}

void NameEditor::key(char c, double now) {
    if (c >= 'a' && c <= 'z' && shifted_) c = static_cast<char>(c - 'a' + 'A');
    type(std::string_view(&c, 1), now);
}

void NameEditor::backspace() {
    if (caret_ == 0) return;
    const size_t from = previous_char(draft_, caret_);
    draft_.erase(from, caret_ - from);
    caret_ = from;
    edited();
}

void NameEditor::erase_next() {
    if (caret_ >= draft_.size()) return;
    draft_.erase(caret_, next_char(draft_, caret_) - caret_);
    edited();
}

void NameEditor::clear() {
    draft_.clear();
    caret_ = 0;
    edited();
}

void NameEditor::left() { caret_ = previous_char(draft_, caret_); }
void NameEditor::right() { caret_ = next_char(draft_, caret_); }

void NameEditor::refuse(std::string why, double now) {
    refusal_ = std::move(why);
    refusal_until_ = now + kRefusalSeconds;
}

void NameEditor::tick(double now) {
    if (!refusal_.empty() && now >= refusal_until_) refusal_.clear();
}

// ---------------------------------------------------------------- display.ini

void DisplayController::load() {
    const display::Loaded loaded = display::load(file_);
    log_ = loaded.log;
    if (!loaded.error.empty()) log_.push_back("display: " + loaded.error);
    settings_ = loaded.settings;
    moved_.reset();
    note_ = loaded.error.empty() ? std::string()
                                 : tr("settings.display_unreadable", "display.ini cannot be read ({why}): the game "
                                                                     "uses its defaults. Changing a setting here "
                                                                     "writes it anew.",
                                      {{"why", unreadable_reason(loaded.error, file_)}});
    error_.clear();
}

bool DisplayController::read_again() {
    const display::Loaded loaded = display::load(file_);
    if (!loaded.error.empty()) return false;
    note_.clear();
    if (loaded.settings == settings_) return false;
    settings_ = loaded.settings;
    moved_.reset();
    return true;
}

bool DisplayController::look(double now) {
    if (now < look_) return false;
    look_ = now + kLookSeconds;
    return read_again();
}

bool DisplayController::change(const display::Settings& wanted) {
    if (wanted == settings_) return true;
    std::string error;
    if (save_display(file_, wanted, &error)) {
        // (Said once, after the change that moved it.)
        moved_.reset();
        if (wanted.upscale_to != settings_.upscale_to && wanted.resolution != settings_.resolution)
            moved_ = wanted.upscale_to;
        settings_ = wanted;
        error_.clear();
        note_.clear(); // (the file is what is shown now)
        return true;
    }
    // (What is shown is what the game reads.)
    error_ = tr("settings.display_not_saved", "The display settings cannot be saved: {error}", {{"error", error}});
    return false;
}

bool DisplayController::set(std::string_view id, int value) {
    read_again();
    display::Settings wanted = settings_;
    if (id == "fullscreen")
        wanted.fullscreen = value != 0;
    else if (id == "input-delay")
        wanted.input_delay = value != 0;
    else if (id == "async-shaders")
        wanted.async_shaders = value != 0;
    else if (id == "precompile-shaders")
        wanted.precompile_shaders = value != 0;
    else if (id == "deep-snow")
        wanted.deep_snow = value != 0;
    else if (id == "select-models")
        wanted.select_models = value != 0;
    else if (id == "dlss5")
        wanted.dlss5 = value != 0;
    else if (id == "resolution" && value >= 0 && static_cast<size_t>(value) < std::size(display::kResolutions)) {
        wanted.resolution = display::kResolutions[value];
        wanted.upscale_to = target_for(wanted.resolution, wanted.upscale_to);
    } else if (id == "picture" && value >= 0 && static_cast<size_t>(value) < std::size(display::kPictures)) {
        wanted.picture = display::kPictures[value];
    } else if (id == "frame-rate" && value >= 0 && static_cast<size_t>(value) < std::size(display::kFrameRates)) {
        wanted.frame_rate = display::kFrameRates[value];
    } else if (id == "extra-frames" && value >= 0 && static_cast<size_t>(value) < std::size(display::kExtraFrames)) {
        wanted.extra_frames = display::kExtraFrames[value];
    } else if (id == "fighter-detail" && value >= 0 &&
               static_cast<size_t>(value) < std::size(display::kFighterDetails)) {
        wanted.fighter_detail = display::kFighterDetails[value];
    } else if (id == "ray-tracing" && value >= 0 && static_cast<size_t>(value) < std::size(display::kRayTracings)) {
        wanted.ray_tracing = display::kRayTracings[value];
    } else {
        return false;
    }
    return change(wanted);
}

bool DisplayController::set_upscaler(display::Upscaler upscaler) {
    read_again();
    display::Settings wanted = settings_;
    wanted.upscaler = upscaler;
    return change(wanted);
}

bool DisplayController::set_upscale_to(display::Resolution target) {
    read_again();
    display::Settings wanted = settings_;
    wanted.upscale_to = target;
    return change(wanted);
}

bool DisplayController::set_sharpness(uint32_t percent) {
    read_again();
    display::Settings wanted = settings_;
    wanted.sharpness = percent;
    return change(wanted);
}

bool DisplayController::performance() {
    read_again();
    // (With upscaling on, its target is still made from the 1280 x 720 drawn: every target is at least that.)
    display::Settings wanted = settings_;
    wanted.resolution = display::Resolution::k720;
    wanted.upscale_to = target_for(wanted.resolution, wanted.upscale_to);
    wanted.frame_rate = 60;
    return change(wanted);
}

#if defined(__ANDROID__)
bool DisplayController::graphics(GpuTier tier) {
    read_again();
    return change(with_graphics(settings_, tier));
}
#endif

display::Settings DisplayController::read() const { return display::load(file_).settings; }

std::string display_summary(const display::Settings& s) {
    return std::string("display.ini: fullscreen ") + (s.fullscreen ? "yes" : "no") + ", resolution " +
           std::string(display::name_of(s.resolution)) + ", frame rate " + std::to_string(s.frame_rate) +
           ", input delay " + (s.input_delay ? "yes" : "no") + ", shaders in the background " +
           (s.async_shaders ? "yes" : "no") + ", shaders prepared " + (s.precompile_shaders ? "yes" : "no") +
           ", picture " + std::string(display::name_of(s.picture)) + ", fighters' detail " +
           std::string(display::name_of(s.fighter_detail)) + ", deep snow " + (s.deep_snow ? "yes" : "no") +
           ", 3D fighters on select " + (s.select_models ? "yes" : "no") +
           ", upscaler " + std::string(display::name_of(s.upscaler)) + ", upscale to " +
           std::string(display::name_of(s.upscale_to)) + ", sharpness " + std::to_string(s.sharpness) +
           ", extra frames " + std::string(display::name_of(s.extra_frames)) + ", Neural Rendering " + (s.dlss5 ? "on" : "off") +
           ", ray tracing " + std::string(display::name_of(s.ray_tracing));
}

std::string upscale_to_why(const display::Settings& s) {
    return s.upscaler == display::Upscaler::kOff ? tr("settings.upscaling_off", "Upscaling is off.") : std::string();
}

std::string sharpness_why(const display::Settings& s) {
    if (std::string why = upscale_to_why(s); !why.empty()) return why;
    return display::is_fsr(s.upscaler) ? std::string() : tr("settings.sharpness_fsr_only", "Only FSR has this setting.");
}

std::string extra_frames_why(const display::Settings& s) {
    return s.frame_rate > 60 ? std::string() : tr("settings.no_extra_frames", "At 60 fps there are no extra frames.");
}

// ---------------------------------------------------------------- keyboard.ini

std::string us_key_label(int usage) {
    const Key* key = key_by_usage(usage);
    return key && key->typed ? std::string(key->name) : key_name(usage);
}

int usage_of_xkb(int keycode) {
    const Key* key = keycode >= 8 ? key_by_evdev(keycode - 8) : nullptr;
    return key ? key->usage : 0;
}

std::string KeyCapture::label(int usage) const {
    std::string text = label_ ? label_(usage) : std::string();
    return text.empty() ? us_key_label(usage) : text;
}

void KeyCapture::load() {
    stop();
    Keymap::Notes notes;
    keymap_ = store_.load(&notes);
    as_shown_ = notes.as_shown();
    note_.clear();
    error_.clear();
    if (!notes.error.empty()) {
        note_ = tr("settings.keyboard_unreadable", "keyboard.ini cannot be read ({why}): the game uses its default "
                                                   "keys, shown here. Choosing a key, or Restore Defaults, writes the "
                                                   "file anew.",
                   {{"why", notes.error}});
    } else if (!notes.shared.empty()) {
        std::string keys;
        for (size_t i = 0; i < notes.shared.size(); ++i) keys += (i ? "; " : "") + notes.shared[i];
        note_ = tr("settings.keyboard_shared", "keyboard.ini, changed by hand, gives a key to two inputs, which the "
                                               "game presses together ({keys}). Here each input has a key of its own: "
                                               "choosing a key, or Restore Defaults, saves them as shown.",
                   {{"keys", keys}});
    }
}

void KeyCapture::pick(int input, Device device, double now) {
    if (input < 0 || input >= kInputs) return;
    const bool again = picking_ == input;
    stop();
    if (again) return;
    picking_ = input;
    modifier_ = 0;
    pressed_since_.clear();
    taken_ = {false, "no key was taken yet"};
    // (Started from the pad: the keyboard's keys of that moment are not the player's choice.)
    keyboard_from_ = device == Device::kPad ? now + kIgnoreAfterPad : now;
}

void KeyCapture::stop() {
    modifier_ = 0;
    if (picking_ < 0) return;
    const int input = picking_;
    picking_ = -1;
    // (A refusal's message goes with it.)
    if (const auto it = rows_.find(input); it != rows_.end() && it->second.tone == Tone::kError) rows_.erase(it);
}

bool KeyCapture::key_down(int usage, bool repeat, double now) {
    const bool fresh = held_.insert(usage).second;
    if (picking_ < 0) return false;
    // (The key that clicked the keycap, held, repeats: it is not taken.)
    if (repeat || !fresh) return true;
    if (now < keyboard_from_) return true;
    pressed_since_.insert(usage);
    // Ctrl, Shift, Alt or Super held with another key: a shortcut (Alt+Tab,
    // Ctrl+Q), the desktop's or the window's, not a key for the game.
    // Choosing stops, and the key goes on.
    if (std::any_of(held_.begin(), held_.end(), [&](int u) { return u != usage && u >= 224 && u <= 231; })) {
        stop();
        taken_ = {false, "choosing a key stopped: a shortcut"};
        return false;
    }
    // A modifier alone is taken once it is let go (pressed first, it may be
    // the start of a shortcut).
    if (modifier_key(usage)) {
        modifier_ = usage;
        return true;
    }
    take(usage, now);
    return true;
}

void KeyCapture::key_up(int usage, double now) {
    held_.erase(usage);
    // (A key let go that was pressed before choosing started is not taken.)
    const bool ours = pressed_since_.erase(usage) > 0;
    if (modifier_ != usage) return;
    modifier_ = 0;
    if (picking_ >= 0 && ours) take(usage, now);
}

void KeyCapture::take(int usage, double now) {
    const int input = picking_;
    if (input < 0) {
        taken_ = {false, "no key is being chosen"};
        return;
    }
    if (usage == kEscape) {
        stop();
        taken_ = {false, "cancelled with Esc"};
        return;
    }
    const Keymap before = keymap_;
    const Keymap::Bound bound =
        key_by_usage(usage) ? keymap_.bind(input, usage) : Keymap::Bound{false, -1, "This key cannot be used"};
    if (!bound.ok) {
        note_row(input, key_refusal(usage, bound.why), Tone::kError, false, kRefusalSeconds, now);
        taken_ = {false, bound.why};
        return;
    }
    picking_ = -1;
    modifier_ = 0;
    if (!save(before)) {
        taken_ = {false, error_};
        return;
    }
    rows_.erase(input); // (an older message of its own is not about this key: gone)
    std::string text = std::string(inputs()[input].full) + " is " + label(usage);
    if (bound.swapped >= 0) {
        note_row(bound.swapped, tr("settings.swapped_with", "Swapped with {input}", {{"input", input_full(inputs()[input])}}),
                 Tone::kOk, true, kSwappedSeconds, now);
        text += std::string(", swapped with ") + inputs()[bound.swapped].full;
    }
    taken_ = {true, text};
}

void KeyCapture::restore(double now) {
    stop();
    const Keymap before = keymap_;
    keymap_.reset();
    if (!save(before)) return;
    // (The rows that changed show it for a moment.)
    for (int i = 0; i < kInputs; ++i) {
        if (before.key(i) != keymap_.key(i)) note_row(i, "", Tone::kNormal, true, kRestoredSeconds, now);
    }
}

bool KeyCapture::save(const Keymap& before) {
    std::string error;
    if (store_.save(keymap_, &error)) {
        error_.clear();
        as_shown_ = true; // (the file is what is shown now)
        note_.clear();
        return true;
    }
    // (What is shown is what the game has.)
    keymap_ = before;
    error_ = tr("settings.keys_not_saved", "The keys cannot be saved: {error}", {{"error", error}});
    return false;
}

void KeyCapture::note_row(int input, std::string text, Tone tone, bool flash, double seconds, double now) {
    rows_[input] = RowNote{std::move(text), tone, flash, now + seconds};
}

void KeyCapture::tick(double now) {
    for (auto it = rows_.begin(); it != rows_.end();) {
        it = it->second.until <= now ? rows_.erase(it) : std::next(it);
    }
}

// ---------------------------------------------------------------- the page

namespace {

SettingRow setting(std::string id, ActionKind kind, std::string name, std::string about, bool on) {
    SettingRow r;
    r.name = name;
    r.about = about;
    r.control.id = std::move(id);
    r.control.kind = kind;
    r.control.checked = on;
    r.control.describe.title = std::move(name);
    r.control.describe.state = kind == ActionKind::kSwitch ? (on ? tr("common.on", "On") : tr("common.off", "Off"))
                                                           : std::string();
    r.control.describe.explain = std::move(about);
    return r;
}

Line warning_note(const std::string& text) {
    Line l = note_line(Icon::kWarning, text, true);
    return l;
}

struct FolderText {
    const char* key;
    std::string name, hint;
};
std::vector<FolderText> folder_texts() {
    return {
        {"source", tr("folders.source", "Wii U archive"), tr("folders.source_hint", "Your European Wii U .wua with update v16")},
        {"title", tr("folders.title", "Extracted Wii U title"),
         tr("folders.title_hint", "For development imports, instead of an installed game")},
        {"install", tr("folders.install", "Installation folder"),
         tr("folders.install_hint", "Where Set Up Game installs the game")},
        {"data", tr("folders.data", "Data folder"),
         tr("folders.data_hint", "Settings, logs and saves: its name ends in TTT2Ultimate")},
        {"packs", tr("folders.packs", "Fighter packs"), tr("folders.packs_hint", "The characters added to the game")},
        {"saves", tr("folders.saves", "Save files"), tr("folders.saves_hint", "The game's saves")},
        {"tools", tr("folders.tools", "Build tools"),
         tr("folders.tools_hint", "The compiler and libraries Set Up Game downloads")},
    };
}

// The on-screen keyboard for typing the name with a pad: digits, letters, - and ., Shift and Delete, then Cancel,
// Space and Done (every row ten key widths).
std::vector<std::vector<NameKey>> name_keys(bool shifted) {
    const auto key = [](std::string id, std::string label, int span = 1) {
        NameKey k;
        k.key.id = std::move(id);
        k.key.label = label;
        k.key.describe.title = std::move(label);
        k.span = span;
        return k;
    };
    std::vector<std::vector<NameKey>> rows;
    for (const std::string_view line : {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm."}) {
        std::vector<NameKey> row;
        if (line == "zxcvbnm.") row.push_back(key("name:shift", tr("name.shift", "Shift")));
        for (const char c : line) {
            const char shown = shifted && c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
            row.push_back(key("name-key:" + std::string(1, c), std::string(1, shown)));
        }
        if (line == "zxcvbnm.") row.push_back(key("name:backspace", tr("name.delete", "Delete")));
        rows.push_back(std::move(row));
    }
    rows.push_back({key("name:cancel", tr("common.cancel", "Cancel"), 2), key("name:space", tr("name.space", "Space"), 5),
                    key("name:done", tr("name.done", "Done"), 3)});
    rows.back().back().key.primary = true;
    return rows;
}

} // namespace

bool dlss5_broken(const Facts& facts) {
    return facts.dlss5_check.state == Dlss5Check::State::kKnown && facts.dlss5_check.folder == "broken";
}

namespace {

// With DLSS 5 on and extra frames drawn, the game stays at 60 (the network's picture cannot be drawn between).
std::string dlss5_drawn_note(const display::Settings& s) {
    if (!s.dlss5 || s.frame_rate <= 60 || s.extra_frames != display::ExtraFrames::kDrawn) return {};
    return tr("settings.dlss5_drawn", "With Neural Rendering on, the game stays at 60 fps while Extra frames is Drawn: choose "
                                      "Generated for {rate} fps.",
              {{"rate", std::to_string(s.frame_rate)}});
}

// Why this PC cannot run DLSS 5, from what the game says of it.
std::string dlss5_cannot(const Caps& caps, const Dlss5Check& c) {
    const std::string gpu = c.gpu.empty() ? tr("settings.dlss5_other_gpu", "another graphics card") : c.gpu;
    if (c.reason == "vendor" || c.reason == "architecture")
        return tr("settings.dlss5_no_gpu", "Neural Rendering is not supported on this PC: it needs an RDNA 4 card (AMD Radeon RX 9000 series), and this "
                                           "PC has {gpu}.",
                  {{"gpu", gpu}});
    if (c.reason == "driver" && caps.windows)
        return tr("settings.dlss5_driver_windows", "The graphics driver is too old for Neural Rendering: it needs AMD Software "
                                                   "{need} or newer, and this PC has {driver}.",
                  {{"need", c.need}, {"driver", c.driver}});
    if (c.reason == "driver")
        return tr("settings.dlss5_driver_linux", "The graphics driver is too old for Neural Rendering: it needs Mesa {need} or "
                                                 "newer, and this PC has {driver}.",
                  {{"need", c.need}, {"driver", c.driver}});
    if (c.reason == "system")
        return tr("dlss5.only_x86_64", "Neural Rendering needs an RDNA 4 card (AMD Radeon RX 9000 series) in an x86-64 PC with Linux or Windows.");
    return tr("settings.dlss5_feature", "The graphics driver lacks something Neural Rendering needs: {what}", {{"what", c.text}});
}

// Remove Neural Rendering and Remove FSR 4: there as long as any of their files are, whatever state those are in and
// whether or not this PC can use them; greyed while the game or a task runs.
SettingRow remove_made_row(const Facts& facts, Made what) {
    const bool fsr4 = what == Made::kFsr4;
    const std::string label = fsr4 ? tr("settings.remove_fsr4", "Remove FSR 4")
                                   : tr("settings.remove_dlss5", "Remove Neural Rendering");
    SettingRow row = setting(
        fsr4 ? "remove-fsr4" : "remove-dlss5", ActionKind::kButton, label,
        fsr4 ? tr("settings.remove_fsr4_about", "Deletes the files Get FSR 4 made and downloaded, to free their space. It "
                                                "asks first.")
             : tr("settings.remove_dlss5_about", "Turns Neural Rendering off and deletes the files Get Neural Rendering made "
                                                 "and downloaded, to free their space. It asks first."),
        false);
    row.control.label = label;
    const fs::path& folder = fsr4 ? facts.fsr4.folder : facts.dlss5.folder;
    row.control.describe.path = path_utf8(folder);
    const std::string where = tr("settings.remove_where", "The files are in {folder}.", {{"folder", shown_path(folder)}});
    row.notes.push_back(text_line(where, Tone::kDim, true));
    row.control.describe.more.push_back(where);
    const std::string why =
        facts.game_running ? tr("settings.remove_game_runs", "The game is running: quit it first.")
        : facts.task       ? tr("settings.remove_task_runs", "Another task is running: wait for it to end.")
                           : std::string();
    if (!why.empty()) {
        row.control.enabled = false;
        row.control.why = why;
        row.control.describe.why = why;
    }
    return row;
}

// Ray tracing (display.ini's ray_tracing): Off, Low or High, greyed with the reason where the installed game says this
// PC's card cannot (--dlss5-check says both; on a phone the app's GPU check: gpu_report_answer). Off unless the player
// turns it on; on, it can always be changed. (A game that gives no answer: a choice all the same, for the game itself
// then keeps its own light where the card cannot.) A phone's row is an experiment, and says how slow it is before it is
// turned on.
SettingRow ray_tracing_row(const Facts& facts, const display::Settings& s) {
    const Dlss5Check& c = facts.dlss5_check;
    using State = Dlss5Check::State;
    const bool on = s.ray_tracing != display::RayTracing::kOff;
    SettingRow row = setting("ray-tracing", ActionKind::kChoice, tr("settings.ray_tracing", "Ray tracing"),
                             tr("settings.ray_tracing_about",
                                "Lights the fights with rays from the lamps, fires and sky each stage shows, in place of the "
                                "game's own light: real shadows, and colours that reach the fighters. High also traces the "
                                "light of more lamps and the shade where things meet; Low is a little faster."),
                             false);
    row.control.choices = {tr("settings.off", "Off"), tr("settings.ray_tracing_low", "Low"), tr("settings.ray_tracing_high", "High")};
    row.control.chosen = static_cast<int>(s.ray_tracing);
    row.control.describe.state = row.control.choices[static_cast<size_t>(row.control.chosen)];
    const auto note = [&row](const std::string& text, Tone tone) {
        row.notes.push_back(text_line(text, tone, true));
        row.control.describe.more.push_back(text);
    };
    std::string why;
    if (c.state == State::kNotAsked || (c.state == State::kKnown && c.rays < 0))
        why = tr("settings.ray_tracing_older_game", "Ray tracing needs this launcher's version of the game: update the game first.");
    else if (c.state == State::kAsking)
        why = facts.caps.phone ? tr("settings.ray_tracing_checking_phone", "Checking whether this phone can run it…")
                               : tr("settings.dlss5_checking", "Checking whether this PC can run it…");
    else if (c.state == State::kKnown && c.rays == 0 && facts.caps.phone)
        why = tr("settings.ray_tracing_cannot_phone",
                 "Ray tracing does not work on this phone: {gpu} or its driver lacks {what}.",
                 {{"gpu", c.gpu.empty() ? tr("settings.ray_tracing_this_gpu_phone", "the graphics chip") : c.gpu},
                  {"what", c.rays_lack}});
    else if (c.state == State::kKnown && c.rays == 0)
        why = tr("settings.ray_tracing_cannot", "Ray tracing does not work on this PC: {gpu} or its driver lacks {what}.",
                 {{"gpu", c.gpu.empty() ? tr("settings.ray_tracing_this_gpu", "the graphics card") : c.gpu}, {"what", c.rays_lack}});
    if (!why.empty() && !on) {
        row.control.enabled = false;
        row.control.why = why;
        row.control.describe.why = why;
    } else if (!why.empty()) {
        note(why, Tone::kWarning);
    }
    if (facts.caps.windows || facts.caps.phone) row.mark = tr("settings.experimental", "Experimental");
    if (facts.caps.phone) {
        // (Its cost first, wherever it can be turned on; what was measured on phones belongs at that text's end.)
        if (row.control.enabled)
            note(tr("settings.ray_tracing_cost_phone",
                    "Very hard work even for the fastest phones: expect far fewer frames a second (about 12 on a Snapdragon "
                    "8 Gen 3), a hot phone and a battery that empties quickly. Try Low first, and lower the Resolution."),
                 Tone::kWarning);
        note(tr("settings.ray_tracing_tested_phone",
                "Made on a Linux PC with a Radeon RX 9060 XT; on phones it is an experiment. If something looks wrong, "
                "turn it off."),
             Tone::kDim);
        return row;
    }
    note(tr("settings.ray_tracing_tested", "Made and tested on Linux with a Radeon RX 9060 XT. Other graphics cards and Windows "
                                           "are untested: if something looks wrong, turn it off."),
         facts.caps.windows ? Tone::kWarning : Tone::kDim);
    if (on)
        note(s.upscaler == display::Upscaler::kOff
                 ? tr("settings.ray_tracing_cost_native", "Hard work for the graphics card, and much more so without Upscaling: turn "
                                                          "Upscaling on if the game slows down.")
                 : tr("settings.ray_tracing_cost", "Hard work for the graphics card: with FSR 3, a Radeon RX 9060 XT holds 60 fps at "
                                                   "2560 × 1440 on Linux."),
             s.upscaler == display::Upscaler::kOff ? Tone::kWarning : Tone::kDim);
    return row;
}

// DLSS 5 (display.ini's dlss5), greyed with its reason where the installed game says this PC cannot run it; under it,
// where it can, Get Neural Rendering, and Remove Neural Rendering while its files are there. Off unless the player
// turns it on. Windows: experimental, which both rows say under their names.
void dlss5_rows(std::vector<SettingRow>& rows, const Facts& facts, const display::Settings& s) {
    const Dlss5Files& f = facts.dlss5;
    const Dlss5Check& c = facts.dlss5_check;
    using State = Dlss5Check::State;
    // (The marker file of a game that runs is only its start.)
    const bool stopped = f.stopped && !facts.game_running;
    const bool broken = dlss5_broken(facts), ready = f.ready && !broken;
    const bool cannot = c.state == State::kKnown && !c.ok;
    const bool on = s.dlss5 && !stopped;
    SettingRow row = setting("dlss5", ActionKind::kSwitch, "Neural Rendering (DLSS 5)",
                             tr("settings.dlss5_about",
                                "Reworks the picture of the fight with the network of NVIDIA's DLSS 5, for more natural light "
                                "and depth. Here it runs on RDNA 4 cards only (AMD Radeon RX 9000 series). Off unless you turn it on."),
                             on);
    const auto note = [&row](const std::string& text, Tone tone) {
        row.notes.push_back(text_line(text, tone, true));
        row.control.describe.more.push_back(text);
    };
    std::string why;
    if (cannot)
        why = dlss5_cannot(facts.caps, c);
    else if (c.state == State::kNotAsked)
        why = tr("settings.dlss5_older_game", "Neural Rendering needs this launcher's version of the game: update the game first.");
    else if (c.state == State::kAsking)
        why = tr("settings.dlss5_checking", "Checking whether this PC can run it…");
    else if (!ready)
        why = tr("settings.dlss5_get_first", "Its files are not on this PC yet: Get Neural Rendering, below, makes them.");
    // (On, it can always be turned off, whatever the PC says by now.)
    if (!why.empty() && !on) {
        row.control.enabled = false;
        row.control.why = why;
        row.control.describe.why = why;
    } else if (!why.empty()) {
        note(why, Tone::kWarning);
    }
    if (stopped)
        note(tr("settings.dlss5_stopped", "Neural Rendering was turned off because the game stopped while starting it. Turn it on to "
                                          "try again; if the game stops again, leave it off."),
             Tone::kWarning);
    const std::string experimental =
        facts.caps.windows ? tr("settings.dlss5_experimental", "Experimental on Windows: it was made and tested on "
                                                               "Linux, and may not work.")
                           : std::string();
    const std::string mark = facts.caps.windows ? tr("settings.experimental", "Experimental") : std::string();
    row.mark = mark;
    if (!experimental.empty()) note(experimental, Tone::kWarning);
    note(facts.caps.windows
             ? tr("settings.dlss5_needs_windows",
                  "Needs an RDNA 4 card (AMD Radeon RX 9000 series) with AMD Software 25.10.2 or newer, and your own nvngx_dlssnr.dll, version "
                  "310.9.16 or 310.8.0, from a game with DLSS 5.")
             : tr("settings.dlss5_needs_linux",
                  "Needs an RDNA 4 card (AMD Radeon RX 9000 series) with Mesa 26.2 or newer, and your own nvngx_dlssnr.dll, version 310.9.16 or "
                  "310.8.0, from a game with DLSS 5."),
         Tone::kDim);
    note(tr("settings.dlss5_origin", "It runs through DLSSNR-AMD, a community project: neither AMD nor NVIDIA makes or "
                                     "supports it. NVIDIA licenses its file for use with its own graphics cards."),
         Tone::kDim);
    if (on) {
        note(tr("settings.dlss5_cost", "Hard work for the graphics card: a Radeon RX 9060 XT just holds 60 fps at 2560 × "
                                       "1440 on Linux."),
             Tone::kDim);
        if (const std::string stays = dlss5_drawn_note(s); !stays.empty()) {
            note(stays, Tone::kWarning);
        } else {
            note(tr("settings.dlss5_frames", "With it, the game draws 60 pictures a second. For more, Extra frames must be "
                                             "Generated, not Drawn."),
                 Tone::kDim);
        }
    }
    rows.push_back(row);
    const auto remove = [&] {
        if (f.there) rows.push_back(remove_made_row(facts, Made::kDlss5));
    };
    if (cannot || c.state == State::kNotAsked || c.state == State::kAsking) return remove();

    const std::string label = !ready       ? tr("settings.get_dlss5", "Get Neural Rendering")
                              : !f.current ? tr("settings.update_dlss5", "Update Neural Rendering")
                                           : tr("settings.get_dlss5_again", "Get Neural Rendering Again");
    const bool update = ready && !f.current;
    SettingRow get =
        setting("get-dlss5", ActionKind::kButton, label,
                update ? tr("settings.update_dlss5_about",
                            "Builds the plugin again for this version of the game. The network's files stay: your "
                            "nvngx_dlssnr.dll is not needed.")
                       : tr("settings.get_dlss5_about",
                            "First you choose your nvngx_dlssnr.dll. Then the launcher downloads the source of DLSSNR-AMD, "
                            "checks it, builds it on this PC and makes the network's files from your DLL, which stays as "
                            "it is. It takes a few minutes and about 300 MB."),
                false);
    get.control.label = label;
    get.control.describe.path = path_utf8(f.folder);
    const std::string have =
        broken ? tr("settings.dlss5_broken", "Neural Rendering's files in {folder} are damaged: get them again.",
                    {{"folder", shown_path(f.folder)}})
        : !f.ready   ? tr("settings.dlss5_missing", "Neural Rendering's files are not on this PC yet.")
        : !f.current ? tr("settings.dlss5_outdated", "The plugin in {folder} is older than this launcher: until it is "
                                                     "updated, the game may run without Neural Rendering.",
                          {{"folder", shown_path(f.folder)}})
                     : tr("settings.dlss5_ready", "Neural Rendering's files are in {folder}.", {{"folder", shown_path(f.folder)}});
    get.notes.push_back(text_line(have, broken || update ? Tone::kWarning : Tone::kDim, true));
    get.control.describe.more.push_back(have);
    if (!experimental.empty()) {
        get.mark = mark;
        get.notes.push_back(text_line(experimental, Tone::kWarning, true));
        get.control.describe.more.push_back(experimental);
    }
    rows.push_back(get);
    remove();
}

// With Improved chosen: the fighters added before there were improved models, which the game draws as with Standard
// until they are updated, here or (their game not here) on the computer with the games.
std::vector<std::string> without_improved(const Facts& facts) {
    long long here = 0, elsewhere = 0;
    if (facts.status) {
        for (const Fighter& f : facts.status->fighters) {
            if (!f.added() || f.improved) continue;
            here += f.update_pack;
            elsewhere += f.reexport;
        }
    }
    std::vector<std::string> notes;
    if (here > 0)
        notes.push_back(trn("settings.fighter_detail_update", here,
                            "{n} fighter has no improved model yet and looks as with Standard: update them under "
                            "Fighters.",
                            "{n} fighters have no improved models yet and look as with Standard: update them under "
                            "Fighters."));
    if (elsewhere > 0)
        notes.push_back(trn("settings.fighter_detail_reexport", elsewhere,
                            "{n} fighter has no improved model yet and looks as with Standard: update them on the "
                            "computer with the games, export them to a file again there, then import that file here.",
                            "{n} fighters have no improved models yet and look as with Standard: update them on the "
                            "computer with the games, export them to a file again there, then import that file here."));
    return notes;
}

} // namespace

SettingsView settings_view(const Facts& facts, const SettingsInput& in) {
    SettingsView v;
    const bool installed = facts.install.state == InstallState::kInstalled;
    // Game: the player's name, the language and the transformation (game.ini) and the input delay (display.ini). As the display's, when the game is
    // installed (Windows: also before).
    if (in.game && (installed || facts.caps.windows)) {
        const GameController& g = *in.game;
        if (!g.error().empty()) v.game_notes.push_back(text_line(g.error(), Tone::kError));
        if (!g.note().empty()) v.game_notes.push_back(warning_note(g.note()));
        if (!g.language_note().empty()) v.game_notes.push_back(warning_note(g.language_note()));
        const std::string& name = g.shown();
        // The game's own name in its language, where the launcher's font can draw it.
        const std::string own(game_ini::own_name(g.language()));
        SettingRow player = setting("player-name", ActionKind::kEntry, tr("settings.player_name", "Player name"),
                                    tr("settings.player_name_about", "The name the game shows for you, in place of "
                                                                     "Player."),
                                    false);
        player.control.label = name;
        player.control.placeholder = own.empty() ? tr("settings.name_placeholder", "Game's own") : own;
        player.control.describe.state = !name.empty() ? name
                                        : own.empty() ? tr("settings.name_own", "The game's own (Player in English)")
                                                      : tr("settings.name_own_is", "{name} (the game's own)",
                                                           {{"name", own}});
        const std::string rule =
            tr("common.two_sentences", "{first} {second}",
               {{"first", game_ini::name_rule()},
                {"second", tr("settings.name_empty", "Left empty, the game's own name in its language (Player in "
                                                     "English).")}});
        player.notes.push_back(text_line(rule, Tone::kDim, true));
        player.control.describe.more.push_back(rule);
        v.game.push_back(player);
        // The language of the game's texts: its languages each by its own name, the one the game will show chosen.
        SettingRow language = setting("language", ActionKind::kChoice, tr("settings.language", "Language"),
                                      tr("settings.language_about", "The game's texts and menus show in this "
                                                                    "language."),
                                      false);
        for (const cafe::host::game::Language& l : cafe::host::game::kLanguages) {
            const i18n::Language* own_name = i18n::find_language(l.code);
            language.control.choices.push_back(std::string(own_name ? own_name->name : l.name));
        }
        const cafe::host::game::Language* chosen = cafe::host::game::find_language(g.language());
        language.control.chosen = chosen ? static_cast<int>(chosen - std::begin(cafe::host::game::kLanguages)) : 0;
        language.control.describe.state = language.control.choices[static_cast<size_t>(language.control.chosen)];
        v.game.push_back(language);
        v.game.push_back(setting("tag-transforms", ActionKind::kSwitch,
                                 tr("settings.tag_transforms", "Transform instead of tagging"),
                                 tr("settings.tag_transforms_about",
                                    "Jin, Devil Jin and Angel Jin are one man: with two of them in a team, Tag "
                                    "transforms one into the other, as quickly as a tag and open to a hit for as long. "
                                    "Off, they tag like every team, as on the Wii U."),
                                 g.tag_transforms()));
        if (in.display) {
            const DisplayController& d = *in.display;
            // (display.ini's: what is said of it goes with its setting here too.)
            if (!d.error().empty()) v.game_notes.push_back(text_line(d.error(), Tone::kError));
            if (!d.note().empty()) v.game_notes.push_back(warning_note(d.note()));
            v.game.push_back(setting("input-delay", ActionKind::kSwitch, tr("settings.input_delay", "Input delay"),
                                     tr("settings.input_delay_about",
                                        "Two frames between a button press and the game acting on it, as on the Wii "
                                        "U. Practice's own Input Delay works either way."),
                                     d.settings().input_delay));
        }
        // The on-screen gamepad (game.ini's touch_gamepad): Automatic, Always or Off.
        SettingRow touch =
            setting("touch-gamepad", ActionKind::kChoice, tr("settings.touch_gamepad", "On-screen gamepad"),
                    tr("settings.touch_gamepad_about",
                       "Buttons drawn over the game, to play by touch. Automatic: shown while no "
                       "controller is in use; a controller's press hides them, a touch brings them "
                       "back."),
                    false);
        touch.control.choices = {tr("settings.touch_gamepad_auto", "Automatic"),
                                 tr("settings.touch_gamepad_always", "Always"), tr("settings.off", "Off")};
        touch.control.chosen = g.touch_gamepad();
        touch.control.describe.state = touch.control.choices[static_cast<size_t>(g.touch_gamepad())];
        v.game.push_back(touch);
        if (in.name && in.name->editing()) {
            const NameEditor& e = *in.name;
            NameEditView edit;
            edit.draft = e.draft();
            edit.caret = e.caret();
            edit.placeholder = player.control.placeholder;
            edit.count = std::to_string(char_count(e.draft())) + "/" + std::to_string(game_ini::kNameMost);
            edit.refusal = e.refusal();
            edit.rule = rule;
            edit.shifted = e.shifted();
            edit.keys = name_keys(e.shifted());
            v.name_edit = std::move(edit);
        }
    }
    // The game's settings: when it is installed (Windows: also before, its files are in the data folder).
    if (in.display && (installed || facts.caps.windows)) {
        const DisplayController& d = *in.display;
        const display::Settings& s = d.settings();
        if (!d.error().empty()) v.display_notes.push_back(text_line(d.error(), Tone::kError));
        if (!d.note().empty()) v.display_notes.push_back(warning_note(d.note()));
#if !defined(__ANDROID__) // (Android: the game's activity has the whole screen always)
        v.display.push_back(setting("fullscreen", ActionKind::kSwitch, tr("settings.fullscreen", "Fullscreen"),
                                    tr("settings.fullscreen_about", "Start the game fullscreen. F11 switches it in the "
                                                                    "game."),
                                    s.fullscreen));
#else
        // Android: the resolution and 120 fps together, as measured on phones (a fight on an Adreno 618: 22 ms of
        // GPU time a frame at 1280 x 720, 17 at 960 x 540); chosen for the GPU at the first start (with_graphics).
        SettingRow graphics = setting("graphics", ActionKind::kChoice, tr("settings.graphics", "Graphics"),
                                      tr("settings.graphics_about",
                                         "Low: 960 × 540 at 60 fps, for the slowest phones. Medium: 1280 × 720 at 60 "
                                         "fps. High: the screen's size, up to 1920 × 1080, with 120 fps. Each draws "
                                         "added fighters reduced; Low and Medium leave the deep snow off. The first "
                                         "start chooses one for this phone's GPU."),
                                      false);
        graphics.control.choices = {tr("settings.graphics_low", "Low"), tr("settings.graphics_medium", "Medium"),
                                    tr("settings.graphics_high", "High")};
        if (const std::optional<GpuTier> tier = graphics_of(s)) {
            graphics.control.chosen = static_cast<int>(*tier);
            graphics.control.describe.state = graphics.control.choices[static_cast<size_t>(*tier)];
        } else {
            graphics.control.chosen = -1; // (the resolution or the frame rate changed on its own)
            graphics.control.label = tr("settings.graphics_own", "Your own");
            graphics.control.describe.state = graphics.control.label;
        }
        v.display.push_back(graphics);
#endif
        SettingRow resolution = setting("resolution", ActionKind::kChoice, tr("settings.resolution", "Resolution"),
                                        tr("settings.resolution_about", "The size the game draws at; the picture is "
                                                                        "scaled to the window or the screen."),
                                        false);
        for (const display::Resolution r : display::kResolutions)
            resolution.control.choices.push_back(resolution_label(r));
        resolution.control.chosen = static_cast<int>(
            std::find(std::begin(display::kResolutions), std::end(display::kResolutions), s.resolution) -
            std::begin(display::kResolutions));
        if (resolution.control.chosen < static_cast<int>(resolution.control.choices.size())) {
            resolution.control.describe.state = resolution.control.choices[resolution.control.chosen];
        }
        const bool upscaling = s.upscaler != display::Upscaler::kOff;
        const auto row_note = [](SettingRow& row, const std::string& note) {
            if (note.empty()) return;
            row.notes.push_back(text_line(note, Tone::kDim, true));
            row.control.describe.more.push_back(note);
        };
        // (Upscale to moved up with the change just made: said where the focus is, and on its own row.)
        const std::string moved =
            upscaling && d.moved()
                ? tr("settings.upscale_moved", "Upscale to moved up to {size}: it is never below Resolution.",
                     {{"size", resolution_label(*d.moved())}})
                : std::string();
        row_note(resolution, upscaling ? upscaled_automatic_note(s, in.monitors) : automatic_note(in.monitors));
        row_note(resolution, moved);
        v.display.push_back(resolution);
        // Upscaling (display.ini's upscaler): the game draws at Resolution and AMD's FSR makes the picture at Upscale
        // to's size. FSR 4 where Caps::fsr4 offers it (else the game uses FSR 3: it says why in its log). Handhelds
        // and phones: Snapdragon GSR 1 and 2 (Caps::gsr), with words of its own.
        const bool gsr = facts.caps.gsr;
        SettingRow upscaler = setting("upscaler", ActionKind::kChoice, tr("settings.upscaler", "Upscaling"),
                                      gsr ? tr("settings.upscaler_about_gsr1",
                                               "The game draws at Resolution's size, and the upscaler makes the picture "
                                               "at Upscale to's size, with the HUD and menus drawn at that size: "
                                               "sharper than Resolution alone, for little of the graphics chip's time.")
                                          : tr("settings.upscaler_about",
                                         "AMD FidelityFX Super Resolution (FSR): the game draws at Resolution's size "
                                         "and FSR makes a sharp picture of it at Upscale to's size. For a slower "
                                         "graphics card, or a large screen."),
                                      false);
        const std::vector<display::Upscaler> upscalers = upscaler_choices(facts.caps.upscalers(), s.upscaler);
        for (const display::Upscaler u : upscalers) upscaler.control.choices.push_back(upscaler_label(u));
        upscaler.control.chosen =
            static_cast<int>(std::find(upscalers.begin(), upscalers.end(), s.upscaler) - upscalers.begin());
        upscaler.control.describe.state = upscaler_label(s.upscaler);
        row_note(upscaler, facts.caps.fsr4_get
                               ? tr("settings.upscaler_fsr4_linux",
                                    "FSR 3 works on any graphics card. FSR 4 needs an AMD Radeon RX 9000 or 7000 (RX "
                                    "6000 too) and AMD's own files, which run here through ffx-vk-linux, a library "
                                    "from outside this project: with FSR 4 chosen, Get FSR 4 downloads both and builds "
                                    "the library on this PC. On other cards the game uses FSR 3.")
                           : facts.caps.fsr4
                               ? tr("settings.upscaler_fsr4",
                                    "FSR 3 works on any graphics card. FSR 4 needs an AMD Radeon RX 9000 or 7000 (RX "
                                    "6000 too) and AMD's own files, which Set Up Game and Update download; on other "
                                    "cards the game uses FSR 3.")
                           : gsr && !facts.caps.fsr3
                               ? tr("settings.upscaler_gsr_only",
                                    "Snapdragon GSR 2 makes smooth edges from several frames: the better picture. GSR "
                                    "1 takes less time, but sharpens the jagged edges of a small Resolution too. Both "
                                    "(Qualcomm's Game Super Resolution) work on any phone's graphics chip, not only on "
                                    "Snapdragon's.")
                           : gsr
                               ? tr("settings.upscaler_gsr_fsr3",
                                    "Snapdragon GSR 2 makes smooth edges from several frames. GSR 1 takes less time, "
                                    "but sharpens the jagged edges of a small Resolution too. FSR 3 takes far longer "
                                    "than both: on a handheld, drawing at the full size can be faster. FSR 4 is "
                                    "offered on Windows and x86-64 Linux.")
                               : tr("settings.upscaler_fsr3_only",
                                    "FSR 3 works on any graphics card. FSR 4 (AMD Radeon RX 9000, 7000 and 6000) is "
                                    "offered on Windows and x86-64 Linux: here the game uses FSR 3."));
        v.display.push_back(upscaler);
        // Linux x86-64 with FSR 4 chosen: Get FSR 4, its own row under Upscaling (AMD's files and ffx-vk-linux, built
        // here; again to update them to this launcher's pins, or to make them anew). A row, as Windows' Performance:
        // keys and a pad reach it as every row (Left and Right on Upscaling change Upscaling).
        if (facts.caps.fsr4_get && s.upscaler == display::Upscaler::kFsr4) {
            const Fsr4Files& f = facts.fsr4;
            const std::string label = !f.ready     ? tr("settings.get_fsr4", "Get FSR 4")
                                      : !f.current ? tr("settings.update_fsr4", "Update FSR 4")
                                                   : tr("settings.get_fsr4_again", "Get FSR 4 Again");
            SettingRow get = setting("get-fsr4", ActionKind::kButton, label,
                                     tr("settings.get_fsr4_about",
                                        "Downloads AMD's FSR 4 files and ffx-vk-linux, checks each file against the "
                                        "launcher's list, and builds the library with this PC's compiler and CMake "
                                        "(the task says what to install first when something is missing)."),
                                     false);
            get.control.label = label;
            get.control.describe.path = path_utf8(f.folder);
            row_note(get, !f.ready     ? tr("settings.fsr4_missing", "FSR 4's files are not on this PC yet: until Get "
                                                                     "FSR 4 puts them there, the game uses FSR 3.")
                          : !f.current ? tr("settings.fsr4_outdated", "This launcher builds a newer FSR 4 than the one "
                                                                      "in {folder}: Update FSR 4 makes it.",
                                            {{"folder", shown_path(f.folder)}})
                                       : tr("settings.fsr4_ready", "FSR 4's files are in {folder}.",
                                            {{"folder", shown_path(f.folder)}}));
            v.display.push_back(get);
        }
        // (Its files, whatever Upscaling is on now.)
        if (facts.caps.fsr4_get && facts.fsr4.there) v.display.push_back(remove_made_row(facts, Made::kFsr4));
        // Upscale to (display.ini's upscale_to): only targets at least Resolution's size; greyed while it is off.
        SettingRow target = setting("upscale-to", ActionKind::kChoice, tr("settings.upscale_to", "Upscale to"),
                                    gsr && !facts.caps.fsr3
                                        ? tr("settings.upscale_to_about_phone",
                                             "The size of the picture you see, the HUD and menus with it. Automatic: "
                                             "the screen's size, up to 1920 × 1080, and Resolution's Automatic then "
                                             "draws at half of it (960 × 540 for 1920 × 1080).")
                                    : gsr
                                        ? tr("settings.upscale_to_about_gsr1",
                                             "The size of the picture you see, the HUD and menus with it, and the "
                                             "window's. Automatic: the display's size, and Resolution's Automatic then "
                                             "draws at half of it (960 × 540 for 1920 × 1080).")
                                        : tr("settings.upscale_to_about",
                                       "The size FSR makes the picture at, and the window's. Automatic: the "
                                       "display's size, and Resolution's Automatic then draws at half of it (960 × "
                                       "540 for 1920 × 1080)."),
                                    false);
        const std::vector<display::Resolution> targets = upscale_target_choices(s.resolution, s.upscale_to);
        for (const display::Resolution t : targets) target.control.choices.push_back(resolution_label(t));
        target.control.chosen = static_cast<int>(std::find(targets.begin(), targets.end(), s.upscale_to) - targets.begin());
        target.control.describe.state = resolution_label(s.upscale_to);
        row_note(target, upscale_target_note(in.monitors));
        row_note(target, moved);
        if (const std::string why = upscale_to_why(s); !why.empty()) {
            target.control.enabled = false;
            target.control.why = why;
            target.control.describe.why = why;
        }
        v.display.push_back(target);
#if !defined(__ANDROID__) // (a phone's game has no FSR)
        // Sharpening (display.ini's sharpness): FSR's own, in steps; greyed while upscaling is off, or not FSR's.
        SettingRow sharp = setting("sharpness", ActionKind::kChoice, tr("settings.sharpness", "Sharpening"),
                                   tr("settings.sharpness_about", "How much FSR sharpens its picture. More brings out "
                                                                  "fine detail, but also makes edges harder."),
                                   false);
        const std::vector<uint32_t> steps = sharpness_choices(s.sharpness);
        for (const uint32_t percent : steps) sharp.control.choices.push_back(sharpness_label(percent));
        sharp.control.chosen = static_cast<int>(std::find(steps.begin(), steps.end(), s.sharpness) - steps.begin());
        sharp.control.describe.state = sharpness_label(s.sharpness);
        if (const std::string why = sharpness_why(s); !why.empty()) {
            sharp.control.enabled = false;
            sharp.control.why = why;
            sharp.control.describe.why = why;
        }
        v.display.push_back(sharp);
#endif
        if (facts.caps.ray_tracing) v.display.push_back(ray_tracing_row(facts, s));
        if (facts.caps.dlss5) dlss5_rows(v.display, facts, s);
        // (On a screen of another shape than 16:9: the game's picture fills it, the HUD 16:9 in its middle.)
        SettingRow picture = setting("picture", ActionKind::kChoice, tr("settings.picture", "Picture"),
                                     tr("settings.picture_about",
                                        "On a screen that is not 16:9 (ultrawide, 16:10, a phone): Fill the screen "
                                        "draws the game across all of it, with the HUD and menus staying 16:9 in the "
                                        "middle; 16:9 keeps black bars."),
                                     false);
        picture.control.choices = {tr("settings.picture_fill", "Fill the screen"), tr("settings.picture_16x9", "16:9")};
        picture.control.chosen = static_cast<int>(
            std::find(std::begin(display::kPictures), std::end(display::kPictures), s.picture) -
            std::begin(display::kPictures));
        if (picture.control.chosen < static_cast<int>(picture.control.choices.size())) {
            picture.control.describe.state = picture.control.choices[picture.control.chosen];
        }
        v.display.push_back(picture);
        // Frame rate (display.ini's frame_rate): the title's 60, or more with extra frames between.
        SettingRow fps = setting("frame-rate", ActionKind::kChoice, tr("settings.frame_rate", "Frame rate"),
                                 tr("settings.frame_rate_about",
                                    "Pictures shown each second. The game itself runs at 60; above that, extra frames "
                                    "between its own make motion smoother on a fast display."),
                                 false);
        for (const uint32_t rate : display::kFrameRates) fps.control.choices.push_back(frame_rate_label(rate));
        fps.control.chosen = static_cast<int>(
            std::find(std::begin(display::kFrameRates), std::end(display::kFrameRates), s.frame_rate) -
            std::begin(display::kFrameRates));
        fps.control.describe.state = frame_rate_label(s.frame_rate);
        row_note(fps, refresh_note(in.monitors, s.frame_rate));
        const std::string dlss5_stays = facts.caps.dlss5 ? dlss5_drawn_note(s) : std::string();
        const auto row_warning = [](SettingRow& row, const std::string& note) {
            if (note.empty()) return;
            row.notes.push_back(text_line(note, Tone::kWarning, true));
            row.control.describe.more.push_back(note);
        };
        row_warning(fps, dlss5_stays);
        v.display.push_back(fps);
#if !defined(__ANDROID__)
        // Extra frames (display.ini's extra_frames): how the frames between are made. Greyed while there are none.
        SettingRow extra = setting("extra-frames", ActionKind::kChoice, tr("settings.extra_frames", "Extra frames"),
                                   tr("settings.extra_frames_about",
                                      "How the frames between the game's own 60 are made."),
                                   false);
        for (const display::ExtraFrames f : display::kExtraFrames)
            extra.control.choices.push_back(extra_frames_label(f));
        extra.control.chosen = static_cast<int>(
            std::find(std::begin(display::kExtraFrames), std::end(display::kExtraFrames), s.extra_frames) -
            std::begin(display::kExtraFrames));
        extra.control.describe.state = extra_frames_label(s.extra_frames);
        // (What the one chosen costs and gives, as measured: docs/ARCHITECTURE.md, Frame generation.)
        if (s.extra_frames == display::ExtraFrames::kDrawn) {
            const std::string cost = tr("settings.extra_frames_drawn_cost",
                                        "Costs performance: the game draws the stage again for each extra frame, more "
                                        "work for the graphics card and the processor the higher the frame rate.");
            extra.notes.push_back(text_line(cost, Tone::kWarning, true));
            extra.control.describe.more.push_back(cost);
            row_note(extra, tr("settings.extra_frames_drawn_gives",
                               "The sharpest picture. The camera and the stage move smoothly; the fighters stay at 60."));
        } else {
            row_note(extra, tr("settings.extra_frames_fsr_gives",
                               "AMD's FSR 3 makes them from the finished pictures. The fighters move smoothly too, but the "
                               "picture is softer and hits can show ghosts."));
            row_note(extra, tr("settings.extra_frames_fsr_cost",
                               "Less work for the processor. For the graphics card, less than Drawn at 240 fps with "
                               "upscaling, but more at 120 fps without it, and far more on integrated graphics."));
        }
        row_warning(extra, dlss5_stays);
        if (const std::string why = extra_frames_why(s); !why.empty()) {
            extra.control.enabled = false;
            extra.control.why = why;
            extra.control.describe.why = why;
        }
        v.display.push_back(extra);
#endif
        // (Added fighters draw 2-4 times a stock fighter's vertices; reduced takes off those that can go within
        // 1 mm of their shape: title/fighter_detail.h. Improved: the sharper models their packs hold beside the
        // others, title/improved_models.h.)
        SettingRow detail = setting("fighter-detail", ActionKind::kChoice,
                                    tr("settings.fighter_detail", "Added fighters' detail"),
                                    tr("settings.fighter_detail_about",
                                       "Reduced draws the fighters you added (from Tekken 7, Tekken 8 and others) "
                                       "with lighter models, leaving out only detail that cannot be seen: for "
                                       "phones whose graphics chip is the limit. Improved draws them sharper, with "
                                       "larger textures and finer models, and takes more graphics memory and disk "
                                       "space. Moves and hits stay exactly the same."),
                                    false);
        detail.control.choices = {tr("settings.fighter_detail_reduced", "Reduced"),
                                  tr("settings.fighter_detail_standard", "Standard"),
                                  tr("settings.fighter_detail_improved", "Improved")};
        detail.control.chosen = static_cast<int>(
            std::find(std::begin(display::kFighterDetails), std::end(display::kFighterDetails), s.fighter_detail) -
            std::begin(display::kFighterDetails));
        if (detail.control.chosen < static_cast<int>(detail.control.choices.size())) {
            detail.control.describe.state = detail.control.choices[static_cast<size_t>(detail.control.chosen)];
        }
        if (s.fighter_detail == display::FighterDetail::kImproved) {
            for (const std::string& note : without_improved(facts)) row_warning(detail, note);
        }
        v.display.push_back(detail);
        // (Arctic Dream's: title/snow_field.cpp. Phones: off unless Graphics is High.)
        v.display.push_back(setting("deep-snow", ActionKind::kSwitch, tr("settings.deep_snow", "Deep snow"),
                                    tr("settings.deep_snow_about",
                                       "Arctic Dream's snow lies deep, and the fighters' steps and falls push "
                                       "through it. Off: the stage's flat snow, as on the Wii U."),
                                    s.deep_snow));
        // (The select screen's: title/select_models.cpp.)
        v.display.push_back(setting("select-models", ActionKind::kSwitch,
                                    tr("settings.select_models", "3D Fighters on Select"),
                                    tr("settings.select_models_about",
                                       "The fighters you pick stand on the select and VS screens as 3D models, with "
                                       "their taunt. Off: their pictures only, as on the Wii U."),
                                    s.select_models));
        v.display.push_back(setting("async-shaders", ActionKind::kSwitch,
                                    tr("settings.async_shaders", "Shaders in the background"),
                                    tr("settings.async_shaders_about",
                                       "The first time something is shown, it may appear a few frames late instead of "
                                       "the game stopping for a moment while its shader is made."),
                                    s.async_shaders));
        v.display.push_back(setting("precompile-shaders", ActionKind::kSwitch,
                                    tr("settings.precompile", "Prepare shaders before playing"),
#if !defined(__ANDROID__)
                                    tr("settings.precompile_about",
                                       "Play first makes ready the shaders the game has used on this PC so far, so "
                                       "that it does not stop for them again, for instance after a graphics driver "
                                       "or game update. What it has never shown yet is still made the first time."),
#else
                                    tr("settings.precompile_about_phone",
                                       "Play first makes ready the shaders the game has used on this phone so far, "
                                       "so that it does not stop for them again, for instance after a game update. "
                                       "Off: the game makes them in the background as it starts. What it has never "
                                       "shown yet is still made the first time."),
#endif
                                    s.precompile_shaders));
        if (facts.caps.performance_preset) {
            SettingRow p = setting("performance", ActionKind::kButton, tr("settings.performance", "Performance"),
                                   tr("settings.performance_about", "1280 × 720 at 60 fps: for a slower graphics card."),
                                   false);
            p.control.label = tr("settings.use", "Use");
            v.display.push_back(p);
        }
        if (facts.windows.data_problem == "name") {
            const std::string why = tr("settings.data_name", "The data folder must end in TTT2Ultimate so the game and "
                                                             "launcher share settings.");
            for (auto [notes, rows] : {std::pair{&v.display_notes, &v.display}, std::pair{&v.game_notes, &v.game}}) {
                if (rows->empty()) continue;
                notes->insert(notes->begin(), text_line(why, Tone::kError));
                for (SettingRow& r : *rows) {
                    r.control.enabled = false;
                    r.control.why = why;
                    r.control.describe.why = why;
                }
            }
            v.name_edit.reset();
        }
    }

    if (in.keys && (installed || facts.caps.windows)) {
        const KeyCapture& k = *in.keys;
        if (!k.error().empty()) v.keys_notes.push_back(text_line(k.error(), Tone::kError));
        if (!k.note().empty()) v.keys_notes.push_back(warning_note(k.note()));
        for (int i = 0; i < kInputs; ++i) {
            const Input& input = inputs()[i];
            const std::string group = input_text(input.group), full = input_full(input);
            if (v.groups.empty() || v.groups.back().id != input.group) v.groups.push_back({group, input.group, {}});
            KeyRow r;
            r.input = input.id;
            r.name = input_text(input.name);
            r.full = full;
            const std::string label = k.label(k.keymap().key(i));
            r.keycap.id = std::string("key:") + input.id;
            r.keycap.kind = ActionKind::kKeycap;
            r.keycap.checked = k.picking() == i;
            const std::string press = tr("keys.press", "Press a key…");
            r.keycap.label = r.keycap.checked ? press : label;
            r.keycap.tooltip = tr("keys.change", "Change the key for {input}", {{"input", full}});
            r.keycap.describe.title = full;
            r.keycap.describe.state = r.keycap.checked ? press : label;
            r.keycap.describe.explain =
                r.keycap.checked
                    ? tr("keys.press_for", "Press the key for {input}, or Esc to keep {key}.", {{"input", full}, {"key", label}})
                    : r.keycap.tooltip;
            if (const auto it = k.row_notes().find(i); it != k.row_notes().end()) {
                r.note = it->second.text;
                r.note_tone = it->second.tone;
                r.flash = it->second.flash;
                if (!r.note.empty()) r.keycap.describe.more.push_back(r.note);
            }
            v.groups.back().rows.push_back(r);
        }
        Action restore;
        restore.id = "restore-keys";
        restore.label = tr("keys.restore", "Restore Defaults");
        restore.enabled = k.restorable();
        restore.why = restore.enabled ? "" : tr("keys.restore_why", "The keys are the default ones.");
        restore.describe.title = restore.label;
        restore.describe.why = restore.why;
        v.keys_actions.push_back(restore);
        if (facts.caps.windows) {
            Action open;
            open.id = "open-keyboard-file";
            open.label = tr("keys.open_file", "Open keyboard.ini");
            open.flat = true;
            open.describe.title = open.label;
            v.keys_actions.push_back(open);
        }
    }

    if (facts.caps.folders) {
        v.folders_shown = true;
        for (const FolderText& f : folder_texts()) {
            FolderRow r;
            r.key = f.key;
            r.name = f.name;
            r.hint = f.hint;
            const auto it = facts.windows.folders.find(f.key);
            r.value = it != facts.windows.folders.end() ? it->second : "";
            r.browse.id = std::string("folder:") + f.key;
            r.browse.label = tr("folders.browse", "Browse…");
            r.browse.describe.title = f.name;
            r.browse.describe.explain = f.hint;
            r.browse.describe.path = r.value;
            v.folders.push_back(r);
        }
        Action save;
        save.id = "save-folders";
        save.label = tr("folders.save", "Save Folders");
        save.primary = true;
        save.enabled = !facts.task;
        save.why = facts.task ? tr("folders.save_why", "Wait for the task to end before changing folders.") : "";
        save.describe.title = save.label;
        save.describe.why = save.why;
        v.folders_actions.push_back(save);
        if (!in.folders_note.empty()) v.folders_notes.push_back(text_line(in.folders_note, Tone::kOk, true));
    }

    // The launcher's own (new).
    SettingRow sounds = setting("sounds", ActionKind::kSwitch, tr("settings.sounds", "Sounds"),
                                tr("settings.sounds_about", "Short sounds when moving between and choosing items."),
                                in.launcher.sounds);
    SettingRow motion = setting("reduce-motion", ActionKind::kSwitch, tr("settings.reduce_motion", "Reduce motion"),
                                tr("settings.reduce_motion_about", "No moving backgrounds, and pages change without "
                                                                   "sliding."),
                                in.launcher.reduce_motion);
    SettingRow prompts = setting("prompts", ActionKind::kChoice, tr("settings.prompts", "Button prompts"),
                                 tr("settings.prompts_about", "The buttons the prompts show: those of the last device "
                                                              "used, or always these."),
                                 false);
    for (const char* p : kPrompts)
        prompts.control.choices.push_back(std::string_view(p) == "Automatic" ? tr("settings.automatic", "Automatic")
                                                                             : std::string(p));
    prompts.control.chosen =
        std::clamp(in.launcher.prompts, 0, static_cast<int>(prompts.control.choices.size()) - 1);
    prompts.control.describe.state = prompts.control.choices[static_cast<size_t>(prompts.control.chosen)];
    SettingRow text = setting("text-size", ActionKind::kChoice, tr("settings.text_size", "Text size"),
                              tr("settings.text_size_about", "How large this launcher's text is."), false);
    for (const int size : kTextSizes) {
        text.control.choices.push_back(std::to_string(size) + " %");
        if (size == in.launcher.text_size) text.control.chosen = static_cast<int>(text.control.choices.size()) - 1;
    }
    if (text.control.chosen >= 0) text.control.describe.state = text.control.choices[text.control.chosen];
    // The launcher's language: the system's (the default) or one of i18n.h's, each by its own name.
    SettingRow language = setting("launcher-language", ActionKind::kChoice, tr("settings.launcher_language", "Language"),
                                  tr("settings.launcher_language_about",
                                     "The language of this launcher's texts. System: the one your system shows, when "
                                     "the launcher has it, else English."),
                                  false);
    language.control.choices.push_back(tr("settings.system_language", "System ({language})",
                                          {{"language", i18n::find_language(i18n::system_language())->name}}));
    language.control.chosen = 0;
    for (const i18n::Language& l : i18n::kLanguages) {
        language.control.choices.emplace_back(l.name);
        if (in.launcher.language == l.code) language.control.chosen = static_cast<int>(language.control.choices.size()) - 1;
    }
    language.control.describe.state = language.control.choices[static_cast<size_t>(language.control.chosen)];
    v.launcher = {language, sounds, motion, prompts, text};
    return v;
}

} // namespace launcher::model
