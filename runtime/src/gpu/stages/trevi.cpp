// Fontana di Trevi (gpu/stage_scene.h), on a clear night. The fight stands knee
// deep in the fountain's basin, between its marble rim and the rocks before the
// palace. Nineteen lamps lie in the water, three more under the falls: they
// light rim, rocks, statues and fighters from below. Two street lamps with four
// heads each stand on the steps behind the rim; round the square lanterns, the
// windows of the shops and of the houses. No moon; the sky gives next to nothing.
//
// One place, nothing in it breaks. Places are those of the meshes; strengths
// those of the title's own light map of the rim and of what it stores round
// each kind.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

enum : uint32_t { kBasin, kRocks, kFall, kSideFall, kStreet, kLantern, kShop, kSmallShop, kInside, kHouse };

// A window: light through so many panes, on one side (about the cosine).
Hand::Kind window(float radius, float r, float g, float b) {
    const auto part = [&](float angle, float k) { return Hand::Ring{angle, {r * k, g * k, b * k}}; };
    return {radius, false, {part(30, 0.2f), part(52, 0.3f), part(70, 0.3f), part(87, 0.2f)}, true}; // (the water mirrors the window itself, no ball of light before it)
}

void hang(Hand& h, uint32_t kind, const Vec3& way, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) h.lamps.push_back({kind, p, way});
}

} // namespace

const Hand& trevi() {
    static const Hand basin = [] {
        constexpr Vec3 kUp{0, 1, 0}, kDown{0, -1, 0};
        Hand h{};
        h.archive = "content/hdd/data001";
        h.first_entry = 0x91E4C207;
        h.entries = 34;
        // Not in it: the falls (0/0-27, added to the picture), light the waves throw on the bottom (4/0-7), splashes, and the title's coarse
        // second set of everything for its own small mirror picture (1/11-15, 2/3-4, 3/0-14, 4/23-24).
        h.models = {{0, 28, 28}, {1, 0, 10}, {2, 0, 2}, {3, 15, 21}, {4, 8, 22}};
        h.sky = {{1, 2, 0, 0}, {1, 3, 0, 1}};
        // Shop windows with what lies in them, neon and lit signs: they shine, their light is that of the lamps before them.
        h.far = {{1, 7, 0, 0}, {1, 5, 5, 5}, {1, 7, 9, 9}, {1, 9, 7, 7}};
        h.lamp_parts = {{4, 16, 5, 5}, {1, 5, 2, 2}, {1, 7, 5, 5}, {1, 9, 5, 5}};
        h.thin_one_sided = h.lamp_parts; // their glass
        for (uint32_t m = 0; m <= 7; ++m) h.under_water.push_back({4, m, 0, 0});
        h.under_water.push_back({4, 22, 0, 1}); // (the bottom, the coins on it)
        h.lamps_in_water = true;
        h.sheets = {{{1, 0, 0, 0}, 2, 32}, {{1, 1, 0, 0}, 2, 32}}; // people round the square
        h.water = {{0, 28, 0, 0}};
        h.clear = h.water;
        h.painted = h.water; // (dark green)
        // What the title hides when it stands before its camera.
        for (uint32_t m = 9; m <= 18; ++m) h.lids.push_back({4, m, 0, 99});
        for (uint32_t m = 0; m <= 2; ++m) h.lids.push_back({2, m, 0, 99});
        for (uint32_t m = 16; m <= 21; ++m) h.lids.push_back({3, m, 0, 99});
        for (uint32_t m = 20; m <= 21; ++m) h.lids.push_back({4, m, 0, 99});
        h.under_lids = {{4, 8, 0, 0}};
        h.marks = {{2, 1, 2}, {3, 15, 17}, {4, 8, 13}, {4, 16, 19}};
        h.overcast = true; // (no sun, no moon)
        // Lamps by night, each lighting what is close: worked out as it is, shown as an eye sees it.
        // kOpen: how far that eye is open.
        constexpr float kOpen = 4;
        h.throws = 2.2f;
        h.shown = 1 / 2.2f;
        h.plain_mirrors = true;
        h.curtains = false;
        h.look = {0.25f, 0.02f};
        h.night[0] = 0.01f * kOpen, h.night[1] = 0.016f * kOpen, h.night[2] = 0.03f * kOpen; // (dark blue)
        // (Colours are pi times the light on a surface a metre off; a window's, what a square metre of it gives times the metres.)
        h.kinds = {
            {120, false, {{85, {3.5f, 2.3f, 0.75f}}}},
            {120, false, {{85, {3.1f, 2.8f, 1.4f}}}}, // (the title's stored light on the rocks asks for 1 to 3 times that; with more the fighters stand before a white wall)
            {150, false, {{180, {4.7f, 3.7f, 1.9f}}}},
            {150, false, {{180, {1.3f, 0.9f, 0.4f}}}},
            {170, false, {{180, {5.0f, 2.7f, 1.05f}}}},
            {110, false, {{180, {1.2f, 1.07f, 0.41f}}}},
            window(1200, 4.6f, 3.6f, 2.3f),
            window(900, 2.2f, 1.7f, 1.1f),
            {200, false, {{87, {4.7f, 4.9f, 4.2f}}}},
            window(1500, 9.0f, 8.8f, 6.6f),
        };
        for (Hand::Kind& k : h.kinds) {
            for (Hand::Ring& r : k.rings) {
                for (float& c : r.colour) c *= kOpen;
            }
        }
        hang(h, kBasin, kUp, {{0, 150, 9580}, {-3000, 150, 9580}, {3000, 150, 9580}, {-6000, 150, 9580}, {6000, 150, 9580}, {-9000, 150, 9580}, {9000, 150, 9580}, {-12020, 150, 9580}, {12020, 150, 9580}});
        hang(h, kRocks, kUp, {{-13000, 150, -11000}, {-11000, 150, -10200}, {-7000, 150, -10200}, {-4900, 150, -12600}, {-2000, 150, -11000}, {2000, 150, -11000}, {4000, 150, -12600}, {8000, 150, -11200},
                              {14000, 150, -12600}, {16900, 150, -15600}});
        hang(h, kFall, kUp, {{0, 3300, -14300}});
        hang(h, kSideFall, kUp, {{-5000, 2600, -13300}, {6000, 2600, -12800}});
        hang(h, kStreet, kDown, {{-21630, 6420, 12920}, {-20950, 6420, 14470}, {-20840, 7130, 13500}, {-19950, 6420, 13110}, {21540, 6490, 11300}, {22210, 6490, 12850}, {22330, 7210, 11880}, {23220, 6490, 11490}});
        hang(h, kLantern, kDown, {{-28390, 6440, -3560}, {-28390, 6430, 2360}, {-28390, 6430, 8150}, {-19850, 5000, 21550}, {-8070, 5120, 23520}, {-180, 5190, 24900}, {11320, 5130, 26810}, {31940, 6750, -5800}});
        const Vec3 square{0.165f, 0, -0.986f}; // the shops look on it
        hang(h, kShop, square, {{-16050, 3700, 23200}, {14570, 4050, 28280}});
        hang(h, kSmallShop, square, {{-10540, 3770, 24130}, {5170, 3940, 26780}});
        hang(h, kInside, kDown, {{-2900, 6300, 28300}, {900, 6300, 28900}});
        hang(h, kHouse, square, {{-1000, 11500, 23200}});
        hang(h, kHouse, {1, 0, 0}, {{-27300, 10000, 0}});
        hang(h, kHouse, {-0.98f, 0, -0.17f}, {{28500, 11500, 6000}});
        h.strongest_leads = true;
        h.air = {{39, 10, 31}, {-14250, 100, -11250}, {750, 750, 750}};
        h.fight = {0, 1300, 0};
        h.points = {{0, 500, 0}, 15000, {-26000, -1e9f, -21500}, {26000, 1e9f, 21000}, 1500, 75, 120000};
        h.sight = 4e6f;
        h.hair = 0.4f;
        h.backs = true;
        h.fireworks = false;
        h.triangles = 68498;
        return h;
    }();
    return basin;
}

} // namespace cafe::gpu::stage
