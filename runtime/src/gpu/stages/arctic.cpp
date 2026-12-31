// Arctic Dream (gpu/stage_scene.h): a Christmas village in the snow of
// Lapland at night. Houses, trees and the snow round the fight are one body
// that goes and turns with it; the ground under it is tiles that stay in the
// world, and the deep snow over them (title/snow_field.cpp), where that is on,
// stays there too. There is no moon: the northern lights stand low in the sky
// and give next to nothing. All light comes from lamps, and from what the snow
// throws on: lanterns on the gates and posts along the way, eight floodlights
// in the snow under two reindeer of ice and eight round two Christmas trees, a
// campfire, penguins of ice with a glowing ball, lit windows, chains and stars
// of small lamps. Their places are those of the meshes.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

// How far the eye is open.
constexpr float kOpen = 5;

enum : uint32_t { kFire, kGate, kPost, kBall, kPenguin, kFlood, kTreeFlood };

constexpr Vec3 kDown{0, -1, 0};

void hang(Hand& h, uint32_t kind, const Vec3& way, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) h.lamps.push_back({kind, p, way});
}

Hand village() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x0C0BED1D;
    h.entries = 35;
    // Not in it: three stars of tin that turn on their threads (3/35-37), Santa's sleigh in the air (0/0-7), the shape for the title's shadow picture (1/0), the flat snow the
    // title makes its deep snow of and never draws (3/18-33), smoke (4/1), what breaks off the ground (5/*).
    h.models = {{0, 8, 8}, {1, 1, 4}, {2, 0, 2}, {3, 0, 17}, {3, 34, 34}, {3, 38, 38}, {4, 2, 2}};
    h.sky = {{0, 8, 0, 0}};
    h.far = {{1, 2, 0, 0}}; // (hills 500 m off, with the northern lights on them)
    // Lamps' glass and glows, lit windows, chains of lamps, lit stars and bells, the
    // pink plates under the ice: what is brighter than white.
    h.lamp_parts = {{2, 0, 3, 3}, {2, 0, 6, 7}, {3, 0, 2, 2}, {3, 0, 5, 6}, {3, 0, 8, 12}, {3, 0, 21, 21}, {3, 34, 0, 1}, {4, 2, 1, 1}};
    for (uint32_t m = 1; m <= 17; ++m) h.lamp_parts.push_back({3, m, 0, 0});
    h.shining = {{3, 0, 0, 0}, {3, 0, 3, 3}, {3, 0, 7, 7}, {3, 0, 20, 20}}; // curtains and arches of lamps that light up in turn
    h.thin = {{2, 2, 0, 0}, {2, 2, 5, 5}};
    h.thin_one_sided = {{2, 2, 2, 4}, {1, 1, 0, 1}};
    h.field = {{4, 3, 18}};
    h.field_period = 18000;
    // The snow round the fight is a sheet 12 cm over the tiles, from 6 m on: from a low camera one sees between the two, onto
    // tiles in its shade and, where they end, the ground below them: a dark line all round.
    h.lids = {{1, 4, 0, 1}}; // (the sheet; the tiles are one of themselves)
    h.under_lids = {{4, 3, 0, 99}, {1, 3, 2, 2}};
    h.field_mirrors = true; // (a sheet of ice under a little snow)
    h.loose = {{5, 0, 16}};
    h.marks = {{1, 1, 4}, {2, 0, 0}, {4, 2, 2}};
    // Light is worked out as it is and shown as an eye sees it, as in the other dark stages.
    h.overcast = true; // (no sun, no moon)
    h.sky_picture = true;
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.8f, 0.03f};
    h.plain_mirrors = true;
    h.night[0] = 0.9f * kOpen, h.night[1] = 1.7f * kOpen, h.night[2] = 2.9f * kOpen; // (the snow under the northern lights: cold)
    // (Colours are pi times the light on a surface a metre off.)
    h.kinds = {
        {350, false, {{180, {9.0f, 3.9f, 0.85f}}}},
        {230, false, {{180, {9.0f, 6.8f, 4.4f}}}},
        {200, false, {{180, {7.0f, 5.3f, 3.4f}}}},
        {110, false, {{180, {2.4f, 1.8f, 1.2f}}}},
        {400, false, {{180, {1.3f, 8.5f, 11.5f}}}},
        {130, true, {{19, {3.8f, 4.8f, 3.9f}}, {60, {0.38f, 0.48f, 0.39f}}}}, // (stronger, the ice right before them has no shape left)
        {120, false, {{19, {15.0f, 12.0f, 2.4f}}, {60, {1.5f, 1.2f, 0.24f}}}},
    };
    for (Hand::Kind& k : h.kinds) {
        for (Hand::Ring& r : k.rings) {
            for (float& c : r.colour) c *= 3.14159f * kOpen;
        }
    }
    // Their beams as long as the title's painted cones; the lamps are two to three times as strong as the bar's.
    h.kinds[kFlood].reaches = 4000, h.kinds[kFlood].haze = 0.2f;
    hang(h, kFire, {0, 1, 0}, {{-2750, 850, 15650}});
    hang(h, kGate, kDown, {{5710, 10110, -16280}, {-6180, 10110, -16280}, {1400, 11040, -35950}, {-10500, 11170, -35940}, {-880, 11170, -63770}, {-12780, 11170, -63760}, {-8170, 11170, -84290}, {-19050, 11170, -81280}});
    hang(h, kPost, kDown, {{-4360, 6540, 17130}, {8660, 6540, 16970}, {1590, 6460, 30330}, {10390, 6560, 30350}, {3350, 6540, 43130}, {18030, 6460, 43150}, {17580, 6500, 59760}, {28640, 6530, 55560}});
    hang(h, kBall, kDown, {{4790, 5840, -16280}, {-5200, 5370, -16270}, {5540, 4700, -16280}, {-6420, 5430, -16270}, {6330, 5290, -16320}, {-6560, 4410, -16270}, {-14000, 6300, -63500}});
    hang(h, kPenguin, kDown, {{1960, 4130, -26070}, {-11340, 4440, -26130}, {-550, 4070, -38350}, {-12550, 4090, -38390}, {-12660, 4090, -49730}, {-13550, 4090, -61120}, {-5530, 5190, -77020}, {-10000, 5600, -88100}});
    // (Each looks up the way of the cone that the title paints over it.)
    const struct { Vec3 at, way; } reindeer[] = {
        {{-11660, 600, -14700}, {0.58f, 0.79f, 0.21f}}, {{-10590, 590, -16990}, {0.30f, 0.90f, 0.31f}}, {{-6850, 600, -12610}, {-0.10f, 0.99f, -0.09f}}, {{-5750, 610, -14800}, {-0.47f, 0.88f, -0.08f}},
        {{4310, 640, -13680}, {0.32f, 0.83f, 0.45f}}, {{5930, 630, -11620}, {0.12f, 0.96f, -0.25f}}, {{8930, 640, -16830}, {-0.22f, 0.89f, 0.41f}}, {{10280, 620, -14490}, {-0.53f, 0.76f, 0.37f}},
    };
    for (const auto& l : reindeer) h.lamps.push_back({kFlood, l.at, l.way});
    const struct { Vec3 at, way; } trees[] = {
        {{-18160, 450, 18010}, {0.43f, 0.90f, -0.09f}}, {{-11180, 560, 18000}, {-0.20f, 0.95f, -0.23f}}, {{-11160, 1740, 24870}, {-0.33f, 0.91f, -0.27f}}, {{-18580, 1200, 24960}, {0.30f, 0.90f, -0.30f}},
        {{15010, 600, 7780}, {0.11f, 0.99f, -0.08f}}, {{15010, 720, 13930}, {0.15f, 0.87f, -0.47f}}, {{20770, 420, 7760}, {-0.46f, 0.89f, -0.05f}}, {{20770, 460, 13900}, {-0.33f, 0.94f, -0.07f}},
    };
    for (const auto& l : trees) h.lamps.push_back({kTreeFlood, l.at, l.way});
    h.strongest_leads = true;
    h.air = {{29, 7, 29}, {-10500, 150, -10500}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 16000, {-24000, -1e9f, -26000}, {24000, 14000, 26000}, 2500, 125, 40000};
    h.sight = 5e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.deep_snow = true;
    h.plain_maps = true; // (the village's ground, up the hill behind it: with the title's light it lay in bright pieces between the lit snow)
    h.triangles = 201640;
    return h;
}

} // namespace

const Hand& arctic() {
    static const Hand hand = village();
    return hand;
}

} // namespace cafe::gpu::stage
