// Wayang Kulit (gpu/stage_scene.h): a shadow theatre in the open at night, on
// a paved square between ruins in the jungle. Its light is what one sees burn:
// the lit screen the puppets play on, two dimmer ones in the stage house's
// wings, strings of bulbs along both sides, four lamps on the ruins' walls, a
// paper lantern that is let go behind the audience, and a low moon. No break,
// no second place. The title lights its fighters from the audience's side,
// where nothing burns: that light is out.

#include "gpu/stage_scene.h"

#include <initializer_list>

namespace cafe::gpu::stage {
namespace {

// How far the eye is open for the night: the moon and the sky, one number.
constexpr float kNight = 1.5f;
// 1: what the title's painted light on the square asks of the screen (on the stage's floor before it, a quarter of that).
constexpr float kScreen = 0.7f;
// 1: what it asks of the bulbs on the ruins behind them; on the square it has an even warm rest besides, in the bulbs' hue, for five times that.
constexpr float kBulbs = 2;

Hand whole() {
    enum : uint32_t { kMiddle, kSide, kWing, kBulb, kWallLamp, kPaper };
    Hand h{};
    h.archive = "content/hdd/data001";
    h.first_entry = 0x49FE44F9;
    h.entries = 35;
    // (Not in it: the strings of bulbs, 4/20 to 4/33, which swing: their glow stays, their light is the lamps'.)
    h.models = {{0, 0, 0}, {2, 0, 3}, {3, 0, 8}, {4, 0, 12}, {4, 18, 19}};
    h.sky = {{0, 0, 0, 3}}; // the dome and its clouds; the moon and its halo are added to it and stay as they are
    h.far = {{4, 1, 4, 4}, {4, 1, 7, 7}}; // the three screens, lit from behind: their light is the lamps' before them
    // Three lanterns that rise, by bones; the puppets on the screen, and those that stand on the wings' screens as shadows.
    for (uint32_t m = 0; m <= 26; ++m) h.as_is.push_back({1, m, 0, 9});
    h.movers = {{4, 13, 16}}; // gongs, which swing a little
    h.loose = {{5, 1, 16}, {5, 18, 25}, {5, 27, 34}};
    h.marks = {{4, 0, 4}}; // (4/2, the wall towards the audience, is in the title's shadow picture)
    // Flags, the stage's hangings, parasols.
    h.cloth = {{4, 1, 12, 12}, {4, 3, 5, 5}, {4, 4, 5, 5}};
    for (uint32_t m = 5; m <= 8; ++m) h.cloth.push_back({3, m, 0, 1});
    h.thin = {{2, 2, 0, 0}, {2, 3, 3, 3}, {2, 3, 5, 5}, {3, 0, 3, 3}, {3, 0, 6, 6}, {3, 2, 3, 4}, {4, 3, 7, 7}, {4, 4, 7, 7}};
    h.thin_one_sided = {{2, 3, 0, 0}, {3, 0, 2, 2}, {3, 2, 6, 6}};

    // The galleries at both sides, and what stands there 10 cm under their floors for when the title hides them before its camera.
    h.lids = {{4, 3, 0, 99}, {4, 4, 0, 99}};
    h.under_lids = {{4, 5, 0, 0}, {4, 10, 0, 0}};

    // (Colours: pi times the light on a surface a metre off.) A sheet lit from behind shines as a matt one: about by the cosine.
    const auto sheet = [](float r, float g, float b) {
        const auto ring = [&](float angle, float part) { return Hand::Ring{angle, {r * part, g * part, b * part}}; };
        return std::vector<Hand::Ring>{ring(30, 0.2f), ring(52, 0.3f), ring(70, 0.3f), ring(87, 0.2f)};
    };
    h.kinds = {
        {800, false, sheet(311 * kScreen, 205 * kScreen, 92 * kScreen), true}, // where the lamp hangs behind it (a mirror shows the lit sheet itself, no ball of light before it)
        {800, false, sheet(198 * kScreen, 130 * kScreen, 58 * kScreen), true},
        {600, false, sheet(13.8f * kScreen, 8.3f * kScreen, 4.0f * kScreen), true}, // .05 of the screen's
        {60, false, {{180, {10.0f * kBulbs, 5.8f * kBulbs, 2.0f * kBulbs}}}},
        {80, false, {{180, {5.0f * kBulbs, 2.9f * kBulbs, 1.0f * kBulbs}}}},
        {250, false, {{180, {4.0f, 2.4f, 1.1f}}}},
    };
    h.lamps = {{kMiddle, {0, 2900, -14600}, {0, 0, 1}}, {kSide, {-2100, 2740, -14600}, {0, 0, 1}}, {kSide, {2100, 2740, -14600}, {0, 0, 1}},
               {kWing, {-6840, 1800, -16810}, {-0.5f, 0, 0.866f}}, {kWing, {6280, 1800, -16490}, {0.5f, 0, 0.866f}}};
    // The bulbs of the strings where they hang at rest.
    struct Pair {
        float x, y, z;
    };
    for (const Pair& p : std::initializer_list<Pair>{{11600, 3650, 9780}, {11600, 3650, -9780}, {11530, 3290, 6520}, {11530, 3290, -6520}, {11500, 3110, 3260}, {11500, 3110, -3260}, {11490, 3040, 0}}) {
        h.lamps.push_back({kBulb, {p.x, p.y, p.z}, {0, -1, 0}});
        h.lamps.push_back({kBulb, {-p.x, p.y, p.z}, {0, -1, 0}});
    }
    for (const Vec3& p : std::initializer_list<Vec3>{{6680, 4150, -14320}, {9200, 4080, -13590}, {-9110, 4080, -13670}, {-6120, 4160, -14570}}) h.lamps.push_back({kBulb, p, {0, -1, 0}});
    for (const Vec3& p : std::initializer_list<Vec3>{{14700, 2020, -4090}, {17480, 2370, 5750}, {-19540, 2370, 6540}, {-16140, 2640, -4080}}) h.lamps.push_back({kWallLamp, p, {0, -1, 0}});
    h.lamps.push_back({kPaper, {-18000, 2300, 24100}, {0, -1, 0}}); // the first lantern, where it hovers most of the time

    h.sun = Hand::Sun{147.0f, 13.1f, {0.1f * kNight, 0.18f * kNight, 0.36f * kNight}}; // the moon, where its picture stands (276.7, 119.7, -426.5 m)
    h.sky_picture = true;
    h.sky_colour = 0.6f;
    h.night[0] = 0.55f * kNight, h.night[1] = 1.0f * kNight, h.night[2] = 2.1f * kNight; // (a tropical night: blue where no lamp reaches)
    h.throws = 2.2f;
    h.shown = 1 / 2.2f;
    h.look = {1, 0.08f};
    h.curtains = false;
    h.plain_mirrors = true;
    h.strongest_leads = true;
    h.air = {{31, 11, 37}, {-11250, 100, -13500}, {750, 750, 750}};
    h.fight = {0, 1300, 0};
    h.points = {{0, 500, -2000}, 14000, {-24000, -1e9f, -24000}, {24000, 12000, 20000}, 2000, 100, 120000};
    h.sight = 9e5f;
    h.hair = 0.4f;
    h.backs = true;
    h.fireworks = false;
    h.triangles = 96649;
    return h;
}

} // namespace

const Hand& wayang() {
    static const Hand hand = whole();
    return hand;
}

} // namespace cafe::gpu::stage
