// The room each fighter takes on the select screen and on the VS screen
// (select_models.cpp), and how far apart two of them have to stand so that
// nothing of them goes through the other: measured on their skins, all poses
// they stand there in together. docs/ARCHITECTURE.md, "Fighters as models on
// the select screen".
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace cafe::title::select_room {

// How far his skin goes, about the place his chest is at (mm): x towards the
// other team, y up from the floor, z to the camera. By cells of the two other
// directions: `inward` by y and z, `front` and `back` by x and y.
class Shape {
public:
    static constexpr int kCell = 40, kAcross = 128, kUp = 72, kDeep = 128; // (5 m across and deep, 2.9 m up)
    static constexpr int16_t kNone = -20000;

    Shape() : inward_(kUp * kDeep, kNone), front_(kAcross * kUp, kNone), back_(kAcross * kUp, kNone) {}

    bool empty() const { return empty_; }

    // A point of the skin. (It counts for the cells around as well: the
    // points are about a cell apart.)
    void add(float x, float y, float z) {
        const int i = cell(x, kAcross), j = static_cast<int>(y) / kCell, k = cell(z, kDeep);
        if (i < 1 || i >= kAcross - 1 || y < 0 || j >= kUp || k < 1 || k >= kDeep - 1) return; // (what is kept below the floor is not there)
        empty_ = false;
        const auto most = [](int16_t& has, float value) { has = std::max(has, static_cast<int16_t>(value)); };
        for (int up = std::max(j - 1, 0); up <= std::min(j + 1, kUp - 1); ++up)
            for (int by = -1; by <= 1; ++by) {
                most(inward_[up * kDeep + k + by], x);
                most(front_[(i + by) * kUp + up], z);
                most(back_[(i + by) * kUp + up], -z);
            }
    }

    void add(const Shape& other) {
        if (other.empty_) return;
        empty_ = false;
        const auto most = [](std::vector<int16_t>& has, const std::vector<int16_t>& more) {
            for (size_t i = 0; i < has.size(); ++i) has[i] = std::max(has[i], more[i]);
        };
        most(inward_, other.inward_), most(front_, other.front_), most(back_, other.back_);
    }

    // How far he reaches to the other team at most.
    float reach() const { return empty_ ? 0.0f : *std::max_element(inward_.begin(), inward_.end()); }

    // How far apart the chests of two who face each other have to be across,
    // the second one `further` from the camera and `higher` than the first.
    friend float apart(const Shape& a, const Shape& b, float further, float higher) {
        const int dz = cells(further), dy = cells(higher);
        int most = kNone;
        for (int up = std::max(0, dy); up < std::min(kUp, kUp + dy); ++up)
            for (int k = std::max(0, -dz); k < std::min(kDeep, kDeep - dz); ++k)
                most = std::max(most, a.inward_[up * kDeep + k] + b.inward_[(up - dy) * kDeep + k + dz]);
        return static_cast<float>(most < kNone / 2 ? kNone : most);
    }

    // How far behind `near` the chest of `far` has to be, who stands `higher`.
    // Of the same team: `out` further from the other team than `near`; of the
    // other one: `out` across from him, face to face.
    friend float behind(const Shape& near, const Shape& far, float out, float higher, bool face_to_face) {
        const int dx = cells(out), dy = cells(higher);
        int most = kNone;
        for (int i = 0; i < kAcross; ++i) {
            const int k = face_to_face ? kAcross - 1 + dx - i : i + dx;
            if (k < 0 || k >= kAcross) continue;
            for (int up = std::max(0, dy); up < std::min(kUp, kUp + dy); ++up) most = std::max(most, near.back_[i * kUp + up] + far.front_[k * kUp + up - dy]);
        }
        return static_cast<float>(most < kNone / 2 ? kNone : most);
    }

private:
    static int cell(float at, int count) { return static_cast<int>(at + static_cast<float>(count * kCell / 2)) / kCell; }
    static int cells(float way) { return static_cast<int>(way + (way < 0 ? -kCell / 2 : kCell / 2)) / kCell; }

    bool empty_ = true;
    std::vector<int16_t> inward_, front_, back_;
};

// A fighter as he is placed: his shape, how much further back and higher than
// others he stands for his size.
struct One {
    const Shape* shape = nullptr; // (none: nobody there)
    float back = 0, up = 0;
    bool beside_art = false; // the art of his partner, who is still being chosen, is there: it would cover him further out
};
struct Place {
    float x = 0, z = 0; // from the picture's middle outwards; to the camera
};

// The picture: how far the camera is from the first ones' line, and half its
// width there (16:9; a wider one shows more at the sides).
struct Picture {
    float far = 0, half = 0;
    float wide(float z) const { return half * (far - z) / far; } // half its width at z
};

// Where they stand: the first of a team between kFirst's two shares of half
// the picture from its middle, as near as the two let each other (one beside
// an art as far in as it gets, and the other one makes the room); if that is
// not enough, the one who reaches further goes back. The second at about
// kSecond, behind the first and as far as those two need, or a little further
// out or in where that brings him nearer.
constexpr float kFirst[2] = {0.335f, 0.5f}, kSecond = 0.725f, kBehind = -750, kGap = 50;
constexpr float kFurthest = -5000; // (as far as the lamps reach: gpu::studio::Light::kBehind)

using Four = std::array<One, 4>;      // by slot: bit 0 the side, bit 1 the second
using Places = std::array<Place, 4>;

// How much further from the camera the one in `far` has to go so that nothing
// of him goes through the one in `near`, who is nearer to it (0: they are
// clear of each other, side by side or one behind the other).
inline float lacks(const Four& four, const Places& to, uint32_t near, uint32_t far) {
    const One &a = four[near], &b = four[far];
    if (!a.shape || !b.shape) return 0;
    const bool face_to_face = ((near ^ far) & 1) != 0;
    const float up = b.up - a.up, ahead = to[near].z - to[far].z;
    if (face_to_face && to[near].x + to[far].x >= apart(*a.shape, *b.shape, ahead, up) + kGap) return 0;
    const float out = face_to_face ? to[near].x + to[far].x : to[far].x - to[near].x;
    return std::max(0.0f, behind(*a.shape, *b.shape, out, up, face_to_face) + kGap - ahead);
}

// The one in `slot` goes back, on the way the camera sees him on, until he is
// clear of all of `others` (a bit each) who are nearer; at most to `limit`.
inline void goes_back(const Four& four, Places& to, uint32_t slot, uint32_t others, float limit, const Picture& picture) {
    const float share = to[slot].x / picture.wide(to[slot].z);
    for (int i = 0; i < 60 && to[slot].z > limit; ++i) {
        float needs = 0;
        for (uint32_t other = 0; other < 4; ++other)
            if (other != slot && (others >> other & 1) && to[other].z >= to[slot].z) needs = std::max(needs, lacks(four, to, other, slot));
        if (needs <= 0) break;
        to[slot].z = std::max(limit, to[slot].z - std::clamp(needs, 20.0f, 120.0f)); // (he goes outwards with it, and may need less there)
        to[slot].x = share * picture.wide(to[slot].z);
    }
}

// Everybody clear of everybody who is nearer, by going back `most` at most.
inline void make_room(const Four& four, Places& to, float most, const Picture& picture) {
    std::array<uint32_t, 4> order = {0, 1, 2, 3};
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return to[a].z > to[b].z; });
    for (uint32_t i = 1, before = 1u << order[0]; i < 4; before |= 1u << order[i++]) goes_back(four, to, order[i], before, std::max(to[order[i]].z - most, kFurthest), picture);
}

inline Places places(const Four& four, const Picture& picture) {
    Places to;
    for (uint32_t slot = 0; slot < 4; ++slot) to[slot].z = (slot >> 1 ? kBehind : 0) - four[slot].back;
    float share[2] = {kFirst[0], kFirst[0]};
    if (four[0].shape && four[1].shape)
        for (int i = 0; i < 12; ++i) {
            const float needs = apart(*four[0].shape, *four[1].shape, to[0].z - to[1].z, four[1].up - four[0].up) + kGap;
            float has = 0, wide = 0; // (those who can stand further out share what is missing)
            for (uint32_t slot : {0u, 1u}) (four[slot].beside_art ? has : wide) += picture.wide(to[slot].z) * (four[slot].beside_art ? kFirst[0] : 1);
            const float out = wide > 0 ? (needs - has) / wide : 0;
            for (uint32_t slot : {0u, 1u}) share[slot] = four[slot].beside_art ? kFirst[0] : std::clamp(out, kFirst[0], kFirst[1]);
            if (wide > 0 ? out <= kFirst[1] : needs <= has) break;
            to[four[0].shape->reach() > four[1].shape->reach() ? 0 : 1].z -= 150;
        }
    for (uint32_t slot : {0u, 1u}) to[slot].x = share[slot] * picture.wide(to[slot].z);
    for (uint32_t slot : {2u, 3u}) { // where he is nearest
        const Place at = to[slot];
        float least = 1e9f;
        Place best;
        for (const float aside : {0.0f, 0.02f, -0.02f, 0.04f, -0.04f, 0.06f, -0.06f}) {
            to[slot] = {(kSecond + aside) * picture.wide(at.z), at.z};
            goes_back(four, to, slot, 1u << (slot - 2), kFurthest, picture);
            const float costs = at.z - to[slot].z + 6000 * std::max(aside, -aside);
            if (costs < least) least = costs, best = to[slot];
        }
        to[slot] = best;
    }
    make_room(four, to, -kFurthest, picture);
    return to;
}

// ... and the one in `slot` while he shows himself, `four` with how far he
// goes with that: far enough from where the others stand, within limits (he
// comes to his own place with the way into his stance). Beside an art he only
// goes back. Who stands behind him makes room for that long (make_room with
// kBackwards).
constexpr float kOutwards = 0.1f, kBackwards = 900, kBackBesideArt = 1500;
inline Place shows_at(const Four& four, Places to, uint32_t slot, const Picture& picture) {
    const Place own = to[slot];
    const uint32_t other = slot ^ 1;
    if (slot < 2 && four[slot].shape && four[other].shape && !four[slot].beside_art) {
        const float needs = apart(*four[other].shape, *four[slot].shape, to[other].z - to[slot].z, four[slot].up - four[other].up) + kGap - to[other].x;
        to[slot].x = std::clamp(needs, own.x, std::max(own.x, (kFirst[1] + kOutwards) * picture.wide(own.z)));
    }
    goes_back(four, to, slot, 15, std::max(own.z - (four[slot].beside_art ? kBackBesideArt : kBackwards), kFurthest), picture);
    return to[slot];
}

// A name on the VS screen, in the picture (of 1280): from its middle outwards.
struct Name {
    float at = 0, wide = 0, to = 0; // its middle as the movie has it; how wide its letters are (0: there is none); where it is to be: over his head
};

// The names of a team's first and second are not over each other: each gives
// way by half of what they lack, within its half of the picture.
inline void names_apart(Name& first, Name& second) {
    constexpr float kLeast = 12, kMost = 620, kBetween = 14;
    const auto within = [](Name& name) { name.to = std::clamp(name.to, kLeast + name.wide / 2, std::max(kLeast + name.wide / 2, kMost - name.wide / 2)); };
    if (first.wide > 0) within(first);
    if (second.wide > 0) within(second);
    if (first.wide <= 0 || second.wide <= 0) return;
    const float apart = (first.wide + second.wide) / 2 + kBetween, lack = apart - (second.to - first.to);
    if (lack <= 0) return;
    second.to += lack / 2;
    within(second);
    first.to = second.to - apart;
    within(first);
    second.to = std::max(second.to, first.to + apart);
}

} // namespace cafe::title::select_room
