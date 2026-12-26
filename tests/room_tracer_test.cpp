// The processor's part of tracing a stage's room (gpu/vulkan/room_tracer.h), on a room made here. No card, no game file.
#include "gpu/vulkan/room_tracer.h"
#include "gpu/vulkan/room_tracer_shaders.h"

#include <cassert>
#include <cmath>
#include <limits>

using namespace cafe::gpu;
using namespace cafe::gpu::vk;

namespace {

// A floor of two triangles, 2 m wide, a sheet seen from one side, a sky.
RoomScene room() {
    RoomScene s;
    const auto corner = [&](float x, float y, float z) {
        RoomScene::Vertex v{};
        v.place[0] = x, v.place[1] = y, v.place[2] = z;
        v.normal[1] = 1;
        for (float& c : v.colour) c = 1;
        s.vertices.push_back(v);
    };
    for (const float x : {0.0f, 2000.0f}) corner(x, 8000, 0), corner(x, 8000, 2000);
    corner(50000, 8000, 0), corner(56000, 8000, 0), corner(50000, 11000, 0);
    s.materials.resize(3);
    s.materials[1].mesh.flags = 2u << RoomLight::kCullShift;
    s.materials[2].mesh.flags = RoomLight::kSky;
    for (auto& m : s.materials) m.mesh.test = 7, m.mesh.picture = -1;
    s.triangles = {{{0, 1, 2}, 0}, {{1, 3, 2}, 0}, {{4, 5, 6}, 1}, {{4, 5, 6}, 2}};
    s.room_solid = 3, s.glow_solid = 1;
    RoomLight::Lamp lamp{};
    lamp.place[1] = 12000, lamp.way[1] = -1, lamp.cones = 1, lamp.colour[0][0] = 5;
    s.lamps.assign(3, lamp);
    s.bulbs = {0, 12000, 0, 100};
    s.air = {{2, 2, 2}, {0, 8000, 0}, {1000, 1000, 1000}};
    s.bursts.resize(1);
    s.bursts[0].points = {0, 100000, 0, 1};
    return s;
}

template <typename Change>
bool sound(const Change& change) {
    RoomScene s = room();
    change(s);
    std::string why;
    const bool good = scene_sound(s, why);
    assert(good == why.empty());
    return good;
}

void bad_scenes() {
    assert(sound([](RoomScene&) {}));
    assert(!sound([](RoomScene& s) { s.triangles[1].corner[2] = 7; }));
    assert(!sound([](RoomScene& s) { s.triangles[1].material = 3; }));
    assert(!sound([](RoomScene& s) { s.room_solid = 4; }));
    assert(!sound([](RoomScene& s) { s.materials[0].mesh.picture = 0; }));
    assert(!sound([](RoomScene& s) { s.materials[0].mesh.picture_wrap = 9; }));
    assert(!sound([](RoomScene& s) { s.pictures.push_back({2, 2, std::vector<uint8_t>(15)}); }));
    assert(!sound([](RoomScene& s) { s.vertices[3].place[1] = std::numeric_limits<float>::quiet_NaN(); }));
    assert(!sound([](RoomScene& s) { s.lamps[2].cones = 5; }));
    assert(!sound([](RoomScene& s) { s.lamps.resize(255, s.lamps[0]); }));
    assert(!sound([](RoomScene& s) { s.bulbs.pop_back(); }));
    assert(sound([](RoomScene& s) { s.lamps[0].colour[0][0] = 6e9f; }));  // a strong sun, 10 km off
    assert(!sound([](RoomScene& s) { s.lamps[0].colour[0][0] = 1e13f; }));
    assert(!sound([](RoomScene& s) { s.bursts.resize(9, s.bursts[0]); }));
    assert(!sound([](RoomScene& s) { s.bursts[0].points.clear(); }));
    assert(!sound([](RoomScene& s) { s.bursts[0].from = -1; }));
    assert(!sound([](RoomScene& s) { s.materials[0].throws[1] = std::numeric_limits<float>::infinity(); }));
    assert(!sound([](RoomScene& s) { s.air.count[1] = 1; }));
    assert(!sound([](RoomScene& s) { s.air.count[0] = s.air.count[1] = s.air.count[2] = 4096; }));
    assert(!sound([](RoomScene& s) { s.air.step[2] = 0; }));
    assert(!sound([](RoomScene& s) { s.sky_low[1] = std::numeric_limits<float>::infinity(); }));
}

void first_lamps() {
    RoomScene s = room();
    s.lamps[0].radius = 28000;
    assert(!first_lamp_everywhere(s)); // (indoors: a lamp among others)
    s.outdoors = true;
    assert(first_lamp_everywhere(s)); // a shaft's open top
    s.lamps[0].radius = 500;
    assert(!first_lamp_everywhere(s));
    s.sun = true;
    assert(first_lamp_everywhere(s));
}

void leaves() {
    RoomScene::Material m;
    assert(!hands_light_on(m));
    m.mesh.flags = RoomLight::kThin;
    assert(hands_light_on(m));
    m.mesh.flags |= RoomLight::kLampPart; // (a chandelier's crystal: its light is the lamp's)
    assert(!hands_light_on(m));
}

void points() {
    const RoomScene s = room();
    const RoomPoints want;
    std::vector<RoomGrid> grids;
    uint32_t n = 0;
    assert(lay_points(s, want, {}, grids, n));
    // The floor, near the fight: 5 cm along both short sides, from the corner between them; both faces.
    assert(grids[0].first == 0 && grids[0].steps == (40u | 40u << 16) && grids[0].start == (0u | 4u));
    assert(grids[1].first == 41 * 41 * 2 && grids[1].steps == (40u | 40u << 16) && (grids[1].start & 3) == 1);
    // Far away, and one face only. The sky has none.
    assert(grids[2].first == 2 * 41 * 41 * 2 && grids[2].steps == (4u | 2u << 16) && grids[2].start == 0);
    assert(grids[3].steps == 0);
    assert(n == 2 * 41 * 41 * 2 + 5 * 3);
    // One of them three times finer.
    assert(lay_points(s, want, {0, 1, 0, 0}, grids, n));
    assert(grids[0].steps == (40u | 40u << 16) && grids[1].steps == (120u | 120u << 16));
    // One face drawn, but thin: the light on the other counts as well.
    RoomScene leaf = s;
    leaf.materials[s.triangles[2].material].mesh.flags |= RoomLight::kThin;
    assert(lay_points(leaf, want, {}, grids, n) && grids[2].start == 4);
    leaf.materials[s.triangles[2].material].mesh.flags = 2u << RoomLight::kCullShift | RoomLight::kCloth;
    assert(lay_points(leaf, want, {}, grids, n) && grids[2].start == 4);
    // From so far off, the corners alone.
    RoomPoints near_by = want;
    near_by.corners = 20000;
    assert(lay_points(s, near_by, {}, grids, n) && grids[0].steps == (40u | 40u << 16) && grids[2].steps == (1u | 1u << 16));
    // No more than the card's memory should hold.
    RoomScene large = s;
    large.triangles.assign(20, s.triangles[0]);
    RoomPoints close = want;
    close.step = 0.5f;
    assert(!lay_points(large, close, {}, grids, n));
}

void lamps() {
    // 10 lamps: the strongest eight, strongest first; too weak ones not; nothing arrives: none.
    std::vector<float> reached = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 0, 50, 0, 0.1f, 0, 0, 0, 0, 25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, shares, sums;
    std::vector<uint32_t> listed;
    choose_lamps(10, reached, listed, shares, sums);
    assert(listed[0] == 0x06070809u && listed[1] == 0x02030405u);
    assert(reached[0] == 1 && reached[1] == 2 && reached[2] == 0 && reached[9] == 0); // (what is left goes with the rest)
    assert(std::fabs(shares[0] - 10.0f / 55) < 1e-6f && sums[0] == 55);
    assert(listed[2] == 0xFFFF0902u && listed[3] == UINT32_MAX && reached[14] == 0.1f && reached[12] == 0);
    assert(listed[4] == UINT32_MAX && listed[5] == UINT32_MAX && shares[16] == 0);
}

// Two cells side by side, 3 lamps. The first cell lists lamps 0 and 2, the second lamp 0 alone.
void air_shares() {
    const uint32_t count[3] = {3, 2, 2};
    std::vector<float> through(12 * 3, 0.5f);
    std::vector<uint32_t> listed(12 * 2, UINT32_MAX), seen(12 * 16, 0);
    listed[0] = 0xFFFF0200u, listed[2] = 0xFFFFFF00u;
    for (uint32_t i : {0u, 1u, 2u, 3u, 16u, 17u}) seen[i] = 0x80808080u;
    share_air(count, 3, through, listed, seen);
    for (uint32_t c = 0; c < 12; ++c) {
        const bool first_alone = c % 3 == 0;                       // (a corner of the first cell and of no other)
        assert(through[c * 3] == 0);                               // on every list
        assert(through[c * 3 + 1] == 0.5f);                        // on none
        assert(through[c * 3 + 2] == (first_alone ? 0.0f : 0.5f)); // on the first cell's: the corners it shares hold it
    }
    // (There the first cell's list has it no more: all of it once, wherever one stands.)
    assert(seen[0] == 0x80808080u && seen[1] == 0x80808080u && seen[2] == 0x00800080u && seen[3] == 0x00800080u && seen[16] == 0x80808080u);
}

void edges() {
    // Two triangles of 2 x 2 steps; lamp 1 lights both, half of the second.
    const std::vector<RoomGrid> grids = {{0, 2u | 2u << 16, 0, UINT32_MAX}, {9, 2u | 2u << 16, 0, UINT32_MAX}};
    std::vector<uint32_t> seen(18, 255), none(18, 0);
    seen[9] = seen[12] = seen[15] = 0;
    const std::vector<float> shares = {1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    const auto of = [&](uint32_t lamp, float sum) {
        const uint32_t l = 0xFFFFFF00u | lamp;
        return shadow_edges(grids, {l, UINT32_MAX, l, UINT32_MAX}, shares, {sum, sum}, seen.data(), none.data());
    };
    assert((of(1, 1) == std::vector<uint8_t>{0, 1}));
    assert((of(0, 1) == std::vector<uint8_t>{0, 0}));     // the first lamp: many bulbs, a soft edge
    assert((shadow_edges(grids, {0xFFFFFF00u, UINT32_MAX, 0xFFFFFF00u, UINT32_MAX}, shares, {1, 1}, seen.data(), none.data(), true) == std::vector<uint8_t>{0, 1})); // (but the sun)
    assert((of(1, 0.01f) == std::vector<uint8_t>{0, 0})); // too weak to be seen
}

// Far triangles that meet have one light where they meet; not round a sharp edge, not where the points lie closer.
void far_corners() {
    RoomScene s = room();
    s.triangles.resize(2); // (they share the corners 1 and 2)
    RoomPoints far;
    far.corners = 0;
    std::vector<RoomGrid> grids;
    uint32_t count = 0;
    assert(lay_points(s, far, {}, grids, count));
    assert(grids[0].steps == (1u | 1u << 16) && grids[1].steps == grids[0].steps);
    const float dark[3] = {0.25f, 0.25f, 0.25f}, bright[3] = {0.75f, 0.75f, 0.75f}, mean[3] = {0.5f, 0.5f, 0.5f};
    std::vector<uint32_t> own(count, light_word(bright));
    for (uint32_t i = 0; i < grids[1].first; ++i) own[i] = light_word(dark);
    const auto joined = [&] {
        std::vector<uint32_t> rest = own;
        join_corners(s, far, grids, rest);
        uint32_t changed = 0;
        for (size_t i = 0; i < rest.size(); ++i) {
            assert(rest[i] == own[i] || rest[i] == light_word(mean));
            changed += rest[i] != own[i];
        }
        return changed;
    };
    const uint32_t sides = (grids[0].start & 4) != 0 ? 2 : 1;
    assert(joined() == 4 * sides);
    grids[1].steps = 2 | 2u << 16;
    assert(joined() == 0);
    far.corners = 1e9f; // (small ones, but near)
    grids[1].steps = grids[0].steps;
    assert(joined() == 0);
    far.corners = 0;
    grids[1].steps = grids[0].steps;
    // The second one's corners as its own, turned on edge.
    for (uint32_t k = 0; k < 3; ++k) {
        RoomScene::Vertex v = s.vertices[s.triangles[1].corner[k]];
        v.normal[0] = 1, v.normal[1] = 0;
        s.triangles[1].corner[k] = static_cast<uint32_t>(s.vertices.size());
        s.vertices.push_back(v);
    }
    assert(joined() == 0);
}

// A pass that takes anything by chance has begun its row of numbers first: another start on each driver else, and one for all points.
void chance() {
    using namespace tracer_text;
    for (const std::string_view pass : {kReached, kSeen, kBursts, kThrown, kEven, kAirLamps, kAir, kAirBursts}) {
        const size_t main = pass.find("void main()"), seeded = pass.find("seed = mixed(", main);
        for (const std::string_view asks : {"any()", "bring(", "meets(", "past_sheets(", "in_ball(", "lamp_place(", "burst_light(", "share("}) {
            const size_t at = pass.find(asks, main);
            assert(at == std::string_view::npos || seeded < at);
        }
    }
}

} // namespace

int main() {
    far_corners();
    chance();
    bad_scenes();
    first_lamps();
    leaves();
    points();
    lamps();
    air_shares();
    edges();
}
