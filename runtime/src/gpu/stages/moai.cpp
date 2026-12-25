// Moai Excavation (gpu/stage_scene.h): a scaffold's deck over a dig on Easter
// Island on a bright day, and the dig 7 m below it once the deck's planks gave
// way. The same sun stands over both: it falls through the hole on the dig's
// floor. The floodlights on the scaffolds above are off by day. Below, lamps
// burn: four under the deck's edge on the painted wall, an oil lantern on the
// rail, and more in a cave with a stream beside the dig.
//
// What each state shows stands in the stage's own table of what its breaks
// hide and show (its 24th file).

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

// What both have: the sun, the sky, the hills, the big moai and the scaffold round it.
Hand moai_both() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x61C17A72;
    h.entries = 33;
    h.sky = {{0, 2, 0, 1}};
    h.left_out = {{1, 9, 0, 0}}; // (haze over the hills: air)
    // Grass and leaves on flat pictures.
    h.thin_one_sided = {{1, 3, 0, 9}, {1, 4, 0, 9}, {1, 5, 0, 9}, {1, 6, 0, 9}, {1, 7, 0, 9}, {1, 8, 0, 9}};
    h.bodies = h.thin_one_sided;
    h.cloth = {{2, 13, 25, 26}, {2, 13, 30, 30}};
    h.shades = {{2, 12, 14, 14}}; // shade painted on a sheet of its own (and so below)
    h.loose = {{4, 1, 13}, {4, 15, 65}};
    h.sun = Hand::Sun{70, 47, {1.15f, 1.07f, 0.92f}}; // the title's own key light x 0.72
    h.sky_picture = true;
    h.throws = 1;
    h.plain_mirrors = true;
    h.curtains = false; // (rock, and plates, of one sheet)
    h.night[0] = 1.1f, h.night[1] = 0.9f, h.night[2] = 0.7f;
    h.sight = 5e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    return h;
}

Hand moai_deck() {
    Hand h = moai_both();
    // (Not in it: the sun's glare 0/3, gulls 0/7-11, the engine's smoke 2/8, the see-through twins of the rails' lower
    // halves 3/26-33 3/45, in the rails' own planes, and what the title draws its shadow picture from.)
    h.models = {{0, 0, 0}, {0, 2, 2}, {0, 4, 6}, {1, 0, 9}, {2, 5, 7}, {2, 9, 10}, {2, 12, 13}, {3, 0, 1}, {3, 24, 25}, {3, 34, 44}, {3, 46, 46}};
    h.left_out.push_back({2, 5, 16, 16});
    h.left_out.push_back({3, 25, 1, 1});
    h.far = {{0, 4, 0, 0}, {0, 5, 0, 3}, {0, 6, 0, 0}}; // painted hills, a town, the sea
    h.thin_one_sided.push_back({1, 0, 0, 2});
    h.bodies.push_back({1, 0, 0, 2});
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{1, 0, 11, 11}, {1, 1, 1, 1}, {3, 34, 15, 15}, {3, 36, 11, 11}, {3, 42, 0, 1}}) h.cloth.push_back(p); // tents, a wind sock, sheets on the rail, flags
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{1, 0, 25, 27}, {2, 7, 2, 2}, {3, 34, 4, 4}, {3, 38, 14, 14}, {3, 40, 14, 14}}) h.shades.push_back(p);
    h.movers = {{1, 1, 1}};
    // (These go at the moment of the break. The rest of the deck stays till the fall is over.)
    h.marks = {{3, 43, 44}, {3, 46, 46}};
    // The rails, which the title hides when they stand before its camera, and the deck under them.
    for (uint32_t m = 34; m <= 41; ++m) h.lids.push_back({3, m, 0, 99});
    h.lids.push_back({3, 46, 0, 99});
    h.under_lids = {{3, 25, 2, 11}, {3, 44, 0, 9}};
    h.air = {{35, 9, 38}, {-12750, 7150, -13875}, {750, 750, 750}};
    h.fight = {0, 8300, 0};
    h.points = {{0, 7500, 0}, 15000, {-32000, -3000, -23000}, {28000, 1e9f, 38000}, 1500, 125, 120000};
    h.triangles = 218503;
    return h;
}

Hand moai_dig() {
    enum : uint32_t { kWork, kWorkNarrow, kLantern, kHead, kHeadBeam, kDeep };
    Hand h = moai_both();
    // (Not in it: the see-through twins of the walls' feet 3/17-23, the dust 2/4, the title's shadow models.)
    h.models = {{0, 2, 2}, {1, 2, 9}, {2, 0, 3}, {2, 12, 13}, {3, 0, 16}, {3, 24, 24}};
    h.left_out.push_back({2, 0, 0, 0});
    h.left_out.push_back({3, 2, 0, 0});
    h.lamp_parts = {{2, 0, 7, 7}, {2, 2, 0, 1}, {3, 3, 8, 8}, {3, 4, 0, 0}}; // the head lamps and lanterns, their glow
    h.dull_lamps = {{2, 0, 7, 7}, {3, 3, 8, 8}};
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{3, 2, 23, 23}, {3, 3, 16, 16}, {3, 8, 4, 5}, {3, 12, 13, 13}, {2, 1, 0, 0}}) h.shades.push_back(p); // (the last: light the stream throws, painted)
    // Ferns and grass.
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{2, 0, 4, 4}, {3, 10, 1, 1}, {3, 11, 0, 0}, {3, 12, 0, 0}, {3, 13, 2, 2}, {3, 14, 7, 7}, {3, 15, 0, 0}}) h.thin_one_sided.push_back(p);
    h.water = {{2, 0, 16, 16}};
    h.painted = {{2, 0, 16, 16}};
    h.movers = {{3, 25, 25}, {3, 34, 41}}; // the deck's rim and its rails: there while they are drawn, till the fall is over
    h.marks = {{2, 0, 0}, {2, 3, 3}, {3, 2, 3}, {3, 5, 16}};
    for (const uint32_t m : {3u, 5u, 6u, 10u, 12u, 13u, 14u, 15u, 16u}) h.lids.push_back({3, m, 0, 99});
    h.under_lids = {{3, 2, 1, 6}};
    // (Half of the dig lies in the sun, the rest under a roof. With the title's way, light times picture as the screen
    // shows them, that half would be black. Here all light is worked out as it is, and shown as an eye sees it. kOpen: how far that eye is open.)
    constexpr float kOpen = 1.3f;
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.sun->light[0] = 1.7f * kOpen, h.sun->light[1] = 1.5f * kOpen, h.sun->light[2] = 1.2f * kOpen;
    h.night[0] = 0.8f * kOpen, h.night[1] = 0.7f * kOpen, h.night[2] = 0.65f * kOpen;
    // (Colours are pi times the light on a surface a metre off.)
    h.kinds = {
        {160, true, {{20, {26, 27.5f, 29}}, {41, {2.5f, 2.7f, 2.9f}}}},
        {160, true, {{24, {19, 20, 22}}}},
        {60, false, {{180, {0.38f, 0.22f, 0.09f}}}},
        {110, false, {{14, {22, 26, 32}}, {30, {8, 9.5f, 12}}}},
        {110, true, {{14, {22, 26, 32}}, {30, {8, 9.5f, 12}}}}, // (one shaft a pair)
        {150, true, {{32, {120, 145, 190}}}},
    };
    for (Hand::Kind& k : h.kinds) {
        for (Hand::Ring& r : k.rings) {
            for (float& c : r.colour) c *= kOpen;
        }
    }
    h.strongest_leads = true;
    // The work lamps: where their shafts begin, and as those go.
    h.lamps = {{kWork, {-4360, 5160, -8360}, {-1970, -1990, -5460}},
               {kWork, {-2750, 5110, -8330}, {2030, -3830, -4340}},
               {kWork, {6160, 5110, -8320}, {-2220, -3490, -4540}},
               {kWorkNarrow, {10330, 4710, -3930}, {-1440, -970, -4790}},
               {kLantern, {6150, 2620, 9470}, {0, -1, 0}},
               // In the cave: a lantern, two machines' head lamps, two lamps at its far ends (their glow and shafts alone are drawn).
               {kLantern, {23890, 2900, -10470}, {0, -1, 0}},
               {kHeadBeam, {30350, 1500, -1390}, {-1, 0.04f, 0}},
               {kHead, {30350, 1510, -1880}, {-1, 0.04f, 0}},
               {kHeadBeam, {30330, 1490, 8830}, {-0.97f, -0.09f, -0.25f}},
               {kHead, {30240, 1510, 9430}, {-0.97f, -0.09f, -0.25f}},
               {kDeep, {35300, 2420, -10510}, {-0.8f, 0, 0.6f}},
               {kDeep, {38560, 2500, 7400}, {-1, 0, 0}}};
    h.air = {{31, 21, 27}, {-13000, 100, -9600}, {750, 450, 725}}; // (up to the deck: the fall)
    h.fight = {-1800, 1300, 0};
    h.points = {{-1800, 500, 0}, 15000, {-36000, -3000, -26000}, {44000, 1e9f, 46000}, 1500, 100, 120000};
    h.triangles = 166591;
    return h;
}

} // namespace

const Hand& moai() {
    static const Hand dig = moai_dig();
    static const Hand deck = [] {
        Hand h = moai_deck();
        h.broken = &dig;
        return h;
    }();
    return deck;
}

} // namespace cafe::gpu::stage
