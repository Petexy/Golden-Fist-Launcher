// TTT2_FIGHT_INPUT and TTT2_FIGHT_LOG: does a setting change a fight?
//
// Two runs get the same presses on the same battle frames however fast
// each runs (TTT2_FIGHT_INPUT, os/input.cpp: the GamePad's reads after n of
// the fighters' frames take frame n's buttons; only the frames the battle
// state runs count, title/practice.cpp, as the fighters' frame also runs on
// select screens) and write, after each of those frames, what decides the
// fight: per fighter in play its place
// (+0, +4, +8: x, y, z in millimetres, as float bits), health (+96) and its
// recoverable ceiling (+100), the move (+280: its hit level and active
// frames) and its frame (+212), the posture (+872), the frame's hit events
// (+1152), the buttons it took (+2032) and the pad's (+2052), and a hash of
// its whole player struct (10592 bytes, title/framedata.cpp) but for the
// heap addresses in it. A line starts with the frame's number, the
// GamePad reads made for it and the buttons the last one gave: one read a
// frame, with the buttons the presses name, shows the presses were frame
// locked. Lines that differ between two runs show where the fights part.
//
//   TTT2_FIGHT_LOG=path TTT2_FIGHT_INPUT="300:right/20,330:a,..." (with
//   TTT2_INPUT_SCRIPT's route into a fight; from the battle's first frame
//   on the route's own timed presses are left out, so a press the route
//   still needs there goes into TTT2_FIGHT_INPUT: the Practice routes'
//   last a, "225:a/6")
//   TTT2_FIGHT_DUMP=100,1000: the raw structs of those frames as well, to
//   find what two runs disagree on.
//   TTT2_FIGHT_SEED=n: the seed of the game's random numbers (below;
//   default 1), to try the fight with other draws.
// Two runs with the same setting agree on every line's named fields (Asuka
// against Law, Kazumi against Raven, Clive against Miary Zo, Lidia against
// Reina: 1550-2558 frames, seed fixed, below); their hashes can still part
// on an address the hash keeps (below).
//
// The game's random numbers: one generator (drand48's multiplier on 32
// bits, its state at (*0x1084FEBC) + 16), seeded from the clock (OSGetTick
// through the title's stub sub_06ED650C) as a mode starts; each battle's
// situation set-up (sub_039C2DB0) then takes the next of 64 seeds drawn
// from it. The fighters draw from it as their moves start (sub_0414FA10:
// +540, a move's variants), so with the clock's seed the same presses on the
// same frames could end in another move (Asuka's d/f+1+2 against the
// Practice dummy: either of two, run to run, in the same program), as they
// can on the Wii U. With TTT2_FIGHT_INPUT the seed is fixed instead, so
// that a replay repeats; players keep the clock's.

#include "title/fight_replay.h"

#include "cafe/input.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace cafe::title::fight_replay {
namespace {

constexpr uint32_t kPlayerSize = 10592;

// The struct's words, those that hold an address in the heap the title
// loads movesets and the like into (0x30000000-0x37FFFFFF) as 0: what is
// loaded where differs from run to run (loads finish in another order),
// not what the fight does (as floats those would be 5e-10 to 3e-5). Not
// every address is in that window: an added fighter's data can be loaded
// past it (Raven's and Miary Zo's moveset table, +3108 to +3272), and +392,
// which each fighter sets at some point in the fight (both to the same
// object), holds one at 0x13..: two runs' hashes then part on frames whose
// named fields are the same. (+540, which two runs used to disagree on
// from their first frame, is the random number the fighter's move drew as
// it started: the same with the seed fixed, below.)
uint64_t hash(const uint8_t* base, uint32_t at, uint32_t size) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (uint32_t i = 0; i < size; i += 4) {
        uint32_t word = ppc::ld32(base, at + i);
        if (word >= 0x30000000u && word < 0x38000000u) word = 0;
        for (int b = 0; b < 4; ++b) h = (h ^ ((word >> (8 * b)) & 0xFF)) * 0x100000001B3ull;
    }
    return h;
}

} // namespace

void fighters_frame(uint8_t* base, const uint32_t fighters[2]) {
    static const bool input = std::getenv("TTT2_FIGHT_INPUT") != nullptr;
    static std::FILE* log = [] {
        const char* path = std::getenv("TTT2_FIGHT_LOG");
        return path ? std::fopen(path, "w") : nullptr;
    }();
    if (!input && log == nullptr) return;
    static uint64_t frame = 0;
    ++frame; // (this one ran: the reads from now on are the next one's)
    uint32_t hold = 0;
    const uint32_t reads = os::set_fight_frame(frame, hold);
    if (log == nullptr) return;
    std::fprintf(log, "%llu reads %u hold %08X", static_cast<unsigned long long>(frame - 1), reads, hold);
    for (int side = 0; side < 2; ++side) {
        const uint32_t p = fighters[side];
        if (p == 0 || !guest_memory_committed(p, kPlayerSize)) {
            std::fprintf(log, " | -");
            continue;
        }
        const auto w = [&](uint32_t at) { return ppc::ld32(base, p + at); };
        // (The move by what it is, not where it was loaded: its hit level
        // and active frames, title/framedata.cpp.)
        const uint32_t move = w(280);
        const bool known = move != 0 && guest_memory_committed(move, 0x6C);
        const auto m = [&](uint32_t at) { return known ? ppc::ld32(base, move + at) : 0u; };
        std::fprintf(log,
                     " | %08X %08X %08X %08X hp %d/%d move %08X:%u-%u %u posture %u events %08X buttons %08X pad %08X "
                     "all %016llx",
                     p, w(0), w(4), w(8), static_cast<int16_t>(ppc::ld16(base, p + 96)),
                     static_cast<int16_t>(ppc::ld16(base, p + 100)), m(0x10), m(0x64), m(0x68), w(212), w(872) & 0xFF,
                     w(1152), w(2032), w(2052), static_cast<unsigned long long>(hash(base, p, kPlayerSize)));
    }
    std::fputc('\n', log);
    if (frame % 60 == 0) std::fflush(log);
    // TTT2_FIGHT_DUMP=frame,...: the player structs of those frames, raw, as
    // TTT2_FIGHT_LOG.<frame>.<side> (which bytes two runs disagree on).
    static const std::vector<uint64_t> dumps = [] {
        std::vector<uint64_t> list;
        for (const char* at = std::getenv("TTT2_FIGHT_DUMP"); at != nullptr && *at != '\0';) {
            char* end = nullptr;
            list.push_back(std::strtoull(at, &end, 10));
            at = (end != nullptr && *end == ',') ? end + 1 : nullptr;
        }
        return list;
    }();
    if (std::find(dumps.begin(), dumps.end(), frame - 1) == dumps.end()) return;
    for (int side = 0; side < 2; ++side) {
        const uint32_t p = fighters[side];
        if (p == 0 || !guest_memory_committed(p, kPlayerSize)) continue;
        const std::string path = std::string(std::getenv("TTT2_FIGHT_LOG")) + "." + std::to_string(frame - 1) + "." +
                                 std::to_string(side);
        if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fwrite(base + p, 1, kPlayerSize, f);
            std::fclose(f);
        }
    }
}

} // namespace cafe::title::fight_replay

// The title's OSGetTick stub: its only callers (0x06ED09D8, 0x06ED8804,
// 0x06EDA0FC, 0x06EDD02C, the modes' starts) seed the random numbers with
// it (the generator's state and the word after it).
PPC_FUNC(sub_06ED650C_orig);
PPC_FUNC(sub_06ED650C) {
    sub_06ED650C_orig(ctx, base);
    static const bool fixed = std::getenv("TTT2_FIGHT_INPUT") != nullptr;
    if (!fixed) return;
    static const uint32_t seed = [] {
        const char* text = std::getenv("TTT2_FIGHT_SEED");
        return text != nullptr ? static_cast<uint32_t>(std::strtoul(text, nullptr, 0)) : 1u;
    }();
    std::fprintf(stderr, "ttt2: fight replay: the random numbers seeded with %u (the clock's: %u)\n", seed, ctx.r[3]);
    ctx.r[3] = seed;
}
