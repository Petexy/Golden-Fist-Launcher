// Tropical Rainforest (gpu/stage_scene.h): a clearing on a jungle's hill, high
// over a valley of waterfalls, and the laboratory hidden 7 m below it, through
// whose roof one falls once the wooden fence broke. Above, the sun comes down
// between the crowns on half of the ground and the rest lies in the shade of
// leaves. Below, the same sun falls in through the broken roof and through a
// large fan; the rest has what floor and walls throw back, the light of a room
// of servers behind a window and of the lamps in its show cases.
//
// What each state shows stands in the stage's own table of what its breaks
// hide and show (its 26th file): the roof goes and the laboratory comes at
// once, the jungle goes about a second later.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

// What both have: the sky, the valley, the jungle, the pieces that fly.
// (Under trees, and in the laboratory far more so, much less light arrives than
// in the sun: the title's way, light times picture as the screen shows them,
// would leave it in the black. So all of it is worked out as it is, and shown
// as an eye sees it. `open`: how far that eye is open.)
Hand rain_both(float open) {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xFAC07568;
    h.entries = 35;
    h.twins = {0x34BE3396}; // (a laboratory by itself, of 167 of the same meshes)
    h.sky = {{0, 5, 0, 0}, {0, 5, 2, 2}}; // (0/5/1, the sun's glare, is added to the picture: it is the sun's light, not a hole in the sky)
    h.loose = {{5, 1, 38}, {5, 40, 55}, {5, 58, 73}, {5, 77, 92}, {5, 94, 117}, {5, 120, 135}};
    h.sun = Hand::Sun{225, 64.8f, {1.36f * open, 1.16f * open, 0.83f * open}}; // (1.15, 1.07, .92 on the screen)
    h.sky_picture = true;
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.plain_mirrors = true;
    h.curtains = false; // (rock, leaves and roof are one sheet)
    h.night[0] = 1.2f * open, h.night[1] = 1.35f * open, h.night[2] = 1.35f * open;
    h.sight = 4e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    // Every leaf, frond, vine and crown is a flat picture; the crowns are seen from below alone, with the sun on their backs.
    h.thin_one_sided = {{2, 0, 0, 3}, {2, 0, 5, 5}, {2, 1, 0, 1}, {2, 1, 3, 5}, {2, 2, 0, 1}, {2, 2, 4, 5}, {2, 3, 0, 1}, {2, 3, 3, 4}, {2, 3, 6, 6}, {3, 34, 0, 0}, {3, 34, 2, 2}, {3, 34, 5, 6},
                        {3, 34, 8, 8}, {3, 35, 1, 1}, {3, 35, 3, 3}, {3, 35, 5, 7}, {3, 35, 9, 9}, {3, 36, 2, 2}, {3, 36, 4, 8}, {3, 37, 3, 3}, {3, 37, 7, 7}, {3, 38, 0, 1}, {3, 38, 3, 3}, {4, 2, 1, 1},
                        {4, 3, 0, 2}, {4, 4, 2, 4}, {4, 5, 1, 3}, {4, 5, 7, 9}, {4, 9, 0, 0}, {4, 10, 1, 1}, {1, 0, 1, 1}, {1, 0, 9, 9}, {1, 0, 13, 13}};
    // Black at the feet of the fence and of the laboratory's walls, and on the clearing: painted shade.
    h.shades = {{4, 2, 10, 10}, {4, 11, 0, 0}, {4, 12, 0, 0}, {3, 1, 0, 0}, {3, 2, 0, 0}, {3, 3, 0, 0}, {3, 4, 0, 0}};
    // The title's own models for its shadow picture.
    h.left_out = {{4, 2, 0, 0}, {3, 0, 0, 0}};
    return h;
}

Hand rain_clearing() {
    Hand h = rain_both(1);
    // (Not in it: leaves 3/28-31 that only stand in for a bush's foot while the bush is hidden; the sun's shafts 3/32 33 39, which are added and keep their light.)
    h.models = {{0, 5, 5}, {1, 0, 0}, {2, 0, 3}, {3, 15, 16}, {3, 34, 38}, {4, 2, 10}};
    // What goes the moment the fence breaks: the laboratory's whole roof, and the fence, which is in the title's shadow picture.
    h.marks = {{3, 15, 16}, {4, 8, 8}, {4, 10, 10}};
    h.stands = {{1, 0, 0}, {2, 0, 3}, {4, 2, 7}};
    // The rock beside the clearing, which the title hides when it stands before its camera, and the ground there.
    h.lids = {{4, 6, 0, 2}, {4, 7, 0, 4}};
    h.under_lids = {{4, 2, 2, 2}, {4, 2, 4, 5}, {4, 2, 11, 12}, {4, 2, 19, 19}};
    h.air = {{31, 9, 29}, {-11250, 7150, -10500}, {750, 750, 750}};
    h.fight = {0, 8300, 0};
    h.points = {{0, 7000, 0}, 13000, {-16000, -1e9f, -20000}, {20000, 11000, 20000}, 1500, 80, 60000};
    h.triangles = 108721;
    return h;
}

// Below. The jungle is still in the picture during the fall, and stands over
// the roof's hole ever after, though the title leaves it out then: it stays.
Hand rain_lab() {
    constexpr float kOpen = 1.5f;
    Hand h = rain_both(kOpen);
    h.models = {{0, 5, 5}, {1, 0, 0}, {2, 0, 3}, {3, 0, 0}, {3, 5, 14}, {3, 27, 27}, {3, 34, 38}, {4, 1, 7}};
    h.movers = {{3, 17, 26}, {4, 0, 0}}; // the arms in the show cases, the fan
    h.marks = {{3, 0, 0}, {3, 5, 14}, {4, 1, 1}};
    // Screens keep what they show. (All of them together give less than a hundredth of the light there.)
    h.far = {{3, 9, 1, 4}, {3, 11, 0, 0}, {3, 12, 0, 0}, {3, 13, 0, 1}, {3, 13, 13, 19}};
    // The lamps' glass; small lights on panels and servers; green discs in the walls of the pits under the floor; the lamps' halos.
    h.lamp_parts = {{3, 0, 14, 15}, {3, 0, 29, 29}, {3, 10, 8, 8}, {3, 13, 4, 4}, {3, 14, 3, 3}, {3, 14, 16, 17}};
    h.dull_lamps = {{3, 0, 15, 15}, {3, 10, 8, 8}, {3, 13, 4, 4}, {3, 14, 3, 3}, {3, 14, 16, 16}};
    constexpr float kPi = 3.14159f; // (colours are pi times the light at a metre)
    const auto down = [](float radius, float angle, float r, float g, float b) { return Hand::Kind{radius, false, {{angle, {r * kPi * kOpen, g * kPi * kOpen, b * kPi * kOpen}}}}; };
    h.kinds = {down(250, 85, 0.3f, 8.0f, 5.2f), down(250, 85, 2.4f, 3.2f, 3.2f), down(300, 88, 0.27f, 0.28f, 0.22f)};
    for (const float x : {1420.0f, 6130.0f, 10830.0f}) {
        for (const float z : {-2360.0f, 2320.0f}) h.lamps.push_back({0, {x, 6100, z}, {0, -1, 0}});
    }
    for (const float x : {-420.0f, 5530.0f, 11560.0f, 17540.0f}) h.lamps.push_back({1, {x, 4790, -8480}, {0, -1, 0}});
    for (const float x : {-23830.0f, -21540.0f, -18030.0f, -15740.0f, -12230.0f, -9930.0f, -6420.0f, -4120.0f}) h.lamps.push_back({2, {x, 3080, 12060}, {0, -1, 0}});
    h.strongest_leads = true; // (the sun reaches only under the hole)
    h.lids = {{3, 5, 0, 99}, {3, 7, 0, 99}, {3, 9, 5, 99}, {3, 13, 2, 12}, {3, 14, 0, 20}};
    h.under_lids = {{3, 0, 21, 25}, {4, 1, 4, 6}};
    h.air = {{34, 14, 31}, {-26250, 100, -11250}, {750, 750, 750}}; // (up over the fence: the fall)
    h.fight = {-14000, 1300, 0};
    h.points = {{-14000, 500, 0}, 14000, {-40000, -4000, -23000}, {20000, 7200, 23000}, 1500, 100, 45000};
    h.triangles = 196227;
    return h;
}

} // namespace

const Hand& rain() {
    static const Hand below = rain_lab();
    static const Hand above = [] {
        Hand h = rain_clearing();
        h.broken = &below;
        return h;
    }();
    return above;
}

} // namespace cafe::gpu::stage
