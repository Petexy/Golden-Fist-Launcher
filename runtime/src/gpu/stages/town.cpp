// Historic Town Square (gpu/stage_scene.h): the market place of an old German
// town at noon. Nothing of it breaks and nothing turns with the fight; barrels,
// planters, stalls and a cafe's fence stand round 18 x 18 m. No lamp is lit by
// day (the lanterns on the houses are dark ones).

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x2EF139EF;
    h.entries = 34;
    h.models = {{0, 0, 0}, {1, 0, 3}, {2, 0, 12}, {3, 0, 6}, {4, 6, 6}, {4, 8, 9}, {4, 11, 12}, {4, 14, 14}, {4, 16, 17}, {4, 19, 19}, {4, 24, 24}};
    h.left_out = {{3, 0, 1, 2}}; // (what the title draws its shadow picture from: blocks, and a black sheet over all of the ground)
    // Dark see-through films, shade painted on the barrels, planters and stalls, millimetres before them.
    h.shades = {{4, 7, 0, 1}, {4, 10, 0, 0}, {4, 13, 0, 0}, {4, 15, 0, 0}, {4, 18, 0, 0}, {4, 20, 0, 0}, {4, 21, 0, 0}};
    h.sky = {{0, 0, 0, 0}};
    h.far = {{2, 0, 0, 0}};      // (flat pictures of houses at the streets' ends, their light painted in)
    // (Petals and leaves that are drawn from both sides.)
    h.thin = {{2, 3, 15, 15}, {2, 7, 22, 22}, {2, 9, 5, 5}, {2, 10, 1, 1}, {4, 9, 15, 15}, {4, 11, 3, 3}, {4, 12, 8, 8}, {4, 14, 4, 4}};
    h.cloth = {{4, 6, 5, 5}, {4, 9, 0, 0}, {4, 11, 10, 10}, {4, 12, 2, 2}, {4, 14, 0, 0}}; // awnings and parasols, each of two sheets
    h.water = {{4, 24, 0, 0}};   // the fountain's
    h.painted = {{2, 2, 52, 52}}; // (an awning dyed green)
    h.movers = {{4, 0, 5}, {4, 22, 23}}; // baskets and fruit that fly off, balloons, the frog and the lid of the music box
    h.loose = {{5, 0, 50}};
    h.marks = {{1, 0, 0}, {2, 1, 10}};
    h.sun = Hand::Sun{45, 60, {1.15f, 1.10f, 0.99f}};
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    h.sky_colour = 0.15f; // (painted a deep blue: .07 .18 .78)
    for (float& n : h.night) n = 4.3f;
    h.air = {{49, 9, 53}, {-12000, 150, -13000}, {500, 600, 500}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 18000, {-32000, -1e9f, -40000}, {32000, 1e9f, 40000}, 1200, 100, 90000};
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 159030;
    return h;
}

} // namespace

const Hand& town() {
    static const Hand hand = whole();
    return hand;
}

} // namespace cafe::gpu::stage
