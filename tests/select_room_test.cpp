// How far apart the fighters of the select screen and the VS screen stand
// (title/select_room.h): nothing of one goes through another, however broad
// they are or far they reach, and those who need no room stay where they were.
#include "title/select_room.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace cafe::title::select_room;

namespace {

constexpr Picture kPicture{5824, 1495};

struct Point {
    float x, y, z; // from his chest: to the other team, from the floor, to the camera
};
using Body = std::vector<Point>;

// A box of points (4 cm apart) from the middle of its floor.
void box(Body& body, float x, float y, float z, float wide, float high, float deep) {
    for (float i = -wide / 2; i <= wide / 2; i += 40)
        for (float j = 0; j <= high; j += 40)
            for (float k = -deep / 2; k <= deep / 2; k += 40) body.push_back({x + i, y + j, z + k});
}
// Somebody `broad`, who `reaches` with one hand and with a coat that goes `back`.
Body body(float broad, float high, float reaches, float hand_at, float back) {
    Body b;
    box(b, 0, 0, 0, broad, high, 300);
    if (reaches > 0) box(b, reaches / 2, high * 0.7f, hand_at, reaches, 100, 100);
    if (back > 0) box(b, 0, 300, -back / 2, broad * 0.8f, 700, back);
    return b;
}
Shape shape(const Body& body) {
    Shape s;
    for (const Point& p : body) s.add(p.x, p.y, p.z);
    return s;
}

// The nearest two points of two of them, in the world; 100 if they are no nearer than that.
float nearest(const Body& a, uint32_t slot_a, Place at_a, const Body& b, uint32_t slot_b, Place at_b) {
    constexpr float kFar = 100;
    const auto world = [](const Body& body, uint32_t slot, Place at) {
        Body to;
        for (const Point& p : body) to.push_back({slot & 1 ? at.x - p.x : p.x - at.x, p.y, at.z + p.z});
        return to;
    };
    const auto near_to = [](const Body& body, const Body& other) { // (what of it can be that near to the other)
        Point low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
        for (const Point& p : other) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        Body near;
        for (const Point& p : body)
            if (p.x > low.x - kFar && p.y > low.y - kFar && p.z > low.z - kFar && p.x < high.x + kFar && p.y < high.y + kFar && p.z < high.z + kFar) near.push_back(p);
        return near;
    };
    const Body all = world(b, slot_b, at_b);
    const Body one = near_to(world(a, slot_a, at_a), all), two = near_to(all, one);
    float least = kFar * kFar;
    for (const Point& u : one)
        for (const Point& v : two) least = std::min(least, (u.x - v.x) * (u.x - v.x) + (u.y - v.y) * (u.y - v.y) + (u.z - v.z) * (u.z - v.z));
    return std::sqrt(least);
}

} // namespace

int main() {
    // Two thin ones and nobody else: as near to the middle as it gets, the seconds at their place.
    const Body thin = body(300, 1700, 0, 0, 0);
    const Shape slim = shape(thin);
    Four four;
    for (One& one : four) one.shape = &slim;
    Places to = places(four, kPicture);
    for (uint32_t slot : {0u, 1u}) assert(to[slot].z == 0 && std::fabs(to[slot].x - kFirst[0] * kPicture.half) < 1);
    for (uint32_t slot : {2u, 3u}) assert(to[slot].z == kBehind && std::fabs(to[slot].x - kSecond * kPicture.wide(kBehind)) < 1);

    // One alone, and one against one.
    to = places({One{&slim}, One{}, One{}, One{}}, kPicture);
    assert(to[0].z == 0 && std::fabs(to[0].x - kFirst[0] * kPicture.half) < 1);
    const Body reaching = body(400, 1700, 700, 200, 0);
    const Shape far_reaching = shape(reaching);
    to = places({One{&far_reaching}, One{&far_reaching}, One{}, One{}}, kPicture);
    assert(to[0].x > 1.05f * kFirst[0] * kPicture.half && to[0].x <= kFirst[1] * kPicture.half + 1 && to[0].z == 0 && to[1].z == 0); // (their hands meet at the same depth: apart, not back)
    assert(nearest(reaching, 0, to[0], reaching, 1, to[1]) > 20);

    // The partner of one is still an art: that one stays in, and the other goes further out for him.
    const Body points = body(400, 1700, 560, 200, 0);
    const Shape pointing = shape(points);
    to = places({One{&pointing}, One{&pointing, 0, 0, true}, One{&slim}, One{}}, kPicture);
    assert(std::fabs(to[1].x - kFirst[0] * kPicture.wide(to[1].z)) < 1 && to[0].x > to[1].x && to[0].x <= kFirst[1] * kPicture.wide(to[0].z) + 1);
    assert(nearest(points, 0, to[0], points, 1, to[1]) > 20);
    {
        const Body wide_open = body(900, 1800, 1100, 100, 0);
        const Shape shows = shape(wide_open);
        Four now = {One{&pointing}, One{&shows, 0, 0, true}, One{&slim}, One{}};
        const Place p = shows_at(now, to, 1, kPicture);
        assert(std::fabs(p.x - kFirst[0] * kPicture.wide(p.z)) < 1 && p.z < to[1].z && p.z >= to[1].z - kBackBesideArt - 1);
        assert(nearest(wide_open, 1, p, points, 0, to[0]) > 20 || p.z <= to[1].z - kBackBesideArt);
    }

    // All sorts of fours: nothing of one goes through another.
    uint32_t seed = 1;
    const auto random = [&](float least, float most) {
        seed = seed * 1664525 + 1013904223;
        return least + (most - least) * static_cast<float>(seed >> 16) / 65535;
    };
    for (int round = 0; round < 40; ++round) {
        std::array<Body, 4> bodies;
        std::array<Shape, 4> shapes;
        for (uint32_t slot = 0; slot < 4; ++slot) {
            const bool giant = random(0, 1) > 0.8f;
            bodies[slot] = body(giant ? random(900, 1500) : random(300, 700), giant ? 2200 : random(1500, 1900), random(0, giant ? 1400 : 800), random(-300, 300), random(0, 700));
            shapes[slot] = shape(bodies[slot]);
            four[slot] = {&shapes[slot], giant ? random(0, 900) : 0, 0};
        }
        to = places(four, kPicture);
        for (uint32_t a = 0; a < 4; ++a)
            for (uint32_t b = a + 1; b < 4; ++b) {
                const float between = nearest(bodies[a], a, to[a], bodies[b], b, to[b]);
                if (between < 20) std::printf("round %d: %u and %u are %.0f mm apart (%.0f %.0f, %.0f %.0f)\n", round, a, b, static_cast<double>(between), static_cast<double>(to[a].x), static_cast<double>(to[a].z), static_cast<double>(to[b].x), static_cast<double>(to[b].z));
                assert(between >= 20);
            }
        // One of them shows himself, further than his stance goes: not through those who stand there already.
        const Body waves = body(500, 1800, 900, 250, 0);
        const Shape waving = shape(waves);
        for (uint32_t slot = 0; slot < 4; ++slot) {
            Four now = four;
            now[slot].shape = &waving;
            const Place p = shows_at(now, to, slot, kPicture);
            assert(p.z >= to[slot].z - kBackwards - 1);
            for (uint32_t other = 0; other < 4; ++other)
                if (other != slot && to[other].z >= p.z && p.z > to[slot].z - kBackwards) assert(nearest(waves, slot, p, bodies[other], other, to[other]) >= 20);
            // ... and who stands behind him makes room meanwhile.
            Places meanwhile = to;
            meanwhile[slot] = p;
            const Places before = meanwhile;
            make_room(now, meanwhile, kBackwards, kPicture);
            for (uint32_t other = 0; other < 4; ++other)
                if (other != slot && meanwhile[other].z > std::max(before[other].z - kBackwards, kFurthest) && meanwhile[slot].z > std::max(before[slot].z - kBackwards, kFurthest))
                    assert(nearest(waves, slot, meanwhile[slot], bodies[other], other, meanwhile[other]) >= 20 || p.z <= to[slot].z - kBackwards);
        }
    }

    // The VS screen's names: over the heads where there is room, never one over the other, and in their half of the picture.
    Name reina{143, 117, 245}, kunimitsu{411, 214, 430};
    names_apart(reina, kunimitsu);
    assert(reina.to == 245 && kunimitsu.to == 430);
    Name law{143, 294, 187}, forest_law{411, 294, 449}; // (the two broadest)
    names_apart(law, forest_law);
    assert(law.to - law.wide / 2 >= 0 && forest_law.to + forest_law.wide / 2 <= 620.5f);
    Name alone{143, 254, 100}, nobody;
    names_apart(alone, nobody);
    assert(alone.to - alone.wide / 2 >= 0 && nobody.to == 0);
    for (int round = 0; round < 1000; ++round) {
        Name first{143, random(60, 294), random(60, 420)}, second{411, random(60, 294), random(200, 620)};
        const float over_heads[2] = {first.to, second.to};
        names_apart(first, second);
        assert(second.to - second.wide / 2 - first.to - first.wide / 2 >= 13.5f);
        assert(first.to - first.wide / 2 >= 11.5f && second.to + second.wide / 2 <= 620.5f);
        if (over_heads[1] - over_heads[0] > (first.wide + second.wide) / 2 + 14 && over_heads[0] - first.wide / 2 > 12 && over_heads[1] + second.wide / 2 < 620)
            assert(first.to == over_heads[0] && second.to == over_heads[1]);
    }
    return 0;
}
