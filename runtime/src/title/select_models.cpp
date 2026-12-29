// The picked fighters as models on the character select screen.
//
// The title loads a fighter's files from the pick on (sub_0715F33C asks the
// loader for the slots of the picked records every frame), so the model is
// there about a second later, and nothing more is loaded for this. What the
// title does not do on this screen is draw a scene: its draw
// (sub_0715ECB8) passes the flags 59, every other mode with fighters -1.
//
// Slots: bit 0 the player, bit 1 the member (0 P1's first, 1 P2's first,
// 2 P1's second, 3 P2's second). The slots nobody is picked for hold the
// title's dummy.
//
// A picked fighter is put into the situation CUSTOMIZE shows fighters in
// (kind 27), alone: the title's set-up for all four (sub_039C2DB0) wants
// all four there. sub_041CF4B4 resets the player and reads the record,
// sub_041CFB0C places him and starts his first move. Then each frame he
// runs as in a battle's frame, but for him alone: his move
// (sub_0414FA10), his pose (sub_065D9FC0: with the look of head and eyes),
// his model's place (sub_0348FEF0). His model is skinned and drawn while
// his +996 is 1.
//
// The scene is drawn with the camera manager's current camera, one of its
// list; sub_060AEC38 makes one current and makes its matrices.
//
// The fighters' moves draw from the title's random numbers (+540, a move's
// variant); the numbers are put back after each frame here, so that what
// comes after (the random stage) is what it is without the models.

#include "title/select_models.h"

#include "title/select_light.h"

#include "cafe/export.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "cafe/sysmem.h"
#include "gpu/gpu.h"
#include "host/display_settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string_view>
#include <vector>

PPC_FUNC(sub_0715F33C_orig);

namespace cafe::title::select_models {
namespace {

constexpr uint32_t kModels = 0x107A71E8;    // -> the fighters' models (tk::CharacterManager)
constexpr uint32_t kLoaderHolder = 0x108CBDD0; // -> +48 the loader of the slots' files
constexpr uint32_t kSystem = 0x1084FEBC;    // +16 the random numbers' state, +732 the camera manager
constexpr uint32_t kSituation = 0x108A3C00; // the situation's kind
constexpr uint32_t kCustomize = 27;
constexpr uint32_t kNoRecord = 139;
constexpr uint32_t kRenderCamera = 17;      // the fight's camera, in the manager's list (+324)

// A player's fields.
constexpr uint32_t kX = 0, kZ = 8, kId = 84, kRecord = 88, kMoveset = 136, kOpponent = 152, kMoveFrame = 212, kMove = 280,
                   kFlags = 928, kMoreFlags = 932, kShown = 996, kColour = 7840;
constexpr uint32_t kStance = 0x8001; // a move by its alias
// A camera's.
constexpr uint32_t kEye = 0x10, kTarget = 0x20, kUp = 0x30, kNear = 0x40, kFar = 0x44, kFov = 0x48, kAspect = 0x50;

// The movie's clips by name (the title's strings): the four arts by slot.
constexpr uint32_t kArts[4] = {0x105311BC, 0x105311D0, 0x10531128, 0x1053113C};

struct Slot {
    uint32_t record = kNoRecord;
    bool placed = false;
    int frames = 0;           // since then
    uint32_t clip = 0;        // the move he shows himself with, while it runs (guest)
    uint32_t name = 0;        // the clip of his name, and where it was across
    float name_at = 0;
};

// Where the first and the second of a team stand (mm from the middle and
// from the front), and how far his name goes from the art's place (of 1280).
struct Place {
    float x, z, name;
};
constexpr Place kPlaces[2] = {{420, 0, 60}, {1060, -700, 0}};
constexpr float kFlash = 12; // frames a fighter comes out of the white
constexpr float kArtFades = 12; // ... and his art fades

Slot g_slots[4];
uint32_t g_movie = 0; // the screen's movie: its task
int g_runs = 0;       // draws until the scene is off: the screen's frames keep it on
std::atomic<bool> g_scene{false};

// The player's choice (display.ini's select_models), or TTT2_SELECT_MODELS (0 or 1) in its place. The game's Options
// change it while the game runs: off, the scene of the select screen before must not stay.
bool on() {
    const char* value = std::getenv("TTT2_SELECT_MODELS");
    const bool wanted = value != nullptr && *value != 0 ? std::strcmp(value, "0") != 0 : host::display::chosen().select_models;
    if (!wanted) g_scene = false;
    return wanted;
}

bool trace() {
    static const bool wanted = std::getenv("TTT2_TRACE_SELECT") != nullptr;
    return wanted;
}

uint32_t ld(uint32_t at) { return ppc::ld32(guest_base(), at); }
uint32_t ld8(uint32_t at) { return guest_base()[at]; }
void st(uint32_t at, uint32_t value) { ppc::st32(guest_base(), at, value); }
float ldf(uint32_t at) {
    const uint32_t word = ld(at);
    float value;
    std::memcpy(&value, &word, 4);
    return value;
}
void stf(uint32_t at, float value) {
    uint32_t word;
    std::memcpy(&word, &value, 4);
    st(at, word);
}

// Calls a guest function, the caller's registers kept.
uint32_t call(PPCContext& ctx, uint32_t function, std::initializer_list<uint32_t> args) {
    const PPCContext saved = ctx;
    const uint32_t result = call_guest(ctx, function, args);
    ctx = saved;
    return result;
}

uint32_t loader() {
    const uint32_t holder = ld(kLoaderHolder);
    return holder ? ld(holder + 48) : 0;
}

// Tests: TTT2_SELECT_CAST="record,record,record,record;..." has these
// stand there one four after the other, as if picked (by slot).
struct Cast {
    std::vector<std::array<uint32_t, 4>> fours;
    size_t at = 0;
    int rest = 0; // frames since all four are done
};
Cast& cast() {
    static Cast c = [] {
        Cast made;
        const char* text = std::getenv("TTT2_SELECT_CAST");
        for (uint32_t i = 0; text && *text; ++i) {
            char* end;
            const uint32_t record = static_cast<uint32_t>(std::strtoul(text, &end, 10));
            if (end == text) break;
            if (i % 4 == 0) made.fours.push_back({kNoRecord, kNoRecord, kNoRecord, kNoRecord});
            made.fours.back()[i % 4] = record;
            text = *end ? end + 1 : end;
        }
        return made;
    }();
    return c;
}

// The record picked for a slot (kNoRecord: none yet, or the second of a
// solo team, whose record repeats the first's).
uint32_t picked(uint32_t screen, uint32_t slot) {
    if (const Cast& c = cast(); !c.fours.empty()) return c.fours[c.at][slot];
    const uint32_t logic = ld(screen + 108), cursor = logic ? ld(logic + (slot & 1 ? 56 : 48)) : 0;
    if (!cursor || (slot >> 1) >= ld(cursor + 360)) return kNoRecord;
    return ld(cursor + 372 + 4 * (slot >> 1));
}

// Not online, and not where a team has more fighters than places here
// (Team Battle).
bool suits(uint32_t screen) {
    const uint32_t logic = ld(screen + 108);
    if (!logic || (ld(screen + 116) & 0x1000)) return false;
    for (uint32_t side : {48u, 56u})
        if (const uint32_t cursor = ld(logic + side); cursor && ld(cursor + 360) > 2) return false;
    return true;
}

// The slot's files are there: this record's, with nothing on the way.
bool loaded(PPCContext& ctx, uint32_t slot, uint32_t record) {
    const uint32_t state = loader() + 28 + 56 * slot;
    return ld8(state + 1) == 0 && ld(state + 12) == record && call(ctx, 0x065D10FC, {ld(kModels), slot}) != 0;
}

// ---- the move a fighter shows himself with

std::string_view name_of(uint32_t move) {
    const uint32_t name = ld(move);
    return name ? reinterpret_cast<const char*>(guest_base() + name) : std::string_view();
}

constexpr uint32_t kAdded = 64; // the added fighters' ids: from here on

// The taunts by name, of those who have one, by the first letters of the
// intro poses (see show_move), which are a fighter's own; an added fighter has his donor's
// there and his taunt by its name alone. (Movesets hold copies of other
// fighters' moves too.)
struct Taunt {
    const char* fighter;
    const char* name;
};
constexpr Taunt kTaunts[] = {
    {"re", "Re_sFUN00"},   {"ym", "Ym_sFUN10_"},  {"hw", "Hw_sFUN00_"},     {"fu", "Fu_sFUN00_"},  {"jz", "Jz_sFUN00_"},
    {"jl", "Jl_sFUN00_"},  {"km", "Km_sFUN00_"},  {"bx", "Bx_sFUN00_"},     {"he", "He_sFUN00_"},  {"bo", "Uk_SUPER_1"},
    {"ta", "Ta_ap"},       {"pn", "Km_sFUN00_"},  {"j8", "J8_Fun00"},       {"og", "Og_sFUN01_"},  {"fl", "Fl_dragon05"},
    {"mh", "Mh_sFUN00_"},  {"mc", "Mc_sFUN00_"},  {"bv", "Bv_kyoro"},       {"sb", "Sb_SUPER_1"},  {"", "Cat_sFUN00_"},
    {"", "Dc_sFUN00_"},    {"", "Kt_sFUN00_"},    {"", "Ka_chouhatsu1p"},   {"", "My_Taunt"},      {"", "Mz_Taunt"},
    {"", "Ba_SUPER_1"},    {"", "Wkz_sFUN00_"},   {"", "Na_sFUN00_"},       {"", "Nd_sFUN01_"},    {"", "Zbr_sFUN00_"},
    {"", "Lon_sFUN00_"},
};

// His taunt, else his pose of the team intro: `<xx>_sls` on the left,
// `<xx>_srs` on the right, both open to the camera. 0: none.
uint32_t show_move(uint32_t player, bool right) {
    const uint32_t moveset = ld(player + kMoveset), moves = moveset ? ld(moveset + 416) : 0, count = moveset ? ld(moveset + 420) : 0;
    if (!moves || count > 8192) return 0;
    const auto find = [&](auto&& wanted) {
        for (uint32_t i = 0; i < count; ++i)
            if (wanted(name_of(moves + 112 * i))) return moves + 112 * i;
        return 0u;
    };
    // (mk_sls: in every moveset)
    const uint32_t pose = find([&](std::string_view name) { return name.size() == 6 && name.ends_with(right ? "_srs" : "_sls") && !name.starts_with("mk"); });
    const std::string_view fighter = !pose || ld(player + kId) >= kAdded ? std::string_view() : name_of(pose).substr(0, 2);
    for (const Taunt& taunt : kTaunts)
        if (fighter == taunt.fighter)
            if (const uint32_t move = find([&](std::string_view name) { return name == taunt.name; })) return move;
    return pose;
}

void start_move(PPCContext& ctx, uint32_t player, uint32_t move) { // (from the next frame on)
    call(ctx, 0x04153FEC, {player, move});
}

// What a move does on its frames besides moving the body: of those only
// the fingers, the face and the eyelids are wanted here (not the intro's
// camera, nor its last one, which hides the fighter).
void run_properties(PPCContext& ctx, uint32_t player) {
    static const uint32_t property = system_alloc(8);
    const uint32_t move = ld(player + kMove), frame = ld(player + kMoveFrame);
    for (uint32_t row = move ? ld(move + 80) : 0, n = 0; row && ld(row) && n < 64; row += 12, ++n) {
        const uint32_t when = ld(row), id = ld(row + 4);
        if (when != (frame == 1 ? 0x8001u : frame) || !((id >= 0x82D5 && id <= 0x82DE))) continue;
        st(property, id), st(property + 4, ld(row + 8));
        for (uint32_t pass : {1u, 0u}) call(ctx, 0x03AE86A0, {player, property, pass});
    }
}

// ---- where he looks

const float* g_target = nullptr; // while his pose is made: what his head and eyes turn to, else his opponent

// His pose, his head and eyes turned to `target`. The title turns them to
// the opponent, in moves that allow it.
void pose(PPCContext& ctx, uint32_t slot, uint32_t player, const float target[3]) {
    const uint32_t move = ld(player + kMove), allows = move ? ld(move + 92) : 0, flags = ld(player + kFlags), more = ld(player + kMoreFlags);
    if (move) st(move + 92, allows | 0x20);
    st(player + kFlags, flags | 0x20000000), st(player + kMoreFlags, more | 0x200);
    g_target = target;
    call(ctx, 0x065D9FC0, {ld(kModels), slot, 255});
    g_target = nullptr;
    if (move) st(move + 92, allows);
    st(player + kFlags, flags), st(player + kMoreFlags, more);
}

// Whether a picked fighter is still on the way, or showing himself.
bool busy() {
    return std::any_of(std::begin(g_slots), std::end(g_slots), [](const Slot& s) { return s.record != kNoRecord && (!s.placed || s.clip); });
}

void place(PPCContext& ctx, uint32_t slot, uint32_t player) {
    st(kSituation, kCustomize);
    st(player + kRecord, g_slots[slot].record);
    call(ctx, 0x041CF4B4, {player, 1, 0, 1});
    call(ctx, 0x041CFB0C, {player, call(ctx, 0x05C5EF74, {slot ^ 1u}), kCustomize, 0});
    Slot& s = g_slots[slot];
    s.placed = true;
    s.clip = show_move(player, slot & 1);
    if (s.clip) start_move(ctx, player, (s.clip - ld(ld(player + kMoveset) + 416)) / 112);
    if (trace()) std::fprintf(stderr, "ttt2: select models: slot %u, fighter %u: shows himself with %.*s\n", slot, ld(player + kId),
                              s.clip ? static_cast<int>(name_of(s.clip).size()) : 4, s.clip ? name_of(s.clip).data() : "none");
}

constexpr float kEyeAt[3] = {0, 1290, 5200}, kLooksAt[3] = {0, 1165, 0}, kLens = 28.8f; // (the lens: degrees across the picture)

void camera(PPCContext& ctx) {
    const uint32_t manager = ld(ld(kSystem) + 732), at = manager ? ld(manager + 324 + 4 * kRenderCamera) : 0;
    if (!at) return;
    for (uint32_t i = 0; i < 3; ++i) {
        stf(at + kEye + 4 * i, kEyeAt[i]);
        stf(at + kTarget + 4 * i, kLooksAt[i]);
        stf(at + kUp + 4 * i, i == 1 ? 1.0f : 0.0f);
    }
    stf(at + kNear, 100), stf(at + kFar, 100000), stf(at + kFov, kLens), stf(at + kAspect, 16.0f / 9.0f);
    call(ctx, 0x060AEC38, {manager, kRenderCamera});
}

void reset() { // (another visit to the screen)
    g_scene = false;
    g_runs = 0;
    for (Slot& s : g_slots) s = {};
}

void frame(PPCContext& ctx, uint32_t screen) {
    const uint32_t models = ld(kModels), system = ld(kSystem);
    if (!models || !loader() || !system) return;
    const uint32_t random[2] = {ld(system + 16), ld(system + 20)};
    for (uint32_t slot = 0; slot < 4; ++slot) {
        const uint32_t record = picked(screen, slot), player = call(ctx, 0x05C5EF74, {slot});
        Slot& s = g_slots[slot];
        if (record != s.record) s = {record};
        if (!s.placed) {
            st(player + kShown, 0); // (a dummy, or a fighter on the way)
            if (record == kNoRecord || !loaded(ctx, slot, record)) continue;
            place(ctx, slot, player);
        }
        const float side = slot & 1 ? 1.0f : -1.0f;
        const Place& where = kPlaces[slot >> 1];
        stf(player + kX, side * where.x);
        stf(player + kZ, where.z);
        const uint32_t at = call(ctx, 0x04E18390, {player});
        stf(at + 48, ldf(player + kX)), stf(at + 56, ldf(player + kZ));
        call(ctx, 0x0414FA10, {player, ld(player + kOpponent), 0});
        run_properties(ctx, player);
        if (s.clip && s.frames > 1 && (ld(player + kMove) != s.clip || ld(player + kMoveFrame) + 1 >= ld(s.clip + 60))) { // (it is over)
            if (trace()) std::fprintf(stderr, "ttt2: select models: slot %u: %d frames of %u, move %08X\n", slot, s.frames, ld(s.clip + 60), ld(player + kMove));
            s.clip = 0;
            start_move(ctx, player, kStance);
        }
        st(player + kShown, s.frames >= 2); // (his first pose is none)
        const float gain = 1 + 14 * std::pow(std::max(0.0f, 1 - static_cast<float>(s.frames) / kFlash), 2.0f);
        for (uint32_t i = 0; i < 3; ++i) stf(player + kColour + 4 * i, gain);
        const float away[3] = {-side * 3000, 1500, 300};
        pose(ctx, slot, player, s.clip ? kEyeAt : away);
        call(ctx, 0x0348FEF0, {player});
        for (uint32_t face : {7940u, 7944u, 7948u})
            if (const uint32_t at_face = ld(player + face)) call(ctx, ld(ld(at_face + 36) + 28), {at_face});
        for (uint32_t fingers : {0x03B7E078u, 0x03B7E0C0u, 0x03B7E108u, 0x03B7E150u, 0x03B7E198u, 0x03B7E1E0u}) call(ctx, fingers, {player});
        ++s.frames;
        g_scene = true;
    }
    st(system + 16, random[0]), st(system + 20, random[1]);
    if (g_scene) {
        g_runs = 3;
        camera(ctx);
    }
}

// A frame with a test's fighters: the title asks for their files with
// their records in the place of the picked ones.
void run_cast(PPCContext& ctx, uint32_t screen) {
    Cast& c = cast();
    const uint32_t logic = ld(screen + 108);
    uint32_t kept[4], at[4];
    for (uint32_t slot = 0; slot < 4; ++slot) {
        at[slot] = ld(logic + (slot & 1 ? 56 : 48)) + 372 + 4 * (slot >> 1);
        kept[slot] = ld(at[slot]), st(at[slot], c.fours[c.at][slot]);
    }
    PPCContext own = ctx;
    sub_0715F33C_orig(own, guest_base());
    for (uint32_t slot = 0; slot < 4; ++slot) st(at[slot], kept[slot]);
    frame(ctx, screen);
    c.rest = busy() ? 0 : c.rest + 1;
    if (c.rest > 60 && c.at + 1 < c.fours.size()) ++c.at, c.rest = 0;
}

} // namespace

bool scene_on() { return g_scene; }

// The arts are clips of the screen's movie, each the art in its frame
// (depth 0), flashes over it (1, 2) and the fighter's name (3 or 4). Of a
// fighter who stands there the art goes, and the name goes over his head.
void arts_placed(PPCContext& ctx) {
    if (!g_scene || !g_movie) return;
    const uint32_t root = call(ctx, 0x08C6E260, {ld(ld(g_movie + 84) + 4)});
    for (uint32_t slot = 0; root && slot < 4; ++slot) {
        Slot& s = g_slots[slot];
        const uint32_t clip = s.placed ? call(ctx, 0x08C5A6F0, {root, kArts[slot]}) : 0, list = clip ? ld(clip + 216 + 40) : 0;
        if (!list) continue;
        const float t = std::min(1.0f, static_cast<float>(s.frames) / kArtFades), left = 1 - t;
        const uint32_t first = ld(list + 4), count = (ld(list + 8) - first) / 4;
        for (uint32_t depth = 0; depth < std::min(count, 8u); ++depth) {
            const uint32_t part = ld(first + 4 * depth);
            if (!part) continue;
            if (depth < 3) {
                ppc::st16(guest_base(), part + 94, static_cast<uint16_t>(256 * left)); // (its opacity)
            } else {
                if (s.name != part) s.name = part, s.name_at = ldf(part + 56);
                stf(part + 56, s.name_at + kPlaces[slot >> 1].name * (slot & 1 ? 1 : -1) * t * (2 - t));
            }
            guest_base()[part + 205] = 1; // (changed)
        }
    }
}

} // namespace cafe::title::select_models

using namespace cafe::title::select_models;

PPC_FUNC(sub_06F4A6A8_orig);
PPC_FUNC(sub_06F4A6A8) { // the screen's movie starts
    g_movie = ctx.r[3];
    reset();
    sub_06F4A6A8_orig(ctx, base);
}

PPC_FUNC(sub_0715F33C) { // each frame while picking and on the way out: the picked slots' files
    const uint32_t screen = ctx.r[3];
    // (The loader takes more than two fighters only when told: before, the seconds would wait for the fight.)
    const bool here = on() && suits(screen);
    if (const uint32_t files = here ? loader() : 0; files && ld8(files + 320) && !ld8(files + 329)) call(ctx, 0x044C2898, {ld(kLoaderHolder)});
    if (here && !cast().fours.empty()) {
        run_cast(ctx, screen);
        return;
    }
    sub_0715F33C_orig(ctx, base);
    if (here) frame(ctx, screen);
}

// Both teams are there: the title waits 90 frames or for a button, then
// fades out. The last ones picked get to finish what they show.
PPC_FUNC(sub_07162A98_orig);
PPC_FUNC(sub_07162A98) {
    const uint32_t frames = ctx.r[3] + 20; // (in this state; the low half)
    static int held = 0;
    if (ld(frames) < 60) held = 0;
    if (scene_on() && busy() && ld(frames) >= 85 && ++held < 300) st(frames, 80);
    sub_07162A98_orig(ctx, base);
}

PPC_FUNC(sub_085195C0);
PPC_FUNC(sub_0715ECB8_orig);
PPC_FUNC(sub_0715ECB8) { // its draw: with the 3D scene
    if (scene_on() && --g_runs < 0) reset(); // (its frames are over)
    if (on()) cafe::title::select_light::screen_drawn();
    if (!scene_on()) {
        sub_0715ECB8_orig(ctx, base);
        return;
    }
    cafe::gpu::put_models_before_background(); // (the movie's background goes behind it: gpu/vulkan/backdrop.cpp)
    ctx.r[3] = ld(ld(ctx.r[3] + 4) + 104);
    ctx.r[4] = cast().fours.empty() ? ~0u : ~0x38u; // (a test's: without the 2D layer)
    sub_085195C0(ctx, base);
}

PPC_FUNC(sub_03C7A600_orig);
PPC_FUNC(sub_03C7A600) { // where a part of a fighter is (r4 out: x, y, z): the opponent's head, for the look
    if (g_target == nullptr) {
        sub_03C7A600_orig(ctx, base);
        return;
    }
    for (uint32_t i = 0; i < 3; ++i) stf(ctx.r[4] + 4 * i, g_target[i]);
}
