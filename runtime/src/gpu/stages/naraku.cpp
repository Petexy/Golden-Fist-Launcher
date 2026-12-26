// Naraku (gpu/stage_scene.h): the bottom of a shaft in the rock, 153 m deep.
// All its daylight falls from one round opening right above the fight, past
// the wooden storey that hangs under it with a hole of 42 x 42 m; fifteen blue
// fires burn 28 to 55 m off, most of them on one side. No break: the ground
// the fight stands on, tiles of rock with bones, repeats for ever, while the
// shaft and its pillars go with the fight.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

// How much brighter the opening is than its white is painted: one number for the stage (the bar's for its night).
constexpr float kOpen = 6;
// How far the eye is open down there, for all of its light: a fighter's side in this shade is seen about as well as in the bar's light from the night.
constexpr float kEye = 3.4f;

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xA2637C8C;
    h.entries = 35;
    // (Not in it: 0/1, a black box for a picture thrown on the fight, of which nothing is seen; the fires' flames, which are added to the picture.)
    h.models = {{0, 2, 4}, {2, 0, 6}, {3, 0, 15}};
    h.left_out = {{2, 0, 0, 0}}; // (what the title draws its shadow picture from, in the plane of the tiles: a mark)
    h.sky = {{0, 2, 0, 0}};      // the opening keeps its white; its light is the first lamp's
    h.water = h.painted = {{3, 15, 0, 1}}; // black water between the pillars
    // Light painted on a sheet: a pale haze far off at -z where nothing shines. (The violet glow round each fire stays: the
    // air of the pit shines there.)
    h.shades = {{0, 0, 0, 0}};
    h.field = {{1, 0, 31}};
    h.field_period = 20000;
    h.loose = {{5, 9, 24}};
    h.marks = {{0, 2, 4}, {2, 0, 0}, {3, 0, 12}};
    h.overcast = true; // (no sun: its first lamp is one place)
    h.sky_picture = true;
    h.eye = {kEye, 0, kEye};
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.8f, 0.16f}; // (all but the floor of the pit and what its fires reach is hidden in the dark)
    h.curtains = false;
    h.plain_mirrors = true;

    // The opening: drawn at twice white, 1,764 m2 of it seen past the storey. Its lamp stands a little over it, so that
    // the shaft's edge and the storey cut it as they cut the real one. (Colour: what a square metre gives, times the metres; about the cosine.)
    const auto opening = [](float angle, float part) {
        const float k = kOpen * 4.59f * 2051 * part; // 2 to the power 2.2; as many metres that much higher
        return Hand::Ring{angle, {0.84f * k, 0.84f * k, 1.08f * k}}; // (pale violet: the day has come down 150 m of rock, through the fires' smoke)
    };
    // (So deep down the day is one pool round the fight, 14 m wide and gone at 34: past it is the dark, and what the fires show.)
    h.kinds = {{25600, false, {opening(5, 0.2f), opening(7, 0.25f), opening(9, 0.25f), opening(11.5f, 0.15f)}, true}, // (a mirror shows the opening itself)
               {1200, false, {{180, {13.0f, 4.4f, 37.0f}}}}}; // a fire (pi x its light at a metre)
    h.lamps = {{0, {500, 165000, 1700}, {0, -1, 0}}};
    for (const Vec3& p : std::initializer_list<Vec3>{{-49431, 2650, 28232}, {-44986, 3100, 35997}, {-45000, 2200, 22700}, {-26400, 1450, 31050}, {-13400, 550, 30550},
                                                     {-19550, 550, 31600}, {0, 4100, 52400}, {8300, 3300, 44700}, {-2850, 3200, 48200}, {26150, 1500, 32850},
                                                     {29400, 1500, 22600}, {22550, 3600, 50250}, {50950, 2200, 400}, {47500, 1900, -5700}, {53000, 1750, 7950}}) {
        h.lamps.push_back({1, p, {0, 1, 0}});
    }

    // (By its size entry the shaft may follow the fight only when that is 10 m off: the air's light reaches further than elsewhere.)
    h.air = {{33, 9, 33}, {-16000, 150, -16000}, {1000, 750, 1000}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 24000, {-45000, -1e9f, -45000}, {45000, 12000, 45000}, 2500, 100, 170000};
    h.sight = 5e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 210363;
    return h;
}

} // namespace

const Hand& naraku() {
    static const Hand hand = whole();
    return hand;
}

} // namespace cafe::gpu::stage
