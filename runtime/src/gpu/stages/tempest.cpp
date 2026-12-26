// Tempest (gpu/stage_scene.h). An oil and gas rig in a rainy night at sea.
// The fight stands on its upper deck; once the railing broke it goes on 7 m
// lower, at the water's side. No moon: the sky gives a little light, the rig's
// own lamps the rest: cage lamps on posts and walls, tubes, two spotlights
// at the stairs, small strip lamps along the lower railing, red ones under its
// grating. Far out the rig burns off its gas: every 2.4 seconds a ball of fire
// goes up, and lights everything on that side while it burns.
// Lamps: the places are those of their meshes.
//
// What each state shows stands in the stage's own table of what its breaks
// hide and show (its 25th file).

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

constexpr Vec3 kDown{0, -1, 0};
enum : uint32_t { kCage, kDimCage, kWhiteCage, kLantern, kSpot, kTube, kStrip, kDeckLights, kRedTube };

void hang(Hand& h, uint32_t kind, const Vec3& way, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) h.lamps.push_back({kind, p, way});
}

// What both have: the sea, the sky, a ship, other rigs, the helicopter's deck, the stairs, the crane's cables.
Hand both() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x39627396;
    h.entries = 34;
    h.sky = {{0, 0, 0, 0}};
    // The sea, and what stands 60 m off and more under lamps of its own.
    h.far = {{0, 0, 1, 1}, {1, 3, 0, 1}, {1, 5, 0, 10}, {1, 6, 0, 0}};
    h.lamp_parts = {{1, 2, 0, 1}, {1, 4, 0, 2}, {2, 2, 1, 3}, {4, 2, 1, 1}, {4, 3, 1, 1}, {4, 5, 8, 9}, {4, 6, 5, 6}, {4, 9, 0, 1}, {4, 10, 14, 14}};
    // The title's own models for its shadow picture.
    h.left_out = {{3, 15, 0, 0}, {4, 4, 0, 0}, {4, 10, 19, 19}};
    h.movers = {{2, 3, 5}, {2, 8, 21}}; // cables that swing, the diving boat on its rail
    h.loose = {{5, 2, 44}};
    // Light is worked out as it is and shown as an eye sees it, as in the other dark stages.
    h.overcast = true;
    h.sky_picture = true;
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.8f, 0.05f};
    h.curtains = false; // (walls of one sheet, with lamps behind them)
    h.plain_mirrors = true;
    // kOpen: how far that eye is open.
    constexpr float kOpen = 2.7f;
    for (float& n : h.night) n = 2.4f * kOpen;
    h.kinds = {
        // (Colours are pi times the light on a surface a metre off.)
        {110, false, {{180, {8.5f, 7.2f, 4.5f}}}},
        {110, false, {{180, {2.0f, 1.7f, 1.05f}}}},
        {110, false, {{180, {4.5f, 4.4f, 4.0f}}}},
        {110, false, {{180, {13.0f, 11.0f, 7.0f}}}},
        {200, true, {{28, {45.0f, 38.0f, 24.0f}}, {60, {6.0f, 5.0f, 3.2f}}}},
        {300, false, {{90, {6.0f, 4.8f, 2.7f}}}},
        {350, false, {{180, {2.6f, 2.2f, 1.4f}}}},
        {900, false, {{180, {9.0f, 7.6f, 4.8f}}}},
        {350, false, {{180, {3.5f, 0.5f, 0.3f}}}},
    };
    for (Hand::Kind& k : h.kinds) {
        for (Hand::Ring& r : k.rings) {
            for (float& c : r.colour) c *= kOpen;
        }
    }
    // (The first lamp first: the one at the corner of the upper deck, whose cone reaches both decks' stairs.)
    hang(h, kSpot, {0.43f, -0.5f, 0.75f}, {{6080, 10970, -14490}});
    hang(h, kSpot, {0, -0.5f, 0.87f}, {{18000, 10970, -14470}});
    hang(h, kCage, kDown, {{7000, 7980, -18670}, {15830, 11490, -15360}, {-28910, 10690, -6160}, {-17030, 10690, -6000}});
    // Strip lamps round the helicopter's deck and on the way to it, 27 to 50 m off: a few for all.
    hang(h, kDeckLights, {0, 1, 0}, {{32600, 11600, -26000}, {32600, 11600, -18000}, {35000, 11600, -32200}, {38500, 11600, -35700}, {37500, 11700, -11500}, {44000, 11700, -36000}, {44000, 11700, -8000}});
    hang(h, kStrip, {0, 0, 1}, {{26780, 10070, -14300}, {26780, 10070, -12300}, {32780, 12410, -14300}, {32780, 12410, -12300}});
    // The gas that burns: a sheet 124 m off, 32 x 8 moments, one a tick, 119 of them with light, from the start again after
    // 142 (the stage's own table). At its brightest it throws what the title's own key light has from there.
    h.flares = {{{1, 0, 0, 0}, 32, 8, 142, 124000, {3.1f, 1.98f, 1.23f}}};
    h.strongest_leads = true;
    h.sight = 5e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    return h;
}

Hand upper_deck() {
    Hand h = both();
    // Not in it: the ball of fire (1/0), rain that drips and shines under the lamps (4/0-1 4/30-31), a man on a board
    // (4/11), the see-through twins of the railings in their own planes (4/22-23 4/27 4/40).
    h.models = {{0, 0, 0}, {1, 1, 6}, {2, 0, 2}, {2, 6, 6}, {3, 14, 15}, {4, 2, 10}, {4, 12, 18}, {4, 21, 21}, {4, 24, 26}, {4, 38, 39}, {4, 41, 41}};
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 12, 0, 1}, {4, 12, 5, 5}, {4, 15, 9, 10}, {4, 16, 0, 0}, {4, 17, 0, 0}, {4, 18, 3, 4}, {4, 21, 11, 11}, {4, 24, 0, 1}, {4, 25, 1, 2}, {4, 38, 0, 0}, {4, 39, 0, 0}}) {
        h.lamp_parts.push_back(p);
    }
    h.thin_one_sided = {{4, 12, 13, 13}, {4, 21, 2, 2}}; // a plant in a pot
    h.movers.push_back({4, 19, 20}); // chain and plates on the railing (those of 4/32 to 4/37 are too small to be known again: no shadow of theirs)
    hang(h, kCage, kDown, {{8010, 7600, -4260}, {8000, 7600, 1250}, {8010, 7580, 6720}, {8720, 7920, -7980}, {12260, 7750, 12040}, {12950, 7740, 9230}, {14700, 10250, -5300}, {8720, 10080, 13700}, {-11840, 8510, 8360}});
    hang(h, kDimCage, kDown, {{-15040, 7180, 7700}}); // (fallen between the pipes)
    hang(h, kWhiteCage, kDown, {{-8000, 9510, 11970}, {-1000, 9510, 11970}, {6030, 9510, 25000}});
    hang(h, kLantern, kDown, {{0, 7830, -8080}});
    hang(h, kTube, {-1, 0, 0}, {{14850, 9770, 7000}});
    h.marks = {{4, 15, 15}, {4, 17, 18}, {4, 26, 26}, {4, 39, 39}}; // (all in the title's shadow picture)
    // What the title hides when it stands before its camera, and the deck under it.
    for (uint32_t m = 15; m <= 26; ++m) {
        if (m != 22 && m != 23) h.lids.push_back({4, m, 0, 99});
    }
    // (The pipes' channel beside the deck has a sheet over it that is seen from below alone: one looks through it, so light goes through too.)
    h.lids.push_back({4, 10, 17, 17});
    h.under_lids = {{4, 10, 4, 11}, {4, 10, 15, 17}, {4, 10, 20, 24}}; // (the ground of the fight, not that behind the pipes, 4/10/18: it lies in the light of the lamps on the wall over it)
    h.air = {{29, 11, 30}, {-12500, 7150, -9000}, {750, 750, 750}};
    h.fight = {-2000, 8300, 2000};
    h.points = {{-2000, 7500, 2000}, 15000, {-24000, -4000, -20000}, {26000, 18000, 34000}, 1500, 100, 120000};
    h.triangles = 49190;
    return h;
}

// The railing is gone and the fight on the lower deck, open to the sea at -z
// and under the upper one's floor at +z.
Hand lower_deck() {
    Hand h = both();
    h.models = {{0, 0, 0}, {1, 1, 6}, {2, 6, 6}, {2, 22, 22}, {3, 3, 4}, {3, 9, 15}, {4, 2, 10}, {4, 28, 29}};
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{3, 3, 10, 10}, {3, 4, 0, 1}, {3, 9, 0, 1}, {3, 10, 7, 8}, {3, 11, 1, 1}, {3, 11, 6, 6}, {3, 12, 1, 1}, {3, 12, 16, 16}, {3, 13, 1, 2}}) h.lamp_parts.push_back(p);
    hang(h, kCage, kDown, {{-17030, 4430, -6000}, {-11850, 4430, -1150}, {7960, 3180, -6730}, {7960, 3180, -2350}, {20000, 4430, -10050}, {-8600, 850, -21030}, {5760, 850, -21030}});
    hang(h, kTube, {0, 0, -1}, {{1550, 3810, 4850}});
    for (float x = -11000; x < 7500; x += 2000) h.lamps.push_back({kStrip, {x, 970, -21060}, {0, 0, 1}});
    for (float z = -20000; z < -9500; z += 2000) h.lamps.push_back({kStrip, {-12060, 970, z}, {1, 0, 0}});
    for (float z = -20000; z < -15500; z += 2000) h.lamps.push_back({kStrip, {8060, 970, z}, {-1, 0, 0}});
    hang(h, kRedTube, {0, 1, 0}, {{-5770, -130, -11000}, {-5770, -130, -7000}, {1770, -130, -11000}, {1770, -130, -7000}, {-2000, -130, -14770}, {-2000, -130, -3230}});
    h.marks = {{3, 10, 10}, {3, 13, 13}}; // (both in the title's shadow picture)
    for (uint32_t m = 9; m <= 13; ++m) h.lids.push_back({3, m, 0, 99});
    h.under_lids = {{3, 3, 7, 7}, {3, 3, 9, 9}, {3, 4, 2, 2}}; // (the grating of the fight alone)
    h.air = {{29, 14, 36}, {-12500, 150, -21750}, {750, 750, 750}}; // (up to the upper deck: the fall)
    h.fight = {-2000, 1300, -9000};
    h.points = {{-2000, 500, -9000}, 16000, {-24000, -4000, -26000}, {26000, 12000, 20000}, 1500, 100, 120000};
    h.triangles = 41891;
    return h;
}

} // namespace

const Hand& tempest() {
    static const Hand broken = lower_deck();
    static const Hand whole = [] {
        Hand h = upper_deck();
        h.broken = &broken;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
