// Eternal Paradise (gpu/stage_scene.h). A hotel's terrace between pools, late
// in the day: the sun and the sky alone. No lamp of it shines, nothing breaks
// but the floor's stones and boards, and the whole place is one still body.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

Hand terrace() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x970AE207;
    h.entries = 36;
    h.twins = {0xFC2E5568}; // (the same shore made ready for Tekken Ball: 100 of its meshes are ours)
    // (Hung from bones, so the air's light: gulls 2/20-21, the hut's curtains 3/0-1, the palm 3/5, fronds 3/8-13, 9/*.
    // For the title's shadow map alone, never seen: 2/18, 4/0.)
    h.models = {{0, 0, 0}, {1, 0, 3}, {2, 1, 17}, {2, 19, 19}, {3, 2, 4}, {3, 6, 7}};
    h.sky = {{0, 0, 0, 1}};
    h.far = {{0, 0, 2, 2}, {1, 0, 0, 1}, {1, 1, 0, 0}, {1, 2, 0, 0}, {1, 3, 0, 0}}; // the hills, the sea, two yachts
    h.thin = {{2, 2, 17, 17}, {2, 2, 24, 25}, {2, 4, 8, 8}, {2, 12, 5, 5}, {2, 14, 8, 8}, {2, 19, 4, 4}, {3, 2, 0, 0}, {3, 3, 0, 0}, {3, 3, 4, 4}, {3, 4, 1, 4}};
    h.water = {{2, 2, 12, 12}, {2, 5, 0, 0}, {2, 13, 5, 5}, {2, 14, 1, 1}, {2, 15, 4, 4}, {2, 17, 5, 5}}; // the pools (the sea's sheet is far off)
    // The houses' shadow, the light the water throws on the bridge, the dark at the foot of the walls.
    h.shades = {{2, 2, 26, 26}, {2, 0, 0, 0}};
    for (uint32_t m = 1; m <= 10; ++m) h.shades.push_back({4, m, 0, 0});
    h.faces = {{2, 3, 2, 2}}; // the slabs in the terrace's corners: their tops have the direction of their edges
    h.movers = {{3, 14, 14}}; // two swimming rings
    h.loose = {{5, 1, 24}, {5, 26, 33}};
    h.marks = {{2, 2, 3}, {2, 8, 8}, {2, 14, 14}, {2, 17, 17}};
    h.sun = Hand::Sun{51.15f, 32.2f, {1.08f, 1.035f, 0.99f}}; // the title's own key light (a quarter more, and white cloth has no folds left)
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    h.night[0] = 1.45f, h.night[1] = 1.28f, h.night[2] = 1.04f;
    h.air = {{36, 9, 42}, {-13125, 150, -12750}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 2000}, 15000, {-40000, -1e9f, -45000}, {40000, 1e9f, 42000}, 1500, 100, 120000};
    h.sight = 4e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 74495;
    return h;
}

} // namespace

const Hand& paradise() {
    static const Hand hand = terrace();
    return hand;
}

} // namespace cafe::gpu::stage
