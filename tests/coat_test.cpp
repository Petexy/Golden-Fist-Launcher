// Cloth of added fighters (title/coat.h) on a made-up skirt round two legs.
#include "title/coat.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace cafe::title::coat;

namespace {
constexpr float kPi = 3.14159265f;
constexpr int kChains = 8, kLinks = 5;
constexpr float kDown = 100, kThigh = 90, kApart = 100;

// A bone at `at` whose X axis points down, turned forwards by `lift` and outwards by `out` (radians).
Frame bone(Vec at, float lift = 0, float out = 0) {
    Frame f;
    f.x = unit(Vec{std::sin(out), -std::cos(lift) * std::cos(out), std::sin(lift) * std::cos(out)});
    f.y = unit(Vec{1, 0, 0} - f.x * f.x.x);
    f.z = cross(f.x, f.y);
    f.at = at;
    return f;
}
Piece thigh(uint32_t number, Vec hip) {
    Piece p;
    p.bones = {number, number}, p.from = 0, p.to = 450, p.bind = bone(hip);
    for (auto& s : p.reach) s.fill(kThigh);
    return p;
}
Coat skirt() {
    Coat c;
    c.thick = 10, c.axis = {0, 1000, 0};
    c.pieces = {thigh(1, {-kApart, 1000, 0}), thigh(2, {kApart, 1000, 0})};
    for (int a = 0; a < kChains; ++a) {
        const float turn = 2 * kPi * static_cast<float>(a) / kChains;
        Chain chain;
        chain.parent = 0, chain.parent_bind = bone({0, 1050, 0});
        for (int j = 0; j < kLinks; ++j) {
            Link l;
            l.number = 400 + static_cast<uint32_t>(a * kLinks + j), l.loose = static_cast<float>(j) * 150;
            l.bind = bone({215 * std::cos(turn), 1050 - kDown * static_cast<float>(j), 130 * std::sin(turn)});
            chain.links.push_back(l);
        }
        c.chains.push_back(chain);
        c.beside.push_back({static_cast<uint32_t>(a), static_cast<uint32_t>((a + 1) % kChains)});
        for (int j = 1; j < kLinks; ++j) { // (drawn at the joints, and half way to the next chain's)
            const float half = turn + kPi / kChains, down = 1050 - kDown * static_cast<float>(j);
            c.points.push_back({{215 * std::cos(turn), down, 130 * std::sin(turn)}, {a * kLinks + j, -1, -1, -1}, {1, 0, 0, 0}});
            c.points.push_back({{215 * std::cos(half), down, 130 * std::sin(half)}, {a * kLinks + j, (a + 1) % kChains * kLinks + j, -1, -1}, {.5f, .5f, 0, 0}});
        }
    }
    return c;
}
struct Body {
    std::vector<Frame> hung = std::vector<Frame>(kChains, bone({0, 1050, 0})), legs = {bone({-kApart, 1000, 0}), bone({kApart, 1000, 0})};
    void shift(Vec v) {
        for (Frame& f : hung) f.at = f.at + v;
        for (Frame& f : legs) f.at = f.at + v;
    }
};
// How deep a joint is in a leg (0: outside); not the ones it hangs from.
float depth(const Sheet& s, const Body& b) {
    float most = 0;
    for (size_t i = 0; i < s.joints().size(); ++i)
        for (const Frame& leg : b.legs) {
            const Vec l = into(leg, s.joints()[i]);
            if (i % kLinks != 0 && l.x > 0 && l.x < 450) most = std::max(most, kThigh - std::sqrt(l.y * l.y + l.z * l.z));
        }
    return most;
}
// The largest angle of a link from straight down (degrees).
float lean(const Sheet& s) {
    float most = 0;
    for (size_t a = 0; a < s.joints().size() / kLinks; ++a)
        for (int j = 1; j < kLinks; ++j) {
            const Vec d = unit(s.joints()[a * kLinks + j] - s.joints()[a * kLinks + j - 1]);
            most = std::max(most, std::acos(std::clamp(-d.y, -1.0f, 1.0f)) * 180 / kPi);
        }
    return most;
}
void run(Sheet& s, const Body& b, int steps, std::vector<Frame>& out, float floor = Sheet::kNoFloor) {
    const std::vector<Frame> bones = {b.legs[0], b.legs[0], b.legs[1], b.legs[1]}; // (a piece's two)
    for (int i = 0; i < steps; ++i) s.step(b.hung, bones, out, floor);
}

// How far a joint still goes in a step once a body has kept still for two seconds.
float restless(Sheet& s, const Body& b) {
    std::vector<Frame> out;
    run(s, b, 120, out);
    float most = 0;
    for (int i = 0; i < 60; ++i) {
        const std::vector<Vec> was = s.joints();
        run(s, b, 1, out);
        for (size_t k = 0; k < was.size(); ++k) most = std::max(most, length(s.joints()[k] - was[k]));
    }
    return most;
}

void word(std::vector<uint8_t>& b, uint32_t v) { for (int k = 24; k >= 0; k -= 8) b.push_back(static_cast<uint8_t>(v >> k)); }
void number(std::vector<uint8_t>& b, float v) { word(b, std::bit_cast<uint32_t>(v)); }
void vec(std::vector<uint8_t>& b, Vec v) { number(b, v.x), number(b, v.y), number(b, v.z); }
void frame(std::vector<uint8_t>& b, const Frame& f) { vec(b, f.x), vec(b, f.y), vec(b, f.z), vec(b, f.at); }
std::vector<uint8_t> written(const Coat& c) {
    std::vector<uint8_t> d, b;
    number(d, c.thick), vec(d, c.axis), word(d, static_cast<uint32_t>(c.pieces.size()));
    for (const Piece& p : c.pieces) {
        word(d, p.bones[0]), word(d, p.bones[1]), number(d, p.from), number(d, p.to);
        for (const auto& m : p.middle) for (float v : m) number(d, v);
        for (const auto& m : p.reach) for (float v : m) number(d, v);
        frame(d, p.bind), frame(d, p.in_bones[0]), frame(d, p.in_bones[1]);
    }
    word(d, static_cast<uint32_t>(c.chains.size()));
    for (const Chain& a : c.chains) {
        word(d, a.parent), frame(d, a.parent_bind), word(d, static_cast<uint32_t>(a.links.size()));
        for (const Link& l : a.links) word(d, l.number), number(d, l.loose), frame(d, l.bind);
    }
    word(d, static_cast<uint32_t>(c.beside.size()));
    for (const auto& s : c.beside) word(d, s[0]), word(d, s[1]);
    word(d, static_cast<uint32_t>(c.points.size()));
    for (const Point& p : c.points) {
        vec(d, p.at);
        for (int k = 0; k < 4; ++k) word(d, static_cast<uint32_t>(p.joint[k])), number(d, p.share[k]);
    }
    word(b, kMagic), word(b, kVersion), word(b, static_cast<uint32_t>(12 + d.size()));
    b.insert(b.end(), d.begin(), d.end());
    return b;
}
} // namespace

int main() {
    std::vector<Frame> out;
    { // standing: it hangs, outside the legs, and a bone keeps how it was modelled
        Sheet s(skirt());
        Body b;
        run(s, b, 200, out);
        assert(out.size() == kChains * kLinks);
        assert(depth(s, b) < 1 && lean(s) < 12);
        for (const Frame& f : out) assert(f.x.y < -.97f && std::fabs(length(f.y) - 1) < 1e-3f && std::fabs(dot(f.x, f.y)) < 1e-3f);
    }
    { // a knee comes up in a sixth of a second: the cloth goes up with it, on the thigh and not through it, and comes down again
        Sheet s(skirt());
        Body b;
        run(s, b, 60, out);
        const float before = s.joints()[2 * kLinks + 4].y;
        for (int i = 1; i <= 10; ++i) {
            for (Frame& f : b.legs) f = bone(f.at, 1.4f * static_cast<float>(i) / 10);
            run(s, b, 1, out);
            assert(depth(s, b) < 25);
        }
        run(s, b, 60, out);
        assert(depth(s, b) < 6);
        assert(s.joints()[2 * kLinks + 4].y > before + 150); // (the front chain lies on the thighs)
        for (Frame& f : b.legs) f = bone(f.at);
        run(s, b, 200, out);
        assert(depth(s, b) < 1 && lean(s) < 12);
    }
    { // a leg held up, to the front or the side, the other bent: the cloth on it comes to rest. (It shook for ever: with whole
      // pushes and no lag, Cloth::push 1 and lags 0, still by up to 40 mm a step.)
        for (float up : {.9f, 1.2f, 1.4f, 1.6f})
            for (float to : {-.5f, 0.0f, .3f}) {
                Sheet s(skirt());
                Body b;
                run(s, b, 60, out);
                for (int i = 1; i <= 10; ++i) {
                    const float part = static_cast<float>(i) / 10;
                    b.legs[0] = bone(b.legs[0].at, up * part, to * part), b.legs[1] = bone(b.legs[1].at, -.2f * part);
                    run(s, b, 1, out);
                }
                const float moves = restless(s, b);
                if (std::getenv("COAT_TEST_LOG")) std::printf("leg up %.1f, out %.1f: still moves %.2f, %.1f deep\n", up, to, moves, depth(s, b));
                assert(moves < 1 && depth(s, b) < 6);
            }
    }
    { // legs wide apart: still outside them, no link drawn out
        Sheet s(skirt());
        Body b;
        b.legs = {bone({-kApart, 1000, 0}, .2f, -.6f), bone({kApart, 1000, 0}, .2f, .6f)};
        run(s, b, 200, out);
        assert(depth(s, b) < 6);
        for (int a = 0; a < kChains; ++a)
            for (int j = 1; j < kLinks; ++j) {
                const float is = length(s.joints()[a * kLinks + j] - s.joints()[a * kLinks + j - 1]);
                assert(is < kDown * 1.06f && is > kDown * .8f);
            }
    }
    { // it swings after a dash and rests again; set elsewhere it hangs there at once
        Sheet s(skirt());
        Body b;
        run(s, b, 60, out);
        for (int i = 0; i < 12; ++i) b.shift({0, 0, 40}), run(s, b, 1, out);
        assert(lean(s) > 7);
        run(s, b, 200, out);
        assert(lean(s) < 12);
        b.shift({5000, 300, -2000});
        run(s, b, 1, out);
        assert(lean(s) < 14 && depth(s, b) < 1);
        const float nan = std::nanf("");
        b.shift({nan, nan, nan}), run(s, b, 1, out); // (a skeleton without a pose yet)
        assert(out.empty());
        b = Body{}, run(s, b, 2, out);
        assert(lean(s) < 14 && depth(s, b) < 1);
    }
    { // tails modelled slanting away from the fighter: loose as they are they fall straight all the same
        Coat c = skirt();
        c.chains.resize(1), c.beside.clear(), c.points.clear();
        for (int j = 0; j < kLinks; ++j) {
            Link& l = c.chains[0].links[static_cast<size_t>(j)];
            l.loose = static_cast<float>(j) * 300;
            l.bind = bone({0, 1050 - kDown * .87f * static_cast<float>(j), -300 - kDown * .5f * static_cast<float>(j)});
        }
        Sheet s(c);
        Body b;
        b.hung.resize(1);
        run(s, b, 90, out);
        const Vec last = s.joints()[kLinks - 1] - s.joints()[kLinks - 2];
        assert(std::atan2(std::hypot(last.x, last.z), -last.y) < .14f);
    }
    { // two tails cut apart below their first joint: each hangs from where it is sewn on, not held as far apart as modelled
        Coat c = skirt();
        c.chains.resize(2), c.beside = {{0, 1}}, c.points.clear();
        for (int a : {0, 1})
            for (int j = 0; j < kLinks; ++j) {
                Link& l = c.chains[static_cast<size_t>(a)].links[static_cast<size_t>(j)];
                l.loose = static_cast<float>(j) * 300;
                l.bind = bone({static_cast<float>(a * 2 - 1) * (40 + 60 * static_cast<float>(j)), 1050 - kDown * .8f * static_cast<float>(j), -300});
                if (j > 0) c.points.push_back({l.bind.at, {a * kLinks + j, -1, -1, -1}, {1, 0, 0, 0}});
            }
        c.points.push_back({{0, 1050 - kDown * .8f, -300}, {1, kLinks + 1, -1, -1}, {.5f, .5f, 0, 0}});
        Sheet s(c);
        Body b;
        b.hung.resize(2);
        run(s, b, 90, out);
        const auto apart = [&](int j) { return s.joints()[static_cast<size_t>(kLinks + j)].x - s.joints()[static_cast<size_t>(j)].x; };
        assert(apart(kLinks - 1) > 80 && apart(kLinks - 1) < 300); // (held together all the way down: 420)
    }
    { // put in his place from another pose, 456 mm in one step out of standing still (the loading screen): it hangs there at once
        Sheet s(skirt()), fresh(skirt());
        Body b;
        b.legs[0] = bone(b.legs[0].at, 1.5f, -.9f), b.legs[1] = bone(b.legs[1].at, -1.2f, .4f);
        run(s, b, 30, out);
        b = Body{};
        b.legs[0] = bone(b.legs[0].at, .5f, -.4f);
        b.shift({-447, 6, 90});
        run(s, b, 1, out), run(fresh, b, 1, out);
        for (size_t i = 0; i < s.joints().size(); ++i) assert(length(s.joints()[i] - fresh.joints()[i]) < 1);
    }
    { // legs thrown about, one after the other: then it hangs as one just hung there
        Sheet s(skirt()), fresh(skirt());
        Body b;
        run(s, b, 60, out);
        for (int i = 0; i < 90; ++i) {
            const float up = 1.6f * std::fabs(std::sin(static_cast<float>(i) * .21f)), out_to = .9f * std::sin(static_cast<float>(i) * .13f);
            b.legs[i / 15 % 2] = bone(b.legs[i / 15 % 2].at, up, out_to), b.legs[1 - i / 15 % 2] = bone(b.legs[1 - i / 15 % 2].at);
            run(s, b, 1, out);
        }
        b = Body{};
        run(s, b, 90, out), run(fresh, b, 90, out);
        for (size_t i = 0; i < s.joints().size(); ++i) assert(length(s.joints()[i] - fresh.joints()[i]) < 15);
    }
    { // walking on at 36 mm a step: it does not trail behind for long
        Sheet s(skirt());
        Body b;
        run(s, b, 60, out);
        for (int i = 0; i < 120; ++i) b.shift({0, 0, 36}), run(s, b, 1, out);
        assert(lean(s) < 4 && depth(s, b) < 1); // (6 degrees in still air)
    }
    { // low over the floor: it lies on it, none of it goes through
        Sheet s(skirt());
        Body b;
        run(s, b, 60, out);
        float low = 1e9f;
        for (const Vec& p : s.joints()) low = std::min(low, p.y);
        run(s, b, 200, out, low + 150);
        for (const Vec& p : s.joints()) assert(p.y >= low + 150);
        assert(depth(s, b) < 6);
        run(s, b, 200, out);
        assert(lean(s) < 12);
    }
    { // a jacket worn as a piece (slot 1) over a body that has it too: the piece's is the one that is drawn; a skirt only the body has stays its
        const std::vector<Held> held = {{7, 400, 10}, {7, 401, 11}, {7, 500, 12}, {7, 0x01000190, 13}, {7, 0x01000191, 14}, {9, 400, 15}};
        const auto by = by_piece(held);
        assert(by.size() == 3 && by.at({7, 0}) == (Links{{500, 12}}) && by.at({7, 1}) == (Links{{400, 13}, {401, 14}}) && by.at({9, 0}) == (Links{{400, 15}}));
    }
    { // the importer's block, whole, cut short, of another version; a piece of an outfit with half the chains
        const Coat c = skirt();
        std::vector<uint8_t> b = written(c);
        assert(block_size(b) == b.size());
        const auto r = read(b);
        assert(r && r->chains.size() == kChains && r->pieces.size() == 2 && r->beside == c.beside && r->thick == c.thick);
        assert(r->points.size() == c.points.size() && r->points[9].joint == c.points[9].joint && r->points[9].share == c.points[9].share);
        assert(r->chains[3].links[4].number == 419 && r->chains[3].links[4].loose == 600 && r->pieces[1].bones[1] == 2 && r->pieces[1].reach[3][5] == kThigh);
        for (size_t n : {size_t(0), size_t(8), size_t(40), b.size() - 1}) assert(!read(std::span(b).first(n)));
        std::vector<uint8_t> odd = b;
        odd[7] = 2;
        assert(block_size(odd) == 0 && !read(odd));
        odd = b, odd[b.size() - 8] = 0; // (a joint it has not)
        assert(!read(odd));
        std::vector<bool> kept(kChains, true);
        kept[0] = kept[5] = false;
        const Coat half = with_chains(c, kept);
        assert(half.chains.size() == 6 && half.beside.size() == 4 && half.chains[4].links[0].number == 430);
        assert(half.points.size() == (6 + 4) * (kLinks - 1)); // (the chains' own, and between those still side by side)
        Sheet s(half);
        Body legs;
        legs.hung.resize(6);
        run(s, legs, 200, out);
        assert(out.size() == 6 * kLinks && depth(s, legs) < 1 && lean(s) < 14);
        Coat one = with_chains(c, {true, false, false, false, false, false, false, false}); // (a belt's end alone)
        Sheet t(one);
        legs.hung.resize(1);
        run(t, legs, 200, out);
        assert(out.size() == kLinks && out[4].x.y < -.97f && std::fabs(out[4].y.x - 1) < .1f);
    }
    std::puts("coat_test: ok");
}
