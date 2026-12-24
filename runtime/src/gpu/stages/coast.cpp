// Coastline Sunset (gpu/stage_scene.h): a shopping street above the sea in a
// town of the Philippines, the sun low over the water. Nothing of it breaks.
// The sun and the sky, and far off two billboards under floodlights: all other
// lamps (streets, cars) are dark ones still.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {
namespace {

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x5246C4F9;
    h.entries = 35;
    // Not in it: the hot air's sheet (0/1), a helper (0/2), what hangs from bones (gulls 1/*, people 9/*: the
    // air's light), marks for sounds (2/26-31, 5/17-31), the see-through twins of the cars' and stalls' lower
    // halves, shown in their place near the camera (3/13-21, 3/23), what the title draws its shadow picture
    // from (3/24-25), the smoke (3/26).
    h.models = {{0, 0, 0}, {2, 0, 10}, {3, 0, 12}, {4, 0, 1}};
    h.left_out = {{4, 0, 27, 27}}; // (for the title's shadow picture alone: a grey sheet in the asphalt's plane)
    // Shade painted on dark sheets under the cars and along the walls.
    h.shades = {{0, 0, 20, 20}, {0, 0, 53, 53}, {2, 11, 7, 7}, {2, 17, 15, 15}, {3, 3, 16, 16}, {3, 4, 29, 29}, {3, 12, 23, 23}};
    h.sky = {{0, 0, 1, 2}};
    h.far = {{0, 0, 0, 0}, {0, 0, 4, 5}}; // the sea with the sun's glitter, what is under the horizon, the skyline's cards
    h.lamp_parts = {{0, 0, 8, 8}}; // (the glasses of the floodlights that burn, among posts and arms)
    // Trees, palms and plants; pennants on strings.
    h.thin_one_sided = {{0, 0, 25, 26}, {2, 3, 1, 1}, {2, 4, 0, 0}, {2, 7, 0, 0}, {2, 8, 23, 23}, {3, 1, 3, 3}, {3, 4, 3, 3}, {3, 4, 6, 6}, {3, 6, 1, 2}, {4, 0, 24, 24}};
    h.thin = {{0, 0, 22, 22}};
    h.cloth = {{2, 0, 7, 7}, {2, 1, 5, 5}}; // the stalls' parasols
    // The cars' windows: clear, and a mirror of the sky.
    h.water = {{3, 0, 14, 14}, {3, 1, 6, 6}, {3, 1, 19, 19}, {3, 2, 12, 12}, {3, 3, 0, 0}, {3, 4, 10, 10}, {3, 4, 26, 26}, {3, 7, 3, 3}, {3, 8, 3, 3}, {3, 9, 3, 3}, {3, 9, 12, 12}, {3, 10, 3, 3}, {3, 11, 3, 3}, {3, 12, 0, 0}, {3, 12, 24, 24}};
    h.movers = {{2, 32, 32}, {3, 22, 22}}; // goods and a sign, that shake and tip over (the cars 2/11-25 drive 60 m off and more: the air's light)
    h.loose = {{5, 1, 16}};
    h.marks = {{4, 0, 1}, {2, 0, 0}};
    h.sun = Hand::Sun{57.1f, 28.5f, {1.20f, 0.81f, 0.42f}}; // the title's own key light x 0.8
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    for (float& n : h.night) n = 1;
    // Seven floodlights over each billboard, on arms before its upper edge (light at a metre, by the painted picture of it).
    h.kinds = {{120, false, {{12, {45, 34, 24}}, {25, {21, 26, 22}}, {40, {22, 14, 10}}, {60, {16, 16, 12}}}}};
    // (Those over the second one the title leaves dark, though its board is painted lit.)
    for (int i = 0; i < 7; ++i) h.lit.push_back({{0, 0, 8, 8}, {47700.0f - 1432.0f * static_cast<float>(i), 15660, -42610.0f - 2637.0f * static_cast<float>(i)}, 1.5f});
    for (const Vec3& first : {Vec3{57570, 15560, -24430}, Vec3{47700, 15560, -42610}}) {
        for (int i = 0; i < 7; ++i) h.lamps.push_back({0, {first[0] - 1432.0f * static_cast<float>(i), first[1], first[2] - 2637.0f * static_cast<float>(i)}, {1124, -4620, -590}});
    }
    h.air = {{49, 9, 49}, {-12000, 150, -12000}, {500, 600, 500}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 16000, {-30000, -1e9f, -34000}, {24000, 1e9f, 32000}, 1500, 100, 70000};
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 183526;
    return h;
}

} // namespace

const Hand& coast() {
    static const Hand hand = whole();
    return hand;
}

} // namespace cafe::gpu::stage
