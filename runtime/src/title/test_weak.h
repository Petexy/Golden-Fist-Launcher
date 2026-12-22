#pragma once
// The developer switch TTT2_TEST_WEAK=<side>[:<select id>] (title/practice.cpp; off unless set), for test routes that
// must win, or lose, a match: the fighter that side (0: 1P's, 1: 2P's) has in play is left one point of health, so
// the next hit knocks it out; with an id, only while the other side's fighter in play is the one with that select id
// (so that a chosen member of a tag team lands the last hit).
//
// Not between rounds: there the title fills the health up again and ends the fighters' effects, and 7 frames later
// takes a Mokujin's effect files out for those of the next fighter he copies, with nothing of his left on them. Held
// at one point of health he was in rage again a frame after the clearing: his rage aura started anew, lost its file,
// and played on from freed memory until the game crashed, often at the next K.O., where the aura ends.
#include <cstdint>
#include <cstdlib>

namespace cafe::title::test_weak {

constexpr uint32_t kRoundState = 0x108A3C00; // u32: where a match is (sub_03A4BE20 runs it)

// From a round's K.O. to the next round's fight: 5 the K.O., 6 its replay, .. 14 the results, 3 the next round's
// start. (0..2: before the first round; 4: the fight; 21: Practice's.)
inline bool between_rounds(uint32_t round_state) { return round_state == 3 || (round_state >= 5 && round_state <= 14); }

struct Spec {
    int side = -1;             // whose fighter (-1: the switch is off)
    bool only_against = false; // only while `against` is the other side's fighter in play
    uint32_t against = 0;
};

inline Spec parse(const char* text) {
    Spec spec;
    if (!text || (text[0] != '0' && text[0] != '1')) return spec;
    spec.side = text[0] - '0';
    spec.only_against = text[1] == ':';
    if (spec.only_against) spec.against = static_cast<uint32_t>(std::strtoul(text + 2, nullptr, 10));
    return spec;
}

// Whether the side's fighter is taken down to one point of health now (`other`: the select id of the fighter against it).
inline bool applies(const Spec& spec, uint32_t round_state, uint32_t other, int health) {
    return spec.side >= 0 && !between_rounds(round_state) && (!spec.only_against || other == spec.against) && health > 1;
}

} // namespace cafe::title::test_weak
