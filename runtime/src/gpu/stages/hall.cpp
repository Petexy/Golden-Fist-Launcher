// Hall of Judgement (gpu/stage_scene.h). A temple hall on an upper floor, open
// on one side to a valley in the morning sun, with torches at its four
// corners. Its floor breaks: the fight goes on 7 m lower, in a dark hall lit
// by blue fires, lanterns, candles and by the water that runs under its floor.
// Lamps: the places are those of their meshes.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

constexpr Vec3 kDown{0, -1, 0}, kUp{0, 1, 0};
// How far the eye is open above, where the low sun falls on the fighters; and
// below, where hardly any daylight gets to.
constexpr float kOpen = 0.22f, kOpenBelow = 1.6f;
// How much of the fires and lanterns is seen beside the day: a flame is far brighter than what it lights.
constexpr float kFires = 5.5f;
enum : uint32_t { kTorch, kBowl, kGoldLantern, kBlueFire, kPaperLantern, kSmallLantern, kCandle, kCandles, kChannel, kDeepWater };

void hang(Hand& h, uint32_t kind, const Vec3& way, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) h.lamps.push_back({kind, p, way});
}

Hand above() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x1B98A764;
    h.entries = 34;
    // Not in it: what the title draws its shadow picture from (0/0, 0/5), heat (0/3-4), smoke, birds and
    // leaves (1/22-31), the floor's button.
    h.models = {{0, 1, 1}, {0, 6, 7}, {1, 0, 1}, {1, 20, 21}, {1, 32, 42}, {1, 45, 46}, {1, 48, 54}, {2, 3, 8}, {3, 2, 2}, {3, 11, 24}, {4, 33, 33}, {4, 37, 41}, {4, 44, 44}};
    h.sky = {{0, 6, 0, 0}};
    h.shades = {{4, 39, 3, 3}, {4, 40, 3, 3}, {4, 2, 13, 13}, {4, 42, 4, 4}, {4, 43, 2, 2}, {4, 41, 5, 5}}; // the dark in the floor's joints
    // Coals: their glow is a second picture that wanders over the first.
    h.far = {{1, 32, 1, 1}, {1, 34, 1, 1}, {1, 36, 1, 1}, {1, 38, 1, 1}, {1, 41, 1, 1}, {1, 45, 0, 0}};
    h.lamp_parts = {{3, 16, 1, 1}, {3, 17, 1, 1}};
    h.dull_lamps = h.lamp_parts;
    h.thin_one_sided = h.lamp_parts; // glass and paper: the light in them comes out
    h.loose = {{5, 0, 50}};
    h.marks = {{4, 39, 41}, {1, 0, 1}}; // (gone at once; the hall's own things stay for 40 ticks more)
    h.stands = {{3, 12, 12}, {3, 24, 24}, {4, 33, 33}, {4, 37, 37}};
    h.kinds = {
        // (Colours are pi times the light on a surface a metre off.)
        {260, false, {{180, {7.0f * kFires, 3.1f * kFires, 0.8f * kFires}}}},
        {500, false, {{180, {16.0f * kFires, 11.0f * kFires, 5.8f * kFires}}}},
        {70, false, {{180, {3.0f * kFires, 1.8f * kFires, 0.7f * kFires}}}},
        {240, false, {{180, {3.8f, 8.2f, 12.6f}}}},
        {150, false, {{180, {3.8f, 3.1f, 2.0f}}}},
        {100, false, {{180, {1.3f, 1.0f, 0.62f}}}},
        {25, false, {{180, {0.45f, 0.31f, 0.17f}}}},
        {300, false, {{180, {2.9f, 2.0f, 1.1f}}}},
        {150, false, {{180, {0.9f, 2.4f, 3.1f}}}},
        {250, false, {{180, {1.8f, 5.0f, 7.0f}}}},
    };
    hang(h, kTorch, kUp, {{14060, 10650, -11800}, {-13220, 9500, -10420}, {-14260, 9850, 4850}, {14380, 10080, 5130}, {-21660, 10820, -7420}, {21340, 8600, 1930}, {27320, 11000, -2500}});
    hang(h, kBowl, kDown, {{0, 12640, -15350}, {-8080, 12640, -15350}, {8220, 12640, -15350}});
    hang(h, kGoldLantern, kDown, {{-2610, 11170, -13190}, {2740, 11170, -13190}, {5510, 9790, -13900}, {10730, 9790, -13900}, {-5280, 9790, -13900}, {-10590, 9790, -13900}});
    h.eye = {1, 0, kOpen};
    h.sun = Hand::Sun{11, 11, {2.5f, 1.9f, 1.2f}}; // where the sky's picture has it
    h.sky_picture = true;
    // Daylight comes in from one side alone, through a hall 24 m deep: its light is worked out as it is.
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {1, 0.05f};
    h.curtains = false;
    h.plain_mirrors = true;
    for (float& n : h.night) n = 7;
    h.strongest_leads = true;
    h.air = {{31, 11, 37}, {-11625, 7150, -11625}, {775, 750, 775}};
    h.fight = {0, 8300, 0};
    h.points = {{0, 7500, 0}, 14000, {-28000, -5000, -25000}, {28000, 19000, 23000}, 2000, 100, 250000};
    h.sight = 5e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 168165;
    return h;
}

// The floor is gone but for a rim round the hole. For two thirds of a second
// the title still draws the hall above; it stays in the room, for its light
// falls through the hole.
Hand below() {
    Hand h = above();
    h.models = {{0, 1, 1}, {0, 6, 7}, {1, 2, 5}, {1, 16, 18}, {1, 20, 21}, {1, 32, 42}, {1, 45, 46}, {1, 48, 54}, {2, 2, 4}, {2, 9, 12}, {3, 3, 17}, {3, 24, 24}, {4, 0, 10}, {4, 18, 19}, {4, 27, 27},
                {4, 29, 30}, {4, 32, 33}, {4, 37, 38}, {4, 42, 44}};
    h.left_out = {{4, 0, 0, 1}}; // (what the title draws its shadow picture from: a mark, there first of all)
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{1, 3, 1, 1}, {1, 4, 1, 1}, {1, 5, 0, 1}, {1, 16, 0, 0}, {1, 17, 1, 1}, {4, 8, 9, 9}, {3, 8, 2, 2}}) h.far.push_back(p); // (more coals; the water under the floor and behind the lattice shines)
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 18, 0, 0}, {4, 18, 3, 3}, {4, 19, 0, 0}, {4, 19, 3, 3}}) {
        h.lamp_parts.push_back(p);
        h.dull_lamps.push_back(p);
        h.thin_one_sided.push_back(p);
    }
    h.marks = {{4, 0, 2}, {4, 42, 43}}; // (not the walls below: the title shows them too when the floor's trap doors open)
    h.stands = {{4, 37, 37}, {3, 12, 12}, {3, 24, 24}, {4, 33, 33}};
    h.eye = {kOpenBelow, 6000, kOpen, true}; // (as long as the camera is still above, the light is as it was; planks and fighters fall through the sun)
    hang(h, kTorch, kUp, {{15000, 1500, -12720}});
    hang(h, kBlueFire, kUp, {{13450, 1100, -6270}, {13880, 2450, 5790}, {-13920, 1530, 5960}, {-13920, 1680, -5800}, {30700, -60, -2220}, {21950, 1030, 2710}});
    hang(h, kGoldLantern, kDown, {{12520, 3780, 820}, {12520, 3780, -840}, {18080, 3690, 1830}, {18080, 3690, -1910}, {23240, 2940, -1910}, {23240, 2940, 1830}, {15770, 1690, -2970}, {15770, 1690, 2860}});
    hang(h, kPaperLantern, kDown, {{-10440, 5110, -12510}, {-8830, 5110, -12510}, {-7300, 5110, -12510}, {-5750, 5110, -12510}, {5790, 5110, -12510}, {7360, 5110, -12510}, {8910, 5110, -12510}, {10480, 5110, -12510}});
    hang(h, kSmallLantern, kDown, {{-11500, 2190, -13800}, {7640, 2190, -13650}, {-7580, 2190, -13750}, {11540, 2190, -13710}});
    hang(h, kCandle, kUp, {{-11850, 1870, -4030}, {-11830, 1870, 4030}, {11850, 1870, -4030}, {11850, 1870, 4000}, {-3840, 1870, -11860}, {3830, 1870, -11860}, {-6210, 2980, -13230}, {5930, 2980, -13230},
                           {-2320, 2980, -13230}, {2090, 2980, -13240}});
    for (const float x : {-12450.0f, 12450.0f}) {
        for (const float z : {-10400.0f, -6500.0f, 6200.0f, 10100.0f}) h.lamps.push_back({kCandles, {x, 1950, z}, kUp});
    }
    for (const float x : {-10600.0f, -8180.0f, -5800.0f, -2100.0f, 0.0f, 2100.0f, 5800.0f, 8180.0f, 10600.0f}) h.lamps.push_back({kChannel, {x, 650, -12020}, {0, 0, 1}});
    for (const float a : {-3000.0f, 3000.0f}) {
        for (const float b : {-6100.0f, 6100.0f}) {
            h.lamps.push_back({kDeepWater, {a, -4150, b}, kUp});
            h.lamps.push_back({kDeepWater, {b, -4150, a}, kUp});
        }
    }
    for (const float x : {-8200.0f, 0.0f, 8200.0f}) h.lamps.push_back({kDeepWater, {x, -4150, -12500}, kUp});
    for (const float x : {-12500.0f, 12500.0f}) {
        for (const float z : {-8230.0f, 8360.0f}) h.lamps.push_back({kDeepWater, {x, -4150, z}, kUp});
    }
    // Down here the blue fires and the lit water are what one sees by; the lanterns are small warm places in it. (The eye is
    // wide open: what the hall above needs beside its daylight would drown them.)
    const auto times = [&h](std::initializer_list<uint32_t> kinds, float by) {
        for (const uint32_t k : kinds) {
            for (Hand::Ring& r : h.kinds[k].rings) {
                for (float& c : r.colour) c *= by;
            }
        }
    };
    times({kTorch, kBowl, kGoldLantern}, 0.6f / kFires);
    times({kPaperLantern, kSmallLantern, kCandle, kCandles}, 0.6f);
    times({kBlueFire}, 5);
    times({kChannel}, 3);
    times({kDeepWater}, 7);
    for (float& n : h.night) n = 0.8f;
    h.look.dark = 0.1f;
    h.sun->light[0] *= 0.3f, h.sun->light[1] *= 0.3f, h.sun->light[2] *= 0.3f;
    h.air = {{31, 17, 37}, {-11625, 150, -11625}, {775, 750, 775}}; // (up into the hall above: the fall)
    h.fight = {0, 1300, 0};
    h.points.middle = {0, 500, 0};
    h.triangles = 308630;
    return h;
}

} // namespace

const Hand& hall() {
    static const Hand broken = below();
    static const Hand whole = [] {
        Hand h = above();
        h.broken = &broken;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
