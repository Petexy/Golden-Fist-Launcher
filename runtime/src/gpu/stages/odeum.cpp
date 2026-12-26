// Odeum of Illusions (gpu/stage_scene.h): the stage of a theatre made up for a
// magic show, seen from on it: its walls and curtains behind, the dark hall
// with its balconies in front. Seven spotlights hang over it, five more behind
// the arch; small lamps on the floor shine up the walls, floods in the pit and
// spots on the balcony at the front; seven hundred small bulbs run along
// everything. No break, no other place.
//
// Places, ways and widths are those of the title's own beams and lenses; the
// colours of the pools those of its picture of them (the one it throws over
// the stage from above, which goes out).

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

enum : uint32_t { kMiddle, kRedFront, kRedBack, kBlue, kArchBlue, kArchOrange, kArchPool, kRow, kFloorLamp, kFlood, kBalcony, kBulbs, kSign, kBoxSpot, kStalls, kDownlight, kDownlights, kExit };

constexpr Vec3 kDown{0, -1, 0};
constexpr float kPi = 3.14159f;

// Light on what faces it, `far` metres off.
Hand::Ring at(float far, float angle, float r, float g, float b) {
    const float k = kPi * far * far;
    return {angle, {k * r, k * g, k * b}};
}

// The left half of the house is its right half in a mirror.
void both(Hand& h, uint32_t kind, const Vec3& place, const Vec3& way) {
    h.lamps.push_back({kind, place, way});
    h.lamps.push_back({kind, {-place[0], place[1], place[2]}, {-way[0], way[1], way[2]}});
}

Hand theatre() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x45D58E80;
    h.entries = 34;
    // Not in it: beams (1/*, 3/1-18), the place the light picture is thrown from (3/0), what lies over the feet of walls,
    // rails and ornaments (below), confetti and people.
    h.models = {{0, 0, 0}, {2, 0, 1}, {2, 3, 3}, {2, 5, 5}, {2, 7, 7}, {2, 9, 10}, {2, 13, 13}, {3, 19, 21}, {4, 0, 2}, {4, 4, 4}, {4, 6, 10}, {4, 12, 12}};
    h.left_out = {{4, 1, 5, 5}}; // (a sheet the title draws its shadow picture from, in the floor's plane)
    // Light and shadow painted on layers of their own: the feet of walls and rails once more in their old light, growing out
    // of the floor; dark round the stage's edge and in the doors; pools under the hall's lamps; and the beams of the seven.
    h.shades = {{4, 0, 2, 2}, {4, 1, 3, 3}, {4, 6, 13, 13}, {4, 7, 0, 4}, {4, 8, 13, 13}, {4, 9, 0, 4}, {2, 10, 5, 5}, {2, 13, 5, 5}, {0, 0, 19, 19}};
    for (const uint32_t m : {2u, 4u, 6u, 8u, 11u, 12u, 14u, 15u}) h.shades.push_back({2, m, 0, 99});
    for (const uint32_t m : {3u, 5u, 11u, 13u}) h.shades.push_back({4, m, 0, 99});
    for (uint32_t m = 12; m <= 18; ++m) h.shades.push_back({3, m, 0, 0});
    // The title's own beams of the smaller lamps, and the letters of light that run over the sign.
    for (uint32_t m = 0; m <= 14; ++m) h.as_is.push_back({1, m, 0, 0});
    for (uint32_t m = 1; m <= 11; ++m) h.as_is.push_back({3, m, 0, 0});
    h.as_is.push_back({2, 9, 4, 4});
    // Bulbs that run, the hall's lit signs and the glass in its ceilings.
    h.far = {{2, 1, 2, 2}, {2, 3, 4, 4}, {2, 5, 4, 4}, {2, 7, 4, 4}, {2, 9, 0, 0}, {2, 10, 8, 8}, {2, 13, 8, 8}, {4, 1, 0, 0}, {4, 2, 0, 0}, {4, 4, 3, 3}, {4, 6, 0, 0}, {4, 8, 0, 0}, {0, 0, 5, 5}, {0, 0, 12, 12}};
    // Lenses, and the stars and glows round them.
    h.lamp_parts = {{0, 0, 3, 4}, {0, 0, 17, 17}, {2, 9, 6, 6}, {2, 9, 10, 10}, {4, 2, 7, 7}, {4, 4, 7, 7}, {0, 0, 20, 20}, {4, 2, 4, 4}, {4, 4, 4, 4}, {4, 6, 1, 1}, {4, 8, 1, 1}};
    h.half_mirrored = true; // (the curtains in the doors)
    h.dull_lamps = {{0, 0, 3, 3}};
    h.cards = {{2, 0, 0, 1}}; // the crowd
    h.sheets = {{{2, 0, 0, 1}, 2, 32}};
    h.marks = {{4, 0, 1}}; // (in the title's shadow picture)
    h.overcast = true;     // (no sun, no sky)
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.7f, 0.03f};
    h.eye = {1.9f, 0, 1.9f};
    h.plain_mirrors = true;
    h.curtains = false;
    h.strongest_leads = true;
    h.kinds = {
        // White in the middle, their filter's colour round it.
        {240, true, {at(8.7f, 11, 0.04f, 0.10f, 0.22f), at(8.7f, 18.4f, 0.70f, 0.61f, 0.45f)}},
        {180, true, {at(9.6f, 6, 0.09f, 0.20f, 0.18f), at(9.6f, 9, 0.05f, 0.18f, 0.18f), at(9.6f, 12.5f, 0.73f, 0.45f, 0.46f)}},
        {180, true, {at(7.9f, 7.5f, 0.09f, 0.20f, 0.18f), at(7.9f, 11, 0.05f, 0.18f, 0.18f), at(7.9f, 15.4f, 0.73f, 0.45f, 0.46f)}},
        {180, true, {at(8.2f, 5, 0.27f, 0.20f, 0), at(8.2f, 8.5f, 0.24f, 0.21f, 0), at(8.2f, 12.7f, 0.19f, 0.42f, 0.96f)}},
        {120, false, {at(4.6f, 11, 0.26f, 0.50f, 0.80f)}},
        {120, false, {at(5.6f, 10, 0.80f, 0.50f, 0.28f)}},
        {120, false, {at(5.7f, 9, 0.40f, 0.35f, 0), at(5.7f, 17.5f, 0.10f, 0.32f, 0.96f)}},
        {600, false, {at(4, 35, 0.12f, 0.10f, 0.10f), at(4, 60, 0.10f, 0.09f, 0.09f)}},
        {90, false, {at(5.6f, 11, 0.40f, 0.31f, 0.14f)}},
        {160, false, {at(10, 7, 0.02f, 0.29f, 0.45f)}},
        {250, false, {at(17.5f, 8, 0.25f, 0.42f, 0.50f)}},
        // For one bulb: so many of them are one lamp.
        {600, false, {at(1, 180, 0.0060f, 0.0045f, 0.0024f)}},
        {500, false, {at(1, 180, 0.20f, 0.10f, 0.03f)}},
        {120, false, {at(4.7f, 8, 0.40f, 0.45f, 0.36f)}},
        {250, false, {at(12, 8, 0.20f, 0.30f, 0.36f)}},
        {170, false, {at(1, 40, 1.8f, 1.9f, 1.9f), at(1, 75, 0.7f, 0.75f, 0.75f)}},
        {900, false, {at(1, 40, 7, 7.5f, 7.5f), at(1, 75, 2.8f, 3, 3)}}, // (four of them)
        {200, false, {at(1, 180, 0.03f, 0.18f, 0.14f)}},
    };
    // How far their beams show, and how strongly: they are far stronger lamps than the bar's.
    for (const uint32_t k : {kMiddle, kRedFront, kRedBack, kBlue}) h.kinds[k].reaches = 9500, h.kinds[k].haze = 0.10f;
    for (const uint32_t k : {kBulbs, kSign, kDownlights}) h.kinds[k].flush = true; // (many small ones each, which stand in the mirrors themselves)

    h.lamps = {{kMiddle, {90, 8350, -1150}, {0, -8.35f, 1.72f}}};
    both(h, kRedFront, {6060, 9200, 5800}, {-2.33f, -9.2f, -0.59f});
    both(h, kRedBack, {6030, 7350, -5000}, {-1.23f, -7.35f, 1.93f});
    both(h, kBlue, {10880, 7650, 1200}, {-2.35f, -7.65f, 0.86f});
    // Behind the arch, and one that shines out through it.
    h.lamps.push_back({kArchBlue, {-40, 5000, -9600}, {0, -4.2f, 0.83f}});
    both(h, kArchBlue, {4080, 4560, -9790}, {-2.1f, -3.8f, 0.69f});
    both(h, kArchOrange, {2400, 5050, -12880}, {-1.55f, -4.3f, 2.34f});
    h.lamps.push_back({kArchPool, {-30, 4350, -9600}, {0, -4.35f, 3.65f}});
    // Two rows of small ones, red, yellow and blue in turn, turned half way down.
    both(h, kRow, {1900, 4000, -11750}, {0, -1, 1});
    both(h, kRow, {1200, 4370, -11050}, {0, -1, 1});
    // On the floor along the walls, turned up.
    both(h, kFloorLamp, {6180, 520, -7290}, {-2.44f, 4.84f, 1.37f});
    both(h, kFloorLamp, {11110, 550, -650}, {-2.2f, 4.6f, 0.99f});
    both(h, kFloorLamp, {8500, 550, -5330}, {-2.2f, 4.6f, 1.08f});
    // In the pit, and on the balcony.
    both(h, kFlood, {3040, -120, 14600}, {-0.14f, 4.24f, -8.84f});
    both(h, kFlood, {11680, -140, 14570}, {-4.74f, 4.04f, -7.57f});
    both(h, kFlood, {17560, -100, 4930}, {-7.8f, 4.39f, -4});
    for (const Hand::Lamp& l : std::initializer_list<Hand::Lamp>{
             {kBalcony, {-18500, 8740, 20500}, {8.86f, -7.44f, -13.54f}}, {kBalcony, {-11860, 8750, 20670}, {8.21f, -7.62f, -12.76f}}, {kBalcony, {-8540, 8550, 20300}, {-0.36f, -7.21f, -13.84f}},
             {kBalcony, {-3390, 8630, 20040}, {-1.94f, -7.37f, -12.31f}}, {kBalcony, {-100, 8420, 19980}, {0.17f, -6.85f, -12.75f}}, {kBalcony, {3410, 8610, 20050}, {2.16f, -7.11f, -12.33f}},
             {kBalcony, {8450, 8500, 20170}, {0.81f, -7.26f, -13.61f}}, {kBalcony, {11690, 8740, 20510}, {-8.17f, -7.67f, -12.55f}}, {kBalcony, {18610, 8780, 20510}, {-8.89f, -7.62f, -13.73f}}}) {
        h.lamps.push_back(l);
    }
    // The bulbs, by groups, a hand's width off what carries them.
    const auto bulbs = [&](float many, const Vec3& place) {
        uint32_t kind = 0;
        for (kind = kExit + 1; kind < h.kinds.size() && h.kinds[kind].rings[0].colour[0] != many * h.kinds[kBulbs].rings[0].colour[0];) ++kind;
        if (kind == h.kinds.size()) {
            Hand::Kind k = h.kinds[kBulbs];
            for (float& c : k.rings[0].colour) c *= many;
            h.kinds.push_back(k);
        }
        both(h, kind, place, kDown);
    };
    bulbs(7, {1890, 400, 7700}); // the stage's edge
    bulbs(7, {5190, 400, 7700});
    bulbs(7, {8000, 400, 7200});
    bulbs(7, {9820, 400, 4980});
    bulbs(7, {11570, 400, 2500});
    bulbs(6, {2730, 1300, 7600}); // the rail in front of it
    bulbs(6, {7750, 1300, 6950});
    bulbs(5, {10800, 1300, 3300});
    bulbs(9, {1140, 4500, -7000}); // the back wall
    bulbs(9, {1930, 700, -7050});
    bulbs(23, {3230, 5600, -6950});
    bulbs(25, {5400, 2900, -6950});
    bulbs(22, {5900, 1000, -6950});
    bulbs(19, {8350, 700, -5150}); // the side walls
    bulbs(31, {8570, 2400, -4770});
    bulbs(34, {9130, 4160, -3620});
    bulbs(16, {9650, 6370, -2890});
    bulbs(33, {10010, 4060, -2070});
    bulbs(31, {10610, 2240, -1110});
    bulbs(18, {11060, 750, -260});
    bulbs(15, {15730, 2800, 1800}); // the boards beside the stage
    bulbs(9, {20050, 3300, 1800});
    bulbs(6, {22440, 2100, 1800});
    both(h, kSign, {1300, 6200, -6900}, {0, 0, 1}); // the letters over the arch
    // The hall: spots at its boxes, others over the stalls, small lamps in the ceilings, signs over the doors.
    for (const Hand::Lamp& l : std::initializer_list<Hand::Lamp>{
             {kBoxSpot, {21020, 5510, 2580}, {-0.67f, -0.74f, -0.02f}}, {kBoxSpot, {21350, 5660, 4390}, {-0.83f, -0.35f, 0.44f}}, {kBoxSpot, {21550, 3050, 4520}, {-0.66f, -0.68f, -0.32f}},
             {kBoxSpot, {22180, 3050, 6930}, {-0.82f, -0.57f, 0.08f}}, {kBoxSpot, {22400, 3160, 8630}, {-0.78f, -0.35f, 0.52f}}, {kBoxSpot, {22620, 7560, 15140}, {-0.30f, -0.65f, -0.70f}},
             {kBoxSpot, {22730, 7810, 17520}, {-0.71f, -0.70f, -0.03f}}, {kBoxSpot, {24880, 4110, 22320}, {-0.86f, -0.46f, 0.24f}}, {kBoxSpot, {24870, 4670, 24420}, {-0.92f, -0.14f, 0.36f}},
             {kBoxSpot, {24690, 9940, 26910}, {-0.30f, -0.65f, -0.70f}}, {kBoxSpot, {25100, 10310, 29390}, {-0.70f, -0.70f, 0.15f}},
             {kStalls, {2180, 10970, 36230}, {0.01f, -0.64f, -0.77f}}, {kStalls, {17000, 11390, 36610}, {0.56f, -0.75f, -0.35f}}, {kStalls, {8800, 11370, 36760}, {-0.16f, -0.58f, -0.80f}},
             {kStalls, {19650, 11330, 37010}, {-0.32f, -0.90f, -0.29f}}, {kStalls, {10360, 11510, 37110}, {0.18f, -0.71f, -0.68f}}}) {
        both(h, l.kind, l.place, l.way);
    }
    for (const Vec3& p : std::initializer_list<Vec3>{{23900, 3560, 3620}, {22140, 3560, 3900}, {23790, 6650, 3950}, {23120, 3560, 6100}, {24150, 7280, 6230}, {24550, 3560, 8050}, {22800, 3560, 8320},
                                                     {24580, 8020, 8910}, {23780, 3560, 10040}, {24830, 8680, 11410}, {25190, 3560, 11960}, {23430, 3560, 12230}, {24440, 3560, 13990}, {25320, 9430, 14070},
                                                     {25690, 3560, 15950}, {23940, 3560, 16220}, {25900, 9770, 17930}, {25100, 3560, 17940}, {27930, 12260, 29750}, {27080, 6010, 29770}}) {
        both(h, kDownlight, p, kDown);
    }
    for (const Vec3& p : std::initializer_list<Vec3>{{29500, 11630, 41600}, {31500, 14110, 53430}, {33500, 16590, 65260}, {3950, 15920, 77190}, {11380, 15920, 77160}, {19990, 15920, 77140}, {30080, 15920, 77180},
                                                     {8050, 24180, 79090}, {20050, 23080, 79090}, {32540, 23080, 79130}}) {
        both(h, kDownlights, p, kDown);
    }
    both(h, kExit, {25300, 3000, 11700}, kDown);
    both(h, kExit, {31400, 9100, 46980}, kDown);
    h.air = {{35, 12, 26}, {-12750, 100, -9000}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 0, 0}, 13000, {-13500, -1500, -9000}, {13500, 9000, 9500}, 1500, 100, 90000};
    h.sight = 3e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 160945;
    return h;
}

} // namespace

const Hand& odeum() {
    static const Hand hand = theatre();
    return hand;
}

} // namespace cafe::gpu::stage
