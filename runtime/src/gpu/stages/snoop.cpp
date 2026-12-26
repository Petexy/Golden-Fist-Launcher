// Snoop Dogg (gpu/stage_scene.h): a golden ring in the middle of a stadium by
// night. A wall of forty flood lamps behind the throne lights it, as the
// title's own key light on the fighters says; eighteen more on the stands, of
// which one sees the glow alone, light it from all sides. All else that shines does so
// with its whole face: panels of light in the ring's floor (a seal under dark
// glass, gold ornaments outside the fence) and in the pit round it, crowns
// and tubes of neon on three towers, two screens, running texts. Six cars
// ride round the ring on a turntable.
//
// One place, nothing in it breaks.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

// One flood lamp of the wall (light a metre off, times pi): forty of them give the title's key light in the ring, 52 m away.
constexpr float kFlood = 444;
constexpr float kStand = 2.6f * kFlood; // (of those on the stands)

Hand::Ring light(float angle, float strength, float r, float g, float b) { return {angle, {strength * r, strength * g, strength * b}}; }

} // namespace

const Hand& snoop() {
    static const Hand ring = [] {
        Hand h{};
        h.archive = "content/hdd/data001";
        h.first_entry = 0x2434D396;
        h.entries = 35;
        // Not in it: search lights and laser fans that sway (0/0-9, 1/1-6: added), the speakers' cones, which have bones (3/0-7),
        // what the title draws its shadow picture from alone (4/0/7-8).
        h.models = {{0, 10, 10}, {1, 0, 0}, {1, 7, 16}, {3, 8, 40}, {4, 0, 1}};
        h.left_out = {{4, 0, 7, 8}};
        h.sky = {{0, 10, 4, 4}};
        // By themselves shine: running texts, neon, signs, the stadium's lamps, dancing bars, the pit's floor of lit panels.
        h.shining = {{0, 10, 1, 2}, {0, 10, 6, 6}, {1, 0, 2, 5}, {1, 0, 8, 9}, {1, 7, 0, 0}, {1, 8, 0, 0}, {1, 9, 0, 0}, {1, 10, 0, 0}, {1, 16, 12, 12}, {1, 16, 15, 15}, {1, 16, 17, 17}, {4, 0, 6, 6}};
        h.far = {{1, 14, 0, 0}, {1, 15, 0, 0}}; // the two screens
        h.lamp_parts = {{3, 8, 0, 0}, {4, 1, 0, 2}};
        // What each throws: the mean of its picture as light (of the screens over all their pictures).
        constexpr float kGold[3] = {0.754f, 0.573f, 0.159f}, kNeon[3] = {0.663f, 0.699f, 0.171f}, kSign[3] = {0.265f, 0.252f, 0.072f}, kScreen[3] = {0.021f, 0.043f, 0.118f};
        const auto glow = [&h](Hand::Parts part, const float (&c)[3], uint32_t pulse = 0) { h.glows.push_back({part, {c[0], c[1], c[2]}, pulse}); };
        // Seal and ornaments go from gold to green and back, six seconds a round (red from .35 to .85).
        h.pulses = {{{4, 1, 0, 0}, {0.6f, 0.65f, 0.4f}}, {{4, 1, 1, 1}, {0.6f, 0.65f, 0.4f}}};
        glow({4, 1, 0, 0}, kGold, 1);
        glow({4, 1, 2, 2}, kGold, 1);
        glow({3, 8, 0, 0}, kGold, 1);
        glow({4, 1, 1, 1}, {1.17f, 1.04f, 0.51f}, 2);
        glow({4, 1, 3, 3}, {0.405f, 0.361f, 0.178f}, 2); // what of the seal comes through its glass
        for (const uint32_t k : {2u, 5u, 8u}) glow({1, 0, k, k}, kNeon);
        glow({0, 10, 6, 6}, kNeon);
        glow({1, 16, 17, 17}, kNeon);
        for (const uint32_t k : {3u, 4u, 9u}) glow({1, 0, k, k}, kSign);
        glow({1, 16, 12, 12}, {0.416f, 0.739f, 0.191f});
        glow({0, 10, 1, 1}, {0.158f, 0.132f, 0.034f});
        glow({1, 16, 15, 15}, {0.158f, 0.132f, 0.034f});
        glow({0, 10, 2, 2}, {0.217f, 0.031f, 0.023f});
        glow({4, 0, 6, 6}, {0.192f, 0.243f, 0.092f});
        glow({1, 14, 0, 0}, kScreen);
        glow({1, 15, 0, 0}, kScreen);
        h.as_is = {{1, 16, 3, 3}}; // a grid of ink over the neon
        h.sheets = {{{1, 11, 0, 0}, 4, 32}, {{1, 12, 0, 0}, 4, 32}, {{1, 13, 0, 0}, 4, 32}, {{1, 14, 0, 0}, 16, 16}, {{1, 15, 0, 0}, 16, 16}};
        h.movers = {{2, 0, 18}}; // cars on a turntable
        h.marks = {{4, 0, 0}};
        h.overcast = true; // (no sun)
        h.sky_picture = true;
        for (float& n : h.night) n = 1;
        h.throws = 2.2f;
        h.shown = 1 / 2.2f;
        h.look = {0.8f, 0.05f};
        h.plain_mirrors = true;
        h.curtains = false;
        h.kinds = {
            {2600, false, {light(85, kFlood * 40 / 3, 1, 0.60f, 0.32f)}, true},
            // Lamps on the stands, two to four together: each so much stronger than one of the wall as its glow is.
            {3500, false, {light(80, kStand * 4, 1, 0.80f, 0.40f)}, true},
            {3500, false, {light(80, kStand * 2, 1, 0.80f, 0.40f)}, true},
            {900, false, {light(80, kStand, 1, 0.80f, 0.40f)}, true},
        };
        constexpr Vec3 kFromWall{0, 0, 1};
        h.lamps = {{0, {0, 9500, -51200}, kFromWall}, {0, {-11000, 9500, -51200}, kFromWall}, {0, {11000, 9500, -51200}, kFromWall}};
        for (const float x : {1.0f, -1.0f}) {
            const auto stand = [&](uint32_t kind, float a, float y, float z) { h.lamps.push_back({kind, {x * a, y, z}, {-x * a, 0, -z}}); };
            stand(1, 13600, 8800, 60700);
            stand(2, 24200, 9700, -57000);
            stand(2, 52500, 9600, -32900);
            stand(3, 54000, 12600, 27500);
        }
        h.strongest_leads = true;
        h.air = {{85, 8, 85}, {-31500, 100, -31500}, {750, 750, 750}}; // (as far as the cars)
        h.fight = {0, 1300, 0};
        h.points = {{0, 0, 0}, 14000, {-17500, -1e9f, -17500}, {17500, 1e9f, 17500}, 1500, 100, 95000};
        h.sight = 4e5f;
        h.hair = 0.4f;
        h.backs = true;
        h.fireworks = false;
        h.triangles = 161199;
        return h;
    }();
    return ring;
}

} // namespace cafe::gpu::stage
