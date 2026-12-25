// Tekken Ball's school yard (gpu/stage_scene.h): Sakura Schoolyard to the
// last tree, but for the ground: one piece of 30 m in place of the tiles that
// repeat, its middle 5 m to the side. Sun, sky and strengths are that stage's.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
const Hand& sakura();
namespace {

Hand school_court() {
    Hand h = sakura();
    h.first_entry = 0xED533F11;
    h.entries = 29;
    h.twins = {};
    // (1/6: what the title shows for a lantern and a bush it hides near its camera.)
    h.models = {{0, 0, 1}, {1, 0, 4}, {1, 7, 7}};
    h.cards = {{1, 0, 0, 2}, {1, 3, 0, 0}, {1, 4, 0, 0}, {1, 7, 0, 2}, {1, 7, 37, 44}};
    h.bodies = h.cards;
    // (The yard's own ground round it lies 3 cm higher, as there.)
    h.lids = {{1, 2, 2, 2}};
    h.under_lids = {{0, 1, 0, 1}};
    h.loose = {{2, 0, 16}};
    h.marks = {{0, 0, 0}, {1, 1, 2}, {1, 7, 7}};
    h.air = {{37, 9, 33}, {-18500, 150, -12000}, {750, 750, 750}};
    h.fight = {-5000, 1300, 0};
    h.points.middle = {-5000, 500, 0};
    h.triangles = 26541;
    return h;
}

} // namespace

const Hand& ball_school() {
    static const Hand hand = school_court();
    return hand;
}

} // namespace cafe::gpu::stage
