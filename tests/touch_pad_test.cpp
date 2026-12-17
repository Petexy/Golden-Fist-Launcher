// The on-screen gamepad's pure parts (host/touch_pad.h): its layout in
// millimetres, the d-pad's sectors, the zones between buttons, slides, and
// presses shorter than a read.

#include "host/touch_pad.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace cafe::host::touch_pad;

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool near(float a, float b, float tolerance = 0.01f) { return std::fabs(a - b) <= tolerance; }

// A POCO X3 NFC across: 2400 x 1080 pixels, 395 dpi (154 x 69 mm).
constexpr float kMm = 395.0f / 25.4f;
const Rect kScreen{0, 0, 2400, 1080};

Layout poco() { return layout(kScreen, kMm); }

const Control& at(const Layout& l, Id id) { return l.controls[id]; }

void places() {
    const Layout l = poco();
    check(near(at(l, kDpad).x, 27 * kMm) && near(at(l, kDpad).y, 1080 - 27 * kMm), "d-pad 27 mm from left and bottom");
    check(near(at(l, kDpad).w, 32 * kMm) && near(at(l, kDpad).reach, 20 * kMm), "d-pad 32 mm, touch 40 mm across");
    const float fx = 2400 - 28 * kMm, fy = 1080 - 27 * kMm, s = 12.5f * kMm;
    check(near(at(l, kOne).x, fx - s) && near(at(l, kOne).y, fy), "1 on the left of the diamond");
    check(near(at(l, kTwo).x, fx) && near(at(l, kTwo).y, fy - s), "2 on top");
    check(near(at(l, kThree).x, fx) && near(at(l, kThree).y, fy + s), "3 at the bottom");
    check(near(at(l, kFour).x, fx + s) && near(at(l, kFour).y, fy), "4 on the right");
    check(at(l, kOne).buttons == bits::kY && at(l, kTwo).buttons == bits::kX && at(l, kThree).buttons == bits::kB &&
              at(l, kFour).buttons == bits::kA,
          "the Wii U's Y X B A: 1 2 3 4 in the game's own button setup");
    check(at(l, kR).buttons == bits::kR && at(l, kTwoTag).buttons == (bits::kX | bits::kR), "R is Tag, 2+Tag between");
    check(near(at(l, kMinus).x, 1200 - 10 * kMm) && near(at(l, kPlus).x, 1200 + 10 * kMm), "- and + 20 mm apart");
    // Every control at least 8.5 mm from the screen's sides (the back gesture).
    bool clear = true;
    for (const Control& c : l.controls) {
        const float half = c.round ? c.w / 2 : c.w / 2;
        clear = clear && c.x - half >= 8.5f * kMm - 0.5f && c.x + half <= 2400 - 8.5f * kMm + 0.5f;
    }
    check(clear, "8.5 mm clear of the sides");
    // A cut-out (a punch hole) 200 pixels into the left side: the left cluster moves out of it, 1 mm clear.
    const Layout cut = layout(kScreen, kMm, {200, 0, 2200, 1080});
    const float left = std::min(at(cut, kDpad).x - at(cut, kDpad).w / 2, at(cut, kL).x - at(cut, kL).w / 2);
    check(near(left, 200 + kMm, 0.05f) && near(at(cut, kOne).x, at(l, kOne).x), "a cut-out moves its side only");
    // On a picture shown at another place (16:9 on a 20:9 screen), the same, in that rectangle.
    const Layout box = layout({240, 0, 1920, 1080}, kMm);
    check(near(at(box, kDpad).x, 240 + 27 * kMm), "laid out on the picture as shown");
}

void dpad() {
    const Layout l = poco();
    const Control& d = at(l, kDpad);
    const auto toward = [&](float degrees, float millimetres) {
        const float r = degrees / 57.29578f;
        return std::pair<float, float>{d.x + std::cos(r) * millimetres * kMm, d.y - std::sin(r) * millimetres * kMm};
    };
    constexpr uint32_t kExpected[8] = {
        bits::kRight, bits::kRight | bits::kUp,  bits::kUp,   bits::kUp | bits::kLeft,
        bits::kLeft,  bits::kLeft | bits::kDown, bits::kDown, bits::kDown | bits::kRight,
    };
    bool all = true;
    for (int s = 0; s < 8; ++s) {
        for (float off : {-20.0f, 0.0f, 20.0f}) {
            const auto [x, y] = toward(45.0f * s + off, 10);
            all = all && dpad_direction(l, x, y, 0) == kExpected[s];
        }
    }
    check(all, "8 sectors of 45 degrees");
    const auto [nx, ny] = toward(30, 3);
    check(dpad_direction(l, nx, ny, 0) == 0, "neutral in the middle");
    // Past its sector's edge by a few degrees: the direction is kept, not flickering.
    const auto [kx, ky] = toward(26, 10);
    check(dpad_direction(l, kx, ky, bits::kRight) == bits::kRight, "kept 3.5 degrees past the edge");
    check(dpad_direction(l, kx, ky, 0) == (bits::kRight | bits::kUp), "new from there: up-forward");
    const auto [fx, fy] = toward(35, 10);
    check(dpad_direction(l, fx, fy, bits::kRight) == (bits::kRight | bits::kUp), "let go of well past the edge");
    // The neutral circle, entered: the direction holds until well inside.
    const auto [ex, ey] = toward(0, 4.0f);
    check(dpad_direction(l, ex, ey, bits::kRight) == bits::kRight && dpad_direction(l, ex, ey, 0) == 0,
          "neutral's edge: kept, not taken");

    // The finger that lands on the d-pad keeps steering wherever it slides.
    Pad pad;
    pad.set_layout(l);
    const auto [rx, ry] = toward(0, 8);
    check(pad.down(1, rx, ry) && pad.held() == bits::kRight, "a finger on the d-pad: forward");
    pad.move(1, d.x + 60 * kMm, d.y); // far off the disc, over the middle of the screen
    check(pad.held() == bits::kRight, "slid off the disc: still forward");
    pad.move(1, at(l, kOne).x, at(l, kOne).y); // over button 1: still the d-pad's
    check(pad.held() == bits::kRight, "over a button: still the d-pad");
    pad.move(1, d.x - 10 * kMm, d.y + 10 * kMm);
    check(pad.held() == (bits::kLeft | bits::kDown), "slid round to down-back");
    pad.up(1);
    check(pad.held() == 0, "lifted: neutral");
    // f,f: two taps, each a press.
    pad.take_presses();
    pad.down(2, rx, ry);
    pad.up(2);
    const uint32_t first = pad.take_presses();
    pad.down(3, rx, ry);
    pad.up(3);
    check(first == bits::kRight && pad.take_presses() == bits::kRight, "f,f: two presses");
}

void buttons() {
    const Layout l = poco();
    Pad pad;
    pad.set_layout(l);
    for (Id id : {kOne, kTwo, kThree, kFour, kL, kR, kMinus, kPlus}) {
        check(hit(l, at(l, id).x, at(l, id).y) == id, "each control at its centre");
    }
    // The touch areas: 8.8 mm round a face button (12 mm drawn).
    check(hit(l, at(l, kFour).x + 8.5f * kMm, at(l, kFour).y) == kFour, "4's touch area beyond its edge");
    check(hit(l, at(l, kFour).x + 9.2f * kMm, at(l, kFour).y) == -1, "past 4's touch area: nothing");
    check(hit(l, at(l, kL).x + 8.5f * kMm, at(l, kL).y) == kL, "L's margin of 2 mm");
    // The zones between neighbours: one finger, both buttons.
    const auto mid = [&](Id a, Id b) {
        return std::pair<float, float>{(at(l, a).x + at(l, b).x) / 2, (at(l, a).y + at(l, b).y) / 2};
    };
    struct Pair {
        Id a, b, zone;
        uint32_t bits;
    };
    for (const Pair& p :
         {Pair{kOne, kTwo, kOneTwo, bits::kY | bits::kX}, Pair{kTwo, kFour, kTwoFour, bits::kX | bits::kA},
          Pair{kThree, kFour, kThreeFour, bits::kB | bits::kA}, Pair{kOne, kThree, kOneThree, bits::kY | bits::kB},
          Pair{kTwo, kR, kTwoTag, bits::kX | bits::kR}}) {
        const auto [x, y] = mid(p.a, p.b);
        check(hit(l, x, y) == p.zone, "a zone at the middle of two");
        pad.down(10, x, y);
        check(pad.held() == p.bits && pad.lit(p.a) && pad.lit(p.b), "a zone presses both, both lit");
        pad.up(10);
    }
    // Slides: 1 -> 1+2 -> 2 -> nothing -> 4.
    pad.take_presses();
    pad.down(1, at(l, kOne).x, at(l, kOne).y);
    check(pad.held() == bits::kY, "1 held");
    const auto [zx, zy] = mid(kOne, kTwo);
    pad.move(1, zx, zy);
    check(pad.held() == (bits::kY | bits::kX), "slid onto 1+2");
    pad.move(1, at(l, kTwo).x, at(l, kTwo).y);
    check(pad.held() == bits::kX, "slid onto 2: 1 let go");
    pad.move(1, at(l, kTwo).x - 40 * kMm, at(l, kTwo).y);
    check(pad.held() == 0, "slid off every control: nothing");
    pad.move(1, at(l, kFour).x, at(l, kFour).y);
    check(pad.held() == bits::kA, "slid onto 4");
    check(pad.take_presses() == (bits::kY | bits::kX | bits::kA), "every press of the slide counted");
    pad.up(1);
    // A held button's touch area is 15 % larger: no flicker at its edge.
    pad.down(2, at(l, kFour).x, at(l, kFour).y);
    pad.move(2, at(l, kFour).x + 9.5f * kMm, at(l, kFour).y);
    check(pad.held() == bits::kA, "held: 9.5 mm out still 4 (8.8 x 1.15)");
    pad.up(2);
    // Several fingers: the d-pad and two buttons.
    pad.down(1, at(l, kDpad).x, at(l, kDpad).y - 10 * kMm);
    pad.down(2, at(l, kOne).x, at(l, kOne).y);
    pad.down(3, at(l, kThree).x, at(l, kThree).y);
    check(pad.held() == (bits::kUp | bits::kY | bits::kB), "three fingers: up, 1 and 3");
    pad.up(2);
    check(pad.held() == (bits::kUp | bits::kB), "one lifted");
    pad.clear();
    check(pad.held() == 0, "cleared");
    // A tap shorter than a read: gone, but its press is kept for the game.
    pad.take_presses();
    pad.down(4, at(l, kPlus).x, at(l, kPlus).y);
    pad.up(4);
    check(pad.held() == 0 && pad.take_presses() == bits::kPlus && pad.take_presses() == 0, "a short tap counted once");
}

void screen() {
    Layout l = poco();
    Pad pad;
    pad.set_layout(l);
    // A finger on no control: the touch screen's (PAINT's pen); a second one is nobody's.
    check(!pad.down(1, 1200, 400) && pad.screen_finger() && pad.screen_finger()->x == 1200,
          "off the controls: the screen's");
    check(!pad.down(2, 1000, 300) && pad.screen_finger()->x == 1200, "a second finger: not the screen's");
    pad.move(1, 1250, 420);
    check(pad.screen_finger()->x == 1250 && pad.held() == 0, "it moves, pressing nothing");
    // A pad finger never touches the screen.
    pad.down(3, at(l, kThree).x, at(l, kThree).y);
    check(pad.held() == bits::kB && pad.screen_finger()->x == 1250, "a button's finger is the pad's");
    pad.up(1);
    check(!pad.screen_finger(), "lifted: the screen untouched");
    pad.clear();
    // PAINT: no d-pad, L down in the - and + row (its tools are a column at the left, under both): their places
    // are the screen's.
    const Layout p = for_paint(l);
    pad.set_layout(p);
    check(!pad.down(5, l.controls[kDpad].x, l.controls[kDpad].y) && pad.screen_finger(), "PAINT: no d-pad");
    pad.clear();
    check(hit(p, at(l, kL).x, at(l, kL).y) == -1 && hit(p, at(p, kL).x, at(p, kL).y) == kL &&
              at(p, kL).y == at(p, kMinus).y && at(p, kL).x == at(l, kL).x,
          "PAINT: L in the - and + row");
    // (Clear of the - button and of the screen's left edge.)
    check(at(p, kMinus).x - at(p, kMinus).w / 2 - (at(p, kL).x + at(p, kL).w / 2) > 30 * kMm,
          "PAINT: L well left of -");
}

} // namespace

int main() {
    places();
    dpad();
    buttons();
    screen();
    if (g_failures) {
        std::fprintf(stderr, "%d failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("touch_pad_test: all passed");
    return EXIT_SUCCESS;
}
