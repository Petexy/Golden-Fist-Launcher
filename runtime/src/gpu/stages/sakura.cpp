// Sakura Schoolyard (gpu/stage_scene.h). The yard, the school, its garden, the
// city round it and the sky are one body that goes and turns with the fight;
// nothing of it moves by itself and nothing breaks. The sand the fight stands
// on is tiles that stay in the world, but all of them are one flat square: they
// are read as a part of the still body, at the same height (no Field). Only the
// sun and the sky shine: no lamp of the stage is lit by day.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x281F19EF;
    h.entries = 29;
    h.twins = {0xED533F11}; // (the same yard with a fixed square of ground)
    h.models = {{0, 0, 36}, {1, 0, 4}, {1, 6, 6}};
    h.sky = {{0, 0, 0, 0}};
    // Trees and people on flat pictures.
    h.cards = {{1, 0, 0, 2}, {1, 3, 0, 0}, {1, 4, 0, 0}, {1, 6, 0, 1}, {1, 6, 37, 45}};
    h.shades = {{1, 5, 0, 0}}; // painted under the people's pictures
    h.sheets = {{{1, 3, 0, 0}, 4, 16}, {{1, 4, 0, 0}, 4, 16}}; // one of 64 pictures at a time
    h.bodies = h.cards; // round, not boards
    // The yard's own ground is a sheet with a hole, 12 m off, 3 cm over the tiles that go on under it: one sees between
    // the two, and there the tiles must not lie in its shade.
    h.lids = {{1, 2, 2, 2}};
    for (uint32_t m = 1; m <= 36; ++m) h.under_lids.push_back({0, m, 0, 0});
    h.water = {{1, 2, 3, 3}}; // the garden's pond
    h.loose = {{2, 0, 15}};
    h.marks = {{0, 0, 0}, {1, 1, 2}, {1, 6, 6}};
    h.sun = Hand::Sun{285, 40, {1.25f, 1.156f, 1.0f}};
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    h.night[0] = 0.8f, h.night[1] = 0.7f, h.night[2] = 0.6f;
    h.air = {{25, 9, 25}, {-12000, 150, -12000}, {1000, 750, 1000}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 15000, {-40000, -1e9f, -40000}, {40000, 1e9f, 40000}, 1500, 100, 120000};
    h.sight = 5e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 28079;
    return h;
}

} // namespace

const Hand& sakura() {
    static const Hand hand = whole();
    return hand;
}

} // namespace cafe::gpu::stage
