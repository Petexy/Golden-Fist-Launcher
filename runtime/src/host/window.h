#pragma once

// The game window: SDL3 on the process's main thread, which owns the event
// loop; keyboard (keys from keyboard.ini, host/keymap.h) and gamepads feed
// the Wii U GamePad state. The renderer presents into it from the GPU
// thread through a Vulkan surface. Whether it starts fullscreen, its size
// and the renderer's scale and frame rate come from display.ini
// (host/display_settings.h), read when it opens; the game's Options change
// them later (title/graphics_menu.h; the window keeps its size).

#include "host/touch_pad.h"
#include "host/touch_screen.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace cafe::host {

// Opens the window; false if there is no display (the port then runs
// headless). Sets display::active() for the run first: the renderer reads
// it. Main thread only.
bool open_window(const char* title);
bool window_open();
// Instead of a window (TTT2_GPU=offscreen): the display settings for the
// run, as open_window sets them; the renderer draws without showing.
void open_offscreen();
bool offscreen();
// The window's icon, RGBA rows top first. Main thread only.
void set_window_icon(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height);

// The kind of controller the player uses: the last one pressed (gamepads
// by their maker's button names; the keyboard counts as kOther).
// TTT2_CONTROLLER=playstation, nintendo or xbox sets it for good.
enum class Controller { kOther, kPlayStation, kNintendo };
Controller active_controller();
// Called on the event loop's thread when the kind changes.
void on_controller_change(std::function<void(Controller)> callback);

// What a player holds, for pictures of it: the keyboard, or a gamepad by
// its maker (kXbox: any other gamepad).
enum class Device { kKeyboard, kXbox, kPlayStation, kNintendo };

// The title's controllers: the GamePad (0) and Pro Controllers 1-4.
constexpr size_t kControllers = 5;

// Players with controllers of their own, in the title's modes for several
// players: `check` says whether the title is in one, told whether any
// device has taken a controller (asked on the event loop's thread).
// Outside them every device drives the GamePad, as one player's. In them
// the first device to press + takes the GamePad, and every other one that
// presses + a Pro Controller of its own; devices that have not pressed +
// drive the GamePad until it is taken, then nothing. Leaving the mode
// gives them all back to the GamePad.
void on_own_controllers(std::function<bool(bool joined)> check);

// The device on each of the title's controllers; none where no device is.
// While every device drives the GamePad, its device is the one used last.
// TTT2_DEVICES=keyboard,playstation,... sets them for good (testing).
std::array<std::optional<Device>, kControllers> controller_devices();
// Called on the event loop's thread when they change.
void on_controller_devices_change(std::function<void()> callback);

// The GamePad's touch screen, as `state` says on each update (asked on the
// event loop's thread): kOff, nothing touches it; kMouse, the window shows
// what the GamePad's screen would (the title's paint mode, title/paint.h)
// and the mouse over the window's picture touches the screen where it
// points, its left button held (a touch screen's taps arrive as such clicks
// too); kCursor, also a gamepad's right stick moves a cursor drawn over the
// picture, which touches while ZR is held, and the right stick and ZR reach
// the title no more (nor does the keyboard's ZR). The cursor shows from the
// stick's first move (at once when a gamepad was used last) until the mouse
// moves.
enum class TouchScreen { kOff, kMouse, kCursor };
// The stick's cursor, while it is to be drawn (on the picture, as
// os::TouchState's points), and whether it touches.
struct TouchCursor {
    float x = 0.0f, y = 0.0f;
    bool touching = false;
};
// `cursor` is called after each update with the cursor of the touch just
// given to the title (none while there is none to draw), on the same
// thread, so it is drawn where that touch is.
void on_touch_screen(std::function<TouchScreen()> state,
                     std::function<void(const std::optional<TouchCursor>&)> cursor);

// The on-screen gamepad (host/touch_pad.h; game.ini's touch_gamepad), set
// before the window opens: kOff, none; kAlways, drawn over the picture
// always; kAuto, also, but hidden from a controller's (or a game key's)
// press until the screen is touched again or the last controller leaves.
// Its buttons are one more device (from its first touch on), merged into
// the GamePad as every other's outside the modes for several players; a
// finger that lands on no control is the GamePad's touch screen's (PAINT).
void set_touch_gamepad(touch_pad::Mode mode);

// Runs the event loop until `finished` returns true or the window closes.
// Returns false if the user closed the window.
bool run_event_loop(const std::function<bool()>& finished);
// TTT2_FIGHT_KEYS with TTT2_GPU=offscreen (tests, gpu/nr_panel.h): its keys as the window's, on a thread of their own.
void start_test_keys();

// Whether the window is fullscreen now, and it told to be (as F11 does; the
// game's Options). Any thread; the window's own follows.
bool fullscreen();
void request_fullscreen(bool full);

// For the renderer (any thread).
std::vector<const char*> vulkan_instance_extensions();
VkSurfaceKHR create_vulkan_surface(VkInstance instance);
void drawable_size(uint32_t& width, uint32_t& height);
// The shape of the picture the renderer draws, width over height: the
// window's (the screen's when fullscreen) with display.ini's `picture =
// fill`, 16:9 with `16:9`; TTT2_ASPECT says another (tests: "20:9").
float picture_aspect();
// Where the last image was shown: its rectangle in a swapchain of extent_w x
// extent_h pixels (letterboxed, host/touch_screen.h): `rect` its 16:9 box
// (the GamePad's touch screen), `whole` all of it (the on-screen gamepad's).
void note_picture(const touch::Rect& rect, int32_t extent_w, int32_t extent_h, const touch::Rect& whole);
// The height in pixels of the images shown, before the swapchain or the
// system stretches them: the on-screen gamepad is drawn into them.
void note_image_height(uint32_t height);
// The desktop resolution of the primary display, in pixels.
void display_size(uint32_t& width, uint32_t& height);
// The primary display's refresh rate, in Hz.
float display_refresh_rate();
// The refresh rate of the display the window is on, in Hz (it follows the
// window to other displays; the primary's before the window opens).
float window_refresh_rate();
#if defined(__ANDROID__)
// Android takes the window's surface away while the app is in the background
// and gives a new one when it comes back: which surface the window has now,
// counted from 1; 0 while it has none (nothing can be shown then).
uint64_t window_surface();
// The app is in the background (window_surface() is 0): the game is held
// still meanwhile, picture and sound (gpu/display.cpp, os/ax.cpp).
bool app_in_background();
#endif

} // namespace cafe::host
