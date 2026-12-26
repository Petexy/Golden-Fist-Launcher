// The Fight Lab's dance floor (gpu/stage_scene.h): a floor of lit panes of
// milk glass without end, inside a round wall that is a lattice of lit frames;
// a panda and a bear dance round it, on flat pictures. No lamp hangs anywhere,
// there is no sky: the floor is the lamp. Two panes in five are coloured, and
// their colour wanders through the rainbow all the time; what they throw is
// taken as the middle of a whole round of it.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

// How far the eye is open (1: a white card on the floor, facing it, is white), and how much of the panes' light comes
// from the one lamp that stands for them, for the sake of shadows and shine.
constexpr float kOpen = 1.5f, kInLamp = 0.35f;

Hand floor_of_light() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x8D45E87E;
    h.entries = 31;
    // (Not in it: the dancers 0/1-2, two sheets that take turns, whose places move; faces that glow under the floor, 3/*;
    // the black box round it all, 2/0/1. Black laid over the floor, 2/0/0, puts it out from 23 to 30 m off.)
    h.models = {{1, 0, 9}, {2, 0, 0}};
    h.left_out = {{2, 0, 1, 1}};
    h.as_is = {{0, 0, 0, 0}};       // a pane over the whole floor: half of the panes' light comes through (without it they are plain white)
    // (All of it keeps the title's look: light and colours wander over it.)
    h.far = {{1, 9, 0, 0}};
    h.lamp_parts = {{1, 9, 0, 0}};
    // (Means of picture x colour as light; of the coloured panes over a whole round of the rainbow.)
    const auto part = [](float r, float g, float b, float share) { return Hand::Glow{{}, {r * share, g * share, b * share}}; };
    for (uint32_t m = 0; m <= 8; ++m) {
        h.lamp_parts.push_back({1, m, 0, 1});
        h.far.push_back({1, m, 0, 1});
        h.dull_lamps.push_back({1, m, 0, 0});
        h.glows.push_back(part(0.80f, 0.77f, 0.72f, kOpen * (1 - kInLamp)));
        h.glows.back().part = {1, m, 0, 0};
        h.glows.push_back(part(0.50f, 0.44f, 0.41f, kOpen * (1 - kInLamp)));
        h.glows.back().part = {1, m, 1, 1};
    }
    h.glows.push_back(part(0.12f, 0.094f, 0.069f, kOpen));
    h.glows.back().part = {1, 9, 0, 0};
    h.loose = {{4, 0, 0}};
    h.marks = {{1, 4, 4}}; // (the title makes the wall larger than its file has it: no place is read off it)
    h.repeats = 36000;     // (the floor is nine equal squares, which the title lays round the fight for ever)
    // A ball far under the floor: its share comes up evenly.
    constexpr float kDeep = 55, kShare = kOpen * kInLamp * 3.14159f * kDeep * kDeep;
    h.kinds = {{36000, false, {{60, {0.67f * kShare, 0.63f * kShare, 0.59f * kShare}}}, true}};
    h.lamps = {{0, {0, -kDeep * 1000, 0}, {0, 1, 0}}};
    h.overcast = true; // (no sun, and its first lamp is one place)
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.8f, 0.03f};
    h.curtains = false;
    h.plain_mirrors = true;
    h.air = {{41, 9, 41}, {-30000, 100, -30000}, {1500, 900, 1500}}; // (as far as a fight stands from the middle of the square its camera is over)
    h.fight = {0, 1300, 0};
    h.points = {{0, 0, 0}, 12000, {-20000, -1e9f, -20000}, {20000, 1e9f, 20000}, 3000, 500, 45000};
    h.sight = 2e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 3576;
    return h;
}

} // namespace

const Hand& disco() {
    static const Hand hand = floor_of_light();
    return hand;
}

} // namespace cafe::gpu::stage
