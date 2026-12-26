// Strategic Space (gpu/stage_scene.h): a white test room under a ceiling of
// light panels. The fight begins on its upper floor, in the first of two rooms;
// the wall between them breaks, a square of the floor breaks and so does the
// rail, over both of which one falls into the hall below. All of it is there
// all the time: a break only takes something away. No window, no sun, no sky.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

constexpr Vec3 kDown{0, -1, 0};
// How bright the panels are (1: a white card under a whole sky of them is white), and their colour: their picture's, as light.
constexpr float kPanel = 1.5f, kHue[3] = {0.85f, 1.035f, 1.07f};
// The panels' light comes from their whole face, by the rays that gather it. So much of it is taken off there and
// comes from the few lamps that stand for them, for the fighters' shadows and shine.
constexpr float kInLamps = 0.4f;
// How far the eye is open: in so white a room it closes a little, else the upper floor is burnt.
constexpr float kEye = 0.7f;

Hand::Ring light(float angle, float strength) { return {angle, {strength * kHue[0], strength * kHue[1], strength * kHue[2]}}; }

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x8BABC87E;
    h.entries = 32;
    // (Not in it: what the title draws its shadow picture from, 3/14 and 3/22; five cameras that turn.)
    h.models = {{0, 0, 0}, {1, 0, 0}, {2, 0, 21}, {3, 0, 13}, {3, 15, 21}, {3, 23, 26}, {3, 29, 29}, {3, 31, 31}, {3, 33, 33}, {3, 35, 35}};
    h.sky = {{0, 0, 0, 0}}; // (black: its picture's blue is never seen)
    // What lies outside the walls is painted black.
    h.far = {{2, 2, 2, 2}, {2, 3, 2, 2}, {2, 4, 2, 2}, {2, 5, 0, 0}, {2, 6, 2, 3}, {2, 7, 4, 4}, {2, 8, 0, 0}, {2, 9, 4, 4}, {2, 10, 0, 0}, {3, 23, 3, 3}};
    for (uint32_t m = 1; m <= 8; ++m) h.far.push_back({3, m, 0, 0});
    for (uint32_t m = 18; m <= 21; ++m) h.far.push_back({3, m, 0, 0});
    // The line round the square that breaks and the wall's DANGER sign: a gleam wanders over them.
    h.far.push_back({3, 15, 1, 1});
    h.far.push_back({3, 25, 0, 0});
    // Painted: the dark along the walls' feet, under the wall's small lamps and in two corners; a red haze under the glass floor, where nothing red shines but lamps as large as a hand.
    h.shades = {{2, 2, 5, 5}, {2, 4, 5, 5}, {2, 6, 11, 11}, {2, 7, 9, 9}, {2, 9, 9, 9}, {3, 9, 0, 0}, {3, 24, 0, 0}};
    for (uint32_t m = 12; m <= 18; ++m) h.shades.push_back({2, m, 0, 0});
    h.lamp_parts = {{2, 11, 0, 1}, {3, 35, 0, 0}, {3, 0, 3, 3}, {3, 16, 1, 1}, {3, 17, 2, 2}, {2, 5, 4, 4}, {2, 6, 10, 10}};
    h.dull_lamps = {{2, 11, 1, 1}, {2, 5, 4, 4}, {2, 6, 10, 10}};
    constexpr float rest = kPanel * (1 - kInLamps);
    h.glows = {{{2, 11, 0, 0}, {rest * kHue[0], rest * kHue[1], rest * kHue[2]}},
               {{3, 35, 0, 0}, {rest * kHue[0], rest * kHue[1], rest * kHue[2]}},
               {{2, 11, 1, 1}, {0.08f, 0.08f, 0.08f}}}; // a beam with two rows of small lamps
    // The square of the upper floor that breaks, the ceiling panels under it; the sides of the hole that is there then.
    h.lids = {{3, 15, 0, 1}, {3, 16, 0, 1}, {3, 35, 0, 0}};
    h.under_lids = {{2, 11, 3, 3}};
    h.movers = {{3, 27, 28}, {3, 30, 30}, {3, 32, 32}, {3, 34, 34}};
    h.loose = {{4, 0, 29}, {4, 39, 53}, {4, 55, 69}};
    h.torn = {{4, 7, 13}}; // the wall's: nothing new is shown when it goes
    h.marks = {{3, 23, 23}};
    h.stands = {{2, 2, 2}, {2, 4, 11}, {3, 0, 0}, {3, 10, 13}, {3, 17, 17}};
    h.kinds = {
        // The ceiling over the front of the hall and the upper floor: a ball far over it, so that its share falls evenly and
        // straight down, cut off by the walls and by the upper floor as the ceiling is.
        {36000, false, {light(60, kPanel * kInLamps * 5000)}},
        // The panels under the upper floor, each for a quarter of them; about the cosine.
        {800, false, {light(30, kPanel * kInLamps * 11), light(52, kPanel * kInLamps * 17), light(70, kPanel * kInLamps * 17), light(87, kPanel * kInLamps * 11)}, true},
    };
    h.lamps = {{0, {4000, 55000, -8000}, kDown}, {1, {-4500, 6000, -3750}, kDown}, {1, {12500, 6000, -3750}, kDown}, {1, {-4500, 6000, 4750}, kDown}, {1, {12500, 6000, 4750}, kDown}};
    h.overcast = true; // (no sun, and its first lamp is one place)
    h.sky_picture = true;
    h.throws = 2.2f;
    h.eye = {kEye, 0, kEye};
    h.shown = 1 / 2.2f;
    h.look = {0.6f, 0};
    h.curtains = false;
    h.plain_mirrors = true;
    h.bright_mirrors = true;
    h.strongest_leads = true;
    h.air = {{40, 14, 45}, {-10625, 150, -24600}, {750, 700, 750}}; // (both floors)
    h.fight = {0, 8300, 0};
    h.points = {{4000, 5000, -8000}, 26000, {-11600, -500, -25800}, {19600, 15400, 9600}, 2500, 100, 1e9f};
    h.sight = 2e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 23069;
    return h;
}

// The wall between the two upper rooms is gone.
Hand torn() {
    Hand h = whole();
    std::erase_if(h.models, [](const Hand::Models& m) { return m.pack == 3 && m.first == 23; });
    h.models.push_back({3, 26, 26});
    h.marks.clear();
    h.torn.clear();
    h.triangles = 22652;
    return h;
}

} // namespace

const Hand& space() {
    static const Hand broken = torn();
    static const Hand hand = [] {
        Hand h = whole();
        h.broken = &broken;
        return h;
    }();
    return hand;
}

} // namespace cafe::gpu::stage
