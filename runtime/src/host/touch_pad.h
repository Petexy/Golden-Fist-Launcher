#pragma once

// The on-screen gamepad (game.ini's touch_gamepad, host/game_settings.h):
// buttons drawn over the game to play it by touch. Its pure parts
// (tests/touch_pad_test.cpp): the layout in millimetres on the screen,
// which control a finger takes, and the buttons the fingers hold. No SDL;
// the window (host/window.cpp) feeds it SDL's fingers and gives the game
// its buttons as one more device, and touch_pad_look.cpp draws it.
//
// The layout (the Wii U GamePad's places, docs/PLAYING.md): a d-pad disc
// on the left (8 directions of 45 degrees; the finger that lands on it
// keeps steering wherever it slides, lifting it is neutral); the face
// buttons in a diamond on the right, left 1 (Y), top 2 (X), bottom 3 (B),
// right 4 (A), with a small zone between each two neighbours that presses
// both; L and R above the clusters, a zone between 2 and R for 2+R (the
// Tag Throw: R is Tag in the game's own Controller Setup); - and + at the
// bottom in the middle. Sizes are the same on every screen, in millimetres
// from its edges, kept clear of the system's cut-outs.

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace cafe::host::touch_pad {

enum class Mode { kOff, kAuto, kAlways };

// The controls, in the order they are drawn.
enum Id : uint8_t {
    kDpad,
    kOne,
    kTwo,
    kThree,
    kFour,
    kOneTwo,
    kTwoFour,
    kThreeFour,
    kOneThree,
    kL,
    kR,
    kTwoTag,
    kMinus,
    kPlus,
    kControls
};

// The VPAD bits (cafe/input.h's; repeated here so that the tests need no
// more than this header).
namespace bits {
constexpr uint32_t kA = 0x8000, kB = 0x4000, kX = 0x2000, kY = 0x1000;
constexpr uint32_t kLeft = 0x0800, kRight = 0x0400, kUp = 0x0200, kDown = 0x0100;
constexpr uint32_t kL = 0x0020, kR = 0x0010, kPlus = 0x0008, kMinus = 0x0004;
} // namespace bits

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};

struct Control {
    bool round = true;    // a circle (w = h = its diameter), else a pill
    float x = 0, y = 0;   // centre, window pixels
    float w = 0, h = 0;   // as drawn
    float reach = 0;      // the touch area: a circle's radius; a pill's margin around it
    uint32_t buttons = 0; // what it presses (the d-pad: by direction)
    bool zone = false;    // a zone between two controls: taken before them
    bool enabled = true;
};

struct Layout {
    std::array<Control, kControls> controls{};
    float mm = 0;      // window pixels per millimetre
    float neutral = 0; // the d-pad's neutral circle, radius in pixels
    Rect area{};       // what it was laid out on
};

// The sizes, in millimetres (docs: vpad DESIGN.md, layout.png).
namespace mm {
constexpr float kDpadX = 27, kDpadY = 27; // centre, from the left and bottom edges
constexpr float kDpad = 32, kDpadReach = 20, kNeutral = 4.5f;
constexpr float kFaceX = 28, kFaceY = 27; // the diamond's centre, from the right and bottom edges
constexpr float kFaceSpread = 12.5f, kButton = 12, kButtonReach = 8.8f;
constexpr float kZone = 7;                           // the pairs' and 2+Tag's zones, across
constexpr float kShoulderX = 16, kShoulderY = 50.4f; // centres, from a side and the bottom
constexpr float kShoulderW = 14, kShoulderH = 8;
constexpr float kPillGap = 20, kPillY = 9.8f, kPillW = 12, kPillH = 8; // - and +: centres 20 apart
constexpr float kPillReach = 2;
constexpr float kClear = 1; // from a cut-out (the safe area's edge)
} // namespace mm

// The pad on `area` (window pixels: the picture as shown), `px_per_mm`
// pixels a millimetre, `safe` the window's part clear of cut-outs and
// rounded corners (window pixels; empty: all of it).
Layout layout(Rect area, float px_per_mm, Rect safe = {});

// The layout for CUSTOMIZE's PAINT screen, whose tools are a column at the
// left (picked by touch there): no d-pad, and L down in the - and + row,
// off the tools.
Layout for_paint(Layout layout);

// The control a finger at x, y takes: -1 for none. A zone (a pair, 2+Tag)
// first, then the control whose touch area it is deepest in (a pill's own
// shape counts as its middle). `held`: the control the finger holds now,
// whose touch area is 15 % larger (it does not flicker at its edge).
int hit(const Layout& layout, float x, float y, int held = -1);

// The d-pad's direction bits for a finger at x, y (anywhere: the finger
// that took the d-pad keeps it): 8 sectors of 45 degrees round its centre,
// none in its neutral circle. `current` is kept a few degrees past its
// sector's edge, and until the finger is well inside the neutral circle.
uint32_t dpad_direction(const Layout& layout, float x, float y, uint32_t current);

// The fingers on the pad.
class Pad {
public:
    void set_layout(const Layout& layout) { layout_ = layout; }
    const Layout& layout() const { return layout_; }

    // A finger down (SDL's id; window pixels): true when it took a control
    // (else it is the touch screen's while it lasts, see screen_finger).
    bool down(uint64_t finger, float x, float y);
    // It moved: the d-pad's finger steers; a button's slides onto another
    // control (letting go of its own), or off all of them (nothing held).
    void move(uint64_t finger, float x, float y);
    void up(uint64_t finger);
    // Every finger let go (the pad hidden, the window left).
    void clear();

    // The buttons held now.
    uint32_t held() const;
    // The buttons pressed since the last call, held or not (a press shorter
    // than a game's read still counts once).
    uint32_t take_presses();
    // The d-pad's bits, and the controls held now (for the picture).
    uint32_t dpad() const;
    bool lit(Id id) const;
    // The first finger down that took no control: the touch screen's, held
    // where it is (window pixels).
    struct Point {
        float x = 0, y = 0;
    };
    std::optional<Point> screen_finger() const;

private:
    struct Finger {
        uint64_t id = 0;
        int control = -1; // -1: the touch screen's (or a button's that slid off all)
        bool screen = false;
        uint32_t buttons = 0;
        float x = 0, y = 0;
    };
    Finger* find(uint64_t id);
    void press(Finger& f, uint32_t buttons);

    Layout layout_{};
    std::vector<Finger> fingers_;
    uint32_t pressed_ = 0;
};

} // namespace cafe::host::touch_pad
