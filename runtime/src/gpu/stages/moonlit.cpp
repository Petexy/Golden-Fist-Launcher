// Moonlit Wilderness (gpu/stage_scene.h): the cloister garden of a ruined
// abbey over the sea, on a clear night. The full moon stands low behind the
// tall wall of traceried windows at the garden's end and is the only light but
// the sky's: no lamp burns, no window is lit. That wall breaks; from then on
// the fight has the garden and the court behind it, both under the open moon.
//
// What each state shows stands in the stage's own table of what its breaks
// hide and show (its 25th file). There is no fall: one place that grows.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

// What both have: the moon, the sky, the garden, its walls, the land and the sea.
Hand both() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xF0059F11;
    h.entries = 34;
    h.sky = {{0, 4, 0, 15}}; // the dome, the moon's own picture, sheets of cloud
    h.far = {{0, 2, 4, 5}};  // the sea, 40 m off and more: the moon's glitter on it is painted, and slides
    // Reeds, twigs and flowers on flat pictures.
    h.thin_one_sided = {{0, 2, 9, 9}, {2, 3, 5, 5}, {2, 7, 3, 3}, {2, 7, 6, 6}, {2, 9, 3, 3}, {2, 9, 7, 7}, {2, 9, 11, 11},
                        {2, 11, 14, 16}, {2, 11, 18, 19}, {2, 13, 1, 1}, {2, 13, 15, 17}, {2, 13, 19, 20}, {2, 17, 1, 1}, {3, 1, 10, 10}};
    for (uint32_t m = 0; m <= 11; ++m) h.thin_one_sided.push_back({1, m, 0, 0});
    // Leaves: the moon stands behind most of them, and an ivy's leaf lets no more through than an awning (a petal, kThin, more than twice that).
    h.cloth = {{0, 2, 11, 11}, {0, 3, 9, 10}};
    // The title's own models for its shadow picture.
    h.left_out = {{3, 0, 0, 0}, {3, 2, 0, 0}};
    // The moon where its picture stands in the sky (14.8, 31.9, 114.3 m). Light
    // is worked out as it is and shown as an eye sees it: at night most of the
    // place is in the shade, which the title's way would leave black.
    // kOpen: how far that eye is open.
    constexpr float kOpen = 1.5f;
    h.sun = Hand::Sun{7.4f, 15.5f, {0.52f * kOpen, 0.81f * kOpen, 1.0f * kOpen}}; // (.74, .91, 1 on the screen: the title's own moonlight)
    h.sky_picture = true;
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.8f, 0.05f};
    h.plain_mirrors = true;
    h.curtains = false;
    h.night[0] = 1.6f * kOpen, h.night[1] = 1.5f * kOpen, h.night[2] = 1.3f * kOpen;
    h.sight = 9e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    // The garden's walls, which the title hides when they stand before its camera (it leaves a strip 30 cm high, 2/19-27, 1/20-22, 4/9: not in the room).
    for (uint32_t m = 0; m <= 18; ++m) h.lids.push_back({2, m, 0, 99});
    h.under_lids = {{3, 1, 0, 9}, {3, 1, 11, 12}};
    // Those walls stand against one another: where one is hidden, the next one's end is seen.
    h.under_lids.insert(h.under_lids.end(), h.lids.begin(), h.lids.end());
    h.loose = {{5, 0, 36}};
    return h;
}

Hand garden() {
    Hand h = both();
    h.models = {{0, 2, 4}, {1, 0, 11}, {2, 0, 18}, {3, 0, 1}, {4, 7, 8}, {4, 10, 14}};
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 7, 10, 11}, {4, 7, 25, 26}}) h.cloth.push_back(p);
    h.thin_one_sided.push_back({4, 7, 12, 12});
    for (const uint32_t m : {7u, 10u, 11u, 12u, 13u}) h.lids.push_back({4, m, 0, 99}), h.under_lids.push_back({4, m, 0, 99});
    h.under_lids.push_back({4, 8, 1, 1});
    h.under_lids.push_back({4, 14, 0, 0});
    h.marks = {{4, 7, 8}, {4, 10, 14}}; // (the wall itself is in the title's shadow picture)
    // In the shade of its walls the eye opens further than in the open moon of the court: a fighter is seen about as well as in the bar's light from the night.
    h.eye = {1.6f, 0, 1.6f};
    h.air = {{31, 11, 23}, {-11250, 100, -7500}, {750, 750, 750}};
    h.fight = {0, 1300, 1000};
    h.points = {{0, 500, 1000}, 13000, {-24000, -1e9f, -20000}, {24000, 1e9f, 30000}, 1500, 100, 120000};
    h.triangles = 83295;
    return h;
}

// The wall is gone but for its stumps.
Hand court() {
    Hand h = both();
    h.models = {{0, 2, 4}, {1, 0, 19}, {2, 0, 18}, {3, 0, 3}, {4, 0, 6}, {5, 37, 37}};
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{1, 12, 0, 5}, {1, 13, 8, 8}, {1, 15, 16, 17}, {1, 17, 16, 20}, {1, 18, 5, 7}, {1, 19, 4, 4}, {1, 19, 9, 9}, {5, 37, 9, 9}, {5, 37, 11, 12}}) {
        h.cloth.push_back(p);
    }
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{1, 12, 19, 19}, {1, 14, 5, 5}, {5, 37, 10, 10}}) h.thin_one_sided.push_back(p);
    for (uint32_t m = 0; m <= 6; ++m) h.thin_one_sided.push_back({4, m, 0, 0});
    for (const uint32_t m : {12u, 17u, 18u, 19u}) h.lids.push_back({1, m, 0, 99}), h.under_lids.push_back({1, m, 0, 99});
    h.lids.push_back({5, 37, 0, 99}); // (the stump is hidden as the whole wall was)
    h.under_lids.push_back({5, 37, 0, 99});
    h.under_lids.push_back({1, 14, 0, 0}); // (its end lies in the thick corner of 1/12)
    h.under_lids.push_back({3, 3, 0, 4});
    h.under_lids.push_back({3, 3, 10, 16});
    h.marks = {{1, 12, 19}, {3, 2, 3}, {4, 0, 0}, {4, 4, 5}, {5, 37, 37}}; // (the court's side walls 1/19 are in the title's shadow picture)
    h.air = {{31, 11, 39}, {-11250, 100, -7500}, {750, 750, 750}};
    h.fight = {0, 1300, 7000};
    h.points = {{0, 500, 7000}, 18000, {-24000, -1e9f, -20000}, {24000, 1e9f, 38000}, 1500, 100, 120000};
    h.triangles = 122700;
    return h;
}

} // namespace

const Hand& moonlit() {
    static const Hand broken = court();
    static const Hand whole = [] {
        Hand h = garden();
        h.broken = &broken;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
