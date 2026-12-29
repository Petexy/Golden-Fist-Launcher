#include "host/window.h"
#if defined(__ANDROID__)
#include "host/fast_cores.h"

#include <jni.h>
#endif
#if defined(_WIN32)
#include "gpu/vulkan/loader.h"
#endif

#include "cafe/input.h"
#include "cafe/runtime.h"
#include "gpu/gpu.h"
#include "gpu/nr_panel.h"
#include "gpu/overlay.h"
#include "host/display_settings.h"
#include "host/keymap.h"
#include "host/touch_pad_look.h"
#include "host/valve_hid.h"
#include "host/valve_hid_gamepad.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

namespace cafe::host {
namespace {

SDL_Window* g_window = nullptr;
std::atomic<uint32_t> g_width{1280}, g_height{720};
std::atomic<uint32_t> g_display_width{1280}, g_display_height{720};
std::atomic<float> g_display_refresh{60.0f};
std::atomic<float> g_window_refresh{60.0f};
std::atomic<bool> g_fullscreen{false};    // the window is (what the desktop said last)
std::atomic<int> g_fullscreen_wanted{-1}; // request_fullscreen(): 1 yes, 0 no, -1 nothing asked

// A display's current refresh rate, as exactly as SDL knows it.
float refresh_of(SDL_DisplayID display) {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display);
    if (mode == nullptr) return 0.0f;
    if (mode->refresh_rate_denominator) {
        return static_cast<float>(double(mode->refresh_rate_numerator) / mode->refresh_rate_denominator);
    }
    return mode->refresh_rate;
}

// The window's display: it moves with the window (and its mode may change).
void update_window_refresh() {
    const SDL_DisplayID display = g_window ? SDL_GetDisplayForWindow(g_window) : 0;
    const float hz = display ? refresh_of(display) : 0.0f;
    if (hz > 0.0f) g_window_refresh = hz;
}

// The keyboard's keys (host/keymap.h): the player's from keyboard.ini, read
// again when the launcher's Settings change it, so new keys apply at once.
// Main thread only.
keymap::Keys g_keymap = keymap::default_keys();
std::optional<keymap::Watcher> g_keymap_file;

// The keymap's numbers are SDL's scancodes: the defaults are these keys.
static_assert(keymap::kKeyCount == SDL_SCANCODE_COUNT);
constexpr SDL_Scancode kDefaultKeys[] = {
    SDL_SCANCODE_W,      SDL_SCANCODE_S,         SDL_SCANCODE_A,    SDL_SCANCODE_D,     // D-pad
    SDL_SCANCODE_I,      SDL_SCANCODE_K,         SDL_SCANCODE_J,    SDL_SCANCODE_L,     // X, B, Y, A
    SDL_SCANCODE_H,      SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_U,    SDL_SCANCODE_O,     // L, R, ZL, ZR
    SDL_SCANCODE_UP,     SDL_SCANCODE_DOWN,      SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, // left stick
    SDL_SCANCODE_RETURN, SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_HOME,                     // +, -, HOME
};
static_assert([] {
    for (size_t i = 0; i < keymap::kInputCount; ++i) {
        if (keymap::kInputs[i].default_key != kDefaultKeys[i]) return false;
    }
    return std::size(kDefaultKeys) == keymap::kInputCount;
}());
static_assert(keymap::kReserved ==
              std::array<uint16_t, 4>{SDL_SCANCODE_F11, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_LGUI, SDL_SCANCODE_RGUI});

void reload_keymap() {
    if (!g_keymap_file) return;
    const std::optional<keymap::Loaded> loaded = g_keymap_file->reload();
    if (!loaded) return;
    for (const std::string& line : loaded->log) std::fprintf(stderr, "ttt2: %s\n", line.c_str());
    g_keymap = loaded->keys;
}

// Gamepads by button position: the Wii U's A is on the right, B at the bottom.
struct PadButton {
    SDL_GamepadButton button;
    uint32_t vpad;
};
constexpr PadButton kPadButtons[] = {
    {SDL_GAMEPAD_BUTTON_EAST, os::vpad::kA},           {SDL_GAMEPAD_BUTTON_SOUTH, os::vpad::kB},
    {SDL_GAMEPAD_BUTTON_NORTH, os::vpad::kX},          {SDL_GAMEPAD_BUTTON_WEST, os::vpad::kY},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, os::vpad::kUp},       {SDL_GAMEPAD_BUTTON_DPAD_DOWN, os::vpad::kDown},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, os::vpad::kLeft},   {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, os::vpad::kRight},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, os::vpad::kL},  {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, os::vpad::kR},
    {SDL_GAMEPAD_BUTTON_START, os::vpad::kPlus},       {SDL_GAMEPAD_BUTTON_BACK, os::vpad::kMinus},
    {SDL_GAMEPAD_BUTTON_GUIDE, os::vpad::kHome},       {SDL_GAMEPAD_BUTTON_LEFT_STICK, os::vpad::kStickL},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, os::vpad::kStickR},
};

// ------------------------------------------------------------ controller kind

std::atomic<Controller> g_controller{Controller::kOther};
bool g_controller_fixed = false;
bool g_controller_used = false; // a button or stick moved: added pads no longer count
std::function<void(Controller)> g_controller_callback;
// A device: the keyboard (0: SDL's gamepad ids never are) or a gamepad.
constexpr SDL_JoystickID kKeyboard = 0;
constexpr SDL_JoystickID kScripted = ~SDL_JoystickID{0}; // TTT2_INPUT_SCRIPT's pad (update_input)
SDL_JoystickID g_last_used = kKeyboard; // the device with the latest input
constexpr SDL_JoystickID kTouchPad = 0x80000000u; // the on-screen gamepad (update_input; SDL's ids count up from 1)

Controller kind_of(SDL_JoystickID id) {
    switch (SDL_GetGamepadTypeForID(id)) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5: return Controller::kPlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return Controller::kNintendo;
    default: return Controller::kOther;
    }
}

// The keyboard, as the window's key events tell it. Steam controllers also
// type (Steam's desktop layout, or the controller's own keyboard mode: A is
// Enter, which is the Wii U's Plus here, opening the pause menu while the
// same press is the gamepad's button): keys from a keyboard whose name says
// it is a controller's are left out.
std::array<bool, SDL_SCANCODE_COUNT> g_keys{};

bool controller_keyboard(SDL_KeyboardID id) {
    const char* name = id ? SDL_GetKeyboardNameForID(id) : nullptr;
    if (name == nullptr) return false;
    const std::string n = name;
    return n.find("Steam Controller") != std::string::npos || n.find("Steam Deck") != std::string::npos ||
           n.find("Valve Software") != std::string::npos;
}

void note_key(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode < SDL_SCANCODE_COUNT && !controller_keyboard(event.key.which)) {
            g_keys[event.key.scancode] = event.type == SDL_EVENT_KEY_DOWN;
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: g_keys.fill(false); break;
    default: break;
    }
}

// Neural rendering's test panel (gpu/nr_panel.h), where there is one: F10,
// the arrows while it is open, and F9 for its ray traced light. True: the key is the panel's, the game
// does not get it. An arrow held as it opens is let go in the game; one
// pressed in it stays the panel's until it is let go, also when it closes.
bool panel_key(const SDL_Event& event) {
    namespace panel = gpu::nr_panel;
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) panel::release_all();
    static std::array<bool, 4> taken{};
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) taken.fill(false);
    if ((event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) || !panel::ready() ||
        controller_keyboard(event.key.which)) {
        return false;
    }
    constexpr std::array<SDL_Scancode, 4> kArrows{SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT};
    const bool down = event.type == SDL_EVENT_KEY_DOWN;
    if (event.key.scancode == SDL_SCANCODE_F10) {
        if (down && !event.key.repeat) {
            panel::toggle();
            for (const SDL_Scancode a : kArrows) g_keys[a] = false;
        }
        return true;
    }
    if (event.key.scancode == SDL_SCANCODE_F9 && panel::has_rays()) {
        if (down && !event.key.repeat) panel::flip_rays();
        return true;
    }
    for (size_t i = 0; i < kArrows.size(); ++i) {
        if (event.key.scancode != kArrows[i]) continue;
        const auto key = static_cast<panel::Key>(i);
        if (!down) {
            if (std::exchange(taken[i], false)) panel::release(key);
            return false; // (let go in the game too, if it had it)
        }
        if (taken[i]) return true; // (held: the panel's own clock repeats it)
        if (!panel::open()) return false;
        if (!event.key.repeat) {
            taken[i] = true;
            panel::press(key);
        }
        return true;
    }
    return false;
}

// TTT2_FIGHT_KEYS="300:F10,320:Down,330:Right/30" (tests of the panel): keys
// by SDL's names, pressed once the title shows that battle frame, for so
// many of its frames (default 4), as if they came from the window.
void test_keys() {
    struct Press {
        uint32_t frame, frames;
        SDL_Scancode key;
        bool down = false, done = false;
    };
    static std::vector<Press> presses = [] {
        std::vector<Press> v;
        for (const char* at = std::getenv("TTT2_FIGHT_KEYS"); at != nullptr && *at != '\0';) {
            unsigned frame = 0, frames = 4;
            char name[24] = "";
            if (std::sscanf(at, "%u:%23[^,/]/%u", &frame, name, &frames) >= 2) {
                if (const SDL_Scancode key = SDL_GetScancodeFromName(name); key != SDL_SCANCODE_UNKNOWN) {
                    v.push_back({frame, frames, key});
                }
            }
            at = std::strchr(at, ',');
            if (at) ++at;
        }
        return v;
    }();
    const uint32_t shown = gpu::shown_fight_frame();
    for (Press& p : presses) {
        if (p.done || shown < p.frame) continue;
        if (p.down && shown < p.frame + p.frames) continue;
        SDL_Event event{};
        event.type = p.down ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN;
        event.key.scancode = p.key;
        event.key.down = !p.down;
        p.done = p.down;
        p.down = !p.down;
        if (!panel_key(event)) note_key(event);
    }
}

void set_controller(Controller kind) {
    if (g_controller_fixed || g_controller.exchange(kind) == kind) return;
    if (g_controller_callback) g_controller_callback(kind);
}

// Which controller the player picked up: the one with the latest input; a
// pad plugged in counts until anything is pressed.
void note_controller(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!g_controller_used) {
            g_last_used = event.gdevice.which;
            set_controller(kind_of(event.gdevice.which));
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        g_controller_used = true;
        g_last_used = event.gbutton.which;
        set_controller(kind_of(event.gbutton.which));
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (std::abs(event.gaxis.value) > 16000) {
            g_controller_used = true;
            g_last_used = event.gaxis.which;
            set_controller(kind_of(event.gaxis.which));
        }
        break;
    case SDL_EVENT_KEY_DOWN:
        if (controller_keyboard(event.key.which)) break;
        g_controller_used = true;
        g_last_used = kKeyboard;
        set_controller(Controller::kOther);
        break;
    default: break;
    }
}

float axis(SDL_Gamepad* pad, SDL_GamepadAxis a) {
    const float v = SDL_GetGamepadAxis(pad, a) / 32767.0f;
    return std::fabs(v) < 0.15f ? 0.0f : std::clamp(v, -1.0f, 1.0f);
}

// ------------------------------------------------------------ players

// A device and what it holds.
struct DeviceState {
    SDL_JoystickID id;
    os::GamepadState state;
};

std::function<bool(bool)> g_own_check;
bool g_own = false;                                          // players have controllers of their own
std::array<std::optional<SDL_JoystickID>, kControllers> g_owners; // the device that took each controller
std::vector<SDL_JoystickID> g_plus_held;                     // devices holding + at the last update
std::optional<std::array<std::optional<Device>, kControllers>> g_fixed_devices; // TTT2_DEVICES
std::function<void()> g_devices_callback;
std::mutex g_devices_mutex;
std::array<std::optional<Device>, kControllers> g_devices{Device::kKeyboard};

Device device_of(SDL_JoystickID id) {
    if (id == kKeyboard) return Device::kKeyboard;
    switch (kind_of(id)) {
    case Controller::kPlayStation: return Device::kPlayStation;
    case Controller::kNintendo: return Device::kNintendo;
    case Controller::kOther: break;
    }
    return Device::kXbox;
}

// The devices on the title's controllers, for the pictures of them.
void update_devices() {
    std::array<std::optional<Device>, kControllers> devices{};
    if (g_fixed_devices) {
        devices = *g_fixed_devices;
    } else {
        devices[0] = device_of(g_owners[0].value_or(g_last_used));
        for (size_t c = 1; c < kControllers; ++c) {
            if (g_owners[c]) devices[c] = device_of(*g_owners[c]);
        }
    }
    {
        std::lock_guard lock(g_devices_mutex);
        if (devices == g_devices) return;
        g_devices = devices;
    }
    if (g_devices_callback) g_devices_callback();
}

void merge(os::GamepadState& into, const os::GamepadState& state) {
    into.buttons |= state.buttons;
    into.left_x = std::clamp(into.left_x + state.left_x, -1.0f, 1.0f);
    into.left_y = std::clamp(into.left_y + state.left_y, -1.0f, 1.0f);
    into.right_x = std::clamp(into.right_x + state.right_x, -1.0f, 1.0f);
    into.right_y = std::clamp(into.right_y + state.right_y, -1.0f, 1.0f);
}

// A press of + by another device this soon after one took a controller
// takes none: the same press, as a controller that shows as two devices
// (Steam's virtual gamepad beside the one it stands for) gives it.
constexpr auto kSamePress = std::chrono::milliseconds(100);
std::chrono::steady_clock::time_point g_last_taken{};

void trace_players(const char* what) {
    static const bool trace = std::getenv("TTT2_TRACE_PLAYERS") != nullptr;
    if (!trace) return;
    std::string owners;
    for (size_t c = 0; c < kControllers; ++c) {
        owners += c ? ", " : "";
        owners += g_owners[c] ? (*g_owners[c] == kKeyboard ? std::string("keyboard")
                                                           : "gamepad " + std::to_string(*g_owners[c]))
                              : std::string("-");
    }
    std::fprintf(stderr, "ttt2: players: %s (%s; GamePad, Pro Controllers: %s)\n", what,
                 g_own ? "own controllers" : "all on the GamePad", owners.c_str());
}

// Who drives which of the title's controllers, from the devices' states.
void assign(const std::vector<DeviceState>& devices) {
    const bool joined = std::any_of(g_owners.begin(), g_owners.end(), [](const auto& o) { return o.has_value(); });
    if (const bool own = g_own_check && g_own_check(joined); own != g_own) {
        g_own = own;
        g_owners = {};
        trace_players(g_own ? "a mode for several players" : "a mode for one");
    }
    const auto present = [&](SDL_JoystickID id) {
        return std::any_of(devices.begin(), devices.end(), [&](const DeviceState& d) { return d.id == id; });
    };
    for (auto& owner : g_owners) {
        if (owner && !present(*owner)) {
            owner.reset();
            trace_players("a device left");
        }
    }
    const auto now = std::chrono::steady_clock::now();
    std::vector<SDL_JoystickID> plus_held;
    for (const DeviceState& d : devices) {
        if (!(d.state.buttons & os::vpad::kPlus)) continue;
        plus_held.push_back(d.id);
        const bool pressed = std::find(g_plus_held.begin(), g_plus_held.end(), d.id) == g_plus_held.end();
        if (!g_own || !pressed || std::find(g_owners.begin(), g_owners.end(), d.id) != g_owners.end()) continue;
        const auto free = std::find(g_owners.begin(), g_owners.end(), std::nullopt);
        if (free == g_owners.end() || now - g_last_taken < kSamePress) continue;
        *free = d.id;
        g_last_taken = now;
        trace_players("a device joined");
    }
    g_plus_held = std::move(plus_held);

    os::GamepadState gamepad{};
    std::array<std::optional<os::GamepadState>, os::kProControllers> pro{};
    for (const DeviceState& d : devices) {
        const auto owned = std::find(g_owners.begin(), g_owners.end(), d.id);
        if (owned == g_owners.begin()) {
            gamepad = d.state;
        } else if (owned != g_owners.end()) {
            pro[static_cast<size_t>(owned - g_owners.begin()) - 1] = d.state;
        } else if (!g_owners[0]) {
            merge(gamepad, d.state);
        }
    }
    // The title offers VS Battle and Pair Play only with another controller
    // connected than the GamePad: each device beyond one keeps a Pro
    // Controller connected, idle until a device takes it.
    size_t connected = std::min(devices.size() - 1, size_t{os::kProControllers});
    for (size_t c = 1; c < kControllers; ++c) {
        if (g_owners[c]) connected = std::max(connected, c);
    }
    for (size_t c = 0; c < connected; ++c) {
        if (!pro[c]) pro[c] = os::GamepadState{};
    }
    os::set_gamepad_state(gamepad);
    os::set_pro_controller_states(pro);
    update_devices();
}

// ------------------------------------------------------------ the touch screen

std::function<TouchScreen()> g_touch_check;
std::function<void(const std::optional<TouchCursor>&)> g_touch_cursor;
std::mutex g_picture_mutex;
touch::Rect g_picture{};                // where the last image's 16:9 box was shown (note_picture)
touch::Rect g_whole{};                  // and all of it
int32_t g_extent_w = 0, g_extent_h = 0; // in a swapchain of this size; 0: none shown yet
std::atomic<uint32_t> g_image_h{0};     // the images' own height (note_image_height)

// ------------------------------------------------------------ the on-screen gamepad

touch_pad::Mode g_pad_mode = touch_pad::Mode::kOff;
touch_pad::Pad g_pad;
bool g_pad_hidden = false; // Automatic: a controller is in use
bool g_pad_used = false;   // touched once: a device from then on

bool pad_on() { return g_pad_mode != touch_pad::Mode::kOff; }

bool pad_shown() {
    return g_pad_mode == touch_pad::Mode::kAlways || (g_pad_mode == touch_pad::Mode::kAuto && !g_pad_hidden);
}

bool pad_owns_player() { return std::find(g_owners.begin(), g_owners.end(), kTouchPad) != g_owners.end(); }

// A key the game is played with (keyboard.ini's): its press counts as a
// controller's (not a phone's volume key, say).
bool game_key(SDL_Scancode key) {
    for (size_t i = 0; i < keymap::kInputCount; ++i) {
        if (g_keymap[i] == key) return true;
    }
    return false;
}

// Window pixels a millimetre: the screen's own dpi where the app measured
// it (TTT2_SCREEN_DPI: Android's DisplayMetrics) and it is about what the
// system's scale says (some phones report a wrong one), else the scale's
// (160 dpi at 1 on Android, 96 elsewhere).
float pad_px_per_mm() {
    static float cached = 0.0f;
    if (cached > 0.0f) return cached;
    const SDL_DisplayID display = g_window ? SDL_GetDisplayForWindow(g_window) : SDL_GetPrimaryDisplay();
    float scale = display ? SDL_GetDisplayContentScale(display) : 0.0f;
    if (!(scale > 0.0f)) scale = 1.0f;
#if defined(__ANDROID__)
    const float guess = 160.0f * scale;
#else
    const float guess = 96.0f * scale;
#endif
    const char* measured = std::getenv("TTT2_SCREEN_DPI");
    const float dpi = measured ? static_cast<float>(std::atof(measured)) : 0.0f;
    const bool plausible = dpi > 0.0f && std::fabs(dpi / guess - 1.0f) < 0.5f;
    cached = (plausible ? dpi : guess) / 25.4f;
    std::fprintf(stderr, "ttt2: on-screen gamepad: %.0f dpi (%s)\n", static_cast<double>(cached * 25.4f),
                 plausible  ? "the screen's"
                 : measured ? "the system's scale: the screen's own is implausible"
                            : "the system's scale");
    return cached;
}

#if defined(__ANDROID__)
// Android hands a view finger moves once a frame, bunched; while the pad is
// shown they come at once (GameActivity.setUnbufferedTouch:
// requestUnbufferedDispatch on SDL's surface).
void set_unbuffered_touch(bool on) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (env == nullptr || activity == nullptr) return;
    const jclass type = env->GetObjectClass(activity);
    const jmethodID method = env->GetMethodID(type, "setUnbufferedTouch", "(Z)V");
    if (method != nullptr) env->CallVoidMethod(activity, method, on ? JNI_TRUE : JNI_FALSE);
    if (env->ExceptionCheck()) env->ExceptionClear(); // (a game program newer than its app)
    env->DeleteLocalRef(type);
    env->DeleteLocalRef(activity);
}
#endif

void hide_pad(bool hidden) {
    if (g_pad_mode != touch_pad::Mode::kAuto || hidden == g_pad_hidden) return;
    if (hidden && pad_owns_player()) return; // (it plays in a session: kept for it)
    g_pad_hidden = hidden;
    if (hidden) g_pad.clear();
    std::fprintf(stderr, "ttt2: on-screen gamepad: %s\n", hidden ? "hidden (a controller is in use)" : "shown");
}

// The window's events for the pad: its fingers (direct touch screens only:
// not a touchpad's, not the mouse's); in Automatic, a controller's press
// (or a game key's) hides it, a touch shows it (and acts at once), and so
// does the last controller leaving.
void note_pad(const SDL_Event& event) {
    if (!pad_on()) return;
    switch (event.type) {
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: {
        if (event.tfinger.touchID == SDL_MOUSE_TOUCHID ||
            SDL_GetTouchDeviceType(event.tfinger.touchID) != SDL_TOUCH_DEVICE_DIRECT) {
            break;
        }
        const float x = event.tfinger.x * static_cast<float>(g_width.load());
        const float y = event.tfinger.y * static_cast<float>(g_height.load());
        const uint64_t finger = event.tfinger.fingerID;
        if (event.type == SDL_EVENT_FINGER_DOWN) {
            hide_pad(false);
            if (g_pad.down(finger, x, y)) {
                g_pad_used = g_controller_used = true;
                g_last_used = kTouchPad;
                set_controller(Controller::kOther);
            }
        } else if (event.type == SDL_EVENT_FINGER_MOTION) {
            g_pad.move(finger, x, y);
        } else {
            g_pad.up(finger);
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: hide_pad(true); break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (std::abs(event.gaxis.value) > 16000) hide_pad(true);
        break;
    case SDL_EVENT_KEY_DOWN:
        if (!event.key.repeat && !controller_keyboard(event.key.which) && game_key(event.key.scancode)) hide_pad(true);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED: {
        int left = 0;
        SDL_free(SDL_GetGamepads(&left));
        if (left == 0) hide_pad(false);
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST: g_pad.clear(); break;
    default: break;
    }
}

// The pad laid out on the picture as last shown (window pixels): for
// PAINT without its d-pad, whose tools are under it.
touch_pad::Rect pad_area() {
    touch::Rect whole;
    int32_t extent_w, extent_h;
    {
        std::lock_guard lock(g_picture_mutex);
        whole = g_whole;
        extent_w = g_extent_w;
        extent_h = g_extent_h;
    }
    const float w = static_cast<float>(g_width.load()), h = static_cast<float>(g_height.load());
    if (extent_w <= 0 || extent_h <= 0 || whole.w <= 0 || whole.h <= 0) return {0, 0, w, h};
    const float sx = w / static_cast<float>(extent_w), sy = h / static_cast<float>(extent_h);
    return {static_cast<float>(whole.x) * sx, static_cast<float>(whole.y) * sy, static_cast<float>(whole.w) * sx,
            static_cast<float>(whole.h) * sy};
}

void layout_pad(bool paint) {
    const touch_pad::Rect area = pad_area();
    touch_pad::Rect safe{};
    SDL_Rect r{};
    if (g_window != nullptr && SDL_GetWindowSafeArea(g_window, &r)) {
        const float d = SDL_GetWindowPixelDensity(g_window);
        safe = {static_cast<float>(r.x) * d, static_cast<float>(r.y) * d, static_cast<float>(r.w) * d,
                static_cast<float>(r.h) * d};
    }
    static touch_pad::Rect laid_area{-1, -1, -1, -1}, laid_safe{};
    static bool laid_paint = false;
    const auto same = [](const touch_pad::Rect& a, const touch_pad::Rect& b) {
        return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
    };
    if (same(area, laid_area) && same(safe, laid_safe) && paint == laid_paint) return;
    laid_area = area, laid_safe = safe, laid_paint = paint;
    touch_pad::Layout l = touch_pad::layout(area, pad_px_per_mm(), safe);
    if (paint) l = touch_pad::for_paint(l);
    g_pad.set_layout(l);
    std::fprintf(
        stderr,
        "ttt2: on-screen gamepad: laid out on %.0fx%.0f pixels at %.0f,%.0f (safe area %.0f,%.0f %.0fx%.0f)%s\n",
        static_cast<double>(area.w), static_cast<double>(area.h), static_cast<double>(area.x),
        static_cast<double>(area.y), static_cast<double>(safe.x), static_cast<double>(safe.y),
        static_cast<double>(safe.w), static_cast<double>(safe.h), paint ? ", for PAINT: no d-pad, L lower" : "");
}

// The pad's pictures for the size the game's picture has now (drawn at its
// own pixels: sharp), made on a thread of their own (a tenth of a second and
// more, in which this one would read no input). Null until the first are
// made; the last ones until those for a new size are.
std::shared_ptr<const touch_pad::Look> pad_look(float area_height) {
    static std::shared_ptr<const touch_pad::Look> look;
    static std::future<std::shared_ptr<const touch_pad::Look>> making;
    static float made_for = 0.0f; // picture pixels a window pixel
    if (making.valid() && making.wait_for(std::chrono::seconds(0)) == std::future_status::ready) look = making.get();
    const uint32_t image_h = g_image_h;
    if (making.valid() || image_h == 0 || area_height <= 0.0f) return look;
    const float scale = static_cast<float>(image_h) / area_height;
    if (std::fabs(scale - made_for) <= 0.002f * scale) return look;
    made_for = scale;
    making = std::async(std::launch::async, [mm = g_pad.layout().mm, scale] {
        const auto start = std::chrono::steady_clock::now();
        auto made = std::make_shared<const touch_pad::Look>(mm, scale);
        const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - start;
        std::fprintf(stderr, "ttt2: on-screen gamepad: its pictures at %.1f pixels a millimetre: %ux%u in %.0f ms\n",
                     static_cast<double>(mm * scale), made->atlas()->width, made->atlas()->height, took.count());
        return std::shared_ptr<const touch_pad::Look>(std::move(made));
    });
    return look;
}

// The pad's picture, given to the renderer when it changes.
void draw_pad() {
    const bool shown = pad_shown();
    uint32_t lit = 0;
    for (int i = 0; i < touch_pad::kControls; ++i) lit |= g_pad.lit(static_cast<touch_pad::Id>(i)) ? 1u << i : 0u;
    const touch_pad::Layout& l = g_pad.layout();
    const std::shared_ptr<const touch_pad::Look> look = shown ? pad_look(l.area.h) : nullptr;
    struct Drawn {
        bool shown;
        const touch_pad::Look* look;
        uint32_t lit, dpad;
        float x, y, w, h;
        bool paint;
        bool operator==(const Drawn&) const = default;
    };
    const Drawn now{shown,    look.get(), lit,      g_pad.dpad(), l.area.x,
                    l.area.y, l.area.w,   l.area.h, !l.controls[touch_pad::kDpad].enabled};
    static std::optional<Drawn> drawn;
    if (drawn == now) return;
    if (!drawn || drawn->shown != shown) {
#if defined(__ANDROID__)
        set_unbuffered_touch(shown);
#endif
    }
    drawn = now;
    if (look == nullptr) { // (hidden, or not made yet)
        gpu::overlay::show_pad(nullptr, {});
        return;
    }
    gpu::overlay::show_pad(look->atlas(), look->quads(g_pad, l.area));
}

// The mouse over the window, from its events: where (window pixels) and
// whether the left button is held.
struct Mouse {
    bool over = false, held = false;
    float x = 0.0f, y = 0.0f;
    bool moved = false; // since the last update
};
Mouse g_mouse;

void note_mouse(const SDL_Event& event) {
    // (With the on-screen gamepad the fingers are its: those that take no
    // control are the touch screen's, update_touch. Not the mouse SDL makes
    // of the first one, which would touch for a finger on a button.)
    if (pad_on() && ((event.type == SDL_EVENT_MOUSE_MOTION && event.motion.which == SDL_TOUCH_MOUSEID) ||
                     ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                      event.button.which == SDL_TOUCH_MOUSEID))) {
        return;
    }
    const float density = g_window ? SDL_GetWindowPixelDensity(g_window) : 1.0f;
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        g_mouse.over = g_mouse.moved = true;
        g_mouse.x = event.motion.x * density;
        g_mouse.y = event.motion.y * density;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button != SDL_BUTTON_LEFT) break;
        g_mouse.held = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        g_mouse.over = g_mouse.moved = true;
        g_mouse.x = event.button.x * density;
        g_mouse.y = event.button.y * density;
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE: g_mouse.over = false; break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: g_mouse.held = false; break;
    default: break;
    }
}

// The stick's cursor: in use from the stick's first move (or ZR) until the
// mouse moves; on the picture, as touch points.
struct Cursor {
    TouchScreen state = TouchScreen::kOff; // as last updated
    bool in_use = false;
    touch::Point at{0.5f, 0.5f};
    std::chrono::steady_clock::time_point last{};
};
Cursor g_cursor;

// The touch screen for this update, from the gamepads' states (their right
// sticks and ZR taken while the cursor can be used, the keyboard's ZR too)
// and the mouse.
void update_touch(std::vector<DeviceState>& devices, const std::optional<std::array<float, 2>>& scripted_mouse) {
    const auto now = std::chrono::steady_clock::now();
    const float seconds = g_cursor.last == std::chrono::steady_clock::time_point{}
                              ? 0.0f
                              : std::chrono::duration<float>(now - g_cursor.last).count();
    g_cursor.last = now;
    const TouchScreen state = g_touch_check ? g_touch_check() : TouchScreen::kOff;
    if (state != g_cursor.state) {
        if (state == TouchScreen::kOff) g_cursor.at = {0.5f, 0.5f};
        if (g_cursor.state == TouchScreen::kOff) g_mouse.moved = false;
        // A drawing tool chosen by a player on a gamepad: the cursor at once.
        g_cursor.in_use = state == TouchScreen::kCursor && g_last_used != kKeyboard && !g_mouse.moved;
        g_cursor.state = state;
    }
    std::optional<TouchCursor> drawn;
    os::TouchState touch{};
    if (state != TouchScreen::kOff) {
        float stick_x = 0.0f, stick_y = 0.0f;
        bool zr = false;
        if (state == TouchScreen::kCursor) {
            for (DeviceState& d : devices) {
                // The keyboard has no stick to move the cursor: its ZR
                // touches nothing, and reaches the title no more either.
                if (d.id != kKeyboard) {
                    stick_x += d.state.right_x;
                    stick_y += d.state.right_y;
                    zr = zr || (d.state.buttons & os::vpad::kZR);
                    d.state.right_x = d.state.right_y = 0.0f;
                }
                d.state.buttons &= ~os::vpad::kZR;
            }
            if (stick_x != 0.0f || stick_y != 0.0f || zr) g_cursor.in_use = true;
        }
        // The mouse: the window's, or the script's (fractions of the window).
        Mouse mouse = g_mouse;
        g_mouse.moved = false;
        // The on-screen gamepad's finger that took no control touches as
        // the mouse would.
        if (const std::optional<touch_pad::Pad::Point> f = g_pad.screen_finger(); f && pad_on() && !mouse.held) {
            mouse.over = mouse.held = mouse.moved = true;
            mouse.x = f->x;
            mouse.y = f->y;
        }
        if (scripted_mouse) {
            mouse.over = mouse.held = mouse.moved = true;
            mouse.x = (*scripted_mouse)[0] * static_cast<float>(g_width.load());
            mouse.y = (*scripted_mouse)[1] * static_cast<float>(g_height.load());
        }
        if (mouse.moved || mouse.held || state != TouchScreen::kCursor) g_cursor.in_use = false;
        if (g_cursor.in_use) {
            g_cursor.at = touch::move_cursor(g_cursor.at, stick_x, stick_y, seconds);
            touch = {zr, g_cursor.at.x, g_cursor.at.y};
            drawn = TouchCursor{g_cursor.at.x, g_cursor.at.y, zr};
        } else if (mouse.over && mouse.held) {
            touch::Rect picture;
            int32_t extent_w, extent_h;
            {
                std::lock_guard lock(g_picture_mutex);
                picture = g_picture;
                extent_w = g_extent_w;
                extent_h = g_extent_h;
            }
            if (extent_w == 0) { // nothing shown yet: as it would be
                extent_w = static_cast<int32_t>(g_width.load());
                extent_h = static_cast<int32_t>(g_height.load());
                picture = touch::letterbox(extent_w, extent_h, 16, 9);
            }
            if (const std::optional<touch::Point> p =
                    touch::picture_point(mouse.x, mouse.y, static_cast<float>(g_width.load()),
                                         static_cast<float>(g_height.load()), extent_w, extent_h, picture)) {
                touch = {true, p->x, p->y};
            }
        }
    }
    os::set_touch_state(touch);
    if (g_touch_cursor) g_touch_cursor(drawn);
}

// A Valve HID device to leave to SDL or Steam (host/valve_hid.h).
bool leave_to_sdl(uint16_t vendor, uint16_t product) {
    std::vector<std::pair<uint16_t, uint16_t>> sdl;
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    for (int i = 0; i < count; ++i) {
        if (!SDL_IsJoystickVirtual(ids[i])) {
            sdl.emplace_back(SDL_GetJoystickVendorForID(ids[i]), SDL_GetJoystickProductForID(ids[i]));
        }
    }
    SDL_free(ids);
    return valve_hid::leave(vendor, product, sdl, SDL_GetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES),
                            SDL_GetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT));
}

os::GamepadState keyboard_state() {
    os::GamepadState keyboard{};
    for (size_t i = 0; i < keymap::kInputCount; ++i) {
        if (!g_keys[g_keymap[i]]) continue;
        keyboard.buttons |= keymap::kInputs[i].button;
        keyboard.left_x += keymap::kInputs[i].stick_x;
        keyboard.left_y += keymap::kInputs[i].stick_y;
    }
    return keyboard;
}

void update_input() {
    std::vector<DeviceState> devices;
    devices.push_back({kKeyboard, keyboard_state()});

    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) {
        SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i]);
        if (pad == nullptr) pad = SDL_OpenGamepad(ids[i]);
        if (pad == nullptr) continue;
        os::GamepadState state{};
        for (const PadButton& b : kPadButtons) {
            if (SDL_GetGamepadButton(pad, b.button)) state.buttons |= b.vpad;
        }
        if (axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 0.5f) state.buttons |= os::vpad::kZL;
        if (axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 0.5f) state.buttons |= os::vpad::kZR;
        state.left_x = axis(pad, SDL_GAMEPAD_AXIS_LEFTX);
        state.left_y = -axis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        state.right_x = axis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
        state.right_y = -axis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
        devices.push_back({ids[i], state});
    }
    SDL_free(ids);
    // Valve controllers in the Steam Deck's format SDL leaves out (a
    // handheld's own, as InputPlumber presents it): ids below the scripted
    // pad's, under SDL's which count up from 1. A handheld's pad is always
    // there, so it is a device only from its first press on (that press
    // included): an idle one would keep a Pro Controller connected (assign)
    // and change the title's menus, offering VS Battle and Pair Play.
    static std::vector<uint32_t> used_hid_pads; // pad numbers, never reused
    for (const valve_hid::Pad& pad : valve_hid::poll(leave_to_sdl)) {
        const SDL_JoystickID id = kScripted - 1 - pad.number;
        if (pad.pressed) hide_pad(true);
        if (pad.pressed || (pad.added && !g_controller_used)) {
            g_controller_used = g_controller_used || pad.pressed;
            g_last_used = id;
            set_controller(Controller::kOther);
        }
        const bool used = std::find(used_hid_pads.begin(), used_hid_pads.end(), pad.number) != used_hid_pads.end();
        if (!used && !pad.pressed) continue;
        if (!used) used_hid_pads.push_back(pad.number);
        devices.push_back({id, valve_hid::to_gamepad(pad.state)});
    }
    // The on-screen gamepad: a device from its first touch on (an untouched
    // one would keep a Pro Controller connected, assign), while it is shown
    // or plays in a session.
    uint32_t pad_presses = 0;
    if (pad_on()) {
        layout_pad(g_cursor.state != TouchScreen::kOff);
        pad_presses = g_pad.take_presses();
        if (g_pad_used && (pad_shown() || pad_owns_player())) {
            os::GamepadState state{};
            state.buttons = g_pad.held();
            devices.push_back({kTouchPad, state});
        }
    }
    // TTT2_INPUT_SCRIPT's held buttons and right stick, as a gamepad's for
    // the touch screen, then as the keyboard's; and its mouse.
    const os::ScriptedHostInput scripted = os::scripted_host_input();
    devices.push_back({kScripted, scripted.pad});
    update_touch(devices, scripted.mouse);
    merge(devices[0].state, devices.back().state);
    devices.pop_back();
    assign(devices);
    if (pad_on()) {
        // Its taps reach the GamePad's next read however short, where the
        // pad drives the GamePad.
        if ((!g_owners[0] && !pad_owns_player()) || g_owners[0] == kTouchPad) os::latch_gamepad_buttons(pad_presses);
        draw_pad();
    }
}

void update_size() {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(g_window, &w, &h);
    g_width = static_cast<uint32_t>(std::max(w, 1));
    g_height = static_cast<uint32_t>(std::max(h, 1));
}

// The player's display settings (display.ini, which the launcher's Settings
// and the game's Options write) with the environment's values over them.
void activate_display_settings() {
    const display::Loaded loaded = display::load(display::file_path());
    std::vector<std::string> log = loaded.log;
    display::set_active(display::resolved(display::chosen(), log));
    for (const std::string& line : log) std::fprintf(stderr, "ttt2: %s\n", line.c_str());
}

bool g_offscreen = false;

#if defined(__ANDROID__)
// The window's surface (window_surface): gone once the app is about to go to
// the background, a new one once it is back in the foreground (SDL sends
// these from the thread that takes the events, while the app's Java part
// waits for them).
std::atomic<uint64_t> g_surface{1}, g_surfaces{1};
// (For a player's log: which controllers the game sees, and whether SDL knows their buttons.)
void note_joystick(SDL_JoystickID id) {
    const char* name = SDL_GetJoystickNameForID(id);
    std::fprintf(stderr, "ttt2: controller %u: %s (%04x:%04x), %s\n", static_cast<unsigned>(id), name ? name : "no name",
                 SDL_GetJoystickVendorForID(id), SDL_GetJoystickProductForID(id),
                 SDL_IsGamepad(id) ? "a gamepad" : "not a gamepad (its buttons are not known)");
}

bool SDLCALL note_lifecycle(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        g_surface = 0;
        std::fprintf(stderr, "ttt2: window: the app went to the background\n");
    } else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        update_size();
        g_surface = ++g_surfaces;
        std::fprintf(stderr, "ttt2: window: the app is back in the foreground (%ux%u pixels)\n", g_width.load(),
                     g_height.load());
    } else if (event->type == SDL_EVENT_JOYSTICK_ADDED) {
        note_joystick(event->jdevice.which);
    } else if (event->type == SDL_EVENT_JOYSTICK_REMOVED) {
        std::fprintf(stderr, "ttt2: controller %u: gone\n", static_cast<unsigned>(event->jdevice.which));
    }
    return true;
}
#endif

} // namespace

bool open_window(const char* title) {
    // The identifier is the Wayland app id: ttt2.desktop's (ttt2 --install).
    SDL_SetAppMetadata(title, nullptr, "ttt2");
#if defined(__ANDROID__)
    // A phone shows the game across, either way up (it turns with the phone).
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "ttt2: no window: %s\n", SDL_GetError());
        return false;
    }
#if defined(__ANDROID__)
    SDL_AddEventWatch(note_lifecycle, nullptr);
    int joysticks = 0;
    if (SDL_JoystickID* ids = SDL_GetJoysticks(&joysticks)) {
        for (int i = 0; i < joysticks; ++i) note_joystick(ids[i]);
        SDL_free(ids);
    }
    std::fprintf(stderr, "ttt2: controllers at the start: %d\n", joysticks);
#endif
    activate_display_settings();
    const display::Active active = display::active();
    // The window starts at the size the player sees (the render size, or
    // with an upscaler the size it makes) when that fits on the desktop with
    // room to spare, else at the largest multiple of 640x360 that does
    // (1280x720 on 1080p, 1920x1080 on 1440p, 3200x1800 on 4K at 100 %).
    int window_w = 1280, window_h = 720;
    if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())) {
        g_display_width = static_cast<uint32_t>(mode->w * mode->pixel_density);
        g_display_height = static_cast<uint32_t>(mode->h * mode->pixel_density);
        if (const float hz = refresh_of(SDL_GetPrimaryDisplay()); hz > 0.0f) g_display_refresh = g_window_refresh = hz;
        std::tie(window_w, window_h) = display::window_size(mode->w, mode->h, mode->pixel_density, active.output_scale);
    }
    // Fullscreen keeps the desktop's mode (F11 switches it in the game; that is not saved).
    g_window = SDL_CreateWindow(title, window_w, window_h,
                                SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                    (active.fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
    if (g_window == nullptr) {
        std::fprintf(stderr, "ttt2: no window: %s\n", SDL_GetError());
#if defined(_WIN32)
        // (Without one the game would run on unseen, only heard.)
        if (!SDL_Vulkan_LoadLibrary(nullptr)) fatal("%s", gpu::vk::kNoVulkan);
#endif
        return false;
    }
    update_size();
    update_window_refresh();
    g_fullscreen = active.fullscreen;
    std::fprintf(stderr, "ttt2: window: %ux%u pixels, %s\n", g_width.load(), g_height.load(),
                 active.fullscreen ? "fullscreen" : "windowed");
    g_keymap_file.emplace(keymap::file_path(), [](const std::string& name) {
        return static_cast<uint16_t>(SDL_GetScancodeFromName(name.c_str()));
    });
    reload_keymap();
    return true;
}

bool window_open() { return g_window != nullptr; }

void open_offscreen() {
    activate_display_settings();
    g_offscreen = true;
    std::fprintf(stderr, "ttt2: no window (TTT2_GPU=offscreen): %ux%u pixels assumed, %.0f Hz\n", g_width.load(),
                 g_height.load(), static_cast<double>(window_refresh_rate()));
}

bool offscreen() { return g_offscreen; }

void start_test_keys() {
    if (std::getenv("TTT2_FIGHT_KEYS") == nullptr) return;
    std::thread([] {
        for (;;) {
            gpu::nr_panel::tick();
            test_keys();
            assign({{kKeyboard, keyboard_state()}});
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    }).detach();
}

void set_window_icon(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height) {
    if (g_window == nullptr || rgba.size() < size_t{width} * height * 4) return;
    SDL_Surface* icon = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32,
                                              const_cast<uint8_t*>(rgba.data()), static_cast<int>(width * 4));
    if (icon == nullptr) return;
    SDL_SetWindowIcon(g_window, icon);
    SDL_DestroySurface(icon);
}

Controller active_controller() { return g_controller; }

void on_controller_change(std::function<void(Controller)> callback) {
    g_controller_callback = std::move(callback);
    if (const char* forced = std::getenv("TTT2_CONTROLLER")) {
        const std::string kind = forced;
        g_controller = kind == "playstation" ? Controller::kPlayStation
                       : kind == "nintendo"  ? Controller::kNintendo
                                             : Controller::kOther;
        g_controller_fixed = true;
    }
    if (g_controller_callback) g_controller_callback(g_controller);
}

void on_own_controllers(std::function<bool(bool)> check) { g_own_check = std::move(check); }

void set_touch_gamepad(touch_pad::Mode mode) {
    g_pad_mode = mode;
    std::fprintf(stderr, "ttt2: on-screen gamepad: %s\n",
                 mode == touch_pad::Mode::kAlways ? "always"
                 : mode == touch_pad::Mode::kAuto ? "automatic"
                                                  : "off");
}

std::array<std::optional<Device>, kControllers> controller_devices() {
    std::lock_guard lock(g_devices_mutex);
    return g_devices;
}

void on_controller_devices_change(std::function<void()> callback) {
    g_devices_callback = std::move(callback);
    if (const char* fixed = std::getenv("TTT2_DEVICES")) {
        std::array<std::optional<Device>, kControllers> devices{};
        const std::string list = fixed;
        size_t c = 0;
        for (size_t pos = 0; pos <= list.size() && c < kControllers; ++c) {
            const size_t end = std::min(list.find(',', pos), list.size());
            const std::string name = list.substr(pos, end - pos);
            devices[c] = name == "playstation" ? Device::kPlayStation
                         : name == "nintendo"  ? Device::kNintendo
                         : name == "xbox"      ? Device::kXbox
                                               : Device::kKeyboard;
            pos = end + 1;
        }
        g_fixed_devices = devices;
        std::lock_guard lock(g_devices_mutex);
        g_devices = devices;
    }
    if (g_devices_callback) g_devices_callback();
}

void on_touch_screen(std::function<TouchScreen()> state,
                     std::function<void(const std::optional<TouchCursor>&)> cursor) {
    g_touch_check = std::move(state);
    g_touch_cursor = std::move(cursor);
}

void note_picture(const touch::Rect& rect, int32_t extent_w, int32_t extent_h, const touch::Rect& whole) {
    std::lock_guard lock(g_picture_mutex);
    g_picture = rect;
    g_whole = whole;
    g_extent_w = extent_w;
    g_extent_h = extent_h;
}

void note_image_height(uint32_t height) { g_image_h = height; }

bool run_event_loop(const std::function<bool()>& finished) {
    using namespace std::chrono_literals;
    track_thread_cpu("window");
#if defined(__ANDROID__)
    place_thread(Placed::kAside);
#endif
    auto keymap_check = std::chrono::steady_clock::now();
    while (!finished()) {
        // A stat about once a second; the file is read only when it changed.
        if (const auto now = std::chrono::steady_clock::now(); now - keymap_check >= 1s) {
            keymap_check = now;
            reload_keymap();
        }
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (panel_key(event)) continue;
            note_controller(event);
            note_key(event);
            note_mouse(event);
            note_pad(event);
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: gpu::nr_panel::close(); return false;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_RESIZED: update_size(); break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED: update_window_refresh(); break;
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: g_fullscreen = true; break;
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: g_fullscreen = false; break;
            case SDL_EVENT_KEY_DOWN:
                // (F11 held repeats its press: the first one toggles, once.)
                if (event.key.scancode == SDL_SCANCODE_F11 && !event.key.repeat &&
                    !controller_keyboard(event.key.which)) {
                    const bool full = (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) != 0;
                    SDL_SetWindowFullscreen(g_window, !full);
                }
                break;
            default: break;
            }
        }
        if (const int full = g_fullscreen_wanted.exchange(-1); full >= 0) SDL_SetWindowFullscreen(g_window, full != 0);
        gpu::nr_panel::tick();
        test_keys();
        update_input();
        std::this_thread::sleep_for(4ms);
    }
    return true;
}

std::vector<const char*> vulkan_instance_extensions() {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (names == nullptr) fatal("SDL cannot present with Vulkan: %s", SDL_GetError());
    return std::vector<const char*>(names, names + count);
}

VkSurfaceKHR create_vulkan_surface(VkInstance instance) {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
#if defined(__ANDROID__)
    // By the renderer's own Vulkan, which may be a driver of its own (gpu/vulkan/loader.h), not SDL's.
    VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    info.window = static_cast<ANativeWindow*>(
        SDL_GetPointerProperty(SDL_GetWindowProperties(g_window), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr));
    if (info.window == nullptr) fatal("cannot create a Vulkan surface: the window has no Android window");
    const VkResult made = vkCreateAndroidSurfaceKHR != nullptr ? vkCreateAndroidSurfaceKHR(instance, &info, nullptr, &surface)
                                                                : VK_ERROR_EXTENSION_NOT_PRESENT;
    if (made != VK_SUCCESS) fatal("cannot create a Vulkan surface for the window (%d)", static_cast<int>(made));
#else
    if (!SDL_Vulkan_CreateSurface(g_window, instance, nullptr, &surface)) {
        fatal("cannot create a Vulkan surface for the window: %s", SDL_GetError());
    }
#endif
    return surface;
}

float display_refresh_rate() { return g_display_refresh; }
#if defined(__ANDROID__)
uint64_t window_surface() { return g_surface; }
bool app_in_background() { return g_surface == 0; }
#endif
float window_refresh_rate() {
    // TTT2_DISPLAY_HZ: report another rate (testing how presentation copes
    // with a display that refreshes otherwise than reported).
    static const float assumed = [] {
        const char* v = std::getenv("TTT2_DISPLAY_HZ");
        return v ? static_cast<float>(std::atof(v)) : 0.0f;
    }();
    return assumed > 0.0f ? assumed : g_window_refresh.load();
}

void request_fullscreen(bool full) { g_fullscreen_wanted = full ? 1 : 0; }
bool fullscreen() { return g_fullscreen; }

void display_size(uint32_t& width, uint32_t& height) {
    width = g_display_width;
    height = g_display_height;
}

void drawable_size(uint32_t& width, uint32_t& height) {
    width = g_width;
    height = g_height;
}

float picture_aspect() {
    // TTT2_ASPECT=shape[@seconds],...: the screen's shape for tests, from
    // that many seconds after the start on (the shape changing in a run).
    struct Shape {
        float aspect;
        double from;
    };
    static const auto start = std::chrono::steady_clock::now();
    static const std::vector<Shape> forced = [] {
        std::vector<Shape> list;
        const char* v = std::getenv("TTT2_ASPECT");
        for (std::string_view rest = v ? v : ""; !rest.empty();) {
            const size_t comma = std::min(rest.find(','), rest.size());
            const std::string_view item = rest.substr(0, comma);
            rest.remove_prefix(std::min(comma + 1, rest.size()));
            const size_t at = item.find('@');
            const std::optional<float> aspect = display::aspect_of(item.substr(0, at));
            if (!aspect) continue;
            list.push_back({*aspect, at == std::string_view::npos ? 0.0 : std::atof(std::string(item.substr(at + 1)).c_str())});
        }
        return list;
    }();
    if (!forced.empty()) {
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        float aspect = forced.front().aspect;
        for (const Shape& s : forced) {
            if (now >= s.from) aspect = s.aspect;
        }
        return aspect;
    }
    if (!display::active().fill) return 16.0f / 9.0f;
    // (A window shrunk to almost nothing, as some desktops report a
    // minimised one, keeps the shape it had.)
    static std::atomic<float> last{16.0f / 9.0f};
    const uint32_t w = g_width, h = g_height;
    if (w >= 64 && h >= 64) last = static_cast<float>(w) / static_cast<float>(h);
    return last;
}

} // namespace cafe::host
