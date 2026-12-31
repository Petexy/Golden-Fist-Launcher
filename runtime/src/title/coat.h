// Coats, jackets and skirts of added fighters: cloth that hangs by its
// weight and lies on the legs.
//
// The title swings cloth on chains of bones, each link by itself: it pulls a
// link towards where it was modelled, keeps it within angles of that and
// pushes its end out of ellipsoids round the legs. Nothing keeps the cloth
// between two chains, or between two joints of one, out of a leg, and
// nothing holds two chains together. Its own coats are cut and shaped for
// that. Tekken 7's and Tekken 8's are not (their games simulate the sheet
// itself, some 600 points of it): with room for the legs in the ellipsoids
// they stood out round the fighter like a bell, without it the legs came
// through (measured on Noctis's jacket over 5,500 steps of a fight's moves:
// no setting of the title's numbers does both).
//
// So those chains are one sheet here. Its points are the chains' joints; the
// distances between them are kept along each chain, across to the chains
// beside it and aslant, it bends only so far, it falls, and it is kept out
// of the body: points of the cloth as it is drawn, some 34 mm apart, not the
// joints (the drawn cloth is up to 20 mm off the lines between them, and
// that much of a thigh came through). The body is as thick as it is, not an
// ellipsoid: for each of its pieces (belly, hips, thighs,
// shins, feet) how far it reaches from its bone, all round, at twelve places
// along it, measured by the importer on the fighter's own clothes. What is
// inside goes out on the side of the leg where the cloth was modelled, swung
// with that leg: a knee that comes up fast lifts the cloth and never ends up
// in front of it.
//
// The importer (tools/characters/ttt2char/convert/coat.py) writes all this
// after the fighter's spring file; coats.cpp reads it and moves the bones.
// Nothing here knows of the title (tests/coat_test.cpp).
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace cafe::title::coat {

struct Vec {
    float x = 0, y = 0, z = 0;
};
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(Vec a) { return std::sqrt(dot(a, a)); }
inline Vec unit(Vec a) {
    const float l = length(a);
    return l > 1e-9f ? a * (1 / l) : Vec{};
}

// A bone: its axes and its place (mm).
struct Frame {
    Vec x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, at;
};
inline Vec turned(const Frame& f, Vec v) { return f.x * v.x + f.y * v.y + f.z * v.z; }
inline Vec put(const Frame& f, Vec v) { return turned(f, v) + f.at; }
inline Vec turned_back(const Frame& f, Vec v) { return {dot(f.x, v), dot(f.y, v), dot(f.z, v)}; }
inline Vec into(const Frame& f, Vec p) { return turned_back(f, p - f.at); }
inline Frame times(const Frame& a, const Frame& b) { return {turned(a, b.x), turned(a, b.y), turned(a, b.z), put(a, b.at)}; }
inline Frame into(const Frame& a, const Frame& b) { return {turned_back(a, b.x), turned_back(a, b.y), turned_back(a, b.z), into(a, b.at)}; }

constexpr int kSlices = 12, kAngles = 16;

// A piece of the body: along its own X axis from `from` to `to` (mm), at each
// slice its middle (about Y and Z) and how far it reaches from there. Its axes
// are its bone's, but for a foot, which lies across the shin's end, and for
// the part of a skirt between the legs that is skin, half way between them.
struct Piece {
    std::array<uint32_t, 2> bones{}; // (the same twice: it goes with that one)
    float from = 0, to = 0;
    std::array<std::array<float, 2>, kSlices> middle{};
    std::array<std::array<float, kAngles>, kSlices> reach{};
    Frame bind;    // as modelled
    std::array<Frame, 2> in_bones; // in either's axes
};

struct Link {
    uint32_t number = 0; // its bone's (OPT)
    float loose = 0;     // how far it may leave its place on the fighter (mm), as its own game has it
    Frame bind;
};

struct Chain {
    uint32_t parent = 0; // the bone it hangs from
    Frame parent_bind;
    std::vector<Link> links;
};

// A point of the drawn cloth: as modelled, and its skin: joints (counted
// through all chains; -1: none) and their shares. The rest is the hips'.
struct Point {
    Vec at;
    std::array<int, 4> joint{-1, -1, -1, -1};
    std::array<float, 4> share{};
};

struct Coat {
    float thick = 0;   // kept from the body (mm)
    Vec axis;          // the fighter's middle as modelled: the cloth's outer side is away from the upright line there (middles())
    std::vector<Piece> pieces;
    std::vector<Chain> chains;
    std::vector<std::array<uint32_t, 2>> beside; // chains side by side
    std::vector<Point> points;
};

// A fighter's links as the title has them: the body part, the number (in its
// top byte the slot of the worn piece the link came with, 0: the body's own)
// and where it is.
struct Held {
    uint32_t part, number, at;
};
using Links = std::map<uint32_t, uint32_t>; // number -> where
// The links of each piece, by {part, slot}. What a worn piece brings, the body
// has as well (its file is the whole costume's), and only the piece's is
// drawn: the body's is left out.
inline std::map<std::array<uint32_t, 2>, Links> by_piece(std::span<const Held> held) {
    std::map<std::array<uint32_t, 2>, Links> out;
    for (const Held& l : held) out[{l.part, l.number >> 24}][l.number & 0xFFFFFF] = l.at;
    for (const auto& [where, links] : out) {
        if (where[1] == 0) continue;
        const auto body = out.find({where[0], 0});
        for (auto l = links.begin(); body != out.end() && l != links.end(); ++l) body->second.erase(l->first);
    }
    return out;
}

// What the cloth is like; all per step of a 60th of a second.
struct Cloth {
    float gravity = 5.4f;            // mm (twice the world's: a fight's moves are as much quicker)
    float keep = 0.87f;              // of its way, the rest is the air's,
    float along = 0.7f;              // which goes this much with the fighter (in still air a coat trailed behind a mere walk)
    float rest = 0.05f;              // of the way back to how it was modelled, where it may leave that by a metre; more
                                     // the less it may (where a jacket's skirt begins, it keeps its shape)
    float falls = 1;                 // and how much of the way from there to straight down it has turned, per metre
    float wide = 1.2f, narrow = 0.75f; // how far a stretch across it can be pulled and pushed together, and how much of
    float gives = 0.6f;              // what is wider it takes back at once (a narrow skirt round legs wide apart has to
                                     // give; but with .3, and .03 of rest, a front panel that a kick threw back over its
                                     // neighbour stayed there for seconds, the neighbour drawn out wide)
    float stiff = 0.3f, bends = 0.8f, turns = 0.98f; // over two stretches down a chain, and over two across: this share of the
                                     // way back to no less than that (nothing is folded flat; with .98 down a chain it could
                                     // not lie round a thigh, which came through; with .7 across a panel stayed folded over)
    float grip = 0.3f;               // it takes this share of the way of the body under it
    float side = 0.6f;               // how much of its way out of the body is towards the side it was modelled on
    // On legs that keep still a point goes this much of its way out in a round (its neighbours push the same joints), and
    // where it is drawn off its joints' line is this much of what it was half a step ago (its own push has just turned
    // them). With 1 and 0 a coat shook for ever on legs that stood still; but quick legs came through with these, so the
    // quicker he is (mm a step: quickest(); from `moving` + a quarter on) the nearer it is to those.
    float push = 0.8f, lags = 0.8f, moving = 15;
    float gets = 0.7f;               // a chain that gets less far than this of the way it makes is held back: settle()
    int steps = 2, rounds = 4;
};

// The importer's block: big-endian, from its magic on. Nothing when it is
// not one or not whole.
constexpr uint32_t kMagic = 0x434F4154, kVersion = 1; // "COAT"
class Reader {
public:
    explicit Reader(std::span<const uint8_t> b) : b_(b) {}
    uint32_t word() {
        if (at_ + 4 > b_.size()) { good_ = false; return 0; }
        const uint8_t* p = b_.data() + at_;
        at_ += 4;
        return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
    }
    float number() {
        const float v = std::bit_cast<float>(word());
        if (!(std::fabs(v) < 1e6f)) good_ = false;
        return v;
    }
    Vec vec() {
        const float x = number(), y = number(), z = number();
        return {x, y, z};
    }
    Frame frame() {
        const Vec x = vec(), y = vec(), z = vec(), at = vec();
        return {x, y, z, at};
    }
    uint32_t count(uint32_t most) {
        const uint32_t n = word();
        if (n > most) good_ = false;
        return good_ ? n : 0;
    }
    bool good() const { return good_; }

private:
    std::span<const uint8_t> b_;
    size_t at_ = 0;
    bool good_ = true;
};

// How long a block says it is, or 0 (b: at least its first twelve bytes).
inline uint32_t block_size(std::span<const uint8_t> b) {
    Reader r(b);
    const uint32_t magic = r.word(), version = r.word(), size = r.word();
    return r.good() && magic == kMagic && version == kVersion && size >= 12 && size < 1u << 20 ? size : 0;
}

inline std::optional<Coat> read(std::span<const uint8_t> b) {
    const uint32_t size = block_size(b);
    if (size == 0 || size > b.size()) return {};
    Reader r(b.subspan(12, size - 12));
    Coat c;
    c.thick = r.number(), c.axis = r.vec();
    c.pieces.resize(r.count(32));
    for (Piece& p : c.pieces) {
        p.bones = {r.word(), r.word()}, p.from = r.number(), p.to = r.number();
        for (auto& m : p.middle) for (float& v : m) v = r.number();
        for (auto& m : p.reach) for (float& v : m) v = r.number();
        p.bind = r.frame(), p.in_bones = {r.frame(), r.frame()};
        if (!(p.to > p.from)) return {};
    }
    c.chains.resize(r.count(100));
    for (Chain& a : c.chains) {
        a.parent = r.word(), a.parent_bind = r.frame();
        a.links.resize(r.count(100));
        for (Link& l : a.links) l.number = r.word(), l.loose = r.number(), l.bind = r.frame();
        if (a.links.size() < 2) return {};
    }
    c.beside.resize(r.count(1000));
    for (auto& s : c.beside) {
        s = {r.word(), r.word()};
        if (s[0] >= c.chains.size() || s[1] >= c.chains.size() || s[0] == s[1]) return {};
    }
    c.points.resize(r.count(10000));
    int joints = 0;
    for (const Chain& a : c.chains) joints += static_cast<int>(a.links.size());
    for (Point& p : c.points) {
        p.at = r.vec();
        for (int k = 0; k < 4; ++k) p.joint[k] = static_cast<int>(r.word()), p.share[k] = r.number();
        for (int k : p.joint) if (k < -1 || k >= joints) return {};
    }
    if (!r.good() || c.chains.empty()) return {};
    return c;
}

// The coat without the chains not in `kept` (a piece of an outfit has only
// some of them).
inline Coat with_chains(const Coat& c, const std::vector<bool>& kept) {
    Coat out;
    out.thick = c.thick, out.axis = c.axis, out.pieces = c.pieces;
    std::vector<uint32_t> number(c.chains.size(), UINT32_MAX);
    for (size_t a = 0; a < c.chains.size(); ++a) if (kept[a]) number[a] = static_cast<uint32_t>(out.chains.size()), out.chains.push_back(c.chains[a]);
    for (const auto& [a, b] : c.beside) if (kept[a] && kept[b]) out.beside.push_back({number[a], number[b]});
    std::vector<int> joint;
    int next = 0;
    for (size_t a = 0; a < c.chains.size(); ++a)
        for (size_t j = 0; j < c.chains[a].links.size(); ++j) joint.push_back(kept[a] ? next++ : -1);
    for (Point p : c.points) {
        bool whole = true;
        for (int& k : p.joint) if (k >= 0) k = joint[k], whole &= k >= 0;
        if (whole) out.points.push_back(p);
    }
    return out;
}

class Sheet {
public:
    explicit Sheet(Coat c, Cloth t = {}) : c_(std::move(c)), t_(t) {
        const std::vector<Vec> middle = middles();
        for (const Chain& a : c_.chains) {
            const int chain = static_cast<int>(first_.size());
            first_.push_back(static_cast<int>(rest_.size()));
            Vec out;
            for (const Link& l : a.links) out = out + (l.bind.at - middle[static_cast<size_t>(chain)]);
            out.y = 0;
            out_.push_back(unit(out));
            for (const Link& l : a.links) {
                rest_.push_back(l.bind.at);
                loose_.push_back(l.loose);
                chain_.push_back(chain);
            }
        }
        const size_t n = rest_.size();
        const auto size = [&](size_t a) { return static_cast<int>(c_.chains[a].links.size()); };
        for (size_t a = 0; a < c_.chains.size(); ++a)
            for (int j = 1; j < size(a); ++j) {
                const int i = first_[a] + j;
                along_.push_back(stretch(i - 1, i));
                if (j > 1) over_.push_back(stretch(i - 2, i));
            }
        sew();
        for (size_t u = 0; u < c_.beside.size(); ++u) // (the chains on either side of one)
            for (size_t w = u + 1; w < c_.beside.size(); ++w)
                for (int s : {0, 1})
                    for (int z : {0, 1}) {
                        if (c_.beside[u][s] != c_.beside[w][z]) continue;
                        const uint32_t a = c_.beside[u][1 - s], b = c_.beside[w][1 - z];
                        for (int j = 1; a != b && j < std::min(size(a), size(b)) && j <= std::min(sewn_[u], sewn_[w]); ++j) around_.push_back(stretch(first_[a] + j, first_[b] + j));
                    }
        for (size_t u = 0; u < c_.beside.size(); ++u) {
            const auto [a, b] = c_.beside[u];
            const int na = size(a), nb = size(b), fa = first_[a], fb = first_[b];
            const auto of_a = [&](int j) { return fa + std::min(j, na - 1); };
            const auto of_b = [&](int j) { return fb + std::min(j, nb - 1); };
            for (int j = 1; j < std::max(na, nb) && j <= sewn_[u]; ++j) {
                across_.push_back(stretch(of_a(j), of_b(j)));
                across_.push_back(stretch(of_a(j - 1), of_b(j)));
                across_.push_back(stretch(of_b(j - 1), of_a(j)));
            }
        }
        for (size_t a = 0; a < c_.chains.size(); ++a)
            for (int j = 0; j < size(a); ++j) lies_.push_back(into(surface(a, j, rest_, {}), c_.chains[a].links[j].bind));
        for (const Point& p : c_.points) {
            if (p.joint[0] < 0) continue;
            const Spot s = spot(p);
            float moves = 0;
            for (int k = 0; k < s.of; ++k) if (!held(s.at[k])) moves += s.share[k];
            if (moves >= kMoves) spots_.push_back(s);
        }
        for (const Piece& q : c_.pieces) {
            float off = 0;
            for (const auto& m : q.middle) off = std::max({off, std::fabs(m[0]), std::fabs(m[1])});
            off_.push_back(off);
            float most = 0;
            for (const auto& slice : q.reach) most = std::max(most, *std::max_element(slice.begin(), slice.end()));
            most_.push_back(most + c_.thick);
        }
        for (const Piece& q : c_.pieces) foot_.push_back(std::fabs(q.bind.x.y) < .7f);
        p_ = goal_ = rest_;
        for (const Piece& q : c_.pieces)
            for (const Spot& s : spots_) off_by_.push_back(room(q, into(q.bind, s.rest)));
        went_.resize(n), path_.resize(n), free_.assign(c_.chains.size(), 1.0f), v_.resize(n), falls_.resize(n), goes_.resize(n), touch_.resize(n), on_.resize(n), drawn_.resize(n);
    }

    const Coat& coat() const { return c_; }

    // One step: the bones the chains hang from and the pieces' bones now, two of each; the
    // chains' bones, one after another, come out (none while those have no
    // pose). floor: how high it lies; the cloth of one who lies there spreads on it.
    void step(std::span<const Frame> parents, std::span<const Frame> bones, std::vector<Frame>& out, float floor = kNoFloor) {
        const size_t n = rest_.size();
        floor_ = floor;
        const auto there = [](const Frame& f) { return std::fabs(f.at.x) + std::fabs(f.at.y) + std::fabs(f.at.z) < 1e6f && std::fabs(dot(f.x, f.x) + dot(f.y, f.y) + dot(f.z, f.z) - 3) < .1f; };
        if (!std::all_of(parents.begin(), parents.end(), there) || !std::all_of(bones.begin(), bones.end(), there)) {
            live_ = false, out.clear(); // (a skeleton that has no pose yet)
            return;
        }
        auto& body = now_;
        body.resize(c_.pieces.size());
        for (size_t q = 0; q < body.size(); ++q) {
            const Piece& p = c_.pieces[q];
            body[q] = times(bones[2 * q], p.in_bones[0]);
            if (p.bones[1] != p.bones[0]) body[q] = between(body[q], times(bones[2 * q + 1], p.in_bones[1]), .5f);
        }
        auto& hung = hung_;
        hung.resize(parents.size());
        for (size_t a = 0; a < parents.size(); ++a) {
            const Frame& b = c_.chains[a].parent_bind;
            hung[a] = times(parents[a], into(b, Frame{}));
        }
        for (size_t i = 0; i < n; ++i) goal_[i] = put(hung[chain_[i]], rest_[i]);
        const float went = length(goal_[0] - was_);
        bool fresh = !live_ || went > kJump || (went > kPlaced && moved_ < kStill);
        moved_ = went;
        for (const Vec& p : p_) fresh |= !(std::fabs(p.x) + std::fabs(p.y) + std::fabs(p.z) < 1e7f);
        was_ = goal_[0], live_ = true;
        if (fresh) { // (a round starts, a fighter is set elsewhere: it hangs already)
            p_ = goal_, body_ = body;
            std::fill(v_.begin(), v_.end(), Vec{});
            for (int i = 0; i < kSettles; ++i) move(body, i == 0);
            std::fill(v_.begin(), v_.end(), Vec{});
        }
        move(body);
        body_ = body;
        out.resize(n);
        for (size_t a = 0; a < c_.chains.size(); ++a)
            for (size_t j = 0; j < c_.chains[a].links.size(); ++j) {
                const size_t i = first_[a] + j;
                out[i] = times(surface(a, static_cast<int>(j), p_, hung[a]), lies_[i]);
                out[i].at = p_[i];
            }
    }

    const std::vector<Vec>& joints() const { return p_; }
    static constexpr float kNoFloor = -1e9f;

private:
    static constexpr float kJump = 800; // mm in one step: set elsewhere. Less than that a hit can do too, but not to one who
    static constexpr float kPlaced = 350, kStill = 10; // stood still the step before: he is put in his place (456 mm, from
                                        // another pose, on the loading screen: the legs went through the cloth, and a
                                        // panel of it stayed behind one)
    static constexpr int kSettles = 40;
    static constexpr float kDrawnOut = 1.05f, kFree = 1e6f;
    static constexpr float kMoves = .3f; // the share of a point's skin that has to be on joints that can move: with less it
                                         // is as good as sewn on, and pushed out step after step it threw them far off
    static constexpr float kNear = 50;  // mm: how far a point can come in half a step
    static constexpr float kRound = 45; // mm: a piece's ends are rounded over so much
    struct Stretch { int a, b; float l; };
    struct Spot { // a point of the drawn cloth
        Vec rest;                    // as modelled
        std::array<int, 4> skin;     // the joints it is drawn by (-1: none),
        std::array<Vec, 4> place;    // its place in the sheet's own frame at each
        std::array<float, 4> weight; // and their shares; the rest is the hips'
        std::array<int, 4> at{};     // the joints that move it (the ends of the links it is drawn along)
        std::array<float, 4> share{}; // and how much of their way it goes
        int of = 0;
        float sum = 0; // of the shares' squares. Of what it is pushed each joint takes share / sum; one that is held keeps
                       // its part, or a point near the seam would throw the next joint far out.
        Vec off, lies; // of the joints' shares: how it is drawn off their lines; the same in the hips' axes
    };

    // How far down two chains side by side are one cloth: to the last joint at which some of it is drawn by both. Below
    // that (two tails, the panels beside a slit) nothing holds one to the other.
    void sew() {
        sewn_.assign(c_.beside.size(), 0);
        for (size_t s = 0; s < c_.beside.size(); ++s) {
            const int most[2] = {static_cast<int>(c_.chains[c_.beside[s][0]].links.size()) - 1, static_cast<int>(c_.chains[c_.beside[s][1]].links.size()) - 1};
            for (const Point& p : c_.points) {
                int down[2] = {-1, -1};
                for (int k = 0; k < 4; ++k)
                    for (int z : {0, 1})
                        if (p.joint[k] >= 0 && p.share[k] > .05f && chain_[p.joint[k]] == static_cast<int>(c_.beside[s][z])) down[z] = std::max(down[z], p.joint[k] - first_[c_.beside[s][z]]);
                if (down[0] >= 0 && down[1] >= 0) sewn_[s] = std::max(sewn_[s], std::min(down[0], down[1]));
            }
            if (sewn_[s] == std::min(most[0], most[1])) sewn_[s] = std::max(most[0], most[1]);
        }
    }

    // By chain, what its cloth goes round: the fighter's middle, or, where the chains side by side close a ring, that
    // ring's (each leg of wide trousers).
    std::vector<Vec> middles() const {
        const size_t n = c_.chains.size();
        std::vector<size_t> piece(n), sides(n);
        for (size_t a = 0; a < n; ++a) piece[a] = a;
        for (const auto& [a, b] : c_.beside) {
            ++sides[a], ++sides[b];
            const size_t from = piece[a], to = piece[b];
            for (size_t& p : piece) if (p == from) p = to;
        }
        std::vector<Vec> out(n, c_.axis);
        for (size_t p = 0; p < n; ++p) {
            Vec sum;
            float joints = 0;
            bool ring = true;
            for (size_t a = 0; a < n; ++a) {
                if (piece[a] != p) continue;
                ring &= sides[a] >= 2;
                for (const Link& l : c_.chains[a].links) sum = sum + l.bind.at, ++joints;
            }
            if (joints == 0 || !ring) continue;
            for (size_t a = 0; a < n; ++a) if (piece[a] == p) out[a] = sum * (1 / joints);
        }
        return out;
    }

    Stretch stretch(int a, int b) const { return {a, b, length(rest_[a] - rest_[b])}; }
    bool held(size_t i) const { return static_cast<int>(i) == first_[chain_[i]]; }

    static Frame between(const Frame& a, const Frame& b, float t) {
        Frame f;
        f.x = unit(a.x * (1 - t) + b.x * t);
        const Vec y = a.y * (1 - t) + b.y * t;
        f.y = unit(y - f.x * dot(f.x, y));
        f.z = cross(f.x, f.y);
        f.at = a.at * (1 - t) + b.at * t;
        return f;
    }

    Spot spot(const Point& p) const {
        Spot s{.rest = p.at, .skin = p.joint, .place = {}, .weight = p.share, .off = {}, .lies = {}};
        std::vector<std::pair<int, float>> moves;
        const auto add = [&](int joint, float share) {
            for (auto& [i, v] : moves) if (i == joint) { v += share; return; }
            if (share > 0) moves.emplace_back(joint, share);
        };
        for (int k = 0; k < 4 && s.skin[k] >= 0; ++k) {
            const int i = s.skin[k], a = chain_[i], j = i - first_[a], last = static_cast<int>(c_.chains[a].links.size()) - 1;
            s.place[k] = put(lies_[i], into(c_.chains[a].links[j].bind, p.at));
            const int next = s.place[k].x > 0 ? j + 1 : j - 1;
            const float t = next < 0 || next > last ? 0.0f : std::min(std::fabs(s.place[k].x) / length(rest_[first_[a] + next] - rest_[i]), 1.0f);
            add(i, s.weight[k] * (1 - t)), add(first_[a] + std::clamp(next, 0, last), s.weight[k] * t);
        }
        std::sort(moves.begin(), moves.end(), [](auto& a, auto& b) { return a.second > b.second; });
        float held_by = 1;
        for (const auto& [i, v] : moves) {
            if (s.of == 4) break;
            s.at[s.of] = i, s.share[s.of++] = v, s.sum += v * v, held_by -= v;
        }
        s.sum += held_by * held_by;
        return s;
    }

    // v turned by the least that takes the direction a to b.
    static Vec swung(Vec a, Vec b, Vec v) {
        const Vec axis = cross(a, b);
        const float c = dot(a, b);
        return c > -.99f ? v * c + cross(axis, v) + axis * (dot(axis, v) / (1 + c)) : v;
    }
    Vec way_of(size_t q, int joint) const { return ways_[q * c_.chains.size() + chain_[joint]]; }

    // Where each joint is drawn back to: down its chain as modelled, each link turned towards straight down by how far it
    // may leave its place. (To the modelled place itself it was drawn harder than by its weight: tails modelled slanting,
    // on hips that lean, stood off slanting.)
    void hang() {
        home_ = goal_;
        for (size_t i = 0; i < home_.size(); ++i) {
            if (held(i)) continue;
            const Vec is = goal_[i] - goal_[i - 1];
            const float l = length(is), falls = std::min(t_.falls * loose_[i] / 1000, 1.0f);
            const Vec to = is * (1 - falls) + Vec{0, -l * falls, 0};
            if (const float d = length(to); d > l * .01f) home_[i] = home_[i - 1] + to * (l / d);
            else home_[i] = home_[i - 1] + is;
        }
    }

    void move(std::span<const Frame> body, bool first = false) {
        const size_t n = rest_.size();
        const float dt = 1.0f / static_cast<float>(t_.steps), keep = std::pow(t_.keep, dt);
        const std::vector<Vec> start = p_;
        hang();
        quick_ = quickest(start, body);
        const float still = std::clamp(1.25f - quick_ / t_.moving, 0.0f, 1.0f);
        push_ = 1 - (1 - t_.push) * still, lags_ = t_.lags * still;
        std::vector<Frame> now(body.size()), before(body.size());
        ways_.resize(body.size() * c_.chains.size());
        for (size_t q = 0; q < body.size(); ++q)
            for (size_t a = 0; a < c_.chains.size(); ++a)
                ways_[q * c_.chains.size() + a] = turned_back(body[q], swung(turned(hung_[a], c_.pieces[q].bind.x), body[q].x, turned(hung_[a], out_[a])));
        for (int s = 1; s <= t_.steps; ++s) {
            const float part = static_cast<float>(s) * dt;
            for (size_t q = 0; q < body.size(); ++q) before[q] = between(body_[q], body[q], part - dt), now[q] = between(body_[q], body[q], part);
            const std::vector<Vec> old = p_;
            for (size_t i = 0; i < n; ++i) {
                if (held(i)) { p_[i] = start[i] + (goal_[i] - start[i]) * part; continue; }
                const size_t hip = static_cast<size_t>(first_[chain_[i]]);
                const Vec air = (goal_[hip] - start[hip]) * t_.along;
                p_[i] = p_[i] + (v_[i] * keep + air * (1 - keep)) * dt + Vec{0, -t_.gravity * dt * dt, 0};
                p_[i] = p_[i] + (home_[i] - p_[i]) * (std::min(t_.rest * 1000 / std::max(loose_[i], 1.0f), 0.5f) * dt);
                falls_[i] = (p_[i] - old[i]) * static_cast<float>(t_.steps);
            }
            std::fill(on_.begin(), on_.end(), -1);
            look_round(now, first && s == 1);
            for (int r = 0; r < t_.rounds; ++r) {
                for (const Stretch& l : across_) hold(l, t_.narrow, kFree, 1), hold(l, 0, t_.wide, t_.gives);
                for (const Stretch& l : over_) hold(l, t_.bends, kFree, t_.stiff);
                for (const Stretch& l : around_) hold(l, t_.turns, kFree, t_.stiff);
                for (const Stretch& l : along_) hold(l, 1, 1, 1);
                for (size_t i = 0; i < n; ++i) {
                    if (held(i)) continue;
                    const Vec d = p_[i] - goal_[i];
                    if (const float far = length(d); far > loose_[i]) p_[i] = goal_[i] + d * (loose_[i] / far);
                }
                keep_out(now);
                for (size_t i = 0; i < n; ++i) if (!held(i)) p_[i].y = std::max(p_[i].y, floor_ + c_.thick);
            }
            for (const Stretch& l : along_) { // (from where it hangs down: no link drawn out, however quick the leg)
                const Vec d = p_[l.b] - p_[l.a];
                if (const float is = length(d); is > l.l * kDrawnOut) p_[l.b] = p_[l.a] + d * (l.l * kDrawnOut / is);
            }
            // What holds a joint can stop it or turn it, it can not make it quicker than it fell, but by moving itself: all
            // together no quicker, against what holds them, than they came. (The stretches and the legs can ask for what
            // can not be, and threw the joints from one end to the other, 300 mm a step, round legs that stood still.)
            float came = 0, goes_on = 0;
            for (size_t i = 0; i < n; ++i) {
                if (held(i)) { v_[i] = {}; continue; }
                const size_t hip = static_cast<size_t>(first_[chain_[i]]);
                goes_[i] = on_[i] < 0 ? goal_[hip] - start[hip] : (p_[i] - put(before[on_[i]], into(now[on_[i]], p_[i]))) * static_cast<float>(t_.steps);
                v_[i] = (p_[i] - old[i]) * static_cast<float>(t_.steps) - goes_[i];
                const Vec fell = falls_[i] - goes_[i];
                came += dot(fell, fell), goes_on += dot(v_[i], v_[i]);
            }
            const float slower = goes_on > came ? std::sqrt(came / goes_on) : 1.0f;
            for (size_t i = 0; i < n; ++i) {
                if (held(i)) continue;
                Vec slides = v_[i] * slower;
                // (what lies on the body goes with it, and being pushed out does not throw it off)
                if (on_[i] >= 0) {
                    const float off = dot(slides, touch_[i]);
                    slides = (slides - touch_[i] * off) * (1 - t_.grip) + touch_[i] * std::min(off, 0.0f);
                }
                v_[i] = goes_[i] + slides;
                if (p_[i].y <= floor_ + c_.thick + 1) v_[i].x *= 1 - t_.grip, v_[i].z *= 1 - t_.grip;
            }
        }
        settle(start, body);
    }

    // How quick the fighter is: how far the hips went in this step, or a leg's end against them.
    float quickest(const std::vector<Vec>& start, std::span<const Frame> body) const {
        float quick = length(goal_[0] - start[0]);
        for (size_t q = 0; q < body.size(); ++q)
            for (float x : {c_.pieces[q].from, c_.pieces[q].to}) {
                const Vec is = put(body[q], {x, 0, 0}), was = put(body_[q], {x, 0, 0});
                quick = std::max(quick, length(is - was - (goal_[0] - start[0])));
            }
        return quick;
    }

    // What goes to and fro on a body that keeps still comes to rest: a chain that gets nowhere by its way (its joints'
    // last steps, against what carries them, cancel each other) goes a smaller part of each step, until it does. Where
    // it comes to rest is the same; and a body that moves lets it go at once.
    void settle(const std::vector<Vec>& start, std::span<const Frame> body) {
        for (size_t a = 0; a < c_.chains.size(); ++a) {
            const size_t first = static_cast<size_t>(first_[a]), last = first + c_.chains[a].links.size();
            float far = 0, along = 0;
            const Vec hip = goal_[first] - start[first];
            for (size_t i = first + 1; i < last; ++i) {
                const Vec with = on_[i] < 0 ? start[i] + hip : put(body[on_[i]], into(body_[on_[i]], start[i]));
                goes_[i] = with;
                const Vec d = p_[i] - with;
                went_[i] = went_[i] * .75f + d * .25f, path_[i] = path_[i] * .75f + length(d) * .25f;
                far += length(went_[i]), along += path_[i];
            }
            const float n = static_cast<float>(last - first);
            free_[a] = along < .02f * n || far > along * t_.gets ? std::min(free_[a] * 1.5f, 1.0f) : free_[a] * .75f;
            free_[a] = std::max({free_[a], quick_ / 30, .05f});
            if (free_[a] >= 1) { free_[a] = 1; continue; }
            for (size_t i = first + 1; i < last; ++i) {
                p_[i] = goes_[i] + (p_[i] - goes_[i]) * free_[a];
                const Vec w = goes_[i] - start[i];
                v_[i] = w + (v_[i] - w) * free_[a];
            }
        }
    }

    void hold(const Stretch& l, float least, float most, float share) {
        const Vec d = p_[l.b] - p_[l.a];
        const float is = length(d), to = std::clamp(is, l.l * least, l.l * most);
        const float a = held(l.a) ? 0.0f : 1.0f, b = held(l.b) ? 0.0f : 1.0f;
        if (is < 1e-6f || is == to || a + b == 0) return;
        const Vec by = d * (share * (is - to) / is / (a + b));
        p_[l.a] = p_[l.a] + by * a, p_[l.b] = p_[l.b] - by * b;
    }

    // atan2(z, y) in turns, -.5 to .5, to a thousandth of one.
    static float turn_of(float y, float z) {
        const float a = std::fabs(y), b = std::fabs(z), most = std::max(a, b);
        if (most < 1e-9f) return 0;
        const float t = std::min(a, b) / most;
        float turn = t * (.125f + .0434f * (1 - t));
        if (b > a) turn = .25f - turn;
        if (y < 0) turn = .5f - turn;
        return z < 0 ? -turn : turn;
    }

    static float reach(const Piece& q, int slice, float t, float y, float z) {
        const float turn = (turn_of(y, z) + 1) * kAngles;
        const int i = static_cast<int>(turn), a = i % kAngles, b = (i + 1) % kAngles;
        const float f = turn - static_cast<float>(i);
        const auto at = [&](int s) { return q.reach[s][a] * (1 - f) + q.reach[s][b] * f; };
        return at(slice) * (1 - t) + at(slice + 1) * t;
    }

    // Where along the piece x is: the slice before it, how far on to the next.
    static std::pair<int, float> slice_of(const Piece& q, float x) {
        const float along = std::clamp((x - q.from) / (q.to - q.from), 0.0f, 1.0f) * (kSlices - 1);
        const int s = std::min(static_cast<int>(along), kSlices - 2);
        return {s, along - static_cast<float>(s)};
    }
    static float rounded(float over) { return over <= 0 ? 1.0f : std::sqrt(1 - over * over / (kRound * kRound)); }

    // How far from the piece a point of the cloth stays: as far as the cloth is to be, or as it was modelled (l, in the
    // piece's axes) where that is nearer. A pocket's flap or a belt is that near, and a sheet of straight stretches is
    // a little inside the round cloth drawn on it: held off by more it would never rest.
    float room(const Piece& q, Vec l) const {
        const float over = std::max(q.from - l.x, l.x - q.to);
        if (!(over < .9f * kRound)) return c_.thick;
        const auto [s, t] = slice_of(q, l.x);
        const float y = l.y - (q.middle[s][0] * (1 - t) + q.middle[s + 1][0] * t), z = l.z - (q.middle[s][1] * (1 - t) + q.middle[s + 1][1] * t);
        return std::min(std::sqrt(y * y + z * z) / rounded(over) - reach(q, s, t, y, z), c_.thick);
    }

    // Whether p is in the piece (its bone now: f), and the way out of it: straight from its middle, or across it
    // where that is not the side `way` (the bone's axes) of it, the cloth's.
    bool inside(size_t piece, const Frame& f, const Spot& spot, float room, Vec p, Vec& by) const {
        const Piece& q = c_.pieces[piece];
        const Vec l = into(f, p);
        const float over = std::max(q.from - l.x, l.x - q.to);
        if (!(over < kRound)) return false;
        const auto [s, t] = slice_of(q, l.x);
        const float y = l.y - (q.middle[s][0] * (1 - t) + q.middle[s + 1][0] * t), z = l.z - (q.middle[s][1] * (1 - t) + q.middle[s + 1][1] * t);
        const float r = std::sqrt(y * y + z * z);
        if (!(r <= most_[piece])) return false;
        // How far out a place is, by how far beyond the piece's end: 1 on its surface, which closes round over an end.
        const auto out = [&, s = s, t = t](float at_y, float at_z, float beyond) {
            const float u = std::sqrt(at_y * at_y + at_z * at_z) / std::max(reach(q, s, t, at_y, at_z) + room, 1.0f), v = std::max(beyond, 0.0f) / kRound;
            return std::sqrt(u * u + v * v);
        };
        if (out(y, z, over) >= 1) return false;
        const float full = std::max(reach(q, s, t, y, z) + room, 1.0f), beyond = std::max(over, 0.0f) / kRound;
        const bool foot = foot_[piece];
        Vec to = r > 1e-3f ? Vec{0, y / r, z / r} : Vec{};
        Vec way;
        for (int k = 0; k < spot.of; ++k) way = way + way_of(piece, spot.at[k]) * spot.share[k];
        // (it turns from the one to the other evenly: where it switched, a point on that line went out now here, now there.
        // Off a foot, and over an end, it goes the nearest way: the hem behind a heel was thrown across it)
        const float flat = std::sqrt(way.y * way.y + way.z * way.z), known = std::clamp(flat / .2f - .5f, 0.0f, 1.0f);
        const Vec side = flat > 1e-3f ? Vec{0, way.y / flat, way.z / flat} : Vec{};
        const float straight = std::clamp(dot(to, side) + .5f, 0.0f, 1.0f) * (1 - t_.side), aside = foot ? 0.0f : known * (1 - straight) * (1 - beyond);
        to = unit(to * (1 - aside) + side * aside);
        const float end = q.from - l.x > l.x - q.to ? -1.0f : 1.0f;
        Vec d = beyond > 0 ? unit(Vec{end * beyond / kRound, to.y * r / (full * full), to.z * r / (full * full)}) : to;
        if (d.x == 0 && d.y == 0 && d.z == 0) return false;
        const float scale = 1 / (std::fabs(d.x) / kRound + std::sqrt(1 - std::min(d.x * d.x, 1.0f)) / full);
        float go = 0;
        for (int i = 0; i < 16; ++i) {
            const float is = out(y + d.y * go, z + d.z * go, over + end * d.x * go);
            if (is > .999f) break;
            go += (1 - is) * scale;
        }
        if (foot && beyond == 0) {
            const float by_end = kRound * std::sqrt(1 - std::min(r * r / (full * full), 1.0f)) - over;
            if (by_end < go) d = {end, 0, 0}, go = by_end;
        }
        by = turned(f, d * go);
        return true;
    }

    Vec at_joints(const Spot& s) const {
        Vec p;
        for (int k = 0; k < s.of; ++k) p = p + p_[s.at[k]] * s.share[k];
        return p;
    }
    Vec place(const Spot& s) const { return s.off + at_joints(s); }

    // The points that can reach each piece before the cloth moves on.
    void look_round(const std::vector<Frame>& now, bool first) {
        near_.clear(), places_.clear();
        for (size_t a = 0; a < c_.chains.size(); ++a)
            for (size_t j = 0; j < c_.chains[a].links.size(); ++j) drawn_[first_[a] + j] = surface(a, static_cast<int>(j), p_, hung_[a]);
        for (Spot& s : spots_) {
            Vec p;
            float rest = 1;
            for (int k = 0; k < 4 && s.skin[k] >= 0; ++k) p = p + put(drawn_[s.skin[k]], s.place[k]) * s.weight[k], rest -= s.weight[k];
            if (rest > 1e-3f) p = p + put(hung_[chain_[s.skin[0]]], s.rest) * rest;
            places_.push_back(p);
            // (it turns with the joints that its own push has just turned: taken anew each time, that went to and fro)
            const Frame& hips = hung_[chain_[s.skin[0]]];
            const Vec is = turned_back(hips, p - at_joints(s));
            s.lies = first ? is : s.lies * lags_ + is * (1 - lags_);
            s.off = turned(hips, s.lies);
        }
        for (size_t q = 0; q < c_.pieces.size(); ++q) {
            const Piece& piece = c_.pieces[q];
            const Frame& f = now[q];
            const float far = most_[q] + off_[q] + kNear, least = piece.from - kRound - kNear, most = piece.to + kRound + kNear;
            for (size_t s = 0; s < places_.size(); ++s) {
                const Vec d = places_[s] - f.at;
                const float x = dot(f.x, d);
                if (x < least || x > most || dot(d, d) - x * x > far * far) continue;
                near_.push_back({static_cast<uint16_t>(q), static_cast<uint16_t>(s)});
            }
        }
    }

    void keep_out(const std::vector<Frame>& now) {
        for (const auto& [q, n] : near_) {
            const Spot& s = spots_[n];
            Vec by;
            if (!inside(q, now[q], s, off_by_[q * spots_.size() + n], place(s), by)) continue;
            const Vec touch = unit(by);
            for (int k = 0; k < s.of; ++k) {
                const int i = s.at[k];
                if (held(i)) continue;
                p_[i] = p_[i] + by * (s.share[k] / s.sum * push_);
                on_[i] = q, touch_[i] = touch;
            }
        }
    }

    // The sheet's own frame at a joint: X down the chain, Y out of the cloth. A chain alone turns by the least that
    // takes it from where it hangs as modelled (hung: what it hangs from, against its bind).
    Frame surface(size_t a, int j, const std::vector<Vec>& p, const Frame& hung) const {
        const auto size = [&](uint32_t c) { return static_cast<int>(c_.chains[c].links.size()); };
        const int k = std::min(j, size(static_cast<uint32_t>(a)) - 2), i = first_[a] + k;
        const Vec outward = turned(hung, out_[a]);
        Frame f;
        f.at = p[first_[a] + j];
        f.x = unit(p[i + 1] - p[i]);
        Vec side;
        for (size_t s = 0; s < c_.beside.size(); ++s) {
            const auto [u, v] = c_.beside[s];
            if (u != a && v != a) continue;
            const uint32_t o = u == a ? v : u;
            const int h = std::min(k, std::max(sewn_[s] - 1, 0)), m = first_[a] + h; // (below a slit it faces as above it)
            const int o0 = first_[o] + std::min(h, size(o) - 1), o1 = first_[o] + std::min(h + 1, size(o) - 1);
            const Vec d = (p[o0] + p[o1]) * .5f - (p[m] + p[m + 1]) * .5f;
            side = side + unit(d) * (dot(rest_[o0] - rest_[m], cross(out_[a], Vec{0, -1, 0})) >= 0 ? 1.0f : -1.0f);
        }
        Vec y = length(side) > .1f ? cross(f.x, side) : Vec{};
        if (length(y) < .05f) {
            y = swung(unit(turned(hung, rest_[i + 1] - rest_[i])), f.x, outward);
        }
        y = y - f.x * dot(f.x, y);
        if (length(y) < 1e-3f) y = cross(f.x, std::fabs(f.x.x) < .9f ? Vec{1, 0, 0} : Vec{0, 1, 0});
        f.y = unit(y);
        f.z = cross(f.x, f.y);
        return f;
    }

    Coat c_;
    Cloth t_;
    std::vector<int> first_, chain_, on_;  // a chain's first joint; a joint's chain, the piece it lies on
    std::vector<int> sewn_;                // how far down (joints) two chains side by side are one cloth
    std::vector<Vec> rest_, out_;          // the joints as modelled; which way is out of the cloth at a chain
    std::vector<Vec> went_;
    std::vector<float> path_, free_;
    std::vector<Vec> falls_, goes_;        // how each would move if nothing held it, how what holds it moves
    std::vector<Vec> goal_, home_, p_, v_, touch_; // where they would be then, where they hang to, where they are, how they
                                                   // move, what holds them off
    std::vector<bool> foot_;               // the pieces that lie across: feet
    std::vector<float> loose_, most_, off_; // (how far each piece reaches at all, how far its middle is off its bone)
    std::vector<Stretch> along_, across_, over_, around_;
    std::vector<Spot> spots_;
    std::vector<Vec> places_;
    std::vector<float> off_by_;            // by piece and spot: how far from it that stays
    std::vector<std::pair<uint16_t, uint16_t>> near_; // (piece, spot)
    std::vector<Vec> ways_;                // by piece and chain: which way is out of the body, in the piece's axes
    std::vector<Frame> hung_;              // how what a chain hangs from has moved since it was modelled
    std::vector<Frame> lies_, drawn_;      // a bone in the sheet's own frame there; those frames now
    std::vector<Frame> now_, body_;        // the pieces now, and a step ago
    Vec was_;                              // the first of them that is held: where, and how far it went in the last step
    float moved_ = 0;
    float quick_ = 0, push_ = 1, lags_ = 0; // how quick the fighter is, and what that makes of `push` and `lags`
    float floor_ = kNoFloor;
    bool live_ = false;
};

} // namespace cafe::title::coat
