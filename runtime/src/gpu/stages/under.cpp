// Extravagant Underground (gpu/stage_scene.h): a marble hall of the Moscow
// metro at night, under three chandeliers, with sconces on its walls. On one
// side the platform and the track, where a train goes through; on the other
// three fields of stained glass. They break as one: behind them lies an old
// service tunnel of brick, with caged lamps on its walls and work lamps on the
// ground. Nobody falls, both are one place then.
//
// Places are those of the meshes. Strengths: the chandeliers' and the tunnel's
// from what the title stores round them; all glass like the chandeliers' by
// its size. The track side has little of its own: four tubes at the track, two
// lit signs, and the train.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

enum : uint32_t { kChandelier, kFarChandelier, kSconce, kTriple, kUpperPair, kPost, kTube, kUplight, kCage, kGateLamp, kWorkLamp, kExit };

constexpr Vec3 kDown{0, -1, 0};
// How far the eye is open.
constexpr float kOpen = 2;

void hang(Hand& h, uint32_t kind, const Vec3& way, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) h.lamps.push_back({kind, p, way});
}

Hand whole() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0xD83AA19A;
    h.entries = 32;
    // Not in it: the short copies of walls and pillars that fade in where the title hides these near its camera
    // (2/26, 2/29-30, 3/1-2), the train's sounds and glare (1/1-2), its people (1/6), pieces.
    h.models = {{0, 0, 0}, {1, 0, 0}, {2, 24, 25}, {2, 27, 28}, {2, 31, 33}, {3, 0, 0}, {3, 3, 12}};
    h.left_out = {{3, 0, 17, 17}}; // (a sheet the title draws its shadow picture from, in the floor's plane)
    h.movers = {{1, 3, 5}, {3, 13, 20}}; // the train; ropes that swing
    // The train's lit inside, its windows and the people in it.
    h.as_is = {{1, 3, 2, 6}, {1, 4, 2, 6}, {1, 5, 2, 6}, {1, 6, 0, 0}};
    // It goes through in 25 seconds, every 50. What its windows give: the lit wood behind them.
    h.passings = {{{1, 3, 5}, {0, 0, 1}, -174300, -82300, 10000, 249500, 50, {-11300, 1800, -28000}, 8000, 6, 1000, {2.0f * kOpen, 1.0f * kOpen, 0.2f * kOpen}}};
    h.lamp_parts = {{3, 0, 44, 46}, {1, 0, 6, 6}, {2, 27, 2, 2}, {2, 28, 17, 17}, {3, 4, 12, 12}, {3, 12, 18, 18}, {0, 0, 0, 0}, {0, 0, 49, 49}, {3, 12, 36, 36}};
    h.dull_lamps = h.lamp_parts;
    h.thin_one_sided = h.lamp_parts; // glass
    // Lit signs, the boards with the trains' times, the track's signals.
    h.far = {{3, 3, 24, 24}, {1, 0, 7, 7}, {0, 0, 36, 36}, {0, 0, 35, 35}, {0, 0, 21, 22}, {0, 0, 24, 24}};
    h.loose = {{4, 0, 88}, {4, 93, 108}};
    h.marks = {{2, 24, 25}, {2, 27, 28}, {2, 31, 31}};
    h.stands = {{3, 7, 9}}; // (in the title's shadow picture, in both states)
    h.kinds = {
        // (Colours are pi times the light on a surface a metre off.)
        {1000, false, {{180, {34.0f, 28.0f, 16.6f}}}},
        {1000, false, {{180, {20.0f, 16.5f, 10.0f}}}},
        {240, false, {{180, {2.9f, 2.4f, 1.4f}}}},
        {350, false, {{180, {4.3f, 3.5f, 2.1f}}}},
        {350, false, {{180, {2.7f, 2.2f, 1.3f}}}},
        {180, false, {{180, {2.2f, 1.8f, 1.07f}}}},
        {250, false, {{87, {1.5f, 1.65f, 1.1f}}}},
        {60, false, {{18, {3.0f, 2.7f, 2.1f}}, {35, {1.0f, 0.9f, 0.7f}}}},
        {130, false, {{180, {1.3f, 2.1f, 2.0f}}}},
        {130, false, {{180, {1.6f, 1.3f, 0.45f}}}},
        {110, false, {{22, {130.0f, 120.0f, 56.0f}}, {38, {34.0f, 31.0f, 14.0f}}, {80, {4.5f, 4.0f, 1.7f}}}},
        {60, false, {{85, {0.09f, 0.19f, 0.13f}}}},
    };
    for (const uint32_t k : {kChandelier, kFarChandelier, kTriple, kUpperPair}) h.kinds[k].flush = true; // (their shades stand in the mirrors themselves)
    for (Hand::Kind& k : h.kinds) {
        for (Hand::Ring& r : k.rings) {
            for (float& c : r.colour) c *= kOpen;
        }
    }
    hang(h, kChandelier, kDown, {{0, 7180, 3000}, {0, 7180, -11000}});
    hang(h, kFarChandelier, kDown, {{0, 7180, -25000}});
    hang(h, kSconce, kDown, {{6600, 3180, 13940}, {6600, 2850, -14350}, {6600, 2850, -23320}, {-6700, 3240, 10650}, {-6640, 2780, -28000}});
    hang(h, kTriple, kDown, {{-1550, 5430, 17710}});
    hang(h, kUpperPair, kDown, {{2530, 8540, 19750}});
    hang(h, kPost, kDown, {{-6040, 1880, 23360}, {-3430, 1880, 23360}, {-6040, 3760, 26370}, {-3430, 3760, 26370}, {-6040, 5590, 29300}, {-3430, 5590, 29300}, // on the stairs
                           {-2670, 1560, -35050}, {0, 1560, -35050}, {2670, 1560, -35050}, {-2670, 5050, -41990}, {0, 5050, -41990}, {2670, 5050, -41990}}); // between the escalators
    hang(h, kTube, {1, 0, 0}, {{-18300, -600, -21500}, {-18300, -600, -7500}, {-18300, -600, 6500}, {-18300, -600, 20500}});
    hang(h, kUplight, {0, 0.87f, -0.5f}, {{-5440, 300, -27300}, {-3790, 300, -27300}, {3790, 300, -27300}, {5440, 300, -27300}}); // at the statues' feet
    // Of the tunnel behind the glass, for the strip of its ground one sees where the title hides that wall: its nearest lamps.
    hang(h, kCage, kDown, {{17600, 4500, -11000}, {17600, 4500, -4000}, {17600, 4500, 3000}});
    hang(h, kWorkLamp, {-0.86f, 0.37f, -0.35f}, {{17550, 1500, -11000}});
    h.overcast = true; // (no sun, no sky)
    // Lamps by night, each lighting what is close: worked out as it is, shown as an eye sees it.
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.8f, 0.05f};
    h.plain_mirrors = true;
    h.curtains = false;
    h.strongest_leads = true;
    // (It ends before the glass, x 7.1 m: what of a fighter reaches through that, a wing, a tail, is seen where the title hides
    // the wall, and has the light of the hall's side.)
    h.air = {{25, 8, 35}, {-11250, 100, -12750}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 15000, {-19500, -2500, -34000}, {18500, 13500, 24500}, 1500, 100, 120000};
    h.sight = 3e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 61218;
    return h;
}

// The glass is gone but for shreds in its arches: hall and tunnel are one.
Hand open() {
    Hand h = whole();
    h.models = {{0, 0, 10}, {1, 0, 0}, {2, 0, 4}, {2, 7, 16}, {2, 18, 18}, {2, 20, 20}, {2, 22, 23}, {3, 0, 0}, {3, 3, 12}};
    h.left_out.push_back({2, 22, 0, 0}); // (as the hall's: for the shadow picture)
    // Painted: a black vault over the wall's wiring, the dark under the rail.
    h.shades = {{2, 13, 20, 20}, {2, 20, 12, 12}};
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{2, 3, 17, 17}, {2, 4, 17, 17}}) h.lamp_parts.push_back(p), h.dull_lamps.push_back(p);
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{0, 1, 0, 1}, {0, 1, 30, 30}, {0, 3, 0, 0}, {0, 6, 18, 18}, {0, 6, 20, 20}, {2, 11, 0, 0}, {2, 13, 15, 16}, {2, 18, 0, 0}}) h.lamp_parts.push_back(p); // (drawn above 1)
    h.thin_one_sided = h.lamp_parts;
    h.far.push_back({0, 6, 0, 0});
    // Three lamps far off that flicker, dark nearly all the time, with the glow round them.
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{0, 6, 10, 11}, {0, 9, 0, 1}, {0, 10, 0, 1}}) h.as_is.push_back(p);
    h.marks = {{0, 1, 6}, {2, 0, 4}, {2, 12, 16}, {2, 22, 22}}; // (2/22 and 0/5 are in the title's shadow picture)
    hang(h, kCage, kDown, {{17700, 3600, 19000}, {17700, 3600, -38000}, {17700, 3600, -46000}, {17700, 3600, 47500},
                           {28550, 3740, -25000}, {28550, 3740, -11000}, {28550, 3740, -4000}, {28550, 3740, 10000}, {28550, 3740, 17000}, {29070, 3680, -43000}, {29070, 3680, 24000}});
    hang(h, kGateLamp, kDown, {{13120, 4390, 11850}});
    // Lamps on the ground, turned up at the vault.
    hang(h, kWorkLamp, {-0.86f, 0.37f, -0.35f}, {{17600, 330, -34750}, {33220, 1520, -15900}});
    hang(h, kWorkLamp, {0.87f, 0.37f, -0.32f}, {{9620, 330, 15530}}); // (behind the gate: through its bars)
    hang(h, kWorkLamp, {-0.73f, 0.31f, 0.61f}, {{31850, 1520, 5370}});
    hang(h, kExit, {-1, 0, 0}, {{17330, 710, -11000}, {17330, 710, -4000}, {17330, 710, 3000}, {17330, 710, 10000}});
    h.air = {{39, 8, 35}, {-11250, 100, -12750}, {750, 750, 750}};
    h.points.middle = {5000, 500, 0};
    h.points.near = 18000;
    h.points.high = {34500, 13500, 24500};
    h.triangles = 114735;
    return h;
}

} // namespace

const Hand& under() {
    static const Hand broken = open();
    static const Hand hand = [] {
        Hand h = whole();
        h.broken = &broken;
        return h;
    }();
    return hand;
}

} // namespace cafe::gpu::stage
