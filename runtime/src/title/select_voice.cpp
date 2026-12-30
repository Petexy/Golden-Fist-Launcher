// The voices of the taunts on the character select screen.
//
// A move says a fighter's voice with a property (0x82F9: value 2, 3 or 4 <<
// 24 | n, the n-th of his voice list; 0x82FA the same without his mouth, which
// then follows a face animation the move names itself, by 0x82F7), and
// sub_0775552C plays it, if the sound bank of his voice is there. A match
// loads those of its fighters into the lists 3 to 6 of the title's sound
// lists (sub_079660FC, one a list), behind the models; on the select screen
// these are empty. So a taunt that says something asks for its fighter's bank
// here in the same way, into his slot's list, and the lists are given back
// when the screen gives back its own (sub_07966E14). The match waits for
// that before it asks for anything (sub_07264CDC), and loads what it always
// did.
//
// The announcer calls the fighter's name at the pick, and the voice comes
// after that: the calls are played with a handle here, which tells when they
// are over. A voice that is due meanwhile waits, those after it with it.

#include "title/select_voice.h"

#include "cafe/export.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "cafe/sysmem.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

PPC_FUNC(sub_078DD6FC_orig);
PPC_FUNC(sub_07966E14_orig);

namespace cafe::title::select_voice {
namespace {

constexpr uint32_t kLists = 0x107D449C, kFirstList = 3; // -> the sound lists (20 bytes: +4 the items, +8 their end)
constexpr uint32_t kId = 84;                            // a player's: the fighter
constexpr uint32_t kVoice = 0x82F9, kVoiceStill = 0x82FA, kFace = 0x82F7;
// The sounds of the name calls: the title's fighters', and from here on the added ones' (roster.cpp).
constexpr uint32_t kNames = 1337, kNamesEnd = 1395, kAddedSounds = 0x221E;

struct Slot {
    uint32_t record = 0;
    uint32_t move = 0;  // the taunt, while there is a voice of it to come
    int at = 0;         // the frame of it, for the voices
    bool asked = false; // his bank, into the slot's list
};
Slot g_slots[4];
bool g_here = false;                       // on the select screen
constexpr uint32_t kCalls = 4, kHandle = 16; // the last name calls (a handle: +8 what plays, 0 nothing)
uint32_t g_calls = 0, g_next = 0;

bool trace() {
    static const bool wanted = std::getenv("TTT2_TRACE_SELECT") != nullptr;
    return wanted;
}

uint32_t ld(uint32_t at) { return ppc::ld32(guest_base(), at); }

// Calls a guest function, the caller's registers kept.
uint32_t call(PPCContext& ctx, uint32_t function, std::initializer_list<uint32_t> args) {
    const PPCContext saved = ctx;
    const uint32_t result = call_guest(ctx, function, args);
    ctx = saved;
    return result;
}

// The number of a slot's list, as the title's functions take it.
uint32_t list_of(uint32_t slot) {
    static const uint32_t lists = system_alloc(16);
    ppc::st32(guest_base(), lists + 4 * slot, kFirstList + slot);
    return lists + 4 * slot;
}

void give_back(PPCContext& ctx, uint32_t slot) {
    if (!g_slots[slot].asked) return;
    g_slots[slot].asked = false;
    call(ctx, 0x07966E14, {list_of(slot), 0});
    if (trace()) std::fprintf(stderr, "ttt2: select voice: slot %u: bank given back\n", slot);
}

// His voice's bank is there. (Two of the same fighter share one, in the
// list of the first: he may go, so it is asked for as long as it isn't there.)
bool loaded(PPCContext& ctx, uint32_t slot, uint32_t player) {
    const uint32_t bank = call(ctx, 0x078D0088, {call(ctx, 0x07A5CAC8, {ld(player + kId)})});
    if (bank && ld(bank)) return true;
    const uint32_t list = ld(kLists) ? ld(kLists) + 20 * (kFirstList + slot) : 0;
    if (!list || ld(list + 4) != ld(list + 8)) return false; // (on the way, or the one before still goes)
    call(ctx, 0x079660FC, {list_of(slot), g_slots[slot].record});
    g_slots[slot].asked = true;
    if (trace()) std::fprintf(stderr, "ttt2: select voice: slot %u: bank asked for\n", slot);
    return false;
}

bool announcer_speaks(PPCContext& ctx) {
    for (uint32_t i = 0; g_calls && i < kCalls; ++i)
        if (const uint32_t handle = g_calls + kHandle * i; ld(handle + 8) && !call(ctx, 0x078D253C, {handle})) return true;
    return false;
}

// Goes through the taunt's properties with `f(frame, property, value)`.
template <typename F> void properties(uint32_t move, F&& f) {
    for (uint32_t row = ld(move + 80), n = 0; row && ld(row) && n < 64; row += 12, ++n)
        f(ld(row) == 0x8001 ? 1 : static_cast<int>(ld(row)), ld(row + 4), ld(row + 8));
}

// .. and through its voices.
template <typename F> void voices(uint32_t move, F&& f) {
    properties(move, [&](int when, uint32_t id, uint32_t value) {
        if (const uint32_t type = value >> 24; (id == kVoice || id == kVoiceStill) && type >= 2 && type <= 4) f(when, id, value);
    });
}

// The face animation the taunt starts in this frame, as the title's own rows do it (sub_03AE86A0, both its passes).
// Only with a voice that has no face of its own (Noctis's): a move's faces don't run on this screen otherwise
// (select_models.cpp, run_properties), where the poses are silent, and this one has to wait with its voice.
void face(PPCContext& ctx, uint32_t player, uint32_t move, int at) {
    static const uint32_t property = system_alloc(8);
    properties(move, [&](int when, uint32_t id, uint32_t value) {
        if (when != at || id != kFace) return;
        ppc::st32(guest_base(), property, id), ppc::st32(guest_base(), property + 4, value);
        for (uint32_t pass : {1u, 0u}) call(ctx, 0x03AE86A0, {player, property, pass});
        if (trace()) std::fprintf(stderr, "ttt2: select voice: face %X at %d with it\n", value, when);
    });
}

} // namespace

void taunt(uint32_t slot, uint32_t move, int at) {
    Slot& s = g_slots[slot];
    s.move = 0, s.at = at;
    voices(move, [&](int, uint32_t, uint32_t) { s.move = move; });
}

void frame(PPCContext& ctx, const uint32_t (&records)[4], uint32_t none) {
    g_here = true;
    for (uint32_t slot = 0; slot < 4; ++slot) {
        Slot& s = g_slots[slot];
        if (s.record != records[slot]) {
            give_back(ctx, slot);
            s = {records[slot]};
        }
        if (s.record == none || !s.move) continue;
        const uint32_t player = call(ctx, 0x05C5EF74, {slot});
        const bool ready = loaded(ctx, slot, player) && !announcer_speaks(ctx);
        bool waits = false, more = false;
        voices(s.move, [&](int when, uint32_t id, uint32_t value) {
            more = more || when > s.at;
            if (when != s.at) return;
            if (!ready) waits = true;
            else call(ctx, id == kVoice ? 0x0775552C : 0x07755534, {player, 1, value});
            if (ready && id == kVoiceStill) face(ctx, player, s.move, when);
            if (ready && trace()) std::fprintf(stderr, "ttt2: select voice: slot %u: %08X at %d said\n", slot, value, when);
        });
        if (waits) continue;
        ++s.at;
        if (!more) s.move = 0;
    }
}

} // namespace cafe::title::select_voice

using namespace cafe::title::select_voice;

PPC_FUNC(sub_078DD6FC) { // plays a sound
    const uint32_t sound = ctx.r[3];
    if (!g_here || !((sound >= kNames && sound <= kNamesEnd) || (sound >= kAddedSounds && sound != ~0u))) {
        sub_078DD6FC_orig(ctx, base);
        return;
    }
    if (!g_calls) g_calls = cafe::system_alloc(kHandle * kCalls);
    const uint32_t handle = g_calls + kHandle * (g_next++ % kCalls);
    if (ld(handle + 8)) call(ctx, 0x078D2328, {handle, 0}); // (what it plays plays on)
    call(ctx, 0x078D1F80, {handle});
    ctx.r[3] = call(ctx, 0x078DD7BC, {sound, handle});
    if (trace()) std::fprintf(stderr, "ttt2: select voice: name call %u\n", sound);
}

PPC_FUNC(sub_07966E14) { // a sound list goes
    if (g_here && (ctx.lr == 0x07162E9C || ctx.lr == 0x071656A4)) { // the select screen's own, on its two ways out
        g_here = false;
        for (uint32_t slot = 0; slot < 4; ++slot) give_back(ctx, slot), g_slots[slot] = {};
    }
    sub_07966E14_orig(ctx, base);
}
