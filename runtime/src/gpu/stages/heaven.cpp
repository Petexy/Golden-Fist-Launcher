// Heavenly Garden (gpu/stage_scene.h). A lotus pond on an island in a violet
// heaven: all of it, the water too, is one body that goes and turns with the
// fight. White clouds stand all round, no lamp burns; the sun is not painted
// in the sky, but it is in the stage's numbers and on the clouds.
//
// Its second state is no break: when the last opponent of Arcade becomes
// Unknown, the next round is fought in the same garden 7 m lower, dead, under a
// black storm. The pieces of the painted heaven fall at its start. There no sun
// is left: light comes from the storm's pale rim and through the holes in it,
// where the violet heaven still stands. (Fallen Garden is that place, to the
// last triangle.)

#include "gpu/stages/dead_garden.h"

namespace cafe::gpu::stage {
namespace {

Hand both() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xB31E16F5;
    h.entries = 34;
    h.sky_picture = true;
    h.plain_mirrors = true;
    h.sight = 4e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.curtains = false;
    h.fireworks = false;
    return h;
}

Hand living() {
    Hand h = both();
    // Not in it: dummies (0/2, 1/19), the dome and flowers of the title's own small mirror picture (4/0, 4/1, 2/9),
    // birds and deer on the wing or on a sheet of many pictures (3/2-22), single petals (4/19-29).
    h.models = {{0, 13, 13}, {1, 18, 18}, {1, 20, 21}, {2, 13, 14}, {4, 46, 46}};
    // The lotuses and their stems sway by a hand's breadth, the islands beyond the pond go up and down by metres.
    h.movers = {{0, 3, 12}, {0, 15, 31}, {2, 15, 21}, {4, 42, 45}};
    h.sky = {{1, 18, 0, 0}};
    h.far = {{1, 18, 1, 1}, {1, 20, 0, 0}, {1, 21, 0, 0}, {2, 13, 0, 1}, {2, 13, 8, 12}, {2, 13, 27, 28}}; // clouds, a turtle a thousand metres off, lakes, cliffs and mist far below
    h.water = {{0, 13, 0, 0}};
    h.clear = h.water; // (its blue is in the shore under it, 4/46:3)
    // The lake's sheet lies over the edges of the pond's in one plane.
    h.lids = {{2, 13, 14, 14}};
    h.under_lids = {{0, 13, 0, 0}, {4, 46, 3, 3}};
    h.painted = {{2, 13, 14, 14}}; // the lake round the pond: rosy with the sky, in its vertices
    h.cards = {{2, 14, 9, 9}, {4, 46, 4, 9}}; // flamingos, deer, a zebra, a horse
    h.thin = {{4, 46, 0, 2}, {2, 13, 24, 25}};
    for (const Hand::Models& m : h.movers) {
        for (uint32_t k = m.first; k <= m.last && m.pack != 2; ++k) h.thin.push_back({m.pack, k, 0, 9});
    }
    h.thin_one_sided = {{2, 13, 3, 3}, {2, 13, 17, 18}, {2, 13, 20, 22}, {2, 14, 1, 3}, {2, 14, 5, 5}};
    h.bodies = {{2, 13, 3, 3}, {2, 13, 17, 18}, {2, 13, 20, 21}, {2, 14, 1, 1}, {2, 14, 9, 9}, {4, 46, 4, 9}};
    h.marks = {{2, 13, 14}, {4, 46, 46}};
    h.sun = Hand::Sun{40, 60, {0.95f, 0.94f, 0.9f}};
    h.sky_colour = 0.7f; // (white mist and clouds stand before the violet on every side)
    h.throws = 1;
    for (float& n : h.night) n = 0.85f;
    h.air = {{37, 9, 37}, {-13500, 7150, -13500}, {750, 750, 750}};
    h.fight = {0, 8300, 0};
    // (Every leaf throws a shadow with an edge, on the bed too, where the points then lie three times closer: so no closer than that.)
    h.points = {{0, 7500, 0}, 16000, {-20000, 5000, -20000}, {20000, 9000, 20000}, 2000, 125, 60000};
    h.triangles = 11216;
    return h;
}

} // namespace

const Hand& heaven() {
    static const Hand after = dead_garden(0xB31E16F5, 11);
    static const Hand whole = [] {
        Hand h = living();
        h.broken = &after;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
