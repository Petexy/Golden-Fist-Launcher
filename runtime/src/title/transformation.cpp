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
#include "title/warp.h"

#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "cafe/sysmem.h"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <mutex>
#include <vector>

PPC_FUNC(sub_03AE86A0); // a move property (title/roster.cpp)
PPC_FUNC(sub_04E184D0); // the combo a side has going (r3 one of its fighters -> r3, 0: none)

namespace cafe::title::transformation {
namespace {

constexpr uint32_t kPlayerSelectId = 84, kPlayerMoveset = 136, kPlayerRowsMoveset = 140, kPlayerOpponent = 152, kPlayerPartner = 172,
                   kPlayerFrame = 212, kPlayerMove = 280;
constexpr uint32_t kMoveName = 0x0, kMoveHitState = 0xC, kMoveHitLevel = 0x10, kMoveCancels = 0x14,
                   kMoveProperties = 0x50, kMoveFirstActive = 0x64, kMoveLastActive = 0x68;
constexpr uint32_t kRowSize = 32, kRowButtons = 4, kRowRequirements = 8, kRowExtra = 12, kRowFirst = 16,
                   kRowLast = 20, kRowStart = 24, kRowMove = 28, kRowOption = 30;
constexpr uint32_t kListEnd = 0x8000;         // a row's direction: the end of the list
constexpr uint32_t kRequirementsEnd = 690;    // a requirement list's end
constexpr uint32_t kOwnStance = 0x8001;       // a row's move: the stance, of the fighter's own moveset
constexpr uint32_t kTransition = 386;         // how the title's own rows to kOut blend
constexpr uint32_t kMaxProperties = 64, kMaxRows = 64;
constexpr uint32_t kRowsKept = 16;            // (the title holds two rows at a time at most)
constexpr std::string_view kWaiting = "Co_Change_Kam"; // the move of who is out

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

// A row for the title to take: from the frame `first` on into move `move` (`direction` 0), or the end of a list
// (kListEnd), where he goes on with it.
uint32_t make_row(uint32_t direction, uint32_t first, uint32_t move, uint32_t extra = kTransition) {
    constexpr uint32_t kLists = 4 * 4; // (its requirements and its extra, behind each row)
    static const uint32_t rows = system_alloc(kRowsKept * (kRowSize + kLists));
    static uint32_t next = 0;
    const uint32_t row = rows + (kRowSize + kLists) * (next++ % kRowsKept), lists = row + kRowSize;
    store(lists, kRequirementsEnd);
    store(lists + 4, 0);
    store(lists + 8, extra);
    store(row, direction);
    store(row + kRowButtons, direction == kListEnd ? 0 : kTagButton);
    store(row + kRowRequirements, lists);
    store(row + kRowExtra, lists + 8);
    store(row + kRowFirst, first);
    store(row + kRowLast, 32767);
    store(row + kRowStart, first);
    store16(row + kRowMove, move);
    store16(row + kRowOption, 0);
    return row;
}

// The title's row with another move.
uint32_t instead(uint32_t row, uint32_t move) {
    const uint32_t to = make_row(0, 1, move);
    for (uint32_t word = 0; word < kRowSize; word += 4)
        if (word != kRowMove) store(to + word, load(row + word));
    store16(to + kRowOption, load16(row + kRowOption));
    return to;
}

// ------------------------------------------------------------------ moves of the port's own

enum Own : uint32_t { kOwnGrab, kOwnPunch, kOwnHold, kOwnBlow, kOwnChase, kOwnRise, kOwnCrash, kOwnFly, kOwnMoves };
constexpr std::array<std::string_view, kOwnMoves> kOwnNames{kGrab, kPunch, kHold, kBlow, kChase, kRise, kCrash, kFly};
constexpr uint32_t kMoveAnimation = 0x8, kMoveMoreCancels = 0x18, kMoveAnimationLength = 0x3C,
                   kMoveAirborneStart = 0x40, kMoveAirborneEnd = 0x44, kMoveGroundFall = 0x48, kMoveFlags = 0x5C;
constexpr uint32_t kTitleMoves = 0x1A0, kTitleCount = 0x1A4; // the moveset's words for its moves
constexpr uint32_t kListMemory = 0x3000;
// A cancel's extra: at once, at the start of the move or (kAtFrame) at the frame of the action kStartFrame in its
// requirements; kGoesOn: into the same clip where it is.
constexpr uint32_t kAtOnce = 0x80, kAtFrame = 0x800, kGoesOn = 0x401, kStartFrame = 0x811C;
constexpr uint32_t kOwnEffectProp = 0x801D, kSoundProp = 0x82F9;
// A cancel row's last half word, which the title works out as it loads a moveset: the row asks for no button, its
// extra is none of the kinds that only act, its move is an alias.
constexpr uint32_t kAutomatic = 0x1 | 0x40, kAlias = 0x100;
constexpr uint32_t kSpeedProp = 0x812A; // how fast the clip runs (0x1000: as it is)
constexpr uint32_t kThereProp = 0x824D, kOutsideProp = 0x818F; // ... 0: the one who comes is in, and not outside
constexpr uint32_t kInAtOnce = 0x114, kInAtFrame = 0x914; // the extras of the rows partners come in by,
constexpr uint32_t kCalledAs = 480;                       // ... and their requirement: the kind of the call

// A move being made: lists in the table's own memory, behind its moves.
struct Maker {
    uint32_t table = 0, count = 0, at = 0, end = 0;

    uint32_t move(Own own) const { return table + eliza_assist::kMoveSize * (count + own); }
    uint32_t words(std::initializer_list<uint32_t> list) {
        const uint32_t to = at;
        for (const uint32_t word : list) {
            if (at + 4 > end) return 0;
            store(at, word);
            at += 4;
        }
        return to;
    }
    // A new move: the fields of `from`, the clip of `clip`, no cancels, no properties, no hit.
    uint32_t start(Own own, uint32_t from, uint32_t clip) {
        static std::array<uint32_t, kOwnMoves> names{};
        if (!names[own]) {
            names[own] = system_alloc(16);
            std::memcpy(guest_pointer(names[own]), kOwnNames[own].data(), kOwnNames[own].size());
        }
        const uint32_t to = move(own);
        std::memmove(guest_pointer(to), guest_pointer(from), eliza_assist::kMoveSize);
        store(to + kMoveName, names[own]);
        store(to + kMoveAnimation, load(clip + kMoveAnimation));
        store(to + kMoveAnimationLength, load(clip + kMoveAnimationLength));
        for (const uint32_t field : {kMoveMoreCancels, kMoveMoreCancels + 4, kMoveMoreCancels + 8, kMoveMoreCancels + 12,
                                     kMoveMoreCancels + 16, kMoveMoreCancels + 20, kMoveHitLevel, kMoveFirstActive,
                                     kMoveLastActive, kMoveAirborneStart, kMoveAirborneEnd, kMoveGroundFall})
            store(to + field, 0);
        return to;
    }
    // Its cancels, one after another: into the move `target` at the frame `from`, or a row of the title's.
    // `needs`: its requirements and actions, {id, value} each.
    void cancel(uint32_t target, uint32_t from, uint32_t extra = kAtOnce,
                std::initializer_list<std::array<uint32_t, 2>> needs = {}) {
        const uint32_t requirements = at;
        for (const auto& [id, value] : needs) words({id, value});
        words({kRequirementsEnd, 0});
        rows.push_back({0, 0, requirements, words({extra}), from, 32767, from,
                        target << 16 | kAutomatic | (target >= 0x8000 ? kAlias : 0)});
    }
    void copy(uint32_t row, uint32_t from) { // (taken at `from`)
        Row& r = rows.emplace_back();
        for (uint32_t i = 0; i < r.size(); ++i) r[i] = load(row + 4 * i);
        r[kRowStart / 4] = from;
    }
    void finish_cancels(uint32_t to, uint32_t at_last = kOwnStance) {
        cancel(at_last, at_last == kOwnStance ? 32767 : 0);
        rows.back()[0] = kListEnd;
        store(to + kMoveCancels, at);
        for (const Row& r : rows) words({r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]});
        rows.clear();
    }
    using Row = std::array<uint32_t, kRowSize / 4>;
    std::vector<Row> rows;
    // Its properties: `own` of another move's that `keep` says, `more`, and the frames it shows.
    template <class Keep> void properties(uint32_t to, uint32_t own, Keep keep, std::initializer_list<Property> more) {
        const uint32_t list = at;
        for (uint32_t p = own, n = 0; p && n < kMaxProperties && (load(p) | load(p + 4) | load(p + 8)); p += 12, ++n)
            if (keep(load(p), load(p + 4))) words({load(p), load(p + 4), load(p + 8)});
        for (const Property& m : more) words({m.frame, m.id, m.value});
        store(to + kMoveProperties, list);
    }
    template <size_t kMax> void shown(const Properties<kMax>& frames) {
        for (uint32_t i = 0; i < frames.count; ++i)
            words({frames.list[i].frame, frames.list[i].id, frames.list[i].value});
    }
    void finish_properties() { words({0, 0, 0}); }
};

// Makes the moves this moveset has the parts for (the others stay empty rows).
void make_moves(Maker& m, const std::map<std::string_view, uint32_t>& moves) {
    const auto named = [&](std::initializer_list<std::string_view> names) {
        for (const std::string_view name : names)
            if (const auto it = moves.find(name); it != moves.end())
                return m.table + eliza_assist::kMoveSize * it->second;
        return 0u;
    };
    const auto number = [&](uint32_t move) { return (move - m.table) / eliza_assist::kMoveSize; };
    const auto own = [&](Own o) { return m.count + o; };
    const uint32_t waiting = named({kWaiting});
    if (!waiting) return;
    // The ways in for who they call: the last of the rows the one who waits goes by.
    const auto rows_of = [](uint32_t move, auto each) {
        for (uint32_t row = load(move + kMoveCancels), n = 0; row && load(row) != kListEnd && n < kMaxRows;
             row += kRowSize, ++n)
            each(row);
    };
    rows_of(waiting, [&](uint32_t row) { m.copy(row, load(row + kRowStart)); });
    m.cancel(own(kOwnHold), 1, kInAtFrame,
             {{kCalledAs, kThrowKind}, {kOutsideProp, 0}, {kStartFrame, kHoldFirst}});
    m.cancel(own(kOwnCrash), 1, kInAtOnce, {{kCalledAs, kFlyKind}, {kOutsideProp, 0}});
    m.finish_cancels(waiting, number(waiting));
    const uint32_t grab = named({"Co_2pt_GrpM_n"}), string = named({"Jz_Dj_Mix1chg", "Jz_Dj_Mix1chgIN"}),
                   blow = named({kStraight, "Jz_Dj_Mix5"}), run = named({"Co_ChgInStd"});
    if (grab && string && blow && run) {
        uint32_t to = m.start(kOwnGrab, grab, grab);
        m.cancel(own(kOwnPunch), kGrabFrames, kAtOnce | kAtFrame, {{kStartFrame, kPunchFirst}});
        m.finish_cancels(to);
        // (without the partner's part of the throw: 0x82EA calls it, 0x82EC and kSwap hand over to him)
        m.properties(to, load(grab + kMoveProperties),
                     [](uint32_t frame, uint32_t id) {
                         return id != 0x82EA && id != 0x82EC && id != kSwap && (frame >= 0x4000 || frame <= kGrabFrames + 5);
                     },
                     {});
        m.finish_properties();

        to = m.start(kOwnPunch, string, string);
        m.cancel(number(waiting), kPunchCalls);
        m.finish_cancels(to);
        m.properties(to, 0, [](uint32_t, uint32_t) { return false; },
                     {{21, kSoundProp, 0x01000018},
                      {22, kOwnEffectProp, 0x10},
                      {24, kOwnEffectProp, 0x3},
                      {25, kOwnEffectProp, 0xC},
                      {27, kOwnEffectProp, 0x4},
                      {28, kOwnEffectProp, 0x7},
                      {29, kSoundProp, 0x06000023},
                      {kPunchCalls, kSoundProp, 0x0100002B},
                      {kPunchCalls, kCall, kThrowKind},
                      {kPunchCalls, kSwap, 0}});
        m.finish_properties();

        const uint32_t lands = load(blow + kMoveFirstActive);
        to = m.start(kOwnHold, string, string);
        store(to + kMoveFlags, load(named({kIn}) + kMoveFlags)); // (in his place at once, without a blend)
        m.cancel(own(kOwnBlow), kHoldFirst + hold_frames(lands) - 1);
        m.finish_cancels(to);
        m.properties(to, 0, [](uint32_t, uint32_t) { return false; },
                     {{kAtStart, kThereProp, 0}, {32, kOwnEffectProp, 0xC}, {36, kOwnEffectProp, 0x9},
                      {46, kOwnEffectProp, 0x8}});
        m.finish_properties();

        to = m.start(kOwnBlow, blow, blow);
        m.cancel(own(kOwnChase), lands + kFollows + kBlowRest, kAtOnce | kAtFrame, {{kStartFrame, kChaseFirst}});
        m.finish_cancels(to);
        m.properties(to, load(blow + kMoveProperties),
                     [](uint32_t, uint32_t id) { return id == kOwnEffectProp || id == kSoundProp; },
                     {{lands, kSpeedProp, 0x800},
                      {lands, kOwnEffectProp, 0x9},
                      {lands + kFollows, kSpeedProp, 0x1000},
                      {lands + kFollows, kOwnEffectProp, 0x7},
                      {lands + kFollows, kSoundProp, 0x0100002B}});
        m.finish_properties();

        to = m.start(kOwnChase, run, run);
        m.cancel(kOwnStance, kChaseEnd);
        m.finish_cancels(to);
        m.properties(to, 0, [](uint32_t, uint32_t) { return false; }, {{kAtStart, kHitStateProp, kOpenState}});
        m.finish_properties();
    }
    const uint32_t lies = named({"dwChg_AoUkeHlp"}), rises = named({"Dj_UDown_OKI"}), flies = named({"Dj_UDown_OKIe"}),
                   comes = named({"Co_ChgInHelpNew"});
    if (!lies || !rises || !flies || !comes) return;
    constexpr uint32_t kWingProp = 0x82DE, kTailProp = 0x82D5;
    const auto wings = [](uint32_t, uint32_t id) { return id == kWingProp || id == kTailProp; };
    uint32_t to = m.start(kOwnRise, rises, rises);
    store(to + kMoveAirborneStart, 1);
    store(to + kMoveAirborneEnd, load(rises + kMoveAirborneEnd));
    m.cancel(number(waiting), kRiseShown.back());
    m.finish_cancels(to);
    // (what one who calls does at his start: the call for the partner among it)
    m.properties(to, load(lies + kMoveProperties), [](uint32_t frame, uint32_t) { return frame == kAtStart; }, {});
    for (uint32_t p = load(rises + kMoveProperties); p && (load(p) | load(p + 4)); p += 12)
        if (wings(load(p), load(p + 4))) m.words({load(p), load(p + 4), load(p + 8)});
    m.shown(frames_shown(kRiseShown));
    m.finish_properties();

    to = m.start(kOwnCrash, comes, rises);
    for (const uint32_t field : {kMoveHitLevel, kMoveAirborneStart}) store(to + field, load(comes + field));
    store(to + kMoveAirborneEnd, load(rises + kMoveAirborneEnd));
    store(to + kMoveFirstActive, kCrashShown[kCrashHits - 1]);
    store(to + kMoveLastActive, kCrashShown.back());
    const auto options = [&](uint32_t move, uint32_t from) { // his moves out of the air, taken from the frame `from`
        rows_of(move, [&](uint32_t row) {
            if (load(row + kRowButtons)) m.copy(row, from);
        });
    };
    options(rises, kCrashShown.back());
    m.cancel(own(kOwnFly), kCrashShown.back(), kGoesOn);
    m.finish_cancels(to);
    m.properties(to, load(comes + kMoveProperties),
                 [](uint32_t frame, uint32_t id) { return frame >= kAtStart && id != kSpeedProp; },
                 {{kAtStart, kThereProp, 0}, {kCrashShown.back(), kHitStateProp, load(flies + kMoveHitState)}});
    for (uint32_t p = load(rises + kMoveProperties); p && (load(p) | load(p + 4)); p += 12)
        if (wings(load(p), load(p + 4))) m.words({load(p), load(p + 4), load(p + 8)});
    m.shown(frames_shown(kCrashShown));
    m.finish_properties();

    to = m.start(kOwnFly, flies, flies);
    store(to + kMoveAirborneStart, load(flies + kMoveAirborneStart));
    store(to + kMoveAirborneEnd, load(flies + kMoveAirborneEnd));
    options(flies, kCrashShown.back() + 1);
    m.cancel(kOwnStance, kFlyShown.back());
    m.finish_cancels(to);
    m.properties(to, load(flies + kMoveProperties), [](uint32_t, uint32_t) { return true; }, {});
    m.shown(frames_shown(kFlyShown));
    m.finish_properties();
}

// The numbers of the port's own moves in a moveset: ~0 for one it has not.
uint32_t own_move(uint32_t moveset, Own own) {
    const Moves moves = moves_of(moveset);
    if (moves.count < kOwnMoves) return ~0u;
    const uint32_t number = moves.count - kOwnMoves + own;
    return name_of(moves[number]) == kOwnNames[own] ? number : ~0u;
}
bool is_own(std::string_view name) { return name.starts_with("Tf_"); }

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

// ------------------------------------------------------------------ one body

constexpr uint32_t kSides = 0x1087FB60;       // the first member of each side
constexpr uint32_t kComboThrow[] = {96, 144}; // in a side's combo: a throw of it holds the opponent
constexpr uint32_t kPlayerAlone = 1012;       // nonzero: no team
constexpr uint32_t kPlayerActive = 7808;      // nonzero: the member in charge
constexpr uint32_t kPlayerCalled = 7820;      // nonzero: he called his partner in for a Tag Assault
constexpr uint32_t kPlayerPlace = 20;         // his place (x, height, z; mm)
OneBody g_bodies[2];
uint32_t g_hidden[2] = {0, 0}; // who of each side is not drawn
uint32_t g_strikes[2] = {0, 0}; // who the lightning strikes on the next frame (it strikes where his bones were last)
bool g_turned[2] = {false, false}; // the winner has turned into the other form (Angel Jin's teams)

// Where a member of the team is.
Place place_of(uint32_t player) {
    const uint32_t move = load(player + kPlayerMove);
    const std::string_view name = name_of(move);
    if (name.empty() || name == kWaiting) return Place::kAway;
    if (name == kIn || name.find("ChgIn") == std::string_view::npos) return Place::kThere;
    const uint32_t lands = load(move + kMoveAirborneEnd); // (0: he runs in)
    return lands && load(player + kPlayerFrame) > lands ? Place::kThere : Place::kComing;
}

// A Tag Assault: who of a side called the other in and the move he did it from, until he is drawn again or leaves
// (0: none). The title counts it over as its combo ends, which can be earlier.
struct Assault {
    uint32_t caller = 0, move = 0;
};
Assault g_assaults[2];

// Whether he is outside, or on his way there.
bool leaves(uint32_t player) {
    const std::string_view name = name_of(load(player + kPlayerMove));
    return name == kWaiting || name.starts_with("Co_StChgOut");
}
void follow(Assault& assault, uint32_t lead, uint32_t other) {
    if (!assault.caller && load(other + kPlayerCalled) && !leaves(other)) assault = {other, load(other + kPlayerMove)};
    if (assault.caller && leaves(assault.caller)) assault = {};
}
// Whether the caller, in charge again, has nothing to show yet: he is still in that move, or stands there, and the other
// one is still at it.
bool waits(const Assault& assault, uint32_t lead, uint32_t other) {
    const uint32_t move = load(lead + kPlayerMove);
    return assault.caller == lead && (move == assault.move || idles(name_of(move))) && !leaves(other);
}

// A member of the team goes on where the other one is (both in play).
void take_place(uint32_t player, uint32_t from) {
    for (const uint32_t axis : {0u, 8u}) {
        const auto at = [&](uint32_t who) { return std::bit_cast<float>(load(who + kPlayerPlace + axis)); };
        const float by = at(from) - at(player);
        for (const uint32_t field : {player + axis, player + kPlayerPlace + axis})
            store(field, std::bit_cast<uint32_t>(std::bit_cast<float>(load(field)) + by));
    }
}

float distance(uint32_t a, uint32_t b) {
    const auto at = [](uint32_t address) { return std::bit_cast<float>(load(address)); };
    return std::hypot(at(a + kPlayerPlace) - at(b + kPlayerPlace), at(a + kPlayerPlace + 8) - at(b + kPlayerPlace + 8));
}

// The lightning of the transformation, as kOut has it: each shape's own effect, on these bones, and its sounds.
constexpr std::array<uint32_t, 5> kStruckBones{0x10, 0x3, 0xC, 0x7, 0x4};
constexpr std::array<uint32_t, 2> kStruckSounds{0x06000023, 0x0100002B};

void run_property(PPCContext& ctx, uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass) {
    const PPCContext saved = ctx;
    ctx.r[3] = player;
    ctx.r[4] = action(id, value);
    ctx.r[5] = pass;
    sub_03AE86A0(ctx, base);
    ctx = saved;
}
// His throw is under way for the title until it lands, as the two partners' is.
void keep_throw(PPCContext& ctx, uint8_t* base, uint32_t thrower) {
    const uint32_t victim = load(thrower + kPlayerOpponent);
    if (!victim || !throw_under_way(name_of(load(thrower + kPlayerMove)), name_of(load(victim + kPlayerMove)),
                                    load(victim + kPlayerFrame)))
        return;
    const PPCContext saved = ctx;
    ctx.r[3] = thrower;
    sub_04E184D0(ctx, base);
    const uint32_t combo = ctx.r[3];
    ctx = saved;
    if (!combo) return;
    for (const uint32_t note : kComboThrow) store(combo + note, 1);
}
void strike(PPCContext& ctx, uint8_t* base, uint32_t player) {
    for (const uint32_t bone : kStruckBones) run_property(ctx, base, player, kOwnEffectProp, bone, 1);
    for (const uint32_t sound : kStruckSounds) run_property(ctx, base, player, kSoundProp, sound, 0);
}

// Whether the title has no scenes of its own for the two.
bool title_lacks(uint32_t a, uint32_t b) {
    return form_of(a) == Form::kAngelJin || form_of(b) == Form::kAngelJin;
}

// Who leads a team into the intro, where the title's one-man team stands: the place his move started from and the one
// he is at.
void stand_as_one(uint32_t player) {
    if (load(player + kPlayerFrame) != 1) return;
    const float place = std::bit_cast<float>(load(player));
    if (std::abs(place) != kBesidePartner) return;
    const float by = std::copysign(kAsOne, place) - place;
    for (const uint32_t x : {player, player + kPlayerPlace})
        store(x, std::bit_cast<uint32_t>(std::bit_cast<float>(load(x)) + by));
}

// Who holds the win's last pose, between the places the title gives the two.
void stand_in_the_middle(uint32_t player, uint32_t beside) {
    if (distance(player, beside) < kSideBySide) return;
    for (const uint32_t axis : {0u, 8u}) {
        const float by = (std::bit_cast<float>(load(beside + axis)) - std::bit_cast<float>(load(player + axis))) / 2;
        for (const uint32_t at : {player + axis, player + kPlayerPlace + axis})
            store(at, std::bit_cast<uint32_t>(std::bit_cast<float>(load(at)) + by));
    }
}

// The number of the first move of this name in a moveset (~0: none).
uint32_t number_of(uint32_t moveset, std::string_view name) {
    const Moves moves = moves_of(moveset);
    for (uint32_t i = 0; i < moves.count; ++i)
        if (name_of(moves[i]) == name) return i;
    return ~0u;
}

} // namespace

void fighters_frame(PPCContext& ctx, uint8_t* base) {
    static const bool trace = std::getenv("TTT2_TRACE_TRANSFORMATION") != nullptr;
    for (uint32_t side = 0; side < 2; ++side) {
        g_hidden[side] = 0;
        const uint32_t first = load(kSides + 4 * side), second = first ? load(first + kPlayerPartner) : 0;
        const uint32_t member[2] = {first, second};
        const bool team = first && second && !load(first + kPlayerAlone) && transforms(form_of(first), form_of(second));
        const bool scene = team && (in_scene(name_of(load(first + kPlayerMove))) ||
                                    in_scene(name_of(load(second + kPlayerMove))));
        if (!team || scene || !g_on) {
            g_bodies[side] = {};
            g_assaults[side] = {};
            g_strikes[side] = 0;
            if (scene && title_lacks(first, second)) {
                const uint32_t lead = load(first + kPlayerActive) ? first : second, other = lead == first ? second : first;
                const std::string_view leads = name_of(load(lead + kPlayerMove));
                if (winners_pose(leads)) g_turned[side] = false;
                if (!g_turned[side] && partners_pose(name_of(load(other + kPlayerMove)))) {
                    g_turned[side] = true;
                    warp::appear(other);
                    strike(ctx, base, other);
                }
                g_hidden[side] = g_turned[side] ? lead : other;
                if (leads_intro(leads)) stand_as_one(lead);
                if (g_turned[side] && side_by_side(leads)) stand_in_the_middle(other, lead);
            } else {
                g_turned[side] = false;
            }
            continue;
        }
        keep_throw(ctx, base, member[load(first + kPlayerActive) ? 0 : 1]);
        OneBody& body = g_bodies[side];
        if (g_strikes[side]) strike(ctx, base, g_strikes[side]);
        g_strikes[side] = 0;
        const uint32_t lead = load(first + kPlayerActive) ? 0 : 1;
        Assault& assault = g_assaults[side];
        follow(assault, member[lead], member[1 - lead]);
        Place place[2] = {place_of(first), place_of(second)};
        if (waits(assault, member[lead], member[1 - lead])) place[lead] = Place::kWaits;
        const float apart = distance(first, second);
        const uint32_t shown = body.next(lead, place[0], place[1], apart);
        g_hidden[side] = member[1 - shown];
        if (body.changed()) {
            warp::appear(member[shown]);
            g_strikes[side] = member[shown];
        }
        // In an assault he goes on where he stood, and the form that is not seen stays with the one that is.
        if (assault.caller && body.changed()) take_place(member[shown], member[1 - shown]);
        else if (assault.caller == member[1 - shown]) take_place(member[1 - shown], member[shown]);
        if (shown == lead && assault.caller == member[lead]) assault = {};
        if (trace && body.changed()) {
            const std::string_view now = name_of(load(member[shown] + kPlayerMove)),
                                   before = name_of(load(member[1 - shown] + kPlayerMove));
            std::fprintf(stderr,
                         "transformation: side %u: %08X is drawn from now on (%.*s frame %u, after %.*s frame %u, %.0f mm "
                         "apart)\n",
                         side, member[shown], static_cast<int>(now.size()), now.data(), load(member[shown] + kPlayerFrame),
                         static_cast<int>(before.size()), before.data(), load(member[1 - shown] + kPlayerFrame), apart);
        }
    }
}

bool outside(uint32_t player) {
    if (!load(player + kPlayerActive) && load(player + kPlayerAlone)) return true;
    // (Asked in menus too, where the title keeps fighters whose movesets are gone.)
    const uint32_t move = load(player + kPlayerMove);
    if (!move || !guest_memory_committed(move, kMoveName + 4)) return false;
    const uint32_t name = load(move + kMoveName);
    return name && guest_memory_committed(name, kWaiting.size() + 1) && name_of(move) == kWaiting;
}

bool hiding() { return g_hidden[0] || g_hidden[1]; }
bool hidden(uint32_t player) { return player && (player == g_hidden[0] || player == g_hidden[1]); }

void prepare(bool on) {
    g_on = on;
    if (on) std::fprintf(stderr, "ttt2: Jin, Devil Jin and Angel Jin transform where others tag\n");
}

void loaded(uint32_t moveset) {
    static std::map<uint32_t, uint32_t> tables; // by moveset
    static std::mutex mutex;
    if (!g_on) return;
    const Moves moves = moves_of(moveset);
    std::map<std::string_view, uint32_t> numbers;
    for (uint32_t i = 0; i < moves.count; ++i) numbers.emplace(name_of(moves[i]), i);
    if (!numbers.contains(kOut) || !numbers.contains(kIn) || numbers.contains(kGrab)) return;
    const std::lock_guard lock(mutex);
    const uint32_t size = eliza_assist::kMoveSize * (moves.count + kOwnMoves) + kListMemory;
    // (Those of movesets that are gone, or read again since, are free: the title puts others in their place.)
    std::erase_if(tables, [&](const auto& entry) {
        const auto& [at, table] = entry;
        if (at != moveset && load(at + 4) == eliza_assist::kMovesetMagic && load(at + kTitleMoves) == table) return false;
        system_free(table);
        return true;
    });
    const uint32_t table = tables[moveset] = system_alloc(size);
    std::memcpy(guest_pointer(table), guest_pointer(moves.at), eliza_assist::kMoveSize * moves.count);
    Maker maker{table, moves.count, table + size - kListMemory, table + size, {}};
    make_moves(maker, numbers);
    store(moveset + kTitleMoves, table);
    store(moveset + kTitleCount, moves.count + kOwnMoves);
    if (std::getenv("TTT2_TRACE_TRANSFORMATION"))
        std::fprintf(stderr, "transformation: moveset %08X: %u moves and %u of the port's own (%u bytes of lists)\n",
                     moveset, moves.count, uint32_t{kOwnMoves}, maker.at - (table + size - kListMemory));
}

bool quickened(uint32_t player) {
    if (!g_on || !player) return false;
    const std::string_view name = name_of(load(player + kPlayerMove));
    return (name == kOut || name == kIn || is_own(name)) && form_of(player) != Form::kNone;
}

uint32_t continued(uint32_t player, uint32_t value) {
    if (is_own(name_of(load(player + kPlayerMove)))) return value;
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

uint32_t action(uint32_t id, uint32_t value) {
    static const uint32_t words = system_alloc(8);
    store(words, id);
    store(words + 4, value);
    return words;
}

uint32_t called_with(uint32_t player, uint32_t id, uint32_t value) {
    if (!g_on || !player || id != kCall || (value & 0xFF) != kCrashKind) return value;
    const uint32_t partner = load(player + kPlayerPartner);
    if (!partner || !transforms(form_of(player), form_of(partner)) ||
        own_move(load(partner + kPlayerMoveset), kOwnCrash) == ~0u)
        return value;
    return kFlyKind; // (the place: the caller's own)
}

uint32_t choose(uint32_t player, uint32_t row) {
    static const bool trace = std::getenv("TTT2_TRACE_TRANSFORMATION") != nullptr;
    // Who goes back to his own moveset, the move he does it from and the one he goes to.
    static uint32_t homeward = 0, homeward_from = 0, homeward_to = 0;
    if (!player || !row) return row;
    const Form own = form_of(player);
    if (own == Form::kNone) return row;
    const uint32_t partner = load(player + kPlayerPartner), moveset = load(player + kPlayerMoveset),
                   move = load(player + kPlayerMove);
    if (!partner || !moveset) return row;
    if (name_of(move).ends_with("_Direct") && !load(player + kPlayerAlone) && transforms(own, form_of(partner)) &&
        title_lacks(player, partner)) {
        // A scene before or after the fight: the one with one man in it.
        const std::string_view scene = name_of(moves_of(moveset)[load16(row + kRowMove)]), one = scene_for_one(scene);
        const uint32_t to = one == scene ? ~0u : number_of(moveset, one);
        return to == ~0u ? row : instead(row, to);
    }
    if (!g_on && !trace) return row;
    // Whose moves the rows are: his own, or, as he reels from a hit, the attacker's. (The title looks at his stance's
    // rows in the same frame as a stun ends, so it is not always the moveset of the move he is in.)
    const uint32_t rows_moveset = load(player + kPlayerRowsMoveset);
    const bool home = homeward == player && homeward_from == move && rows_moveset == moveset;
    if (homeward == player) homeward = 0;
    const bool end = load(row) == kListEnd;
    // (One who is not in charge, the partner of a Tag Assault, leaves as everybody does: he is not drawn.)
    const bool team = g_on && load(player + kPlayerActive) && transforms(own, form_of(partner));
    // A launcher's own move for the tag, which would have called the partner by now.
    const auto call = g_calls.find(player);
    if (call != g_calls.end() && call->second.move != move) g_calls.erase(player);
    const bool launcher = team && g_calls.contains(player) && rows_moveset == moveset;
    if (end && !home && !launcher) return row;
    const uint32_t target = load16(row + kRowMove);
    const std::string_view from = name_of(move), to = name_of(moves_of(rows_moveset)[target]);
    uint32_t chosen = row;
    // Who goes on with a move of his own moveset, which the attacker's may not have: his own stance first, whose rows
    // the title looks at next, in this frame.
    const auto go_home = [&](uint32_t to_do) {
        chosen = make_row(kListEnd, load(row + kRowFirst), kOwnStance);
        homeward = player;
        homeward_from = move;
        homeward_to = to_do;
    };
    if (team && to == "Co_2pt_GrpM_n") {
        // The tag throw: where both shapes have its moves.
        const uint32_t grab = own_move(moveset, kOwnGrab);
        if (grab != ~0u && own_move(load(partner + kPlayerMoveset), kOwnHold) != ~0u) chosen = instead(row, grab);
    } else if (const uint32_t rise = own_move(moveset, kOwnRise);
               team && rise != ~0u && ((home && homeward_to == rise) || to == "dwChg_AoUkeHlp" || to == "dwChg_UtUkeHlp")) {
        // The Tag Crash of a winged shape.
        if (rows_moveset == moveset) chosen = make_row(0, 1, rise, kAtOnce);
        else go_home(rise);
    } else if (team && (home || launcher || tags_out(from, to, load(row + kRowButtons)))) {
        Pair mine, his;
        if (quick(load(partner + kPlayerMoveset), his) && quick(moveset, mine)) {
            if (rows_moveset == moveset) {
                chosen = make_row(0, 1, mine.out);
                g_launcher[player] = g_launcher[partner] = launcher;
            } else {
                go_home(mine.out);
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

using namespace cafe;

// A moveset as it is loaded: its links become addresses (once: its byte +2 says it is done).
PPC_FUNC(sub_040D1DA4_orig);
PPC_FUNC(sub_040D1DA4) {
    const uint32_t moveset = ctx.r[3];
    const bool done = ppc::ld8(base, moveset + 2) != 0;
    sub_040D1DA4_orig(ctx, base);
    if (!done) title::transformation::loaded(moveset);
}
