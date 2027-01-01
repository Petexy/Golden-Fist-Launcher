#pragma once
// The tables a fighter's springs are moved by (title/spring_bones.cpp), for any number of swinging bones.
//
// A fighter on screen is one skeleton: the body's and those of everything worn (garments, hair, hat, accessories),
// each of which lists its extra bones (OPT<n>). For all of them together the title makes one block (sub_0398E3C8) of four
// tables one after another: a record of 80 bytes a bone, 384 bytes a capsule, and for each bone room for the numbers of
// the capsules it touches (4 bytes each) and for the bones it is tied to (32 each). It takes the number of bones as eight
// bits, (n + 4) & 0xFC: its own fighters list up to 90, and the most any of them can wear comes to 231. From 252 bones on
// the block is made for 256 fewer: the tables run over its end, and the fight reads a null address as it loads
// (sub_039904B0) or never finishes loading. An added fighter's body alone can list 163, and its own two pieces the same
// bones again.
//
// A bone's room in the last two tables is, as the title makes it, what all its spring files hold together (Geese in his
// own clothes with a balloon and long hair: 1,154 capsules and 184 ties, 10 KB a bone, 3.4 MB for 327 bones of the 60
// the resource manager has for a whole match). A bone gets those of its own entry in its own file and no others, 7 and 3
// there, so the larger blocks made here have room for the bone with the most.
#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace cafe::title::spring_bones {

constexpr uint32_t kTitleMost = 251; // extra bones the title's own count holds
constexpr uint32_t kBone = 80, kHead = 16, kTouched = 4, kTied = 32;

// What the bone with the most of them touches and is tied to; at least what the title keeps for one (1 and 6).
struct Widest {
    uint32_t touched = 1, tied = 6;
};

// One spring file more: `entries` of them, at(i) {the bone's number, the capsules it touches, its ties}. Two entries of
// one bone fill the same room.
template <class At> Widest widest(Widest so_far, uint32_t entries, At at) {
    std::unordered_map<uint32_t, Widest> bones;
    for (uint32_t i = 0; i < entries; ++i) {
        const auto [bone, touched, tied] = at(i);
        Widest& all = bones.try_emplace(bone, Widest{0, 0}).first->second;
        all.touched += touched, all.tied += tied;
        so_far = {std::max(so_far.touched, all.touched), std::max(so_far.tied, all.tied)};
    }
    return so_far;
}

// The block's tables, in bytes, in the order they lie in it.
struct Tables {
    uint32_t bones, capsules, touched, tied;
    constexpr uint32_t size() const { return bones + capsules + touched + tied; }
};

// `bones` extra bones, `capsules` the size of the capsules' table.
constexpr Tables tables(uint32_t bones, uint32_t capsules, Widest most) {
    const uint32_t n = (bones + 4) & ~3u;
    return {n * kBone + kHead, capsules, n * most.touched * kTouched, n * most.tied * kTied};
}

} // namespace cafe::title::spring_bones
