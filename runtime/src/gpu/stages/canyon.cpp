// Condor Canyon (gpu/stage_scene.h): a terrace on the rim of a canyon at noon,
// and the canyon's floor 7 m below it once its low wall broke. One sun, high
// over the desert behind the camera, and the sky light both: above all lies
// open to them, below only a strip and the far wall do, the rest is a cave
// under the terrace with a stream in it. No lamp burns in either.
//
// What each state shows stands in the stage's own table of what its breaks
// hide and show (its 27th file).

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

// What both have: the sun, the sky, the far rocks, the pieces that fly.
Hand canyon_both() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xB5F036F5;
    h.entries = 36;
    h.twins = {0x7652300B}; // (its old form with mushrooms on it, which no mode shows any more: Mushroom Battle is fought on ours, on Naraku and on Bountiful Sea)
    h.sky = {{0, 1, 0, 0}, {1, 0, 0, 0}}; // (the clouds are sheets before it)
    h.far = {{0, 2, 0, 0}, {3, 4, 0, 1}};  // a painted chain of rocks; the canyon upstream, its light painted in
    h.loose = {{5, 9, 22}, {5, 31, 64}, {5, 66, 84}};
    h.sun = Hand::Sun{15, 60, {1.33f, 1.21f, 1.07f}};
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    h.curtains = false; // (the rock is one sheet, bent in folds)
    h.night[0] = 2.0f, h.night[1] = 1.6f, h.night[2] = 1.45f;
    h.sight = 4e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    return h;
}

Hand canyon_rim() {
    Hand h = canyon_both();
    // (Not in it: the heat haze 0/0, the title's shadow model 0/3, condors 1/3-5, which hang from bones, the dust 2/4.
    // Of 4/73 to 4/90 what only stands in for a wall's foot while the wall is hidden: in the wall's own plane.)
    h.models = {{0, 1, 2}, {1, 0, 2}, {2, 0, 3}, {3, 4, 5}, {4, 0, 1}, {4, 57, 72}, {4, 80, 84}, {4, 87, 87}, {4, 89, 89}};
    h.left_out = {{4, 1, 0, 0}};
    // Twigs, leaves and grass on flat pictures.
    h.thin_one_sided = {{2, 0, 0, 0}, {2, 0, 2, 3}, {2, 0, 6, 8}, {2, 0, 10, 12}, {2, 2, 0, 0}, {2, 3, 0, 0}, {4, 57, 1, 1}, {4, 58, 5, 5}, {4, 58, 7, 7}, {4, 60, 1, 1},
                        {4, 62, 1, 1}, {4, 62, 4, 5}, {4, 63, 5, 5}, {4, 64, 0, 0}, {4, 65, 0, 0}, {4, 67, 0, 0}, {4, 68, 0, 0}, {4, 69, 0, 0}, {4, 72, 0, 1}, {4, 83, 2, 2}, {4, 84, 0, 1}};
    h.bodies = {{2, 0, 2, 3}, {2, 0, 6, 8}, {2, 0, 10, 12}, {2, 2, 0, 0}, {2, 3, 0, 0}, {4, 84, 0, 1}};
    h.water = {{1, 2, 0, 0}};
    h.painted = {{1, 2, 0, 0}};
    h.lamp_parts = {{4, 91, 0, 0}, {4, 92, 0, 0}, {4, 93, 0, 0}}; // (no lamps: the sun's own shafts in the canyon's dust, which keep their light)
    h.marks = {{4, 57, 63}, {4, 66, 66}, {4, 80, 84}};
    // The low rocks round the terrace, which the title hides (with the plants on them) when they stand before its
    // camera, and the ground there. (The plants themselves are none: their shade belongs on the ground beside them.)
    h.lids = {{4, 57, 2, 2}, {4, 58, 3, 3}, {4, 59, 0, 0}, {4, 60, 2, 3}, {4, 61, 1, 1}, {4, 61, 6, 6}, {4, 62, 2, 2}, {4, 63, 0, 1}, {4, 87, 0, 0}, {4, 89, 0, 0}};
    h.under_lids = {{3, 5, 0, 6}};
    h.air = {{29, 9, 37}, {-10500, 7150, -9000}, {750, 750, 750}};
    h.fight = {0, 8300, 4000};
    h.points = {{0, 7500, 4000}, 16000, {-24000, -1e9f, -34000}, {24000, 1e9f, 26000}, 1500, 100, 120000};
    h.triangles = 107535;
    return h;
}

// Below. The terrace stays in the picture until the fall is over: as a thing of
// its own, there while it is drawn. Behind the fight, over the stream, daylight
// falls through four gaps in the cave's roof. The roof's model has no holes;
// the gaps are known by the shafts the stage shows under them (4/38 to 4/42),
// and stand where those begin, as wide as those and as strong as the sun.
Hand canyon_floor() {
    Hand h = canyon_both();
    h.models = {{0, 1, 2}, {1, 0, 0}, {3, 0, 4}, {4, 2, 2}, {4, 20, 21}, {4, 24, 27}, {4, 30, 36}, {4, 56, 56}};
    h.movers = {{3, 5, 5}, {4, 3, 19}, {4, 22, 23}}; // the bones and fossils, whole and broken: which of the two is drawn is there
    h.water = {{3, 3, 0, 0}};
    h.painted = {{4, 26, 0, 0}, {4, 27, 4, 4}, {4, 32, 3, 3}, {4, 36, 2, 2}, {4, 56, 0, 0}}; // rock that is wet
    h.shades = {{4, 28, 0, 0}, {4, 29, 0, 0}, {4, 36, 0, 0}, {4, 37, 0, 0}, {4, 43, 0, 0}, {4, 44, 0, 0}, {4, 45, 0, 0}}; // light that water throws on the rock, painted
    h.lamp_parts = {{4, 38, 0, 0}, {4, 39, 0, 0}, {4, 40, 0, 0}, {4, 41, 0, 0}, {4, 42, 0, 0}, {4, 54, 0, 0}, {4, 55, 0, 0}}; // (the sun's shafts)
    // (So much less of the light gets in than falls outside that the title's way, light times
    // picture as the screen shows them, would leave the fight in the black. Here all of it is
    // worked out as it is, and shown as an eye sees it that is open so far down there; as long
    // as the camera is still over the rim, the light on what is there is the rim's.)
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.eye = {6, 6000};
    h.sun->light[0] = 1.87f, h.sun->light[1] = 1.52f, h.sun->light[2] = 1.16f; // (the rim's, to the power 2.2)
    h.night[0] = 1.16f, h.night[1] = 1.14f, h.night[2] = 1.32f;
    const auto gap = [](float angle, float light) { return Hand::Kind{500, false, {{angle, {1.87f * light, 1.52f * light, 1.16f * light}}}}; };
    h.kinds = {gap(19, 130), gap(16, 130), gap(22, 120), gap(9, 110)}; // (at the stream, 6 m on, the sun's own light)
    h.lamps = {{0, {-2120, 5900, 10400}, {-1100, -6530, -1750}},
               {1, {4800, 5500, 15000}, {-1250, -6400, -1900}},
               {2, {20130, 5500, 4850}, {-1400, -6100, -1200}},
               {3, {28600, 5400, 400}, {-900, -6200, -800}}};
    h.marks = {{3, 0, 0}, {4, 24, 25}, {4, 30, 36}, {4, 56, 56}};
    h.lids = {{4, 24, 0, 99}, {4, 25, 0, 99}, {4, 27, 0, 99}, {4, 30, 0, 99}, {4, 31, 0, 99}, {4, 32, 0, 99}, {4, 33, 0, 99}, {4, 34, 0, 99}, {4, 35, 0, 99}};
    h.under_lids = {{3, 0, 0, 5}, {3, 1, 0, 0}, {4, 36, 2, 2}};
    h.air = {{37, 22, 37}, {-13500, 100, -22500}, {750, 450, 750}}; // (up to the rim: the fall)
    h.fight = {0, 1300, -8000};
    h.points = {{0, 500, -8000}, 15000, {-24000, -1e9f, -34000}, {24000, 1e9f, 22000}, 1500, 100, 120000};
    h.triangles = 38476;
    return h;
}

} // namespace

const Hand& canyon() {
    static const Hand below = canyon_floor();
    static const Hand rim = [] {
        Hand h = canyon_rim();
        h.broken = &below;
        return h;
    }();
    return rim;
}

} // namespace cafe::gpu::stage
