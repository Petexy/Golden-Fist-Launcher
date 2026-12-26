// Dusk after the Rain (gpu/stage_scene.h). A tea house in an old Chinese town
// at the end of a wet day. The fight stands on its terrace, on the upper floor;
// once the rail there broke it goes on 7 m lower, in the courtyard between the
// shops and a gate. The clouds have opened a little: the last sun comes in from
// over the stairs to the lake. Paper lanterns burn everywhere.
// Lamps: the places are those of their meshes. (Off, by the stage's own light
// round them: the wall lamps of the upper floor, the red lanterns of the house
// opposite, one of the eight yellow signs.)

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

constexpr Vec3 kDown{0, -1, 0};
constexpr float kPi = 3.14159f;
enum : uint32_t { kPaper, kPaperPair, kPaperStack, kSilk, kSign, kPost, kShop };

void hang(Hand& h, uint32_t kind, std::initializer_list<Vec3> places) {
    for (const Vec3& p : places) h.lamps.push_back({kind, p, kDown});
}

// Those farther off, last in each list: a mirror shows the spots of the first 64 lamps.
void far_lanterns(Hand& h) {
    // Over the stairs to the lake.
    hang(h, kPaper, {{-11100, 4690, 31280}, {-7940, 3630, 27960}, {-5850, 3410, 25870}, {-2280, 3720, 22380}, {-9480, 4060, 29570}, {-4090, 3430, 24140}, {-9910, 2220, 20660}, {-7470, 1510, 24980}, {-4870, 1700, 29410}, {-2430, 2570, 33460},
                     {-6160, 1470, 27230}, {-3600, 2070, 31470}, {-11100, 2800, 18530}, {-8730, 1740, 22780}});
    // On the house behind the gate, three rows (each lamp of the list: two neighbours).
    for (const float y : {3980.0f, 8240.0f, 12110.0f}) {
        const float out = y < 5000 ? 0 : y < 10000 ? 60 : 310;
        for (const Vec3& p : std::initializer_list<Vec3>{{12250, 0, -16280}, {14200, 0, -18240}, {16870, 0, -20910}, {20830, 0, -24850}}) h.lamps.push_back({kPaperPair, {p[0] + out, y, p[2] - out}, kDown});
    }
}

// What both places have: the sky, the houses round the court, the gate, the
// stairs, and the terrace. (After the break the title goes on drawing it for a
// second, then no more: from below nobody sees onto it. It stays, for it keeps
// the sun off the shops, and its lamps still burn.)
Hand both() {
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x1D768764;
    h.entries = 34;
    // Not in it: the model for the title's shadow picture (1/1), the see-through twins it shows in place of what stands
    // before its camera (3/18, 3/25, 4/8-10, 4/27-29, 4/62), the terrace's swinging lanterns (4/40-53), people (9/*).
    h.models = {{0, 0, 1}, {1, 0, 0}, {2, 2, 5}, {3, 0, 17}, {3, 19, 24}, {3, 26, 28}, {4, 13, 26}, {4, 57, 59}, {4, 61, 61}};
    h.left_out = {{4, 59, 0, 0}};
    h.sky = {{0, 0, 0, 1}, {1, 0, 0, 0}}; // (the last: a band of clouds with the sun on it)
    h.far = {{3, 21, 0, 0}, {3, 22, 2, 2}}; // flat pictures of lanterns at the far end of the lane
    h.water = h.clear = {{0, 1, 0, 0}}; // the wet film on the court's paving
    // Lanterns, the lit signs, the red ones.
    h.lamp_parts = {{3, 0, 0, 0}, {3, 1, 0, 0}, {3, 2, 0, 0}, {3, 3, 0, 0}, {3, 4, 0, 0}, {3, 5, 0, 0}, {3, 6, 0, 0}, {3, 7, 0, 0}, {3, 8, 1, 1}, {3, 9, 0, 0}, {3, 10, 1, 1}, {3, 11, 0, 0}, {3, 12, 0, 0},
                    {3, 15, 11, 11}, {3, 15, 15, 15}, {3, 16, 0, 0}, {3, 17, 0, 0}, {3, 20, 9, 9}, {3, 21, 1, 1}, {3, 22, 0, 0}, {3, 24, 5, 5}};
    h.cards = {{3, 23, 0, 0}, {3, 26, 0, 0}, {3, 27, 0, 0}}; // people at the windows
    h.sheets = {{{3, 23, 0, 0}, 4, 4}, {{3, 26, 0, 0}, 16, 4}, {{3, 27, 0, 0}, 16, 4}};
    h.thin = {{3, 24, 14, 14}, {4, 17, 3, 3}, {4, 18, 5, 5}};
    h.thin_one_sided = {{2, 5, 2, 2}, {3, 20, 11, 11}, {3, 24, 3, 4}, {3, 24, 12, 13}, {3, 28, 1, 2}, {4, 13, 0, 0}, {4, 15, 0, 0}, {4, 18, 3, 4}, {4, 18, 8, 8}};
    // The swinging lanterns: their silk with the light in it and the glow round them stay as the title draws them.
    for (uint32_t m = 40; m <= 53; ++m) h.as_is.push_back({4, m, 0, 0});
    h.loose = {{5, 3, 16}, {5, 18, 31}, {5, 35, 46}, {5, 48, 69}}; // the floor, the paving, the rail
    h.stands = {{3, 0, 2}, {3, 15, 17}, {3, 19, 19}, {4, 58, 58}};
    // Light is worked out as it is and shown as an eye sees it, as in the other dark stages.
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {0.8f, 0.07f};
    h.curtains = false; // (walls of one sheet)
    h.plain_mirrors = true;
    h.sun = Hand::Sun{340, 35, {1.15f, 0.62f, 0.25f}};
    h.sky_picture = true;
    // The sun is as good as gone: opposite it the sky is a blue evening already, and that is the light of all it does not reach.
    h.sky_colour = 0.2f;
    h.night[0] = 1.3f, h.night[1] = 2.0f, h.night[2] = 3.9f;
    const auto lamp = [](float radius, float r, float g, float b) { return Hand::Kind{radius, false, {{180, {r * kPi, g * kPi, b * kPi}}}}; }; // (the light at a metre)
    h.kinds = {lamp(270, 0.95f, 0.43f, 0.16f), lamp(800, 1.9f, 0.86f, 0.32f), lamp(900, 2.85f, 1.29f, 0.48f), lamp(260, 2.2f, 1.05f, 0.5f), lamp(600, 1.4f, 0.95f, 0.12f), lamp(180, 1.5f, 1.0f, 0.5f), lamp(140, 1.1f, 0.85f, 0.5f)};
    for (Hand::Kind& k : h.kinds) k.flush = true; // (their paper, silk and glass stand in the mirrors themselves: beside them a spot as strong as the light they give would be a burning ball in the puddles)
    // On the gate.
    hang(h, kPaper, {{-9920, 12220, -13460}, {-9920, 4010, -13410}, {-9740, 8410, -13590}, {-8120, 4060, -13470}, {-8120, 12250, -13470}, {-8010, 8170, -13470}, {-6290, 3950, -13470}, {-6290, 12060, -13470}, {-6160, 8350, -13520}, {-4520, 12200, -13470},
                     {1070, 12060, -13470}, {2120, 8170, -13470}, {2610, 4060, -13470}, {2610, 12250, -13470}, {4040, 8170, -13340}, {4340, 3950, -13470}, {4340, 12060, -13470}, {5760, 8170, -13470}, {6190, 12200, -13470}, {6190, 4080, -13470}});
    // Three in a row, one under the other, at the corners.
    hang(h, kPaperStack, {{10640, 12080, -12250}, {10640, 8240, -12250}, {-14520, 12080, -12500}, {-14520, 3880, -12500}, {-14520, 8240, -12500}});
    hang(h, kSilk, {{16400, 13450, -11510}, {18960, 13450, -8960}, {21520, 13450, -6390}, {24090, 13450, -3830}, {26640, 13450, -1270}});
    // Under the eaves round the terrace.
    hang(h, kSilk, {{17020, 8970, 10890}, {24180, 8970, 3720}, {26650, 8970, 1250}, {16410, 8970, -11510}, {21530, 8970, -6390}, {26650, 8970, -1280}, {18980, 8980, -8980}, {24110, 8980, -3840}});
    hang(h, kSign, {{7700, 150, 18840}, {7700, 1650, 18840}, {7700, 3150, 18840}, {7700, 4650, 18840}, {13370, 5900, -15040}, {13370, 8900, -15040}, {13370, 10400, -15040}});
    h.strongest_leads = true;
    h.sight = 3e6f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    return h;
}

Hand terrace() {
    Hand h = both();
    for (const Hand::Models& m : std::initializer_list<Hand::Models>{{4, 30, 39}}) h.models.push_back(m); // lanterns on strings over the court, the rail
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 30, 1, 1}, {4, 31, 0, 0}, {4, 32, 0, 0}, {4, 33, 0, 0}, {4, 34, 1, 1}, {4, 35, 0, 0}, {4, 36, 0, 0}, {4, 37, 0, 0}, {4, 38, 0, 0}}) h.lamp_parts.push_back(p);
    h.dull_lamps = h.lamp_parts;
    hang(h, kPaper, {{-8690, 6130, 6680}, {-3690, 6160, 6850}, {1620, 7100, 7030}, {3800, 7830, 7110}, {-6190, 6100, 6760}, {-1190, 6480, 6940}, {5990, 8800, 7190}, {-5760, 6270, -760}, {-1190, 6690, -2770}, {3380, 7930, -4940},
                     {5370, 8760, -5850}, {1380, 7250, -3970}, {7300, 9710, -6750}, {-8040, 6240, 220}, {-3450, 6400, -1780}});
    far_lanterns(h);
    h.marks = {{4, 39, 39}}; // (the one thing that is gone at once; it is in the title's shadow picture)
    // What the title hides when it stands before its camera, and the floor under it.
    h.lids = {{3, 13, 0, 99}, {3, 15, 0, 99}, {4, 17, 0, 99}, {4, 18, 0, 99}, {4, 20, 0, 0}, {4, 21, 0, 1}, {4, 22, 0, 1}};
    h.under_lids = {{4, 19, 0, 3}};
    h.air = {{31, 9, 41}, {5250, 7150, -15000}, {750, 750, 750}};
    h.fight = {14000, 8300, 0};
    h.points = {{15000, 7500, 0}, 14000, {-20000, -7000, -30000}, {36000, 20000, 32000}, 1500, 100, 120000};
    h.triangles = 101848;
    return h;
}

Hand court() {
    Hand h = both();
    for (const Hand::Models& m : std::initializer_list<Hand::Models>{{4, 0, 7}, {4, 11, 12}}) h.models.push_back(m);
    for (const Hand::Parts& p : std::initializer_list<Hand::Parts>{{4, 0, 7, 7}, {4, 1, 1, 1}, {4, 1, 5, 5}, {4, 2, 0, 0}, {4, 12, 0, 0}}) h.lamp_parts.push_back(p);
    h.dull_lamps = h.lamp_parts;
    // (The strings of lanterns over the court hang there for a second more, then the title takes them away: no light of theirs here.)
    for (uint32_t m = 30; m <= 38; ++m) h.as_is.push_back({4, m, 0, m == 30 || m == 34 ? 1u : 0u});
    // The shops are painted as rooms with their lights on: what comes out of them.
    h.glows = {{{4, 1, 5, 5}, {0.9f, 0.7f, 0.5f}}};
    h.cloth = {{4, 6, 1, 1}, {4, 7, 0, 0}}; // parasols
    h.thin.push_back({4, 7, 2, 2});
    h.thin_one_sided.push_back({4, 1, 0, 0});
    h.thin_one_sided.push_back({4, 6, 3, 3});
    h.movers = {{2, 0, 1}, {4, 54, 56}, {4, 60, 60}}; // two small figures, cords between posts, a jar
    hang(h, kPaperStack, {{10620, 4070, -12200}});
    hang(h, kPost, {{10790, 3070, 10710}, {10790, 3920, 10710}, {10790, 4790, 10710}, {10790, 3070, -10770}, {10790, 3920, -10770}, {10790, 4790, -10770}});
    hang(h, kShop, {{15550, 2240, -9990}, {15550, 2240, -5990}, {15550, 2240, -2000}, {15550, 2240, 2000}, {15550, 2240, 6000}, {15550, 2240, 10000}});
    far_lanterns(h);
    h.marks = {{4, 0, 0}, {4, 5, 7}, {4, 11, 11}}; // (all in the title's shadow picture)
    h.lids = {{3, 19, 0, 99}, {3, 24, 0, 99}, {4, 0, 0, 99}, {4, 1, 0, 6}, {4, 2, 0, 99}, {4, 3, 0, 0}, {4, 4, 0, 1}, {4, 5, 0, 1}, {4, 6, 0, 7}, {4, 7, 0, 3}, {4, 11, 0, 1}, {4, 58, 0, 0}, {4, 61, 0, 4}};
    h.under_lids = {{4, 57, 0, 5}};
    h.air = {{33, 14, 33}, {-12000, 150, -12000}, {750, 800, 750}}; // (up to the terrace: the fall)
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, 0}, 15000, {-28000, -7000, -30000}, {28000, 17000, 34000}, 1500, 100, 120000};
    h.triangles = 124306;
    return h;
}

} // namespace

const Hand& dusk() {
    static const Hand broken = court();
    static const Hand whole = [] {
        Hand h = terrace();
        h.broken = &broken;
        return h;
    }();
    return whole;
}

} // namespace cafe::gpu::stage
