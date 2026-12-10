// Jin and Devil Jin as one man (title/transformation.h). In the title a team
// of the two tags as any other, and transforms only on up-back and Tag:
// Dj_jzTransf (50 frames) calls the partner, who takes his place with
// Dj_ChgIn_trans (30 more), 25 frames slower than a tag. With game.ini's
// `tag_transforms = yes` Tag itself transforms, in the frames a tag takes,
// and so do Angel Jin's teams with either (his pack has both moves).
//
// The title picks a fighter's next move out of his move's cancel rows
// (sub_0414E7E4, title/roster.cpp); where the row is a tag-out of one of
// these teams the port gives it its own row to Dj_jzTransf instead, so Tag
// keeps its place among the inputs (throws, Tag Assaults, tech rolls and
// rising tags stay). The two moves get the tag's timing in the moveset in
// memory, when a fighter first uses it: the title reads the file again for
// each match, and the file itself stays as it is.
// TTT2_TRACE_TRANSFORMATION=1 logs the rows these fighters take.

#include "title/transformation.h"

#include "title/eliza_assist.h"
#include "title/roster.h"

#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "cafe/sysmem.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

namespace cafe::title::transformation {
namespace {

constexpr uint32_t kPlayerSelectId = 84, kPlayerMoveset = 136, kPlayerRowsMoveset = 140, kPlayerPartner = 172, kPlayerFrame = 212,
                   kPlayerMove = 280;
constexpr uint32_t kMoveName = 0x0, kMoveHitState = 0xC, kMoveHitLevel = 0x10, kMoveCancels = 0x14,
                   kMoveProperties = 0x50, kMoveFirstActive = 0x64, kMoveLastActive = 0x68;
constexpr uint32_t kRowSize = 32, kRowButtons = 4, kRowRequirements = 8, kRowExtra = 12, kRowFirst = 16,
                   kRowLast = 20, kRowStart = 24, kRowMove = 28, kRowOption = 30;
constexpr uint32_t kListEnd = 0x8000;         // a row's direction: the end of the list
constexpr uint32_t kRequirementsEnd = 690;    // a requirement list's end
constexpr uint32_t kOwnStance = 0x8001;       // a row's move: the stance, of the fighter's own moveset
constexpr uint32_t kTransition = 386;         // how the title's own rows to kOut blend
constexpr uint32_t kMaxProperties = 64, kMaxRows = 64;
constexpr uint32_t kRowsKept = 8;             // the title holds two rows at a time at most

bool g_on = false;

uint32_t load(uint32_t address) { return ppc::ld32(guest_base(), address); }
uint32_t load16(uint32_t address) { return ppc::ld16(guest_base(), address); }
void store(uint32_t address, uint32_t value) { ppc::st32(guest_base(), address, value); }
void store16(uint32_t address, uint32_t value) { ppc::st16(guest_base(), address, static_cast<uint16_t>(value)); }
std::string_view text(uint32_t address) {
    return address ? reinterpret_cast<const char*>(guest_pointer(address)) : std::string_view();
}
std::string_view name_of(uint32_t move) { return move ? text(load(move + kMoveName)) : std::string_view(); }

// The moves of a moveset in memory.
struct Moves {
    uint32_t at = 0, count = 0;
    uint32_t operator[](uint32_t index) const { return index < count ? at + eliza_assist::kMoveSize * index : 0; }
};
Moves moves_of(uint32_t moveset) {
    if (!moveset || load(moveset + 4) != eliza_assist::kMovesetMagic) return {};
    return {load(moveset + eliza_assist::kMovesetMoves), load(moveset + eliza_assist::kMovesetMoves + 4)};
}

// The numbers of kOut and kIn in a moveset (looked up once for each place in
// memory, and again when it holds another one).
struct Pair {
    uint32_t out = ~0u, in = ~0u;
};
Pair find(uint32_t moveset, const Moves& moves) {
    static std::map<uint32_t, Pair> found;
    Pair& pair = found[moveset];
    if (name_of(moves[pair.out]) == kOut && name_of(moves[pair.in]) == kIn) return pair;
    pair = {};
    for (uint32_t i = 0; i < moves.count; ++i) {
        const std::string_view name = name_of(moves[i]);
        if (name == kOut) pair.out = i;
        if (name == kIn) pair.in = i;
    }
    return pair;
}

// The move's properties with `more` behind them, in memory of the port's own
// (one list for each place a moveset is read to).
void add_properties(uint32_t move, const Property* more, uint32_t count) {
    static std::map<uint32_t, uint32_t> lists; // move -> its list
    uint32_t& list = lists[move];
    const uint32_t own = load(move + kMoveProperties);
    if (list && own == list) return;
    if (!list) list = system_alloc(12 * (kMaxProperties + count + 1));
    uint32_t at = list;
    const auto put = [&](uint32_t frame, uint32_t id, uint32_t value) {
        store(at, frame);
        store(at + 4, id);
        store(at + 8, value);
        at += 12;
    };
    for (uint32_t p = own, n = 0; p && n < kMaxProperties && (load(p) | load(p + 4) | load(p + 8)); p += 12, ++n) {
        put(load(p), load(p + 4), load(p + 8));
    }
    for (uint32_t k = 0; k < count; ++k) put(more[k].frame, more[k].id, more[k].value);
    put(0, 0, 0);
    store(move + kMoveProperties, list);
}

// Gives the two moves the normal tag's timing; whether the moveset has them.
bool quick(uint32_t moveset, Pair& pair) {
    const Moves moves = moves_of(moveset);
    pair = find(moveset, moves);
    const uint32_t out = moves[pair.out], in = moves[pair.in];
    if (!out || !in) return false;
    // No attack any more: his shock wave hits nobody (transformation.h).
    for (const uint32_t field : {kMoveHitLevel, kMoveFirstActive, kMoveLastActive}) store(out + field, 0);
    store(out + kMoveHitState, kOpenState);
    static constexpr auto kOutProperties = out_properties();
    static constexpr auto kInProperties = in_properties();
    add_properties(out, kOutProperties.list.data(), kOutProperties.count);
    add_properties(in, kInProperties.list.data(), kInProperties.count);
    uint32_t row = load(in + kMoveCancels);
    for (uint32_t n = 0; row && load(row) != kListEnd && n < kMaxRows; ++n) row += kRowSize;
    if (!row || load(row) != kListEnd) return false;
    store(row + kRowFirst, kInEnd);
    store(row + kRowStart, kInEnd);
    return true;
}

// A row for the title to take: from the frame `first` on into move `move`
// (`direction` 0), or the end of a list (kListEnd), where he goes on with it.
uint32_t make_row(uint32_t direction, uint32_t first, uint32_t move) {
    static const uint32_t shared = system_alloc(16), rows = system_alloc(kRowsKept * kRowSize);
    static uint32_t next = 0;
    store(shared, kRequirementsEnd);
    store(shared + 4, 0);
    store(shared + 8, kTransition);
    const uint32_t row = rows + kRowSize * (next++ % kRowsKept);
    store(row, direction);
    store(row + kRowButtons, direction == kListEnd ? 0 : kTagButton);
    store(row + kRowRequirements, shared);
    store(row + kRowExtra, shared + 8);
    store(row + kRowFirst, first);
    store(row + kRowLast, 32767);
    store(row + kRowStart, first);
    store16(row + kRowMove, move);
    store16(row + kRowOption, 0);
    return row;
}

// Who transforms, or comes in, after a launcher (else: as a tag).
std::map<uint32_t, bool> g_launcher;

// The calls for the partner taken over (takes_call): who, from which move and on which frame.
struct Call {
    uint32_t move = 0, frame = 0;
};
std::map<uint32_t, Call> g_calls;

Form form_of(uint32_t player) {
    return player ? form(load(player + kPlayerSelectId), added_code(player)) : Form::kNone;
}

} // namespace

void prepare(bool on) {
    g_on = on;
    if (on) std::fprintf(stderr, "ttt2: Jin, Devil Jin and Angel Jin transform where others tag\n");
}

bool quickened(uint32_t player) {
    if (!g_on || !player) return false;
    const std::string_view name = name_of(load(player + kPlayerMove));
    return (name == kOut || name == kIn) && form_of(player) != Form::kNone;
}

uint32_t continued(uint32_t player, uint32_t value) {
    const auto found = g_launcher.find(player);
    return goes_on(value, found != g_launcher.end() && found->second);
}

bool takes_call(uint32_t player, uint32_t id, uint32_t value) {
    const bool call = calls_for_launcher(id, value);
    if (!g_on || !player || (!call && id != kSwap)) return false;
    const uint32_t move = load(player + kPlayerMove), frame = load(player + kPlayerFrame);
    if (!call) {
        const auto found = g_calls.find(player);
        return found != g_calls.end() && found->second.move == move && found->second.frame == frame;
    }
    const uint32_t partner = load(player + kPlayerPartner);
    Pair mine, his;
    if (!partner || !transforms(form_of(player), form_of(partner)) || !quick(load(partner + kPlayerMoveset), his) ||
        !quick(load(player + kPlayerMoveset), mine))
        return false;
    g_calls[player] = {move, frame};
    return true;
}

uint32_t choose(uint32_t player, uint32_t row) {
    static const bool trace = std::getenv("TTT2_TRACE_TRANSFORMATION") != nullptr;
    // Who goes back to his own moveset to transform, and the move he does it from.
    static uint32_t homeward = 0, homeward_from = 0;
    if ((!g_on && !trace) || !player || !row) return row;
    const Form own = form_of(player);
    if (own == Form::kNone) return row;
    const uint32_t partner = load(player + kPlayerPartner), moveset = load(player + kPlayerMoveset),
                   move = load(player + kPlayerMove);
    if (!partner || !moveset) return row;
    // Whose moves the rows are: his own, or, as he reels from a hit, the attacker's. (The title looks at his stance's
    // rows in the same frame as a stun ends, so it is not always the moveset of the move he is in.)
    const uint32_t rows_moveset = load(player + kPlayerRowsMoveset);
    const bool home = homeward == player && homeward_from == move && rows_moveset == moveset;
    if (homeward == player) homeward = 0;
    const bool end = load(row) == kListEnd;
    const bool team = g_on && transforms(own, form_of(partner));
    // A launcher's own move for the tag, which would have called the partner by now.
    const auto call = g_calls.find(player);
    if (call != g_calls.end() && call->second.move != move) g_calls.erase(player);
    const bool launcher = team && g_calls.contains(player) && rows_moveset == moveset;
    if (end && !home && !launcher) return row;
    const uint32_t target = load16(row + kRowMove);
    const std::string_view from = name_of(move), to = name_of(moves_of(rows_moveset)[target]);
    uint32_t chosen = row;
    if (team && (home || launcher || tags_out(from, to, load(row + kRowButtons)))) {
        Pair mine, his;
        if (quick(load(partner + kPlayerMoveset), his) && quick(moveset, mine)) {
            if (rows_moveset == moveset) {
                chosen = make_row(0, 1, mine.out);
                g_launcher[player] = g_launcher[partner] = launcher;
            } else {
                // The attacker's moveset may not have the transformation: his own stance first, whose rows the title
                // looks at next, in this frame.
                chosen = make_row(kListEnd, load(row + kRowFirst), kOwnStance);
                homeward = player;
                homeward_from = move;
            }
        }
    }
    if (trace) {
        std::fprintf(stderr, "transformation: player=%08X %.*s frame %u -> %.*s (%u) buttons %08X first %u start %u%s\n",
                     player, static_cast<int>(from.size()), from.data(), load(player + kPlayerFrame),
                     static_cast<int>(to.size()), to.data(), target, load(row + kRowButtons), load(row + kRowFirst),
                     load(row + kRowStart), chosen == row ? "" : ": transforms");
    }
    return chosen;
}

} // namespace cafe::title::transformation
