// Tulip Festival (gpu/stage_scene.h). The village, its meadow and the sky are
// one body that goes and turns with the fight; the soil and tulips the fight
// stands in are tiles that stay in the world. No lamp shines by day.

#include "gpu/stage_scene.h"

#include <cstdio>
#include <cstdlib>

namespace cafe::gpu::stage {
namespace {

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xC947CBE3;
    h.entries = 35;
    h.twins = {0x6036F00B, 0x9DCF087E}; // (with a ring's side round it; at another hour)
    // (The flags, 3/0-2, hang from bones: the air's light.)
    h.models = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {3, 3, 9}, {3, 14, 26}};
    h.sky = {{0, 0, 13, 14}};
    for (uint32_t m = 14; m <= 26; ++m) h.cards.push_back({3, m, 0, 0});
    h.painted = {{0, 0, 16, 17}, {3, 27, 0, 6}, {3, 28, 0, 0}, {3, 29, 0, 0}};
    for (uint32_t m = 4; m <= 9; ++m) h.painted.push_back({3, m, 3, 3});
    for (uint32_t m = 16; m <= 47; ++m) h.painted.push_back({4, m, 0, 4});
    for (uint32_t m = 4; m <= 9; ++m) h.thin.push_back({3, m, 0, 4});
    for (uint32_t m = 0; m <= 47; ++m) h.thin.push_back({4, m, 0, 4});
    h.field = {{4, 0, 47}};
    h.field_period = 15000;
    h.movers = {{1, 1, 16}, {2, 1, 4}, {3, 10, 13}, {3, 27, 30}}; // cars and boats, sails, the clock's hand, balloons, the engine
    h.loose = {{5, 3, 14}};
    h.marks = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
    h.sun = Hand::Sun{270, 56, {1.25f, 1.18f, 1.06f}};
    h.sky_picture = true;
    h.throws = 1;
    h.night[0] = 1.7f, h.night[1] = 1.35f, h.night[2] = 1.0f;
    h.air = {{25, 9, 25}, {-9000, 150, -9000}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 15000, {-40000, -1e9f, -40000}, {40000, 1e9f, 40000}, 1500, 100, 120000};
    h.sight = 5e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false; // (by day, 160 m off: a glow, no light worth the name)
    h.triangles = 161040;
    // (TTT2_RT_LIGHT_SUN=heading,height[,strength]: another sun, to choose it by.)
    if (const char* s = std::getenv("TTT2_RT_LIGHT_SUN")) {
        float strength = 1;
        if (std::sscanf(s, "%f,%f,%f", &h.sun->heading, &h.sun->height, &strength) == 3) {
            for (float& c : h.sun->light) c *= strength;
        }
    }
    return h;
}

} // namespace

const Hand& tulip() {
    static const Hand hand = whole();
    return hand;
}

} // namespace cafe::gpu::stage
