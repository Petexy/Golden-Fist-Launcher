// World Arena (gpu/stage_scene.h): an eight-cornered ring in the middle of a
// dark hall. What lights it are flood lamps: a wall of forty behind one end of
// the ring, and four towers of thirty-two round it. The title's own key light
// on the fighters comes from that wall. On each of the ring's corner posts two
// small lamps look inwards. Screens and running texts shine by themselves; at
// forty metres their light is next to nothing in the ring.
//
// One place, nothing in it breaks. A warm pool of light in the ring's middle is
// painted: no lamp hangs there.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

enum : uint32_t { kWall, kTower, kTowerSide, kPost, kUnderScreen, kRound };

// One flood lamp of the wall or of a tower (light a metre off, times pi): forty of them give the title's key light in the ring, 51 m away.
constexpr float kFlood = 204;

Hand::Ring light(float angle, float strength, float r, float g, float b) { return {angle, {strength * r, strength * g, strength * b}}; }

} // namespace

const Hand& arena() {
    static const Hand ring = [] {
        Hand h{};
        h.archive = "content/hdd/data001";
        h.first_entry = 0x3F8C5396;
        h.entries = 30;
        // Not in it: what the title draws its shadow picture from alone (0/12, every other model from 2/9 to 2/23, the last two
        // parts of each fence), the strips it shows for a fence that is hidden (2/24-39), beams that sway (0/13-14: added).
        h.models = {{0, 3, 11}, {1, 0, 7}, {2, 0, 8}};
        for (uint32_t m = 10; m <= 22; m += 2) h.models.push_back({2, m, m});
        for (uint32_t m = 0; m <= 7; ++m) h.left_out.push_back({2, m, 5, 6});
        h.sky = {{1, 0, 21, 21}};
        // Screens, light boards, running texts and the strips of light in the posts and round the big screen.
        h.far = {{1, 3, 1, 1}, {1, 0, 5, 5}, {1, 0, 8, 10}, {1, 0, 14, 18}};
        for (uint32_t m = 8; m <= 22; m += 2) h.far.push_back({2, m, 2, 2});
        h.lamp_parts = {{1, 0, 2, 2}, {1, 2, 2, 2}};
        for (uint32_t m = 8; m <= 22; m += 2) h.lamp_parts.push_back({2, m, 5, 5});
        h.dull_lamps = h.lamp_parts;
        // Added to the picture, and a lamp's own: the boards' colours, the glow round the four balls, the beams of two search lights.
        h.lamp_parts.insert(h.lamp_parts.end(), {{1, 0, 15, 15}, {1, 2, 3, 3}, {1, 4, 0, 0}, {1, 5, 0, 0}});
        // (The mean of its 404 pictures and of the boards' as light.)
        h.glows = {{{1, 3, 1, 1}, {0.086f, 0.089f, 0.111f}}, {{1, 0, 14, 14}, {0.07f, 0.09f, 0.17f}}};
        h.as_is = {{0, 3, 7, 7}}; // the sign on the floor: ink, which darkens what lies under it
        h.sheets = {{{1, 6, 0, 0}, 4, 64}, {{1, 7, 0, 0}, 4, 64}, {{1, 3, 1, 1}, 32, 16}}; // the crowd; the big screen
        h.movers = {{3, 9, 12}}; // lamps that run round the hall on rails
        // Round spots that wander over the floor and the fighters: the title throws them from a place it moves over the ring, 10 to 20 m up.
        h.thrown = 900;
        h.marks = {{1, 0, 3}, {2, 0, 7}};
        h.overcast = true; // (no sun)
        h.sky_picture = true;
        h.night[0] = 0.7f, h.night[1] = 1.0f, h.night[2] = 1.7f; // (the hall is blue)
        h.throws = 2.2f;
        h.shown = 1 / 2.2f;
        h.look = {0.9f, 0.05f};
        h.plain_mirrors = true;
        h.curtains = false;
        h.kinds = {
            {2600, false, {light(85, kFlood * 40 / 3, 1, 0.93f, 0.82f)}},
            {2200, false, {light(30, kFlood * 12 * 0.2f, 0.52f, 0.78f, 1.15f), light(52, kFlood * 12 * 0.3f, 0.52f, 0.78f, 1.15f), light(70, kFlood * 12 * 0.3f, 0.52f, 0.78f, 1.15f), light(87, kFlood * 12 * 0.2f, 0.52f, 0.78f, 1.15f)}},
            // (Those that look past the ring: the ring has its light from the ones above.)
            {2200, false, {light(30, kFlood * 12 * 0.25f, 0.52f, 0.78f, 1.15f), light(45, kFlood * 12 * 0.35f, 0.52f, 0.78f, 1.15f), light(60, kFlood * 12 * 0.4f, 0.52f, 0.78f, 1.15f)}},
            {170, false, {light(85, 9.4f, 0.66f, 0.83f, 1)}},
            {2500, false, {light(85, 300, 1, 0.89f, 0.70f)}},
            {500, false, {light(180, 25, 1, 0.70f, 0.46f)}},
        };
        for (const uint32_t k : {kWall, kTower, kTowerSide, kUnderScreen}) h.kinds[k].flush = true; // (many lamps each, which stand in the mirrors themselves)
        constexpr Vec3 kDown{0, -1, 0}, kFromWall{0, 0, 1};
        h.lamps = {{kWall, {0, 9200, -51300}, kFromWall}, {kWall, {-10700, 9200, -51300}, kFromWall}, {kWall, {10700, 9200, -51300}, kFromWall}};
        // A tower's lamps look to eight sides: four that stand for them, two of them along the ring's sides.
        for (const float side : {1.0f, -1.0f}) {
            for (const float x : {33600.0f, -33600.0f}) {
                const float z = 33600.0f * side, to[2] = {x > 0 ? -0.7071f : 0.7071f, z > 0 ? -0.7071f : 0.7071f};
                const float ways[4][2] = {{to[0], to[1]}, {-to[0], -to[1]}, {to[1], -to[0]}, {-to[1], to[0]}};
                for (uint32_t k = 0; k < 4; ++k) h.lamps.push_back({k < 2 ? kTower : kTowerSide, {x + 4300 * ways[k][0], 8200, z + 4300 * ways[k][1]}, {ways[k][0], 0, ways[k][1]}});
            }
        }
        for (const float x : {1.0f, -1.0f}) {
            for (const float z : {1.0f, -1.0f}) {
                h.lamps.push_back({kPost, {x * 4800, 2970, z * 11600}, {x * -0.38f, 0, z * -0.92f}});
                h.lamps.push_back({kPost, {x * 11600, 2970, z * 4800}, {x * -0.92f, 0, z * -0.38f}});
                h.lamps.push_back({kRound, {x * 18560, 0, z * 18560}, kDown});
            }
        }
        h.lamps.push_back({kUnderScreen, {0, 4600, 49800}, kDown});
        h.lamps.push_back({kUnderScreen, {0, 5400, 41400}, kDown});
        h.strongest_leads = true;
        h.air = {{45, 9, 45}, {-16500, 100, -16500}, {750, 750, 750}};
        h.fight = {0, 1300, 0};
        h.points = {{0, 0, 0}, 14000, {-17500, -1e9f, -17500}, {17500, 1e9f, 17500}, 1500, 100, 95000};
        h.sight = 4e5f;
        h.hair = 0.4f;
        h.backs = true;
        h.fireworks = false;
        h.triangles = 53604;
        return h;
    }();
    return ring;
}

} // namespace cafe::gpu::stage
