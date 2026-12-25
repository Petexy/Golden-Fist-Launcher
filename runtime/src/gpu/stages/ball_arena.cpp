// Tekken Ball's arena (gpu/stage_scene.h): World Arena, its hall cut into
// other parts, without the sign on the ring's floor. Every lamp hangs where it
// hangs there: lamps and strengths are that stage's.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
const Hand& arena();
namespace {

Hand arena_court() {
    Hand h = arena();
    h.first_entry = 0x54A8E4F9;
    h.entries = 30;
    h.twins = {};
    // (Not in it, as there: what the title draws its shadow picture from, 0/12, the last parts of each fence and post.)
    h.models = {{0, 3, 11}, {1, 0, 15}, {2, 0, 15}};
    h.left_out.clear();
    for (uint32_t m = 0; m <= 7; ++m) h.left_out.push_back({2, m, 5, 6});
    for (uint32_t m = 8; m <= 15; ++m) h.left_out.push_back({2, m, 7, 7});
    h.sky = {{1, 0, 0, 0}};
    h.far = {{1, 10, 1, 1}, {1, 0, 7, 7}, {1, 0, 11, 13}, {1, 0, 23, 27}};
    h.lamp_parts = {{1, 0, 4, 4}};
    for (uint32_t m = 2; m <= 5; ++m) h.lamp_parts.push_back({1, m, 2, 2});
    for (uint32_t m = 8; m <= 15; ++m) h.far.push_back({2, m, 2, 2}), h.lamp_parts.push_back({2, m, 5, 5});
    h.dull_lamps = h.lamp_parts;
    h.lamp_parts.insert(h.lamp_parts.end(), {{1, 0, 24, 24}, {1, 2, 3, 3}, {1, 3, 4, 4}, {1, 4, 4, 4}, {1, 5, 4, 4}, {1, 11, 0, 0}, {1, 12, 0, 0}});
    for (Hand::Glow& g : h.glows) g.part = g.part.model == 3 ? Hand::Parts{1, 10, 1, 1} : Hand::Parts{1, 0, 23, 23}; // the big screen, the boards
    h.as_is.clear(); // (the lines on the floor are paint, which is lit)
    h.sheets = {{{1, 13, 0, 0}, 4, 64}, {{1, 14, 0, 0}, 4, 64}, {{1, 10, 1, 1}, 32, 16}};
    h.marks = {{1, 0, 10}, {2, 0, 7}};
    h.triangles = 54624;
    return h;
}

} // namespace

const Hand& ball_arena() {
    static const Hand hand = arena_court();
    return hand;
}

} // namespace cafe::gpu::stage
