// Winter Palace (gpu/stage_scene.h): the hall of a ruined palace in the ice, by
// day under a white sky, and the frozen vault 7 m below it once the balcony's
// rail broke. No sun: daylight comes through the tall windows of coloured glass
// (each a lamp as large as its panes) and through what is broken. Ten torches
// burn on the hall's pillars, ten in the hall behind its gate, thirteen in the
// passages round the vault.
//
// What each state shows stands in the stage's own table of what its breaks hide
// and show (its 25th file). Places are those of the meshes.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

// How far the eye is open: a picture taken in such a hall is exposed for the hall, not for its windows. (The title's own
// closes to .6 before them, and then it takes a seventh of white away from all it shows: what is dimmer than that is black.)
constexpr float kOpen = 4, kOpenBelow = 4.5f;

enum : uint32_t { kApse, kCorner, kTall, kNarrow, kBay, kTorch };

// A window: light through so many panes, on one side.
Hand::Kind window(float r, float g, float b) {
    const auto part = [&](float k) { return Hand::Ring{0, {r * k, g * k, b * k}}; };
    Hand::Kind o{900, false, {part(0.2f), part(0.3f), part(0.3f), part(0.2f)}};
    o.rings[0].angle = 30, o.rings[1].angle = 52, o.rings[2].angle = 70, o.rings[3].angle = 87; // (about the cosine)
    o.flush = true; // (the panes are in every mirror themselves: a ball of light besides stood in the polished floor)
    return o;
}

// What both have: the daylight, the hall's shell, the hall behind it.
Hand both() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x8099A87E;
    h.entries = 34;
    h.sky = {{0, 0, 0, 0}};
    // The glass is drawn as bright as the day behind it: it keeps that, its light is that of the lamps before it.
    h.far = {{3, 0, 27, 29}, {3, 1, 0, 0}, {3, 2, 0, 0}, {3, 3, 2, 2}, {3, 3, 6, 6}, {3, 4, 2, 2}, {3, 4, 6, 6}, {3, 7, 5, 5}};
    h.lamp_parts = {{3, 8, 0, 0}};
    h.shades = {{3, 0, 32, 32}};
    h.thin_one_sided = {{2, 13, 5, 5}, {3, 7, 10, 10}}; // icicles on flat pictures
    h.overcast = true;
    h.sky_picture = true;
    // (Little of the daylight gets in, and much less down to the vault: worked out as it is, shown as an eye sees it.)
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.5f, 0.14f, {0.94f, 1, 1.06f}}; // (frost)
    h.plain_mirrors = true;
    h.curtains = false;
    // The sky's picture is no brighter than the walls; the glass before it is. As bright as that needs.
    h.night[0] = 0.75f, h.night[1] = 1.3f, h.night[2] = 2.0f; // (blue: it comes through ice and falls on ice)
    // Colour: what a square metre of the panes gives, times the metres.
    h.kinds = {window(17.0f, 33.5f, 47.0f), window(18.0f, 33.0f, 45.0f), window(6.2f, 11.5f, 15.5f), window(3.7f, 7.0f, 9.7f), window(2.2f, 5.4f, 7.4f),
               {120, false, {{180, {3.0f, 1.5f, 0.45f}}}}};
    for (const float y : {11600.0f, 17200.0f}) h.lamps.push_back({kApse, {0, y, -27300}, {0, 0, 1}});
    for (const float s : {-1.0f, 1.0f}) {
        for (const float y : {12000.0f, 18000.0f}) {
            h.lamps.push_back({kCorner, {s * 10310, y, -20890}, {-s * 0.68f, 0, 0.73f}});
            h.lamps.push_back({kCorner, {s * 13080, y, -17320}, {-s * 0.87f, 0, 0.49f}});
        }
        for (const float z : {-7480.0f, 7450.0f}) {
            for (const float y : {10800.0f, 15600.0f}) h.lamps.push_back({kTall, {s * 9930, y, z}, {-s, 0, 0}});
        }
        for (const float t : {-1.0f, 1.0f}) h.lamps.push_back({kNarrow, {s * 11360, 12600, t * 2760}, {-s * 0.62f, 0, -t * 0.79f}});
    }
    for (const float s : {-1.0f, 1.0f}) {
        for (const float z : {-10000.0f, -5000.0f, 4900.0f, 10000.0f}) h.lamps.push_back({kTorch, {s * 9950, 12600, z}, {0, 1, 0}});
        h.lamps.push_back({kTorch, {s * 5310, 12600, 9910}, {0, 1, 0}});
    }
    h.eye = {kOpenBelow, 6000, kOpen};
    h.strongest_leads = true;
    h.sight = 5e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    return h;
}

Hand hall() {
    Hand h = both();
    // (Not in it: strips at the walls' feet that stand in for a wall the title hides near its camera, 2/0-7; the
    // ground outside is there twice, 2/10-11.)
    h.models = {{0, 0, 0}, {2, 8, 9}, {2, 12, 36}, {3, 0, 15}, {3, 18, 23}, {4, 19, 36}};
    h.left_out = {{2, 22, 2, 2}}; // (what the title draws its shadow picture from, in the floor's plane)
    for (uint32_t m = 27; m <= 36; ++m) h.lamp_parts.push_back({2, m, 0, 0});
    h.shades.push_back({2, 22, 3, 4}); // the windows' light on the floor, painted
    h.shades.push_back({4, 19, 6, 6});
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 19, 0, 0}, {4, 19, 5, 5}, {4, 20, 2, 2}, {4, 21, 2, 2}, {4, 22, 2, 2}, {4, 23, 2, 2}}) h.thin_one_sided.push_back(p);
    // What the title hides when it stands before its camera; the ground of the box round the hall is seen then.
    for (uint32_t m = 3; m <= 5; ++m) h.lids.push_back({3, m, 0, 99});
    h.lids.push_back({2, 23, 0, 99});
    h.under_lids = {{2, 8, 1, 1}, {2, 9, 1, 1}, {2, 12, 0, 0}};
    h.loose = {{5, 0, 72}};
    h.marks = {{2, 23, 26}, {3, 11, 14}, {4, 19, 35}};
    h.mark_parts = {{2, 22, 2, 2}};
    for (const float s : {-1.0f, 1.0f}) { // the hall behind the gate: a window lamp a bay
        for (int i = 0; i < 5; ++i) h.lamps.push_back({kBay, {s > 0 ? 16000.0f : -15200.0f, 19000, 29700 + 9140.0f * static_cast<float>(i)}, {-s, 0, 0}});
    }
    for (const Vec3& p : std::initializer_list<Vec3>{{-7370, 13500, 25040}, {8280, 13400, 25060}, {-7540, 13300, 34150}, {8520, 13500, 34000}, {8400, 13300, 43150},
                                                     {-7290, 13400, 43470}, {8280, 13350, 52020}, {-7370, 13200, 52480}, {8580, 13500, 61290}, {-7800, 13300, 62500}}) {
        h.lamps.push_back({kTorch, p, {0, 1, 0}});
    }
    h.eye = {1, 0, kOpen};
    h.air = {{27, 10, 27}, {-9750, 7150, -9750}, {750, 750, 750}};
    h.fight = {0, 8300, 0};
    h.points = {{0, 7500, 0}, 15000, {-17500, -500, -29000}, {17500, 30500, 17500}, 1200, 75, 120000};
    h.triangles = 49335;
    return h;
}

// The rail broke. The hall's shell still stands over the vault (the title
// leaves out its floor by the gate, its ice and its torches' flames: these burn
// on), and all the daylight below falls through the opening before it.
Hand vault() {
    Hand h = both();
    h.models = {{0, 0, 0}, {1, 0, 8}, {1, 17, 32}, {2, 8, 9}, {2, 12, 21}, {3, 0, 10}, {3, 16, 23}, {4, 0, 18}, {4, 37, 38}, {5, 37, 37}};
    h.left_out = {{1, 17, 0, 0}};
    for (const uint32_t m : {22u, 25u, 27u}) h.lamp_parts.push_back({1, m, 0, 0});
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{1, 32, 0, 0}, {4, 8, 0, 0}}) h.thin_one_sided.push_back(p);
    // The vault's sides, which the title hides before its camera, 5 mm over a plain ground of their own.
    for (uint32_t m = 18; m <= 32; ++m) h.lids.push_back({1, m, 0, 99});
    for (uint32_t m = 14; m <= 21; ++m) h.lids.push_back({2, m, 0, 99});
    for (uint32_t m = 0; m <= 8; ++m) h.under_lids.push_back({1, m, 0, 0});
    h.loose = {{5, 0, 36}, {5, 38, 72}};
    h.marks = {{1, 17, 32}, {3, 16, 17}, {4, 0, 18}, {4, 37, 38}};
    h.mark_parts = {{1, 17, 0, 0}};
    for (const float z : {-17950.0f, -12950.0f, -7950.0f, -2950.0f, 2050.0f, 7050.0f, 12050.0f, 17050.0f}) {
        h.lamps.push_back({kTorch, {23800, 3600, z}, {0, 1, 0}});
        if (z > -7000) h.lamps.push_back({kTorch, {-23800, 3600, z}, {0, 1, 0}});
    }
    h.air = {{33, 12, 33}, {-12000, 150, -23000}, {750, 800, 750}}; // (up to the hall: the fall)
    h.look.dark = 0.04f; // (no window stands near: the fighters have little but the day from above)
    h.night[0] = 1.15f, h.night[1] = 1.5f, h.night[2] = 1.95f;
    h.fight = {0, 1300, -11000};
    h.points = {{0, 500, -11000}, 15000, {-27500, -1500, -37500}, {27500, 24500, 31500}, 1200, 100, 120000};
    h.triangles = 53218;
    return h;
}

} // namespace

const Hand& winter() {
    static const Hand broken = vault();
    static const Hand whole = [] {
        Hand h = hall();
        h.broken = &broken;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
