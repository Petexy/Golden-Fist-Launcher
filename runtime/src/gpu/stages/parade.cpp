// Festive Parade (gpu/stage_scene.h): the balcony of a hotel over a street in
// which a parade goes by, on a sunny day, and the hall behind its glass wall.
// The wall breaks: from then on the fight has both, the balcony in the sun and
// the hall under its chandeliers. Balloons and floats stand still in the files.

#include "gpu/stage_scene.h"

#include <initializer_list>
#include <utility>

namespace cafe::gpu::stage {
namespace {

// Before the wall breaks.
Hand whole() {
    enum : uint32_t { kChandelier, kWallLamp, kTableLamp, kSideLamp, kBowl, kPillar, kCandle };
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x8677887E;
    h.entries = 34;
    // (4/48, the hall's ceilings and chandeliers, is drawn after the break alone; it hangs there all the same.)
    h.models = {{0, 0, 0}, {1, 0, 10}, {2, 0, 1}, {3, 0, 13}, {4, 0, 2}, {4, 4, 5}, {4, 9, 23}, {4, 27, 27}, {4, 29, 29}, {4, 35, 45}, {4, 48, 48}, {4, 55, 55}};
    h.left_out = {{1, 10, 0, 0},   // (what the title draws its shadow picture from)
                  {4, 48, 3, 8}};  // (the hall's floor: before the break a flat picture of it lies there, 4/55)
    h.unseen = {{4, 48, 0, 99}};
    h.shades = {{4, 3, 0, 0}, {4, 6, 0, 3}, {4, 7, 0, 1}, {4, 8, 0, 3}, {4, 53, 0, 0}, {4, 54, 0, 0}}; // the dark at the walls' feet
    h.sky = {{0, 0, 0, 0}};
    h.lamp_parts = {{4, 41, 6, 6}, {4, 42, 7, 7}, {4, 43, 3, 3}, {4, 43, 18, 18}, {4, 44, 2, 2}, {4, 48, 9, 11}};
    h.thin_one_sided = h.lamp_parts; // crystal, glass and shades: the light in them comes out
    h.cloth = {{4, 2, 11, 11}, {4, 49, 1, 1}, {4, 50, 2, 2}, {4, 51, 1, 1}, {4, 52, 4, 4}}; // the glass wall's canopy
    h.movers = {{4, 24, 24}, {4, 56, 57}}; // a chair and two wagons that slide when they are hit
    h.loose = {{5, 0, 63}, {5, 66, 81}, {5, 83, 96}, {5, 99, 105}};
    h.marks = {{4, 0, 2}, {4, 55, 55}};
    h.settings = 16.3f;
    h.stands = {{4, 9, 20}, {4, 23, 23}, {4, 35, 35}, {4, 37, 40}, {4, 44, 45}};
    // (Colours: of an incandescent lamp, and so are the hall's floor and walls in the title.)
    h.kinds = {
        {900, false, {{180, {6.8f, 5.5f, 4.1f}}}},
        {200, false, {{180, {2.2f, 1.75f, 1.3f}}}},
        {300, false, {{180, {2.0f, 1.6f, 1.2f}}}},
        {180, false, {{180, {1.2f, 0.95f, 0.7f}}}},
        {350, false, {{180, {5.0f, 4.0f, 3.0f}}}},
        {250, false, {{180, {3.0f, 2.5f, 1.9f}}}},
        {20, false, {{180, {0.12f, 0.08f, 0.045f}}}},
    };
    for (const auto& [x, z] : std::initializer_list<std::pair<float, float>>{{0, -18780}, {-5430, -16450}, {5430, -16450}, {-3450, -21220}, {3470, -21240}}) {
        h.lamps.push_back({kChandelier, {x, 6300, z}, {0, -1, 0}});
    }
    for (const auto& [x, z] : std::initializer_list<std::pair<float, float>>{{-9970, -20950}, {-9970, -20470}, {-9970, -17080}, {-9970, -16610}, {9970, -20950}, {9970, -20480},
                                                                             {9970, -17080}, {9970, -16610}, {-4280, -25430}, {-3810, -25430}, {3810, -25430}, {4280, -25430}}) {
        h.lamps.push_back({kWallLamp, {x, 2810, z}, {0, -1, 0}});
    }
    h.lamps.push_back({kTableLamp, {-10070, 1710, -15810}, {0, -1, 0}});
    h.lamps.push_back({kTableLamp, {-10190, 1710, -21810}, {0, -1, 0}});
    h.lamps.push_back({kTableLamp, {9440, 1710, -24710}, {0, -1, 0}});
    for (const auto& [x, z] : std::initializer_list<std::pair<float, float>>{{-12090, -24210}, {-12090, -21580}, {-12090, -16120}, {-12090, -13370}, {12030, -24240}, {12030, -21400}, {12030, -16010}}) {
        h.lamps.push_back({kSideLamp, {x, 1400, z}, {0, -1, 0}});
    }
    for (const float x : {-7265.0f, 0.0f, 7250.0f}) h.lamps.push_back({kBowl, {x, 3960, -28290}, {0, -1, 0}}); // in the hall behind the hall
    for (const float x : {-6890.0f, -2310.0f, 2310.0f, 6910.0f}) h.lamps.push_back({kPillar, {x, 4410, -29560}, {0, 0, 1}});
    h.lamps.push_back({kCandle, {10430, 950, -14150}, {0, 1, 0}});
    h.lamps.push_back({kCandle, {-10190, 940, -23390}, {0, 1, 0}});
    h.sun = Hand::Sun{331.5f, 26.1f, {1.25f, 1.2f, 1.1f}};
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    h.night[0] = 1.9f, h.night[1] = 1.6f, h.night[2] = 1.35f;
    h.air = {{35, 11, 58}, {-11900, 100, -26400}, {700, 750, 510}};
    h.fight = {0, 1300, -3200};
    h.points = {{0, 500, -6000}, 13000, {-24000, -1e9f, -31000}, {24000, 24000, 18000}, 2000, 100, 300000};
    h.sight = 5e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.strongest_leads = true;
    h.fireworks = false;
    h.triangles = 155871;
    return h;
}

// The glass wall is gone but for its frame; the hall is drawn as it is.
Hand opened() {
    Hand h = whole();
    std::erase_if(h.models, [](const Hand::Models& m) { return m.pack == 4 && (m.first == 0 || m.first == 55 || m.first == 48); });
    h.models.push_back({4, 31, 31});
    h.models.push_back({4, 46, 54});
    h.left_out = {{1, 10, 0, 0}};
    h.unseen.clear();
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 46, 4, 5}, {4, 47, 1, 1}}) h.lamp_parts.push_back(p), h.thin_one_sided.push_back(p);
    h.movers.push_back({4, 25, 26}); // the doors swing open
    h.marks = {{4, 31, 31}, {4, 46, 54}};
    h.settings = 16;
    h.lamps.push_back({6, {10390, 80, -21680}, {0, 1, 0}});
    h.lamps.push_back({6, {-10200, 80, -13350}, {0, 1, 0}});
    h.fight = {0, 1300, -12000};
    h.points.middle = {0, 500, -12000};
    h.points.near = 17000;
    h.triangles = 154470;
    return h;
}

} // namespace

const Hand& parade() {
    static const Hand broken = opened();
    static const Hand hand = [] {
        Hand h = whole();
        h.broken = &broken;
        return h;
    }();
    return hand;
}

} // namespace cafe::gpu::stage
