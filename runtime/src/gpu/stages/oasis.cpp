// Modern Oasis (gpu/stage_scene.h), at night. The fight stands on a platform 23 m
// square that rides up through the atrium of a hotel, past balconies, lounges,
// shops and restaurants. To the title it is the hotel that goes: down, 90 m in
// 65 s, which is just how far on it looks the same again; so it never ends. The
// front is open to a town of lit towers, too far off to light much here.
//
// All light comes from lamps: downlights on the four pillars, in the ceilings
// of the walkways, in lounges and niches, in the bridge across the front, chandeliers; on the platform itself two
// lanterns at its gate, small lights in the arches beside it, and two lights in the
// corners of its front. Places are those of the meshes. The title's stored
// light is painted by hand and tells no strength: they are chosen.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

constexpr float kPeriod = 90000;
// How far the eye is open.
constexpr float kOpen = 6;

enum : uint32_t { kLantern, kArch, kCorner, kPillar, kWalk, kHoneycomb, kLounge, kNiche, kStrip, kSpots, kBalcony, kHall, kChandelier, kRoom, kShade, kGallery, kPanel, kBand };

// (The light on a surface a metre off, square on.)
Hand::Kind all_round(float radius, float r, float g, float b) { return {radius, false, {{180, {r, g, b}}}}; }
Hand::Kind down(float radius, float r, float g, float b) { return {radius, false, {{38, {r * 0.7f, g * 0.7f, b * 0.7f}}, {80, {r * 0.3f, g * 0.3f, b * 0.3f}}}}; }
Hand::Kind wide(float radius, float r, float g, float b) { return {radius, false, {{60, {r * 0.5f, g * 0.5f, b * 0.5f}}, {88, {r * 0.5f, g * 0.5f, b * 0.5f}}}}; }

constexpr Vec3 kUp{0, 1, 0}, kDown{0, -1, 0};

void hang(Hand& h, uint32_t kind, const Vec3& way, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) h.lamps.push_back({kind, p, way});
}
// Of the hotel: the same again a period higher.
void ride(Hand& h, uint32_t kind, const Vec3& way, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) {
        for (const float up : {0.0f, kPeriod}) h.riding_lamps.push_back({kind, {p[0], p[1] + up, p[2]}, way});
    }
}

} // namespace

const Hand& oasis() {
    static const Hand lift = [] {
        Hand h{};
        h.archive = "content/hdd/data001";
        h.first_entry = 0x70BC100B;
        h.entries = 34;
        // Not in it: the thin stand-ins of what the title hides near its camera (4/11-18), the rope (4/22), what breaks off the floor (5/*).
        h.models = {{0, 0, 0}, {0, 2, 2}, {1, 0, 7}, {2, 0, 1}, {3, 0, 9}, {3, 11, 11}, {4, 0, 10}, {4, 19, 19}};
        h.left_out = {{3, 11, 0, 0}, {4, 10, 0, 0}}; // (shapes for the title's shadow picture alone: marks)
        h.rides = {{1, 0, 6}, {2, 0, 1}, {3, 0, 9}, {3, 11, 11}};
        h.ride_period = kPeriod;
        // Sky and town are far off alike: the title's picture of them, which gives what little light its lit windows have.
        h.sky = {{0, 0, 0, 9}, {0, 2, 0, 1}, {1, 7, 0, 99}};
        // Waves of light on the glass of the escalators, a lit band round the bridge, lit glass on the pillars.
        h.far = {{3, 6, 7, 7}, {3, 7, 7, 7}, {3, 8, 4, 4}, {3, 9, 4, 4}, {3, 11, 8, 8}, {3, 0, 0, 0}, {3, 1, 0, 0}, {3, 2, 4, 4}, {3, 3, 0, 0}, {3, 4, 2, 2}, {3, 5, 4, 4}, {2, 0, 52, 52}, {2, 0, 117, 117}};
        h.lamp_parts = {{4, 1, 5, 5}, {2, 0, 5, 5}, {2, 0, 71, 71}, {2, 1, 2, 2}, {2, 1, 69, 69}};
        h.shining = {{2, 0, 59, 59}, {2, 0, 75, 75}, {2, 1, 20, 20}, {2, 1, 89, 89}}; // niches, painted with the light of their lamps
        h.shades = {{4, 20, 0, 0}, {4, 21, 0, 0}};                                    // the shaft's dark ends, painted
        h.cards = {{1, 0, 0, 0}, {1, 1, 0, 0}, {1, 2, 0, 0}, {1, 3, 0, 0}, {1, 4, 0, 0}, {1, 5, 0, 0}, {1, 6, 0, 0}};
        h.sheets = {{{1, 0, 0, 0}, 2, 32}, {{1, 1, 0, 0}, 2, 32}, {{1, 2, 0, 0}, 2, 32}, {{1, 3, 0, 0}, 2, 32}, {{1, 4, 0, 0}, 8, 8}, {{1, 5, 0, 0}, 8, 8}, {{1, 6, 0, 0}, 8, 8}};
        for (uint32_t m = 1; m <= 8; ++m) h.lids.push_back({4, m, 0, 99}); // (the rails)
        h.under_lids = {{4, 9, 0, 99}};
        h.movers = {{4, 22, 22}};
        h.loose = {{5, 0, 15}, {5, 18, 33}, {5, 37, 44}};
        h.marks = {{4, 10, 10}, {4, 9, 9}, {4, 19, 19}};
        h.overcast = true; // (no sun, no moon)
        h.sky_picture = true;
        h.throws = 2.2f;
        h.shown = 1 / 2.2f;
        h.look = {0.35f, 0.05f};
        h.plain_mirrors = true;
        h.curtains = false;
        h.night[0] = 1.0f, h.night[1] = 1.5f, h.night[2] = 1.9f; // (the town: cold beside the hotel)
        h.kinds = {
            all_round(90, 1.5f, 1.0f, 0.75f),
            wide(150, 0.6f, 0.3f, 0.1f),
            wide(200, 0.8f, 0.6f, 0.15f),
            down(250, 9.0f, 5.4f, 2.7f),
            wide(900, 12.0f, 9.0f, 6.0f),
            all_round(900, 8.0f, 7.2f, 5.4f),
            wide(1200, 12.0f, 8.0f, 4.6f),
            wide(700, 7.0f, 3.6f, 1.4f),
            wide(1500, 14.0f, 10.0f, 6.0f),
            wide(700, 8.0f, 5.6f, 3.2f),
            wide(900, 7.0f, 5.2f, 3.0f),
            wide(1800, 24.0f, 17.0f, 11.0f),
            all_round(900, 9.0f, 5.4f, 2.7f),
            wide(1500, 12.0f, 8.0f, 5.0f),
            all_round(900, 2.2f, 4.0f, 7.0f),
            wide(900, 12.0f, 9.4f, 6.4f),
            wide(900, 11.0f, 7.6f, 4.4f),
            all_round(1200, 5.0f, 3.2f, 1.2f),
        };
        for (Hand::Kind& k : h.kinds) {
            k.flush = k.radius >= 700; // (a lit ceiling, a row of small lamps: its own picture stands in the mirrors)
            for (Hand::Ring& r : k.rings) {
                for (float& c : r.colour) c *= 3.14159f * kOpen;
            }
        }
        hang(h, kLantern, kDown, {{-1500, 2150, 11540}, {1500, 2150, 11540}});
        hang(h, kArch, {0, 0, -1}, {{-9850, 500, 11050}, {-8250, 500, 11050}, {-6650, 500, 11050}, {-5050, 500, 11050}, {5050, 500, 11050}, {6650, 500, 11050}, {8250, 500, 11050}, {9850, 500, 11050}});
        hang(h, kCorner, kUp, {{-11200, 100, -11200}, {11200, 100, -11200}});
        for (const float x : {1.0f, -1.0f}) {
            for (const float z : {9600.0f, -21900.0f}) {
                ride(h, kPillar, kDown, {{x * 15900, -35400, z}, {x * 20600, -20400, z}, {x * 24700, -5700, z}, {x * 23800, 9200, z}, {x * 18500, 23700, z}, {x * 14900, 39000, z}});
            }
            ride(h, kWalk, kDown, {{x * 24500, 47400, -15000}, {x * 24500, 47400, -2000}, {x * 24500, 47400, 11000}, {x * 24500, 47400, 20800}});
            ride(h, kHoneycomb, kDown, {{x * 27300, 46500, -11600}, {x * 27300, 46500, 7800}});
            // (The bridge across the front: a lit gallery over a lit band.)
            ride(h, kGallery, kDown, {{x * 9000, 42300, -43000}, {x * 18000, 42300, -38500}, {x * 27000, 42300, -32000}});
            ride(h, kBand, kDown, {{x * 9500, 30800, -36500}});
        }
        ride(h, kGallery, kDown, {{0, 42300, -44500}});
        ride(h, kBand, kDown, {{0, 30800, -32300}});
        ride(h, kLounge, kDown, {{-33000, -28800, -9000}, {-31100, -28800, 400}, {-25500, -28800, -5600}});
        ride(h, kNiche, {0, -0.7f, -0.7f}, {{-33900, -23900, 8400}, {-29600, -23900, 8400}, {-25300, -23900, 8400}});
        ride(h, kNiche, {-0.7f, -0.7f, 0}, {{29900, -32600, -18700}, {29900, -32600, 7600}, {33600, -32600, -12900}, {33600, -32600, 1700}});
        ride(h, kStrip, kDown, {{24500, 31300, -15900}, {24500, 31300, 3600}, {35000, 31200, -11900}, {35000, 31200, -400}});
        ride(h, kSpots, kDown, {{28600, -16900, -12400}, {31300, -6200, -5900}, {31400, 4900, -6100}});
        ride(h, kPanel, kDown, {{29500, -15200, -16000}, {29500, -15200, 2000}, {25500, -21700, 3500}, {33000, -21700, 3500}, {-33200, -22200, -16000}, {-33200, -22200, -2000}, {-40700, 14300, 9500}, {-40700, 20300, 9500}, {-40700, 26300, 9500}});
        ride(h, kBalcony, kDown, {{-43600, 10100, -900}, {-43600, 19100, -900}, {-43600, 28100, -900}});
        ride(h, kHall, kDown, {{-66000, 10400, -700}, {-58000, 10400, -14000}, {-58000, 10400, 12600}, {-49000, 10400, -700}});
        ride(h, kChandelier, kDown, {{-62000, 5000, -21000}, {-37500, 5000, -23000}, {-62000, 5000, 19500}, {-42000, 5000, 21500}});
        for (const float y : {15200.0f, 21100.0f, 27000.0f}) {
            ride(h, kChandelier, kDown, {{-60000, y, -23200}, {-36000, y, -23200}, {-60000, y, 25700}, {-36000, y, 25700}});
        }
        ride(h, kRoom, {-1, 0, 0}, {{43000, 9600, -16500}, {43000, 21400, -16500}, {43000, 9600, 4000}, {43000, 21400, 4000}});
        ride(h, kShade, kDown, {{42000, 26000, -19000}, {42000, 26000, 6500}});
        h.strongest_leads = true;
        h.air = {{26, 6, 26}, {-12500, 150, -12500}, {1000, 900, 1000}};
        h.fight = {0, 1300, 0};
        h.points = {{0, 0, 0}, 16500, {-13000, -2000, -13000}, {13000, 3500, 13000}, 900, 75, 1e9f};
        h.sight = 4e6f;
        h.hair = 0.4f;
        h.backs = true;
        h.fireworks = false;
        h.triangles = 184217;
        return h;
    }();
    return lift;
}

} // namespace cafe::gpu::stage
