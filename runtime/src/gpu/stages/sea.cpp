// Bountiful Sea (gpu/stage_scene.h): the deck of a fishing boat under way, a
// low sun over the bow, the sea and the sky all round. One state, nothing of
// it breaks. No lamp shines by day.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xA48D5C8C;
    h.entries = 37;
    // Not in it: the sun's painted glare (0/0), what hangs from bones (flags 0/2-4,
    // fish 1/0-9, gulls 2/9-16: the air's light), a helper sheet (2/3), sheets for the
    // title's shadow picture alone (3/1, 4/5), the spray (3/2, 3/4), and the side
    // walls' see-through twins, shown in their place near the camera (4/2, 4/7).
    h.models = {{0, 1, 1}, {1, 10, 10}, {3, 0, 0}, {3, 3, 3}, {3, 5, 5}, {4, 0, 1}, {4, 3, 4}, {4, 6, 6}, {4, 8, 17}};
    h.left_out = {{3, 3, 0, 0}, {3, 5, 0, 0}}; // water that runs from the scuppers
    // What the title hides when it stands before its camera, and the deck and the hold's floor under it.
    h.lids = {{4, 1, 0, 99}, {4, 15, 0, 99}, {4, 16, 0, 99}, {4, 17, 1, 1}};
    h.under_lids = {{3, 0, 10, 10}, {3, 0, 15, 15}, {3, 0, 20, 20}, {3, 0, 26, 26}, {4, 17, 5, 5}};
    h.sky = {{0, 1, 0, 0}};
    h.cards = {{4, 0, 2, 2}, {4, 6, 13, 13}, {4, 11, 15, 15}, {4, 12, 1, 1}, {4, 13, 1, 1}, {4, 17, 4, 4}}; // (bolts)
    h.movers = {{2, 0, 2}, {2, 4, 8}}; // two ships and their flags
    h.marks = {{3, 0, 0}};
    h.sun = Hand::Sun{167.5f, 32.3f, {1.26f, 1.26f, 1.16f}};
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    h.night[0] = 1.0f, h.night[1] = 0.8f, h.night[2] = 0.68f;
    h.air = {{27, 9, 35}, {-9750, 150, -12750}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 17000, {-16000, -7000, -31000}, {16000, 16000, 47000}, 1500, 75, 120000};
    h.sight = 2e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 68471;
    return h;
}

} // namespace

const Hand& sea() {
    static const Hand hand = whole();
    return hand;
}

} // namespace cafe::gpu::stage
