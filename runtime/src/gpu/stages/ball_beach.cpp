// Tekken Ball's beach (gpu/stage_scene.h): Eternal Paradise's terrace made
// ready for a ball. All that is the same stands at the same place and is lit
// alike, so the sun, the sky and their strengths are that stage's; what
// differs is the floor (sand marks, no ropes at its edge), the hut without
// its curtains, and the numbers of the models.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
const Hand& paradise();
namespace {

Hand beach_court() {
    Hand h = paradise();
    h.first_entry = 0xFC2E5568;
    h.entries = 36;
    h.twins = {};
    // (Hung from bones, so the air's light: gulls 2/18-19, the palm 3/3, fronds 3/6-11, 9/*. For the title's shadow map
    // alone: 2/16, 4/0. The sun's glare 0/1 is added to the sky.)
    h.models = {{0, 0, 0}, {1, 0, 3}, {2, 1, 15}, {2, 17, 17}, {3, 0, 2}, {3, 4, 5}};
    h.thin = {{2, 1, 17, 17}, {2, 1, 24, 25}, {2, 4, 8, 8}, {2, 10, 3, 3}, {2, 12, 8, 8}, {2, 17, 4, 4}, {3, 0, 0, 0}, {3, 1, 0, 0}, {3, 1, 4, 4}, {3, 2, 1, 4}};
    h.water = {{2, 1, 12, 12}, {2, 5, 0, 0}, {2, 11, 5, 5}, {2, 12, 1, 1}, {2, 13, 4, 4}, {2, 15, 5, 5}};
    h.shades = {{2, 1, 26, 26}, {2, 0, 0, 0}};
    for (uint32_t m = 1; m <= 8; ++m) h.shades.push_back({4, m, 0, 0});
    h.faces = {{2, 3, 3, 3}}; // the slabs in the corners: their tops have the direction of their edges
    h.movers = {{3, 12, 13}}; // the swimming rings
    h.loose = {{5, 0, 5}};    // what the ball throws up
    h.marks = {{2, 1, 1}, {2, 3, 3}, {2, 8, 8}, {2, 12, 12}, {2, 15, 15}};
    h.triangles = 68535;
    return h;
}

} // namespace

const Hand& ball_beach() {
    static const Hand hand = beach_court();
    return hand;
}

} // namespace cafe::gpu::stage
