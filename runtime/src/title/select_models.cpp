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

#include "cafe/export.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "host/display_settings.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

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
constexpr uint32_t kX = 0, kZ = 8, kRecord = 88, kOpponent = 152, kShown = 996;
// A camera's.
constexpr uint32_t kEye = 0x10, kTarget = 0x20, kUp = 0x30, kNear = 0x40, kFar = 0x44, kFov = 0x48, kAspect = 0x50;

// The movie's clips by name (the title's strings): the background, and the
// four arts by slot.
constexpr uint32_t kBack = 0x105310BC, kArts[4] = {0x105311BC, 0x105311D0, 0x10531128, 0x1053113C};

struct Slot {
    uint32_t record = kNoRecord;
    bool placed = false;
    uint32_t frames = 0; // since then
};

Slot g_slots[4];
uint32_t g_screen = 0, g_movie = 0; // the select mode's object and its movie's task
std::atomic<bool> g_scene{false};

// The player's choice (display.ini's select_models), or TTT2_SELECT_MODELS (0 or 1) in its place. The game's Options
// change it while the game runs: off, the scene of the select screen before must not stay.
bool on() {
    const char* value = std::getenv("TTT2_SELECT_MODELS");
    const bool wanted = value != nullptr && *value != 0 ? std::strcmp(value, "0") != 0 : host::display::chosen().select_models;
    if (!wanted) g_scene = false;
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

// The record picked for a slot (kNoRecord: none yet).
uint32_t picked(uint32_t screen, uint32_t slot) {
    const uint32_t logic = ld(screen + 108), cursor = logic ? ld(logic + (slot & 1 ? 56 : 48)) : 0;
    return cursor ? ld(cursor + 372 + 4 * (slot >> 1)) : kNoRecord;
}

// The slot's files are there: this record's, with nothing on the way.
bool loaded(PPCContext& ctx, uint32_t slot, uint32_t record) {
    const uint32_t state = loader() + 28 + 56 * slot;
    return ld8(state + 1) == 0 && ld(state + 12) == record && call(ctx, 0x065D10FC, {ld(kModels), slot}) != 0;
}

void place(PPCContext& ctx, uint32_t slot, uint32_t player) {
    st(kSituation, kCustomize);
    st(player + kRecord, g_slots[slot].record);
    call(ctx, 0x041CF4B4, {player, 1, 0, 1});
    call(ctx, 0x041CFB0C, {player, call(ctx, 0x05C5EF74, {slot ^ 1u}), kCustomize, 0});
    g_slots[slot].placed = true;
}

void camera(PPCContext& ctx) {
    const uint32_t manager = ld(ld(kSystem) + 732), at = manager ? ld(manager + 324 + 4 * kRenderCamera) : 0;
    if (!at) return;
    const float eye[3] = {0, 1150, 5200}, target[3] = {0, 1000, 0};
    for (uint32_t i = 0; i < 3; ++i) {
        stf(at + kEye + 4 * i, eye[i]);
        stf(at + kTarget + 4 * i, target[i]);
        stf(at + kUp + 4 * i, i == 1 ? 1.0f : 0.0f);
    }
    stf(at + kNear, 100), stf(at + kFar, 100000), stf(at + kFov, 24), stf(at + kAspect, 16.0f / 9.0f);
    call(ctx, 0x060AEC38, {manager, kRenderCamera});
}

void frame(PPCContext& ctx, uint32_t screen) {
    if (screen != g_screen) {
        g_screen = screen;
        g_scene = false;
        for (Slot& s : g_slots) s = {};
    }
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
        const float side = slot & 1 ? 1.0f : -1.0f, back = static_cast<float>(slot >> 1);
        stf(player + kX, side * (700 + 700 * back));
        stf(player + kZ, -700 * back);
        const uint32_t at = call(ctx, 0x04E18390, {player});
        stf(at + 48, ldf(player + kX)), stf(at + 56, ldf(player + kZ));
        call(ctx, 0x0414FA10, {player, ld(player + kOpponent), 0});
        st(player + kShown, 1);
        call(ctx, 0x065D9FC0, {models, slot, 255});
        call(ctx, 0x0348FEF0, {player});
        ++s.frames;
        g_scene = true;
    }
    st(system + 16, random[0]), st(system + 20, random[1]);
    if (g_scene) {
        if (g_movie) call(ctx, 0x06EF9C4C, {g_movie, kBack, 0});
        camera(ctx);
    }
}

} // namespace

bool scene_on() { return g_scene; }

void arts_placed(PPCContext& ctx) {
    if (!g_scene || !g_movie) return;
    for (uint32_t slot = 0; slot < 4; ++slot) {
        if (g_slots[slot].placed) call(ctx, 0x06EF9C4C, {g_movie, kArts[slot], 0});
    }
}

} // namespace cafe::title::select_models

using namespace cafe::title::select_models;

PPC_FUNC(sub_06F4A6A8_orig);
PPC_FUNC(sub_06F4A6A8) { // the screen's movie starts
    g_movie = ctx.r[3];
    sub_06F4A6A8_orig(ctx, base);
}

PPC_FUNC(sub_0715F33C_orig);
PPC_FUNC(sub_0715F33C) { // each frame while picking and on the way out: the picked slots' files
    const uint32_t screen = ctx.r[3];
    // (The loader takes more than two fighters only when told: before, the seconds would wait for the fight.)
    if (const uint32_t files = on() ? loader() : 0; files && ld8(files + 320) && !ld8(files + 329)) call(ctx, 0x044C2898, {ld(kLoaderHolder)});
    sub_0715F33C_orig(ctx, base);
    if (on()) frame(ctx, screen);
}

PPC_FUNC(sub_085195C0);
PPC_FUNC(sub_0715ECB8_orig);
PPC_FUNC(sub_0715ECB8) { // its draw: with the 3D scene
    if (!scene_on()) {
        sub_0715ECB8_orig(ctx, base);
        return;
    }
    ctx.r[3] = ld(ld(ctx.r[3] + 4) + 104);
    ctx.r[4] = ~0u;
    sub_085195C0(ctx, base);
}
