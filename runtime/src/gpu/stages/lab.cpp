// The Fight Lab's laboratory (gpu/stage_scene.h): the one under Tropical
// Rainforest, before anybody fell through its roof. Walls, floor, lamps and
// show cases stand where they stand there, so the lamps, their strengths and
// the daylight are that stage's; here the roof is whole, steel with panes of
// glass, and over it lies the open sky and no jungle. Nothing breaks.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
const Hand& rain();
namespace {

Hand laboratory() {
    Hand h = *rain().broken;
    h.first_entry = 0x34BE3396;
    h.entries = 30;
    h.twins = {};
    h.models = {{0, 0, 0}, {1, 0, 2}, {1, 7, 27}, {2, 0, 0}, {2, 2, 2}};
    h.left_out = {{1, 0, 0, 0}}; // the title's own model for its shadow picture
    h.sky = {{0, 0, 0, 0}};
    h.thin_one_sided.clear();
    h.movers = {{1, 28, 32}, {2, 1, 1}}; // the arms in the show cases, the fan
    h.loose = {{3, 0, 54}};
    h.stands.clear();
    h.marks = {{1, 0, 0}, {1, 11, 12}, {2, 0, 0}};
    h.shades = {{1, 3, 0, 0}, {1, 4, 0, 0}, {1, 5, 0, 0}, {1, 6, 0, 0}}; // black at the walls' feet
    // Screens keep what they show.
    h.far = {{1, 11, 1, 3}, {1, 13, 0, 0}, {1, 14, 0, 1}, {1, 15, 0, 0}, {1, 16, 0, 1}, {1, 16, 13, 17}};
    // The lamps' glass and halos; small lights on panels and servers; green discs in the walls of the pits under the floor.
    h.dull_lamps = {{1, 0, 9, 9}, {1, 12, 8, 8}, {1, 16, 4, 4}, {1, 18, 3, 3}, {1, 19, 3, 3}, {1, 20, 3, 3}, {1, 21, 2, 2}, {1, 23, 11, 11}, {1, 24, 11, 11}, {1, 25, 11, 11}, {1, 26, 10, 10}};
    h.lamp_parts = h.dull_lamps;
    h.lamp_parts.insert(h.lamp_parts.end(), {{1, 0, 8, 8}, {1, 23, 12, 12}, {1, 24, 12, 12}, {1, 25, 12, 12}, {1, 26, 11, 11}, {2, 0, 6, 6}, {2, 0, 17, 17}, {2, 0, 29, 29}, {2, 0, 41, 41}, {2, 0, 53, 53}});
    // Walls, machines and show cases the title hides when they stand before its camera, and the floor under them.
    h.lids = {{1, 7, 0, 99}, {1, 9, 0, 99}, {1, 11, 4, 99}, {1, 16, 2, 12}};
    for (uint32_t m = 18; m <= 27; ++m) h.lids.push_back({1, m, 0, 99});
    h.under_lids = {{1, 0, 15, 16}, {2, 0, 0, 2}, {2, 0, 11, 13}, {2, 0, 22, 25}, {2, 0, 34, 37}, {2, 2, 36, 38}};
    h.air = {{34, 9, 31}, {-26250, 100, -11250}, {750, 750, 750}};
    h.triangles = 96191;
    return h;
}

} // namespace

const Hand& lab() {
    static const Hand hand = laboratory();
    return hand;
}

} // namespace cafe::gpu::stage
