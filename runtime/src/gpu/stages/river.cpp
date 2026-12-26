// Riverside Promenade (gpu/stage_scene.h). A bridge in Paris after the rain,
// under a closed ceiling of clouds: no sun, the light comes from the whole sky.
// The street lamps are lit all the same, and so are the lanterns in the tunnel
// below, the small lamps on the barricades and the head lamps of the cars that
// wait behind them. Once the stone rail broke the fight goes on 7 m lower, on
// the quay by the water. Lamps: the places are those of their meshes.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

constexpr Vec3 kDown{0, -1, 0};
enum : uint32_t { kPost, kWall, kAmber, kRed, kHead };

struct Head { // a car's two head lamps, and where they look (from above)
    Vec3 one, other;
    float x, z;
};

Hand bridge() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x433BAE80;
    h.entries = 34;
    // Not in it: birds (0/6-9), two cars that the title drives (1/0-1), the halos of a police car's lamps (2/1-6),
    // a sheet for the title's shadow picture alone (3/10), the see-through twins it shows in place of what stands
    // before its camera (3/3-4, 4/3, 4/6, 4/12-14, 4/21), people (9/*).
    h.models = {{0, 0, 5}, {2, 0, 0}, {3, 5, 9}, {3, 11, 17}, {4, 15, 20}};
    h.sky = {{0, 2, 133, 133}};
    h.far = {{0, 0, 0, 1}, {0, 1, 0, 1}, {0, 2, 132, 132}, {0, 2, 161, 161}, {0, 3, 0, 4}, {0, 5, 8, 8}, {0, 5, 10, 13}}; // airships, and towns on flat pictures
    h.lamp_parts = {{0, 2, 3, 3}, {0, 2, 5, 5}, {0, 2, 19, 20}, {0, 2, 123, 124}, {3, 5, 11, 11}, {3, 9, 0, 0}, {3, 11, 1, 1}, {3, 11, 5, 5}, {3, 11, 17, 18},
                    {3, 11, 26, 26}, {3, 11, 28, 28}, {3, 12, 3, 3}, {3, 12, 7, 7}, {3, 12, 22, 22}, {3, 12, 24, 24}, {3, 12, 30, 30}, {4, 15, 0, 0}, {4, 16, 0, 0}, {4, 18, 0, 0}, {4, 19, 0, 0}};
    h.dull_lamps = {{3, 5, 11, 11}, {3, 11, 1, 1}, {3, 11, 5, 5}, {3, 12, 3, 3}, {3, 12, 7, 7}};
    h.shades = {{0, 2, 169, 169}}; // the bridge's shade on the river
    h.water = {{0, 2, 168, 168}, {0, 2, 170, 170}, {3, 14, 0, 0}, {3, 15, 0, 0}}; // the river near by, puddles
    h.painted = {{3, 14, 0, 0}, {3, 15, 0, 0}};
    h.thin_one_sided = {{0, 2, 15, 15}, {0, 2, 63, 63}, {0, 2, 67, 67}, {0, 2, 96, 97}, {0, 2, 129, 129}, {0, 2, 136, 136}, {2, 0, 0, 0}, {3, 8, 0, 0}, {3, 9, 9, 9}};
    // What the title may hide when it stands before its camera, and the floor under it.
    for (uint32_t m = 15; m <= 19; ++m) h.lids.push_back({4, m, 0, 99});
    h.under_lids = {{3, 13, 0, 9}, {3, 13, 13, 15}};
    h.movers = {{1, 0, 1}};
    // (The halos over the police car's roof, 2/1 to 2/6, are never drawn in a fight: no light of theirs.)
    h.loose = {{5, 3, 21}}; // stones of the floor and of the rail
    h.marks = {{2, 0, 0}, {4, 15, 17}, {4, 20, 20}};
    h.overcast = true;
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    for (float& n : h.night) n = 1.5f;
    h.kinds = {
        // (Colours are pi times the light on a surface a metre off.)
        {150, false, {{180, {8.2f, 5.2f, 2.35f}}}},
        {110, false, {{180, {6.9f, 4.2f, 1.7f}}}},
        {60, false, {{180, {0.063f, 0.042f, 0.019f}}}},
        {60, false, {{180, {0.038f, 0.006f, 0.005f}}}},
        {90, false, {{14, {15.7f, 15.0f, 13.8f}}, {35, {4.7f, 4.5f, 4.1f}}}},
    };
    for (const float x : {-9750.0f, 9750.0f}) {
        for (const float z : {10600.0f, -10600.0f}) h.lamps.push_back({kPost, {x, 12500, z}, kDown});
    }
    // On the bank, along the quays and at the houses round the square, to 50 m.
    for (const Vec3& p : std::initializer_list<Vec3>{{15290, 12420, 10610}, {15290, 12420, -10610}, {-9620, 4970, 20080}, {-9620, 4970, 28680}, {9520, 5050, 20450}, {9520, 5050, 34350}, {300, 4950, 36440}, {300, 4950, 45100},
                                                     {6330, 9460, -25360}, {34360, 12400, 10500}, {34330, 12380, -10400}, {39860, 12400, 10500}, {39830, 12380, -10400}, {-560, 13430, 42280}, {-3530, 14390, 42310},
                                                     {-36710, 13950, 14680}, {-38510, 14890, 12380}, {-36170, 13980, 31350}, {-37980, 14860, 29030}, {-43070, 13940, -20100}, {-43080, 14900, -23060}}) {
        h.lamps.push_back({kPost, p, kDown});
    }
    for (const float z : {190.0f, -430.0f, -2210.0f, 2590.0f, 1960.0f, -3610.0f, 4370.0f, -5390.0f, 5760.0f, -5970.0f, 7550.0f, -7740.0f}) h.lamps.push_back({kAmber, {9430, 8000, z}, kDown});
    for (const float z : {110.0f, -190.0f, 1890.0f, -2370.0f, -1960.0f, 3290.0f, -4150.0f, 5070.0f, -5540.0f, 5640.0f, -7320.0f, 7320.0f}) h.lamps.push_back({kAmber, {z == 7320 ? -9840.0f : -9430.0f, z == 7320 ? 8300.0f : 8050.0f, z}, kDown});
    for (const Vec3& p : std::initializer_list<Vec3>{{10910, 8030, -2400}, {9390, 8030, 8850}, {9500, 8030, -9040}, {-11160, 8080, 3230}, {-9460, 8080, -8660}, {-9540, 8080, 8850}}) h.lamps.push_back({kRed, p, kDown});
    for (const Head& c : std::initializer_list<Head>{{{11760, 7930, -4520}, {12660, 7930, -3620}, -0.707f, 0.707f}, {{12670, 8010, 3700}, {13760, 8010, 2810}, -0.632f, -0.775f}, {{17820, 7750, 1480}, {18380, 7750, 2520}, -0.881f, 0.474f},
                                                     {{-12960, 7720, 2700}, {-13570, 7720, 1690}, 0.856f, -0.517f}, {{-13950, 7820, -3250}, {-14590, 7820, -2190}, 0.856f, 0.517f}, {{-18370, 7700, -370}, {-19340, 7700, 300}, 0.568f, 0.823f}}) {
        for (const Vec3& p : {c.one, c.other}) h.lamps.push_back({kHead, p, {c.x, -0.05f, c.z}});
    }
    h.strongest_leads = true;
    h.air = {{27, 9, 30}, {-9750, 7150, -10875}, {750, 750, 750}};
    h.fight = {0, 8300, 0};
    // (The palace at 160 to 200 m: with its corners alone its bays, half behind pillars, get black wedges.)
    h.points = {{0, 7500, 0}, 15000, {-28000, -4000, -30000}, {28000, 30000, 46000}, 1500, 100, 250000};
    h.sight = 3e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 118930;
    return h;
}

// The rail broke: the fight goes on below. The title shows the tunnel under
// the bridge then, and takes away the bridge's other rail, its posts there and
// the quay as it looked from above.
Hand quay() {
    Hand h = bridge();
    h.models = {{0, 0, 5}, {3, 0, 2}, {3, 5, 9}, {3, 11, 17}, {4, 0, 2}, {4, 4, 5}, {4, 7, 11}};
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{3, 0, 2, 2}, {3, 2, 5, 5}, {4, 0, 0, 0}, {4, 1, 0, 0}, {4, 7, 4, 4}, {4, 8, 6, 6}}) h.lamp_parts.push_back(p);
    h.dull_lamps.push_back({4, 7, 4, 4});
    h.dull_lamps.push_back({4, 8, 6, 6});
    h.shades.push_back({4, 7, 7, 7}); // the lanterns' own shadows, painted on the wall behind them
    h.shades.push_back({4, 8, 5, 5});
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{3, 0, 6, 7}, {3, 0, 11, 11}, {3, 2, 12, 13}, {3, 2, 17, 18}, {4, 5, 10, 12}, {4, 5, 14, 14}}) h.thin_one_sided.push_back(p);
    h.lids = {{3, 0, 0, 99}, {3, 2, 0, 99}, {4, 0, 0, 99}, {4, 1, 0, 99}, {4, 4, 5, 9}, {4, 5, 5, 99}, // beds, posts, the tunnel's crates
              {4, 2, 0, 99}, {4, 9, 0, 99}, {4, 10, 0, 99}}; // the bridge's vault above its springs, in three: hidden while the camera is close, in the fall
    h.under_lids = {{0, 2, 172, 172}, {0, 2, 175, 179}, {3, 13, 0, 9}, {3, 13, 13, 15}, {4, 11, 0, 0}}; // (the last: the flat ceiling right over those three)
    h.marks = {{3, 0, 2}, {4, 2, 2}, {4, 4, 5}, {4, 7, 11}};
    // (The barricades' and the cars' lamps stand 7 m higher behind the bridge's edge: none of their light gets down.)
    std::erase_if(h.lamps, [](const Hand::Lamp& l) { return l.kind == kAmber || l.kind == kRed || l.kind == kHead; });
    for (const float x : {-9110.0f, 9070.0f}) {
        for (const float z : {-6940.0f, -1030.0f, 4730.0f}) h.lamps.push_back({kWall, {x, 3530, z}, kDown});
    }
    h.air = {{27, 12, 39}, {-9750, 150, 750}, {750, 800, 750}}; // (up to the bridge: the fall)
    h.fight = {0, 1300, 15000};
    h.points = {{0, 500, 14000}, 17000, {-28000, -4000, -30000}, {28000, 17000, 50000}, 1500, 100, 250000};
    h.triangles = 158330;
    return h;
}

} // namespace

const Hand& river() {
    static const Hand broken = quay();
    static const Hand whole = [] {
        Hand h = bridge();
        h.broken = &broken;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
