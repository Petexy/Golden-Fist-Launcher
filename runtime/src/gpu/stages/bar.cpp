// Our own numbers for the stages with traced light (gpu/stage_scene.h). Lamps:
// measured and chosen by us; colours are light at a metre.

#include "gpu/stage_scene.h"

#include <initializer_list>
#include <utility>

namespace cafe::gpu::stage {

namespace {

constexpr Vec3 kDown{0, -1, 0};

// Rosa Flamenco, whole: a hall on the first floor with its balcony.
Hand bar_whole() {
    enum : uint32_t { kChandelier, kSpot, kOuterSpot, kSignSpot, kPendant, kSconce, kLantern, kCorridor, kNeonGreen, kNeonViolet, kNeonRed,
                      kSmallSign, kBottles, kBottlesDim, kShelf, kStreet };
    return {
        .archive = "content/hdd/data001",
        .first_entry = 0xEBBD1F11,
        .entries = 34,
        .models = {{0, 2, 2}, {1, 0, 0}, {1, 2, 17}, {1, 33, 33}, {2, 6, 13}, {3, 0, 0}, {3, 37, 37}, {3, 39, 39}, {3, 41, 45},
                   {4, 1, 2}, {4, 4, 5}, {4, 7, 8}},
        .left_out = {{4, 1, 14, 14}},
        .sky = {{0, 2, 0, 1}, {0, 2, 9, 9}, {0, 2, 28, 29}, {1, 33, 0, 3}, {1, 33, 5, 5}},
        .lamp_parts = {{1, 8, 0, 1}, {1, 11, 5, 5}, {1, 16, 5, 5}, {1, 12, 6, 6}, {1, 14, 6, 6}, {2, 6, 4, 5}, {2, 7, 18, 19}, {2, 9, 1, 1}},
        .far = {{0, 2, 2, 33}, {1, 3, 0, 2}, {1, 4, 0, 2}, {1, 33, 4, 7}}, // (1/3, 1/4: chains of bulbs over the yard)
        .bulbs = {1, 8, 1, 1},
        .bulb = 190, .high_bulb = 300, .high = 13700,
        .kinds = {
            {1000, false, {{40, {57.5558f, 45.0269f, 28.9441f}}, {55, {19.3601f, 15.1454f, 9.7365f}}, {85, {45.5250f, 31.8656f, 16.8696f}}}},
            {60, true, {{10, {4.3884f, 2.8661f, 1.4532f}}, {24, {14.0316f, 9.1638f, 4.6463f}}, {35, {5.8248f, 3.8046f, 1.9288f}}, {55, {0.6036f, 0.3942f, 0.1995f}}}},
            {60, true, {{14, {15.5832f, 10.9431f, 3.9576f}}, {20, {25.0184f, 17.5698f, 6.3537f}}, {28, {4.2472f, 2.9826f, 1.0786f}}}},
            {35, false, {{10, {0.5225f, 0.3574f, 0.1833f}}, {16, {1.4894f, 1.0207f, 0.5244f}}, {24, {1.2573f, 0.8611f, 0.4417f}}, {35, {0.6908f, 0.4728f, 0.2432f}}}},
            {80, false, {{20, {2.5644f, 3.2313f, 3.0427f}}, {35, {7.1136f, 8.9612f, 8.4387f}}}},
            {190, false, {{180, {0.1339f, 0.0957f, 0.0850f}}}},
            {600, false, {{180, {6.8587f, 3.9087f, 1.9849f}}}},
            {150, false, {{180, {0.2500f, 0.2750f, 0.2250f}}}},
            {60, false, {{180, {0.1058f, 1.1151f, 1.0766f}}}},
            {60, false, {{180, {1.0615f, 0.4683f, 1.2922f}}}},
            {60, false, {{180, {0.5761f, 0.0725f, 0.0700f}}}},
            {120, false, {{180, {0.1267f, 0.3304f, 0.3272f}}}},
            {120, false, {{180, {0.0466f, 0.0605f, 0.0665f}}}},
            {120, false, {{180, {0.0416f, 0.0437f, 0.0448f}}}},
            {500, false, {{180, {0.1935f, 0.1746f, 0.1890f}}}},
            {300, false, {{180, {766.8562f, 976.3287f, 1635.6189f}}}},
        },
        .lamps = {
            {kChandelier, {0, 13700, 0}, kDown},
            // The row over the podium's edge.
            {kSpot, {-2364.8f, 11124.5f, 6044.9f}, {66.4f, -700.6f, 710.5f}},
            {kSpot, {-1633.8f, 11114.3f, 6041.4f}, {177.0f, -700.5f, 691.3f}},
            {kSpot, {-638.8f, 11109.4f, 6051.4f}, {115.7f, -700.7f, 704.0f}},
            {kSpot, {456.1f, 11105.2f, 6033.0f}, {-165.8f, -730.0f, 663.1f}},
            {kSpot, {1602.6f, 11104.2f, 6026.4f}, {-299.7f, -730.0f, 614.2f}},
            {kSpot, {2676.2f, 11125.1f, 6031.9f}, {-199.8f, -730.0f, 653.6f}},
            {kOuterSpot, {-3235.1f, 11108.1f, 6039.5f}, {212.5f, -700.5f, 681.3f}},
            {kOuterSpot, {3319.2f, 11102.7f, 6036.8f}, {-256.4f, -730.1f, 633.5f}},
            {kSignSpot, {-1963.9f, 11391.8f, 11367.3f}, {263.4f, -775.2f, 574.3f}},
            {kSignSpot, {-654.6f, 11395.3f, 11367.3f}, {329.9f, -749.2f, 574.3f}},
            {kSignSpot, {667.5f, 11390.6f, 11367.3f}, {-228.8f, -786.0f, 574.3f}},
            {kSignSpot, {1958.1f, 11393.9f, 11367.3f}, {-296.6f, -763.1f, 574.3f}},
            // Over the counter.
            {kPendant, {10120, 9610, -5370}, kDown},
            {kPendant, {10120, 9610, -1990}, kDown},
            {kPendant, {10120, 9610, 1840}, kDown},
            {kPendant, {10120, 9610, 5200}, kDown},
            {kSconce, {-10574.3f, 9628.2f, -8400.0f}, kDown},
            {kSconce, {-10592.3f, 9628.2f, 8404.1f}, kDown},
            {kSconce, {10612.7f, 9628.2f, -8409.1f}, kDown},
            {kSconce, {10609.0f, 9628.2f, 8401.0f}, kDown},
            {kLantern, {-11740, 10690, -4390}, kDown},
            {kLantern, {-11900, 10690, 0}, kDown},
            {kCorridor, {-21100, 10390, 6640}, kDown},
            {kNeonGreen, {13231.5f, 12500.7f, -24.8f}, kDown},
            {kNeonGreen, {13226.6f, 12102.6f, 586.8f}, kDown},
            {kNeonGreen, {13224.4f, 11880.4f, -405.6f}, kDown},
            {kNeonGreen, {13232.4f, 12524.2f, -752.1f}, kDown},
            {kNeonGreen, {13231.1f, 11873.0f, -1200.4f}, kDown},
            {kNeonViolet, {13224.5f, 12274.9f, 1358.2f}, kDown},
            {kNeonViolet, {13224.8f, 12862.2f, 1510.2f}, kDown},
            {kNeonViolet, {13233.3f, 11531.8f, 1719.9f}, kDown},
            {kNeonRed, {13229.8f, 11626.2f, 1229.8f}, kDown},
            {kSmallSign, {12890, 10820, 1340}, kDown},
            {kBottles, {13250, 10010, -1780}, kDown},
            {kBottlesDim, {13350, 9440, 1780}, kDown},
            {kShelf, {13800, 10790, 20}, kDown},
            // Outside, beyond the balcony.
            {kStreet, {25613, 20208, -24092}, kDown},
        },
        .night = {0.48f, 0.42f, 0.78f}, // six times what the stage's own light has of it
        .gloss = {-10500, 6880, -13500, 10500, 7120, 5500, 0.6f},
        .air = {{57, 13, 71}, {-10500, 7040, -13700}, {375, 250, 25500.0f / 70}},
        .fight = {0, 8300, -2900},
        .burst_seen = {1, 1, 0.805f, 0.975f, 1, 0.432f, 0.955f, 0.785f},
        .loose = {{5, 0, 21}, {5, 23, 38}, {5, 40, 55}, {5, 57, 72}, {5, 74, 89}, {5, 95, 110}},
        .marks = {{1, 33, 33}, {2, 6, 9}, {3, 37, 37}, {3, 39, 39}, {3, 43, 45}, {4, 1, 2}, {4, 4, 5}, {4, 7, 8}},
        .flat_mirror = true,
        .triangles = 177839,
        .points = {},
        .backs = true, // (a frill's inside, a lock from behind: before, they had the light of their other side)
    };
}

// The rail of the balcony broke: the fight goes on in the yard in front of the
// house, 7 m below. The hall is still there (the title leaves its furniture and
// floor out; its light falls out as before). The lamps' places are those of
// their meshes: small ones in the ground, lanterns on the garden's wall, the
// lit windows.
Hand bar_broken() {
    Hand h = bar_whole();
    h.models = {{0, 2, 2}, {1, 0, 32}, {2, 0, 9}, {3, 0, 21}, {3, 35, 35}, {4, 0, 2}, {4, 4, 5}};
    h.left_out.push_back({4, 0, 16, 16}); // (as the hall's: a sheet for its mirror picture)
    h.left_out.push_back({4, 1, 15, 48}); // (the yard as it is seen from the balcony before)
    h.left_out.push_back({3, 1, 0, 0});   // (light painted on the garden's wall, as 3/22 to 3/34, which are not in the list: in the wall's plane, and facing into it)
    h.sky = {{0, 2, 0, 1}, {0, 2, 9, 9}, {0, 2, 28, 29}};
    h.far = {{0, 2, 2, 33}, {1, 3, 0, 2}, {1, 4, 0, 2}, {2, 0, 0, 0}, {2, 3, 0, 2}, {2, 4, 0, 2}, {2, 5, 0, 5}, {4, 0, 0, 2}, {3, 3, 6, 6}, {3, 4, 4, 4}, {3, 5, 4, 4}, {3, 6, 4, 4}}; // (and the rooms behind the lit windows: seen through their curtains alone, lit from inside; their light is kWindow's)
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 0, 14, 15}, {1, 19, 0, 0}, {1, 20, 0, 0}, {1, 22, 0, 0}, {1, 24, 0, 0}, {1, 25, 1, 1}, {1, 26, 0, 0}, {1, 27, 0, 0},
                                                                    {1, 29, 0, 0}, {1, 31, 0, 0}, {1, 32, 0, 0}, {2, 3, 2, 2}, {2, 4, 2, 2}, {2, 5, 3, 5}}) {
        h.lamp_parts.push_back(p);
    }
    h.marks = {{1, 18, 32}, {2, 0, 5}, {3, 2, 21}, {3, 35, 35}, {4, 0, 0}};
    // (Of the hall's own lamps those whose light gets out of it.)
    std::erase_if(h.lamps, [](const Hand::Lamp& l) { return l.place[0] > 11000 && l.place[2] > -20000; });
    std::erase_if(h.lamps, [](const Hand::Lamp& l) { return l.place[0] < -20000 || (l.place[0] == 10120 && l.place[1] < 10000); });
    const uint32_t kGround = static_cast<uint32_t>(h.kinds.size()), kGarden = kGround + 1, kWindow = kGround + 2;
    h.kinds.push_back({100, false, {{45, {3.5f, 2.3f, 1.0f}}, {75, {1.2f, 0.8f, 0.36f}}}});
    h.kinds.push_back({100, false, {{180, {1.2f, 0.75f, 0.32f}}}});
    h.kinds.push_back({600, false, {{40, {11, 7.2f, 3.3f}}, {65, {11, 7.4f, 3.3f}}, {88, {5.5f, 3.6f, 1.65f}}}}); // (the lamps behind it, spread by glass and curtain)
    for (const auto& [x, z] : std::initializer_list<std::pair<float, float>>{{-12530, -17400}, {-12530, -11350}, {-12270, -23000}, {-9980, -26920}, {-6590, -11350}, {-4950, -28580}, {0, -28580},
                                                                             {20, -11350}, {4960, -28580}, {6610, -11350}, {10000, -26930}, {12270, -23020}, {12530, -17420}, {12530, -11390}}) {
        h.lamps.push_back({kGround, {x, 60, z}, {0, 1, 0}});
    }
    for (const auto& [x, z] : std::initializer_list<std::pair<float, float>>{{-14920, -14500}, {-14920, -20510}, {-13590, -26430}, {-8850, -30560}, {-2800, -30560},
                                                                             {2660, -30560}, {8820, -30490}, {13520, -26600}, {14980, -20450}, {14980, -14470}}) {
        h.lamps.push_back({kGarden, {x, 1270, z}, kDown});
    }
    for (int i = 0; i < 7; ++i) h.lamps.push_back({kWindow, {-9000 + 3600.0f * static_cast<float>(i), 2500, -9750}, {0, 0, -1}});
    for (float& g : h.gloss) g = 0;
    h.air = {{58, 22, 43}, {-14250, 40, -30500}, {500, 400, 500}}; // (up to the balcony: the fall)
    h.points = {{0, 500, -20000}, 12500, {-18500, -1e9f, -36500}, {18500, 16900, -8900}, 700};
    h.burst_seen = {0.97f, 0.96f, 0.84f, 0.98f, 0.98f, 0.42f, 0.98f, 0.73f}; // (what the tracer lets through: the cathedral)
    h.flat_mirror = false;
    h.strongest_leads = true;
    h.triangles = 227140;
    return h;
}

} // namespace

const Hand& bar() {
    static const Hand broken = bar_broken();
    static const Hand whole = [] {
        Hand h = bar_whole();
        h.broken = &broken;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
