// Fallen Garden (gpu/stage_scene.h): a dead pond of lotuses under a storm that
// has no end and no way out: one place, nothing in it breaks. No sun, no moon,
// no lamp, no fire. What light there is comes from the sky, low all round: the
// storm's grey edge, and in it the holes through which the heaven this garden
// was still shows, violet: together about as much from every side. The water is
// black and mirrors both.
//
// The ghosts of the green lotuses (1/5 to 1/17) and the light on the waves are
// added to the picture by the title: they glow, and give nothing off.

#include "gpu/stages/dead_garden.h"

namespace cafe::gpu::stage {

Hand dead_garden(uint32_t first_entry, uint32_t more) {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = first_entry;
    h.entries = 34;
    // Not in it: a square of the title's own (1/4), smoke in a book of pictures far off (2/0), the falling petals (3/0-1:
    // a curtain whose picture slides), what the title draws upside down for its mirror (2/9, 4/0-1), splashes (5/*).
    h.models = {{0, 0, 1}, {1, 0, 3}, {2, 1, 8}, {4, 2, 18}, {4, 26 + more, 30 + more}};
    h.movers = {{4, 19 + more, 25 + more}}; // lotuses on long stems: they sway by a hand's breadth
    h.sky = {{1, 0, 0, 0}, {1, 1, 0, 0}, {2, 1, 0, 1}};
    // Clouds and mist before it, black falls, a dead turtle in it. And the splinters that fall when the fight begins: the heaven's
    // picture is on them (they lie under the water afterwards).
    h.far = {{1, 2, 0, 0}, {1, 3, 0, 0}, {2, 1, 7, 7}, {2, 1, 10, 10}, {2, 1, 13, 13}, {2, 1, 29, 29}};
    for (uint32_t m = 2; m <= 18; ++m) h.far.push_back({4, m, 0, 0});
    h.left_out = {{2, 1, 24, 24}, {2, 1, 28, 28}}; // (black mist, black by its paint)
    h.water = {{0, 0, 0, 0}, {0, 1, 0, 0}, {2, 1, 2, 2}};
    h.painted = {{0, 0, 0, 0}, {0, 1, 0, 0}, {2, 1, 2, 2}, {2, 1, 24, 24}, {2, 1, 28, 28}};
    // What is left of the living island and its tree lies right on the dead ones, and may go before the fight is over.
    h.lids = {{2, 2, 0, 1}};
    h.under_lids = {{2, 1, 18, 18}, {2, 1, 20, 20}};
    // Petals and withered leaves; blossoms, twigs and reeds on flat pictures.
    for (uint32_t m = 19; m <= 30; ++m) h.thin.push_back({4, m + more, 0, 99});
    for (uint32_t m = 3; m <= 8; ++m) h.thin_one_sided.push_back({2, m, 0, 0});
    for (const uint32_t p : {14u, 17u, 21u, 22u, 25u}) h.thin_one_sided.push_back({2, 1, p, p});
    h.bodies = {{2, 1, 21, 21}};
    for (uint32_t m = 3; m <= 8; ++m) h.bodies.push_back({2, m, 0, 0});
    h.marks = {{2, 1, 1}, {4, 26 + more, 29 + more}};
    h.overcast = true;
    h.sky_picture = true;
    // (Dim, and nearly all of it from low down: worked out as it is, shown as an eye sees it.)
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.6f, 0.02f};
    h.plain_mirrors = true;
    h.curtains = false;
    h.night[0] = 2.7f, h.night[1] = 2.5f, h.night[2] = 3.7f; // (violet: the sky behind the storm)
    // (There is no lamp. The first of the list has to be one: it gives nothing.)
    h.kinds = {{500, false, {{180, {0, 0, 0}}}}};
    h.lamps = {{0, {0, 100000, 0}, {0, -1, 0}}};
    h.air = {{27, 9, 27}, {-9750, 100, -9750}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 15000, {-60000, -5000, -60000}, {70000, 30000, 70000}, 8000, 100, 1.2e6f};
    h.sight = 4e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 12614;
    return h;
}

const Hand& fallen() {
    static const Hand garden = dead_garden(0x0AE5CD1D, 0);
    return garden;
}

} // namespace cafe::gpu::stage
