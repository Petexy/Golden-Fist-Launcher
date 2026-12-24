// Our own numbers for the stages with traced light (gpu/stage_scene.h). Lamps:
// measured and chosen by us; colours are light at a metre.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {

const Hand& bar() {
    enum : uint32_t { kChandelier, kSpot, kOuterSpot, kSignSpot, kPendant, kSconce, kLantern, kCorridor, kNeonGreen, kNeonViolet, kNeonRed,
                      kSmallSign, kBottles, kBottlesDim, kShelf, kStreet };
    constexpr Vec3 kDown{0, -1, 0};
    static const Hand hand{
        .archive = "content/hdd/data001",
        .first_entry = 0xEBBD1F11,
        .entries = 34,
        .models = {{0, 2, 2}, {1, 0, 0}, {1, 2, 8}, {1, 11, 17}, {1, 33, 33}, {2, 6, 13}, {3, 0, 0}, {3, 37, 37}, {3, 39, 39}, {3, 43, 45},
                   {4, 1, 2}, {4, 4, 5}, {4, 8, 8}},
        .left_out = {{4, 1, 14, 14}},
        .sky = {{0, 2, 0, 1}, {0, 2, 9, 9}, {0, 2, 28, 29}, {1, 33, 0, 3}, {1, 33, 5, 5}},
        .lamp_parts = {{1, 8, 0, 1}, {1, 11, 5, 5}, {1, 16, 5, 5}, {1, 12, 6, 6}, {1, 14, 6, 6}, {2, 6, 4, 5}, {2, 7, 18, 19}, {2, 9, 1, 1}},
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
        .mark = {4, 1, 0, 0},
        .flat_mirror = true,
        .triangles = 170765,
    };
    return hand;
}

} // namespace cafe::gpu::stage
