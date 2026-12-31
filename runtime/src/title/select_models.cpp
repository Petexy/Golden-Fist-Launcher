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
//
// The VS screen before the fight shows them in the same way, as soon as all
// are loaded (below: versus_frame). docs/ARCHITECTURE.md, "Fighters as
// models on the select screen", has all of it.

#include "title/select_models.h"

#include "title/select_light.h"
#include "title/select_room.h"
#include "title/select_voice.h"
#include "title/unseen_ask.h"
#include "title/versus_picture.h"

#include "cafe/export.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "cafe/sysmem.h"
#include "gpu/gpu.h"
#include "gpu/light_wait.h"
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
#include <unordered_set>
#include <utility>
#include <vector>

PPC_FUNC(sub_0715F33C_orig);
PPC_FUNC(sub_044BE1EC_orig); // (hooked in roster.cpp)
PPC_FUNC(sub_085195C0_orig);

namespace cafe::title::select_models {
namespace {

constexpr uint32_t kModels = 0x107A71E8;    // -> the fighters' models (tk::CharacterManager)
constexpr uint32_t kLoaderHolder = 0x108CBDD0; // -> +48 the loader of the slots' files
constexpr uint32_t kSystem = 0x1084FEBC;    // +16 the random numbers' state, +732 the camera manager
constexpr uint32_t kSituation = 0x108A3C00; // the situation's kind
constexpr uint32_t kSprings = 0x107AB0CC;  // -> +560 whether hair and clothes swing (a byte: a fight's frame says so each time)
constexpr uint32_t kCustomize = 27;
constexpr uint32_t kMatchObject = 0x10872CB8; // -> +208 the fade over the whole picture, its +20 1 while it runs
constexpr uint32_t kNoRecord = 139;
constexpr uint32_t kModeManager = 0x06ECB1B0, kTeamBattle = 14; // (the function that gives it: +444 the mode)
constexpr uint32_t kNoScene = 59, kScene = 4; // what the title draws of a picture: all but the 3D scene; that
constexpr uint32_t kSolo = 2; // a side's play style: 1 a tag team, 2 one fighter, 3 Pair Play
constexpr uint32_t kRenderCamera = 17;      // the fight's camera, in the manager's list (+324)

// A player's fields. (kProgress: the frame of his move, 4096 to one; the title makes kMoveFrame and kTime from it.)
constexpr uint32_t kX = 0, kZ = 8, kFaces = 12, kFloor = 72, kId = 84, kRecord = 88, kMoveset = 136, kOpponent = 152, kYaw = 190, kMoveFrame = 212, kTime = 248, kProgress = 256, kMove = 280, kBlendsOver = 516,
                   kBends = 916, kFlags = 928, kMoreFlags = 932, kShown = 996, kRaised = 1776, kBlend = 2992, kColour = 7840, kHisSprings = 7932;
constexpr uint32_t kHeadTurn = 13248; // a model's: how far Mokujin's head is turned round (sub_069DCD44); made of what was there, not always a number
constexpr uint32_t kStance = 0x8001; // a move by its alias
constexpr uint32_t kHead = 5; // of his bones
// A camera's.
constexpr uint32_t kEye = 0x10, kTarget = 0x20, kUp = 0x30, kNear = 0x40, kFar = 0x44, kFov = 0x48, kAspect = 0x50;

// The movies' clips by name (the title's strings): the four arts by slot.
constexpr uint32_t kArts[4] = {0x105311BC, 0x105311D0, 0x10531128, 0x1053113C}, kVersusArts[4] = {0x1052DD58, 0x1052DD6C, 0x1052DD30, 0x1052DD44};

constexpr int kInto = 36; // frames from one move into the next (what he shows himself with, his stance): his body's turn as well

// A bone's place and turn (three rows), or how one goes from one to another.
using Place3 = std::array<float, 12>;
// A pose he was placed by: the bones all fighters have, in the world.
struct Pose {
    bool shows = false; // (of what he shows himself with, else of his stance)
    std::vector<Place3> bones;
};
struct Slot {
    uint32_t record = kNoRecord;
    bool placed = false;
    int frames = 0;           // since then
    uint32_t clip = 0;        // the move he shows himself with, while it runs (guest)
    uint32_t facing[13] = {}; // the way he faces (keep_facing)
    int yaw = 0;              // his body's own turn as the title places him (to the opponent)
    uint32_t from = 1;        // ... and the frame of it he starts with
    float turn[2] = {};       // how far his body is turned (radians): in that move, in his stance
    float turned = 0;         // ... and now
    int into = kInto;         // frames since he goes into another move, until he is in it
    float turned_from = 0, turns_to = 0; // his body's turn meanwhile
    float looks = 0, looks_from = 0; // where he looks: 0 to the camera, 1 to the other team
    uint32_t to = 0;          // ... and the one he goes into his stance from
    bool picked = false;      // it is one of kPicked
    bool strikes = false;     // it is a pose alone: he is shown in his stance, and strikes it
    float back = 0, up = 0;   // how much further back and up he stands than his place (mm), for his size
    float off[2] = {};        // where his chest is from the player (x, z), followed slowly
    float chest[3] = {}, heads = 0; // ... and in the picture before (x, z, y), and the way it pointed
    float stood = 0;          // how much higher he stood in the move he comes from, at its end
    float over = 0;           // how far his head is from his place in his stance (x)
    std::array<float, 8> name_at{}, name_put{}; // where the movie has each part of his name's clip across (by depth), and where it was put
    float name_box[2] = {}, name_from = 0; // the name's picture across as the movie made it, and where the part was then
    float name_goes = 0;                   // how far outwards it goes from there
    uint32_t tried = 0; // the picture that asked for his shaders
    int waited = 0;     // frames he stayed unseen longer, until they were there
    std::vector<Pose> poses; // the ones he was placed by, until his skin is there to be posed with them
    select_room::Shape stands, shows; // the room he takes in his stance, and while he shows himself
    std::array<float, 2> at{}, goes{}, from_at{}; // the place his chest is at (x, z), the one it is to be at, and the one it goes there from
    int moves = kInto;  // frames since then
};

// The camera; where they stand is worked out for each four (select_room.h).
constexpr float kEyeAt[3] = {0, 1247, 5824}, kLooksAt[3] = {0, 1107, 0}, kLens = 28.8f; // (the lens: degrees across the picture)
constexpr select_room::Picture kPicture{kEyeAt[2], 0.25676f * kEyeAt[2]};
// Nobody's eyes are higher in the picture than this, by slot (of 720 from the
// top): under the names, and over player 1's second is the player's plate too.
constexpr float kEyesAt[4] = {118, 118, 145, 118};
// The VS screen's names (of 1280): how far in their pictures the letters begin,
// and how far from the picture's middle those of a first and a second are.
constexpr float kNameEdge = 13, kNamesAt[2] = {143, 411};
constexpr int kHidden = 20;  // frames a fighter moves unseen first: his hair and clothes come to rest
// .. and in one of them he is drawn as he will be, in a picture that is not shown: the traced light's shaders take the driver
// half a second to two the first time, and they are made beside the game, with his art still there. (At most so long.)
constexpr int kTries = 2, kLongestWait = 300, kMeasured = 8;
constexpr float kMoves = 300; // how far hands and feet go in a gesture, at least (mm)
constexpr uint32_t kPoses = 45; // frames more that one of kPicked holds his pose (his game has some stand so for seven seconds)
constexpr uint32_t kStrikes = 96; // frames of a pose without one: into it, and there for a second
constexpr int kSeen = 10;         // ... and the frames he is seen in his stance before
constexpr uint32_t kThroughShows = 16; // poses of what he shows himself with that are looked at for the room it takes
constexpr uint32_t kBody = 138; // the bones all fighters have; after them hair, clothes and what they carry
constexpr float kFlash = 12; // frames a fighter comes out of the white
constexpr float kArtFades = 12; // ... and his art fades

Slot g_slots[4];
uint32_t g_movie = 0; // the screen's movie: its task
bool g_art_there[2] = {}, g_beside_art[2] = {}; // by side: the second's art is there; .. and stands beside a first whose partner is still being chosen
int g_runs = 0;       // draws until the scene is off: the screen's frames keep it on
std::atomic<bool> g_scene{false};
UnseenAsk g_ask; // (the picture that asks for shaders)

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
uint32_t picked(PPCContext& ctx, uint32_t screen, uint32_t slot) {
    if (const Cast& c = cast(); !c.fours.empty()) return c.fours[c.at][slot];
    const uint32_t logic = ld(screen + 108), cursor = logic ? ld(logic + (slot & 1 ? 56 : 48)) : 0;
    if (!cursor || (slot >> 1) >= ld(cursor + 360)) return kNoRecord;
    if (slot >> 1 && call(ctx, ld(ld(cursor) + 116), {cursor}) == kSolo) return kNoRecord;
    return ld(cursor + 372 + 4 * (slot >> 1));
}

// Not online, and not in Team Battle, whose teams stand there as small faces.
bool suits(PPCContext& ctx, uint32_t screen) {
    const uint32_t logic = ld(screen + 108), mode = call(ctx, kModeManager, {});
    if (!logic || (ld(screen + 116) & 0x1000) || (mode && ld(mode + 444) == kTeamBattle)) return false;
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
constexpr uint32_t kMokujin = 18, kCombot = 49; // these fight with others' moves

// The taunts by name, of those who have one, by the first letters of the
// intro poses (see show_move), which are a fighter's own; an added fighter has his donor's
// there and his taunt by its name alone. (Movesets hold copies of other
// fighters' moves too.)
struct Taunt {
    const char* fighter;
    const char* name;
};
constexpr Taunt kTaunts[] = {
    {"re", "Re_sFUN00"},   {"hw", "Hw_sFUN00_"},     {"fu", "Fu_sFUN00_"},  {"jz", "Jz_sFUN00_"},
    {"jl", "Jl_sFUN00_"},  {"km", "Km_sFUN00_"},  {"bx", "Bx_sFUN00_"},     {"he", "He_sFUN00_"},  {"bo", "Uk_SUPER_1"},
    {"ta", "Ta_ap"},       {"pn", "Km_sFUN00_"},  {"j8", "J8_Fun00"},       {"og", "Og_sFUN01_"},  {"fl", "Fl_dragon05"},
    {"mh", "Mh_sFUN00_"},  {"mc", "Mc_sFUN00_"},  {"bv", "Bv_kyoro"},       {"sb", "Sb_SUPER_1"},  {"", "Cat_sFUN00_"},
    {"", "Dc_sFUN00_"},    {"", "Kt_sFUN00_"},    {"", "Ka_chouhatsu1p"},   {"", "My_Taunt"},      {"", "Mz_Taunt"},
    {"", "Ba_SUPER_1"},    {"", "Wkz_sFUN00_"},   {"", "Na_sFUN00_"},       {"", "Nd_sFUN01_"},    {"", "Zbr_sFUN00_"},
    {"", "Lon_sFUN00_"},
};

// What a fighter from Tekken 8 does there when he is picked, for the left side
// and the right: the importer adds these to his moves. They are made for this:
// his forward goes to the camera, against its view, and they end in a pose.
constexpr std::string_view kPicked[2] = {"T8_select_l", "T8_select_r"};

// What he can show himself with, the best first: that, else his taunt, else how
// he presents himself in the intro. That one has two moves for either side of the
// picture (`l`, `r`), all open to the camera: `<xx>_sl?` ends with `m` for the
// one who fights first, who has a gesture and then stands in his pose, and
// with `s` for his partner, mostly the pose alone. An added fighter's come
// from his own game, where the partner's are the shorter ones.
std::array<uint32_t, 5> show_moves(uint32_t player, bool right) {
    std::array<uint32_t, 5> found{};
    const uint32_t moveset = ld(player + kMoveset), moves = moveset ? ld(moveset + 416) : 0, count = moveset ? ld(moveset + 420) : 0;
    if (!moves || count > 8192) return found;
    const auto find = [&](auto&& wanted) {
        for (uint32_t i = 0; i < count; ++i)
            if (wanted(name_of(moves + 112 * i))) return moves + 112 * i;
        return 0u;
    };
    if (const uint32_t picked = find([&](std::string_view name) { return name == kPicked[right]; })) {
        found[0] = picked;
        return found;
    }
    const uint32_t id = ld(player + kId);
    const bool lent = id == kMokujin || id == kCombot, added = id >= kAdded; // (Mokujin's own poses are in every moveset)
    const auto intro = [&](bool on_the_right, bool partner) {
        const char end[5] = {'_', 's', on_the_right ? 'r' : 'l', partner ? 's' : 'm', 0};
        return find([&](std::string_view name) { return name.size() == 6 && name.ends_with(end) && name.starts_with("mk") == lent; });
    };
    for (uint32_t i = 0; i < 4; ++i) found[1 + i] = intro(right != (i % 2 == 1), added != (i >= 2));
    const std::string_view fighter = !found[1] || added ? std::string_view() : name_of(found[1]).substr(0, 2);
    for (const Taunt& taunt : kTaunts)
        if (fighter == taunt.fighter && !found[0]) found[0] = find([&](std::string_view name) { return name == taunt.name; });
    return found;
}

uint32_t move_number(uint32_t player, uint32_t move) { return (move - ld(ld(player + kMoveset) + 416)) / 112; }

void start_move(PPCContext& ctx, uint32_t player, uint32_t move) { // (from the next frame on)
    call(ctx, 0x04153FEC, {player, move});
}

// What a move does on its frames besides moving the body: of those only
// the fingers and what of him has animations of its own (0x82DE: wings, a
// tail) are wanted here (not the intro's camera, nor its last one, which
// hides the fighter; a face comes with its voice alone: select_voice.cpp).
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

bool g_asks = false; // the select screen asks for files
uint32_t g_lent[4] = {kNoRecord, kNoRecord, kNoRecord, kNoRecord}; // whom moves were lent to
const float* g_target = nullptr; // while his pose is made: what his head and eyes turn to, else his opponent

// His pose as the move has it. The title then bends neck, arms and legs to
// where a fight has them (sub_064AD114), from a state in the model that no
// fight has begun here: heads tipped back. Bit 0x1000 is its own switch.
void plain_pose(PPCContext& ctx, uint32_t slot, uint32_t player) {
    const uint32_t bends = ld(player + kBends);
    st(player + kBends, bends | 0x1000);
    call(ctx, 0x065D9FC0, {ld(kModels), slot, 255});
    st(player + kBends, bends);
}

// His pose, his head and eyes turned to `target`. The title turns them to
// the opponent, in moves that allow it, and not at all while the opponent's
// model is not there: the first one picked is his own until then, but for
// what he shows himself with. The head's target is asked for (sub_03C7A600),
// the eyes' is read from the opponent's head itself: with him further to the
// front they looked past the head's target, towards the camera. So his head
// is there for as long as the pose is made.
void pose(PPCContext& ctx, uint32_t slot, uint32_t player, const float target[3]) {
    const uint32_t move = ld(player + kMove), allows = move ? ld(move + 92) : 0, flags = ld(player + kFlags), more = ld(player + kMoreFlags), opponent = ld(player + kOpponent);
    const bool there = call(ctx, 0x065D10FC, {ld(kModels), slot ^ 1u}) != 0, alone = !g_slots[slot].clip && !there;
    if (alone) st(player + kOpponent, player);
    if (move) st(move + 92, allows | 0x20);
    st(player + kFlags, flags | 0x20000000), st(player + kMoreFlags, more | 0x200);
    const uint32_t skeleton = there && opponent ? call(ctx, 0x04E1A4C8, {opponent}) : 0, bones = skeleton && ld(skeleton + 52) > kHead ? ld(skeleton + 32) : 0;
    const uint32_t his_head = bones + 144 * kHead + 112;
    float head[3] = {};
    for (uint32_t i = 0; bones && i < 3; ++i) head[i] = ldf(his_head + 4 * i), stf(his_head + 4 * i, target[i]);
    g_target = target;
    plain_pose(ctx, slot, player);
    g_target = nullptr;
    for (uint32_t i = 0; bones && i < 3; ++i) stf(his_head + 4 * i, head[i]);
    if (alone) st(player + kOpponent, opponent);
    if (move) st(move + 92, allows);
    st(player + kFlags, flags), st(player + kMoreFlags, more);
}

// Whether a picked fighter is still on the way, or showing himself.
bool busy() {
    return std::any_of(std::begin(g_slots), std::end(g_slots), [](const Slot& s) { return s.record != kNoRecord && (!s.placed || s.clip); });
}

// ---- how he stands there

// One of his bones in the world: its place, and the way its second axis
// points (of the chest: his back).
struct Bone {
    float at[3], axis[3];
};
constexpr uint32_t kChest = 3, kShoulders[2] = {7, 11};
constexpr uint32_t kEyes[2] = {113, 116};
constexpr uint32_t kHands[2] = {9, 13}, kFingers[2] = {75, 104}; // (from .. to)
constexpr uint32_t kEnds[5] = {kHead, 9, 13, 16, 20}; // (.. his hands and feet)
Bone bone(PPCContext& ctx, uint32_t player, uint32_t which) {
    const uint32_t skeleton = call(ctx, 0x04E1A4C8, {player}), world = skeleton ? ld(skeleton + 32) + 144 * which + 64 : 0;
    Bone b{};
    for (uint32_t i = 0; world && i < 3; ++i) b.at[i] = ldf(world + 48 + 4 * i), b.axis[i] = ldf(world + 16 + 4 * i);
    return b;
}

float smooth(float t) { return t * t * (3 - 2 * t); }

// Where the player is (his chest is to be at `where`).
void put(PPCContext& ctx, uint32_t player, const Slot& s, const std::array<float, 2>& where) {
    const uint32_t matrix = call(ctx, 0x04E18390, {player});
    for (uint32_t i : {0u, 1u}) stf(player + 8 * i, where[i] - s.off[i]), stf(matrix + 48 + 8 * i, where[i] - s.off[i]);
}

float wrapped(float angle) { return std::remainder(angle, 6.2831853f); }

// The way his chest points (0: to the camera, + to the right), `other` when
// it points up or down.
float heading(const Bone& chest, float other) {
    return std::hypot(chest.axis[0], chest.axis[2]) > 0.3f ? std::atan2(-chest.axis[0], -chest.axis[2]) : other;
}

void turn(uint32_t player, const Slot& s) { // his body, by what `turned` says
    ppc::st16(guest_base(), player + kYaw, static_cast<uint16_t>(s.yaw + static_cast<int>(s.turned * 10430.378f)));
}

// The title's own blend from one move into the next (sub_06899470; kind 1:
// from the pose the last one ended in, by what is left of it). It takes 4
// frames here, 16 at most in a fight, which was a jolt from a pose that a
// fight never comes out of: here it takes kInto, soft at both ends. The way
// a move has gone, risen and turned him is over with it: he stays where his
// chest was, as high, and turned as it was.
void blended_pose(PPCContext& ctx, uint32_t slot, uint32_t player, const float target[3], int into, const std::array<float, 2>& where) {
    if (into == 0) return pose(ctx, slot, player, target);
    constexpr uint32_t kKind = kBlend + 24, kFrames = kBlend + 60, kFramesLeft = kBlend + 68, kLeft = kBlend + 72; // (kLeft, kFrames + 4: 4096 a frame)
    const uint32_t move = ld(player + kMove), how = ld(move + 92);
    st(move + 92, how & ~0x80u); // (a move that begins at once, as the intros do)
    const auto softly = [&] {
        const uint32_t frames = ld(kFrames + player);
        const int left = static_cast<int>(ld(kFramesLeft + player)) - 1; // (it takes one off first)
        if (ld(kKind + player) == 1 && left >= 0 && frames >= 2)
            st(kLeft + player, static_cast<uint32_t>(smooth(static_cast<float>(left) / static_cast<float>(frames)) * static_cast<float>(frames) * 4096) + 4096);
        pose(ctx, slot, player, target);
    };
    if (into == 1) {
        const uint32_t over = ld(player + kBlendsOver);
        st(player + kBlendsOver, kInto);
        pose(ctx, slot, player, target);
        st(player + kBlendsOver, over);
        const auto again = [&] { // (its first step, a soft one)
            st(kFramesLeft + player, ld(kFrames + player));
            softly();
        };
        Slot& s = g_slots[slot];
        again();
        const float lost = wrapped(s.heads - heading(bone(ctx, player, kChest), s.heads));
        s.turned += lost, s.turned_from += lost;
        turn(player, s);
        again();
        const Bone chest = bone(ctx, player, kChest);
        for (uint32_t i : {0u, 1u}) s.off[i] = where[i] - s.chest[i] + chest.at[2 * i] - ldf(player + 8 * i);
        put(ctx, player, s, where);
        s.stood = s.chest[2] - chest.at[1];
        stf(player + kRaised, s.up + s.stood);
        again();
    } else {
        softly();
    }
    st(move + 92, how);
}

// What a move looks like from the camera, by a few of its frames: the way
// the chest points on average (0: to the camera, + to the right), and how
// high the head gets; where the chest is at the first (from the player); and
// how far apart the shoulders are.
struct Seen {
    float chest = 0, head = 0, off[2] = {}, shoulders = 0;
    float eyes = 0, over = 0; // (on average: how high his eyes are; of his stance, how far his head is from his place across)
};
float eyes_of(PPCContext& ctx, uint32_t player) { // (some have none where they could be: animals, a log)
    const float head = bone(ctx, player, kHead).at[1], over = (bone(ctx, player, kEyes[0]).at[1] + bone(ctx, player, kEyes[1]).at[1]) / 2 - head;
    return head + (over > 0 && over < 250 ? over : 100);
}
// Those whose hair, wings or spikes are broader than their shoulders, by id: Ogre, True Ogre, Azazel.
constexpr std::pair<uint32_t, float> kBroader[] = {{54, 720.0f}, {41, 1150.0f}, {86, 1750.0f}};

Seen seen(PPCContext& ctx, uint32_t slot, uint32_t player, uint32_t from, uint32_t to) {
    Seen r;
    float x = 0, z = 0;
    const uint32_t time = ld(player + kTime), time2 = ld(player + kTime + 4);
    for (uint32_t i = 0; i < 5; ++i) {
        const float frame = static_cast<float>(from) + static_cast<float>(to - from) * static_cast<float>(i) / 5;
        stf(player + kTime, frame), stf(player + kTime + 4, frame);
        plain_pose(ctx, slot, player);
        const Bone chest = bone(ctx, player, kChest);
        const float length = std::max(0.001f, std::hypot(chest.axis[0], chest.axis[2]));
        x -= chest.axis[0] / length, z -= chest.axis[2] / length;
        r.head = std::max(r.head, bone(ctx, player, kHead).at[1]), r.eyes += eyes_of(ctx, player) / 5;
        const Bone left = bone(ctx, player, kShoulders[0]), right = bone(ctx, player, kShoulders[1]);
        r.shoulders = std::max(r.shoulders, std::hypot(left.at[0] - right.at[0], left.at[1] - right.at[1], left.at[2] - right.at[2]));
        if (i == 0) r.off[0] = chest.at[0] - ldf(player + kX), r.off[1] = chest.at[2] - ldf(player + kZ);
    }
    st(player + kTime, time), st(player + kTime + 4, time2);
    r.chest = std::atan2(x, z);
    return r;
}

// Where he is measured: the place of the fighter in `slot` when there is room enough (x, z).
std::array<float, 2> usual_place(uint32_t slot) {
    const float z = slot >> 1 ? select_room::kBehind : 0;
    return {(slot & 1 ? 1.0f : -1.0f) * (slot >> 1 ? select_room::kSecond : select_room::kFirst[0]) * kPicture.wide(z), z};
}

// How far down the picture (of 720) something `high` over the floor is at `z`.
float picture_y(float high, float z) {
    const float middle = kEyeAt[1] - (kEyeAt[1] - kLooksAt[1]) * (kEyeAt[2] - z) / kEyeAt[2]; // (how high the picture's middle is there)
    return 360 - 640 * (high - middle) / kPicture.wide(z);
}

// What the one in `slot` looks at from `at`: 0 the camera, 1 the other team
// (from his usual place: from further back the same point is nearly where the
// camera is).
std::array<float, 3> looks_to(uint32_t slot, const std::array<float, 2>& at, float looks) {
    constexpr float kAway[2] = {3000, 300}; // (the other team: how far across, and before the middle)
    const std::array<float, 2> usual = usual_place(slot);
    const float side = slot & 1 ? 1.0f : -1.0f, camera_way = std::atan2(kEyeAt[0] - at[0], kEyeAt[2] - at[1]), away = std::atan2(-side * kAway[0] - usual[0], kAway[1] - usual[1]);
    const float way = camera_way + (away - camera_way) * looks;
    return {at[0] + 4000 * std::sin(way), kEyeAt[1] + 210 * looks, at[1] + 4000 * std::cos(way)};
}

// ---- the room he takes

// His skin: the title has a fighter's meshes in one buffer, as they were
// modelled, with four bones to each vertex. Of 30000 to 80000 as many are
// taken as are 4 cm apart.
struct Point {
    float at[3], weights[4];
    uint32_t bones[4];
};
std::vector<Point> skin(PPCContext& ctx, uint32_t slot, uint32_t player) {
    constexpr uint32_t kDrawn = 0x108517E4, kMost = 200000, kEach = 3264; // (-> all that is drawn: +48 pairs of an id and what it is; the most vertices; a fighter among the models)
    const auto at = [](uint32_t where) { return where >= 0x10000000 && guest_memory_committed(where, 4) ? ld(where) : 0; };
    const uint32_t skeleton = call(ctx, 0x04E1A4C8, {player}), bones = skeleton ? ld(skeleton + 52) : 0;
    const uint32_t drawn = at(kDrawn), id = at(at(kModels) + kEach * slot + 512);
    uint32_t his = 0;
    for (uint32_t i = 0; i < 32 && his == 0; ++i)
        if (at(drawn + 48 + 8 * i) == id) his = at(drawn + 52 + 8 * i);
    const uint32_t model = at(at(his) + 48), buffer = at(model + 40), head = at(model + 20);
    const uint32_t bytes = at(buffer + 16), data = at(buffer + 24), polygons = at(head + 16), records = at(head + 20);
    std::vector<Point> points;
    if (!buffer || !head || polygons > 2000 || !guest_memory_committed(records, 72 * std::max(polygons, 1u)) || data < 0x10000000 || !guest_memory_committed(data, std::max(bytes, 1u))) return points;
    std::unordered_set<uint64_t> cells;
    cells.reserve(8192), points.reserve(4096);
    for (uint32_t i = 0; i < polygons; ++i) {
        const uint32_t record = records + 72 * i, from = ld(record + 8), count = ld(record + 52), kind = ld(record + 56) >> 16;
        const uint32_t size = kind == 0x14 ? 96 : kind == 0x12 ? 64 : 0; // (with the directions of a relief on it, or without)
        if (size == 0 || count > kMost || from > bytes || count * size > bytes - from) continue;
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t vertex = data + from + size * k, influence = vertex + size - 32;
            Point p;
            uint64_t cell = 0;
            for (uint32_t c = 0; c < 3; ++c) p.at[c] = ldf(vertex + 4 * c), cell = cell << 10 | (static_cast<uint32_t>(p.at[c] / 40 + 512) & 1023);
            uint32_t strongest = 0;
            bool fits = true;
            for (uint32_t w = 0; w < 4; ++w) {
                p.bones[w] = ld(influence + 4 * w), p.weights[w] = ldf(influence + 16 + 4 * w);
                fits = fits && p.bones[w] < bones;
                if (p.weights[w] > p.weights[strongest]) strongest = w;
            }
            if (fits && cells.insert(cell << 16 | p.bones[strongest]).second) points.push_back(p);
        }
    }
    return points;
}

// The skeleton's tables: a record a bone (144 bytes: its place on its parent,
// then in the world), from as it was modelled to the bone, and the parents.
struct Skeleton {
    uint32_t records = 0, modelled = 0, parents = 0, count = 0;
};
Skeleton skeleton_of(PPCContext& ctx, uint32_t player) {
    const uint32_t at = call(ctx, 0x04E1A4C8, {player}), file = at ? ld(at + 16) : 0;
    if (!file || !ld(at + 32) || !ld(at + 36) || ld(at + 52) < kBody || ld(at + 52) > 1024) return {};
    return {ld(at + 32), ld(at + 36), file + 64, ld(at + 52)};
}
// (of a matrix of 4 x 4)
Place3 place3(uint32_t matrix) {
    Place3 m;
    for (uint32_t r = 0; r < 4; ++r)
        for (uint32_t c = 0; c < 3; ++c) m[3 * r + c] = ldf(matrix + 16 * r + 4 * c);
    return m;
}
// First `a`, then `b`.
Place3 then(const Place3& a, const Place3& b) {
    Place3 m;
    for (uint32_t r = 0; r < 4; ++r)
        for (uint32_t c = 0; c < 3; ++c) m[3 * r + c] = a[3 * r] * b[c] + a[3 * r + 1] * b[3 + c] + a[3 * r + 2] * b[6 + c] + (r == 3 ? b[9 + c] : 0);
    return m;
}

// His pose now, for when his skin is there.
void keep_pose(PPCContext& ctx, uint32_t player, Slot& s, bool shows) {
    const Skeleton skeleton = skeleton_of(ctx, player);
    if (skeleton.count == 0) return;
    Pose& pose = s.poses.emplace_back(Pose{shows, std::vector<Place3>(kBody)});
    for (uint32_t b = 0; b < kBody; ++b) pose.bones[b] = place3(skeleton.records + 144 * b + 64);
}

// The way what hangs on bone `on` goes when that goes from `is` to `poses`:
// hair and cloth hang down as before and turn with him about the vertical
// only; what is `fixed` to it (in his hand) turns as it does.
Place3 hangs(const Place3& is, const Place3& poses, const Place3& root, const Place3& on_it, bool fixed) {
    float turn[9]; // from the one to the other
    for (uint32_t r = 0; r < 3; ++r)
        for (uint32_t c = 0; c < 3; ++c) turn[3 * r + c] = is[r] * poses[c] + is[3 + r] * poses[3 + c] + is[6 + r] * poses[6 + c];
    if (!fixed) {
        const float yaw = std::atan2(turn[6] - turn[2], turn[0] + turn[8]), co = std::cos(yaw), si = std::sin(yaw);
        const float upright[9] = {co, 0, -si, 0, 1, 0, si, 0, co};
        std::copy_n(upright, 9, turn);
    }
    Place3 way;
    std::copy_n(turn, 9, way.begin());
    for (uint32_t c = 0; c < 3; ++c) {
        const float to = on_it[9] * poses[c] + on_it[10] * poses[3 + c] + on_it[11] * poses[6 + c] + poses[9 + c];
        way[9 + c] = to - (root[9] * turn[c] + root[10] * turn[3 + c] + root[11] * turn[6 + c]);
    }
    return way;
}

// His hair and clothes begin at rest where he stands now, over a floor at 0
// (the fight's own set-up does this: 20 steps in one, in CUSTOMIZE too).
void rests(PPCContext& ctx, uint32_t player) {
    const uint32_t springs = ld(player + kHisSprings);
    call(ctx, 0x05E4AD34, {springs, 20});
    call(ctx, 0x05E4AC4C, {springs});
    PPCContext floor = ctx;
    floor.f[1] = {0, 0};
    call(floor, 0x05E4AE24, {springs});
}

// The room he takes, from the poses kept. Some frames after he was placed the
// title has his skin (it is made for the first picture he is drawn for), his
// hair and clothes hang as they do, and what he does not carry just now, a
// sword or his wings, is put away.
bool takes_room(PPCContext& ctx, uint32_t slot, uint32_t player, Slot& s) {
    const Skeleton skeleton = skeleton_of(ctx, player);
    const std::vector<Point> points = skin(ctx, slot, player);
    if (skeleton.count == 0 || points.empty()) return false;
    std::vector<Place3> is(skeleton.count), modelled(skeleton.count), moves(skeleton.count);
    std::vector<uint32_t> root(skeleton.count); // of what is no part of the body: the bone that hangs on it
    std::vector<bool> there(skeleton.count);    // (what is not to be seen just now is made small to nothing)
    for (uint32_t b = 0; b < skeleton.count; ++b) {
        is[b] = place3(skeleton.records + 144 * b + 64), modelled[b] = place3(skeleton.modelled + 64 * b);
        const uint32_t on = ld(skeleton.parents + 4 * b);
        root[b] = b >= kBody && on >= kBody && on < b ? root[on] : b;
        there[b] = is[b][0] * is[b][0] + is[b][1] * is[b][1] + is[b][2] * is[b][2] > 0.04f && (b < kBody || on < b);
    }
    for (const Pose& pose : s.poses) {
        for (uint32_t b = 0; b < skeleton.count; ++b) {
            if (b < kBody) {
                moves[b] = then(modelled[b], pose.bones[b]);
                continue;
            }
            const uint32_t r = root[b], on = std::min(ld(skeleton.parents + 4 * r), kBody - 1);
            const bool fixed = on == kHands[0] || on == kHands[1] || (on >= kFingers[0] && on <= kFingers[1]);
            moves[b] = then(then(modelled[b], is[b]), hangs(is[on], pose.bones[on], is[r], place3(skeleton.records + 144 * r), fixed));
        }
        const Place3& chest = pose.bones[kChest];
        for (const Point& p : points) {
            float q[3] = {};
            bool seen = true;
            for (uint32_t w = 0; w < 4; ++w) {
                if (p.weights[w] <= 0 || p.bones[w] >= moves.size()) continue;
                seen = seen && (there[p.bones[w]] || p.weights[w] < 0.5f);
                const Place3& m = moves[p.bones[w]];
                for (uint32_t c = 0; c < 3; ++c) q[c] += p.weights[w] * (p.at[0] * m[c] + p.at[1] * m[3 + c] + p.at[2] * m[6 + c] + m[9 + c]);
            }
            if (seen) (pose.shows ? s.shows : s.stands).add((slot & 1 ? -1.0f : 1.0f) * (q[0] - chest[9]), q[1], q[2] - chest[11]);
        }
    }
    if (!s.shows.empty()) s.shows.add(s.stands); // (he goes into it from there)
    s.poses = {};
    return true;
}

// Everybody's place, for those who are there: a new one is put there, the
// others go. The one who shows himself has a place of his own meanwhile.
void arrange() {
    select_room::Four four;
    for (uint32_t slot = 0; slot < 4; ++slot)
        if (const Slot& s = g_slots[slot]; s.placed) four[slot] = {&s.stands, s.back, s.up, slot < 2 && g_beside_art[slot]};
    select_room::Places to = select_room::places(four, kPicture);
    for (uint32_t slot = 0; slot < 4; ++slot)
        if (const Slot& s = g_slots[slot]; s.placed && s.clip) {
            four[slot].shape = &s.shows;
            to[slot] = select_room::shows_at(four, to, slot, kPicture);
        }
    select_room::make_room(four, to, select_room::kBackwards, kPicture);
    for (uint32_t slot = 0; slot < 4; ++slot) {
        Slot& s = g_slots[slot];
        if (!s.placed) continue;
        const select_room::Place p = to[slot];
        const std::array<float, 2> goes = {slot & 1 ? p.x : -p.x, p.z};
        if (s.frames < kHidden) s.at = goes, s.moves = kInto;
        else if (goes != s.goes) s.from_at = s.at, s.moves = 0;
        s.goes = goes;
        if (trace()) std::fprintf(stderr, "ttt2: select models: slot %u, fighter place %.0f %.0f%s; reaches %.0f\n", slot, static_cast<double>(p.x), static_cast<double>(p.z), s.clip ? " (shows himself)" : "", static_cast<double>(s.stands.reach()));
    }
}

// His stance as it will be seen, looking at the other team: how far his body
// has to be turned for that, his chest `least` to `most` towards them (radians
// off the camera). The title's look turns more than head and eyes: the upper
// body goes with them, by up to 40 degrees and over half a second; and a
// move's first poses are a blend with what he did before. So he looks at them
// here until nothing changes any more, all through the stance, and is turned
// by what is missing, until nothing is. It is left so: he is seen looking at
// them.
Seen settle(PPCContext& ctx, uint32_t slot, uint32_t player, Slot& s, float least, float most) {
    constexpr uint32_t kSettles = 30, kThrough = 12, kPasses = 5;
    constexpr float kEnough = 0.05f;
    const std::array<float, 2> at = usual_place(slot);
    const std::array<float, 3> target = looks_to(slot, at, 1);
    const float middle = slot & 1 ? -1.0f : 1.0f; // (the way to the picture's middle)
    const uint32_t move = ld(player + kMove), length = std::max(2u, move ? ld(move + 60) : 2u), time = ld(player + kTime), time2 = ld(player + kTime + 4);
    Seen r;
    s.turned = wrapped((slot & 1 ? 0.44f : 2.32f) - static_cast<float>(s.yaw) / 10430.378f); // (to begin with: a chest is some 80 degrees from the way its fighter faces)
    for (uint32_t pass = 1; pass <= kPasses; ++pass) {
        turn(player, s);
        put(ctx, player, s, at);
        float x = 0, z = 0;
        r = {};
        s.poses.clear();
        for (uint32_t i = 0; i < kSettles + kThrough; ++i) {
            const float frame = i < kSettles ? 1.0f : 1.0f + static_cast<float>((length - 1) * (i - kSettles)) / kThrough;
            stf(player + kTime, frame), stf(player + kTime + 4, frame);
            pose(ctx, slot, player, target.data());
            if (i < kSettles) continue;
            keep_pose(ctx, player, s, false);
            const Bone chest = bone(ctx, player, kChest), left = bone(ctx, player, kShoulders[0]), right = bone(ctx, player, kShoulders[1]);
            const float across = std::max(0.001f, std::hypot(chest.axis[0], chest.axis[2]));
            x -= chest.axis[0] / across, z -= chest.axis[2] / across;
            r.head = std::max(r.head, bone(ctx, player, kHead).at[1]);
            r.shoulders = std::max(r.shoulders, std::hypot(left.at[0] - right.at[0], left.at[1] - right.at[1], left.at[2] - right.at[2]));
            if (i == kSettles) r.off[0] = chest.at[0] - ldf(player + kX), r.off[1] = chest.at[2] - ldf(player + kZ);
            r.eyes += eyes_of(ctx, player) / kThrough, r.over += (bone(ctx, player, kHead).at[0] - at[0]) / kThrough;
        }
        r.chest = std::atan2(x, z);
        if (trace()) std::fprintf(stderr, "ttt2: select models: slot %u, fighter %u: turned %.0f, chest %.0f\n", slot, ld(player + kId), static_cast<double>(s.turned) * 57.3, static_cast<double>(r.chest) * 57.3);
        std::copy(r.off, r.off + 2, s.off);
        const float lacks = middle * std::clamp(middle * r.chest, least, most) - r.chest;
        if (std::fabs(lacks) < kEnough) break;
        if (pass < kPasses) s.turned = wrapped(s.turned + lacks);
    }
    st(player + kTime, time), st(player + kTime + 4, time2);
    return r;
}

// How his chest is turned to his hips, his arms to his chest and his forearms
// to those (each by the three axes of either). A blend goes through close to
// half a turn in a few frames or in one, whatever it takes.
using Joints = std::array<std::array<float, 9>, 5>;
Joints joints(PPCContext& ctx, uint32_t player) {
    constexpr uint32_t kPairs[5][2] = {{0, kChest}, {kChest, 7}, {7, 8}, {kChest, 11}, {11, 12}};
    const uint32_t skeleton = call(ctx, 0x04E1A4C8, {player}), world = skeleton ? ld(skeleton + 32) + 64 : 0;
    Joints r{};
    for (uint32_t j = 0; world && j < r.size(); ++j)
        for (uint32_t i = 0; i < 9; ++i)
            for (uint32_t k = 0; k < 3; ++k) r[j][i] += ldf(world + 144 * kPairs[j][0] + 16 * (i / 3) + 4 * k) * ldf(world + 144 * kPairs[j][1] + 16 * (i % 3) + 4 * k);
    return r;
}
bool opposite(const Joints& a, const Joints& b) {
    for (uint32_t j = 0; j < a.size(); ++j) {
        float trace = 0;
        for (uint32_t i = 0; i < 9; ++i) trace += a[j][i] * b[j][i];
        const float apart = std::acos(std::clamp((trace - 1) / 2, -1.0f, 1.0f));
        if (apart > (j == 0 ? 2.4f : 2.8f)) return true;
    }
    return false;
}

void run(PPCContext& ctx, uint32_t player) { // his move, a frame on
    if (ld(player + kMove)) call(ctx, 0x0414FA10, {player, ld(player + kOpponent), 0});
}

// The part of a move that has the gesture, by how fast his head, hands and
// feet go: from just before it until he has stood in his pose for a moment.
// `way`: how far they go in it (mm): a pose alone goes nowhere.
struct Gesture {
    uint32_t from = 1, to = 1;
    float way = 0;
};
Gesture gesture(PPCContext& ctx, uint32_t slot, uint32_t player, uint32_t length) {
    constexpr float kStill = 1.5f, kDash = 90; // (mm a frame)
    constexpr uint32_t kBefore = 8, kHolds = 30, kLongest = 270;
    const uint32_t end = std::max(length, 3u) - 2, step = std::max(6u, length / 30);
    const uint32_t time = ld(player + kTime), time2 = ld(player + kTime + 4);
    std::array<float, 3 * std::size(kEnds)> was{};
    std::array<float, 64> speeds{};
    float chest_was[2] = {};
    uint32_t count = 0, there = 0;
    for (uint32_t frame = 1; frame <= end && count < speeds.size(); frame += step, ++count) {
        stf(player + kTime, static_cast<float>(frame)), stf(player + kTime + 4, static_cast<float>(frame));
        plain_pose(ctx, slot, player);
        const Bone chest = bone(ctx, player, kChest);
        if (std::hypot(chest.at[0] - std::exchange(chest_was[0], chest.at[0]), chest.at[2] - std::exchange(chest_was[1], chest.at[2])) > kDash * static_cast<float>(step) && count > 0) there = count;
        for (uint32_t k = 0; k < std::size(kEnds); ++k) {
            const Bone b = bone(ctx, player, kEnds[k]);
            for (uint32_t i = 0; i < 3; ++i) {
                const float moved = std::fabs(b.at[i] - std::exchange(was[3 * k + i], b.at[i])) / static_cast<float>(step);
                if (count > 0) speeds[count] = std::max(speeds[count], moved);
            }
        }
    }
    st(player + kTime, time), st(player + kTime + 4, time2);
    std::fill_n(speeds.begin(), there + 1, 0.0f); // (one who comes running, or out of nowhere: from where he is there)
    const float moves = std::max(kStill, 0.1f * *std::max_element(speeds.begin(), speeds.end())); // (not how he sways in his pose)
    Gesture g;
    uint32_t first = 0, last = 0;
    for (uint32_t i = 1; i < count; ++i) {
        if (speeds[i] <= moves) continue;
        if (first == 0) first = i;
        last = i, g.way += speeds[i] * static_cast<float>(step);
    }
    g.from = first > 0 && 1 + (first - 1) * step > kBefore ? 1 + (first - 1) * step - kBefore : 1;
    if (there > 0) g.from = std::max(g.from, 1 + there * step);
    g.to = std::min(end, 1 + last * step + kHolds);
    if (g.to - g.from > kLongest) g.from = g.to - kLongest; // (a walk to the place comes first)
    return g;
}

// The way he faces (`kept`: his angle and the matrix's three rows). The
// title turns everybody to his opponent, who comes, goes and changes here:
// it stays as it was when he was looked at (seen).
void keep_facing(PPCContext& ctx, uint32_t player, uint32_t (&kept)[13], bool remember) {
    const uint32_t matrix = call(ctx, 0x04E18390, {player});
    for (uint32_t i = 0; i < 13; ++i) {
        const uint32_t at = i == 12 ? player + kFaces : matrix + 4 * i;
        if (remember) kept[i] = ld(at);
        else st(at, kept[i]);
    }
}

void place(PPCContext& ctx, uint32_t slot, uint32_t player, bool shows_himself) {
    st(kSituation, kCustomize);
    st(player + kRecord, g_slots[slot].record);
    call(ctx, 0x041CF4B4, {player, 1, 0, 1});
    call(ctx, 0x041CFB0C, {player, call(ctx, 0x05C5EF74, {slot ^ 1u}), kCustomize, 0});
    Slot& s = g_slots[slot];
    s.placed = true;
    stf(player + kFloor, 0); // (the last fight's stage had its own height)
    // As a fight begins: nothing left of the one who had this place before,
    // in his two models and in where he looks; Mokujin and Combot without
    // the weapons of everybody's moves.
    if (const uint32_t both = ld(ld(0x107B34B8) + 260 + 4 * slot))
        for (uint32_t model : {ld(both + 88), ld(both + 92)}) {
            call(ctx, ld(ld(model + 12948) + 28), {model});
            stf(model + kHeadTurn, 0);
        }
    call(ctx, 0x03BF7DC4, {player});
    rests(ctx, player);
    if (const uint32_t id = ld(player + kId); id == kMokujin || id == kCombot) call(ctx, 0x065DACBC, {ld(kModels), slot});
    s.yaw = static_cast<int16_t>(ppc::ld16(guest_base(), player + kYaw));
    run(ctx, player);
    keep_facing(ctx, player, s.facing, true);
    const Seen stance = settle(ctx, slot, player, s, 0.85f, 1.15f);
    s.turn[1] = s.turned;
    const Joints stands = joints(ctx, player);
    if (shows_himself) call(ctx, 0x03BF7DC4, {player}), s.turned = 0, turn(player, s);
    Seen shows = stance;
    const float middle = slot & 1 ? -1.0f : 1.0f; // (the way to the picture's middle)
    const uint32_t matrix = call(ctx, 0x04E18390, {player});
    const auto start = [&](uint32_t move) {
        start_move(ctx, player, move ? move_number(player, move) : kStance);
        run(ctx, player);
        keep_facing(ctx, player, s.facing, false);
    };
    if (shows_himself) {
        bool taunts = false, turns_over = false;
        Gesture best;
        const std::array<uint32_t, 5> moves = show_moves(player, slot & 1);
        for (const uint32_t move : moves) {
            if (!move) continue;
            start(move);
            const Gesture g = gesture(ctx, slot, player, ld(move + 60));
            const bool bad = move != moves[0] && opposite(stands, joints(ctx, player)); // (the pose he ends in)
            if (!s.clip || (bad ? turns_over && g.way > best.way : turns_over || g.way > best.way)) s.clip = move, best = g, taunts = move == moves[0], turns_over = bad;
            if (best.way >= kMoves && !turns_over) break;
        }
        if (s.clip) {
            const uint32_t length = ld(s.clip + 60);
            s.picked = name_of(s.clip) == kPicked[slot & 1];
            if (s.picked) best.from = 1, best.to += kPoses;
            else if (taunts) best.from = length > 300 ? length - 240 : 1, best.to = length;
            s.from = best.from, s.to = std::min(best.to, std::max(length, 20u) - 17); // (then the title begins to go into the next move itself)
            start(s.clip);
            shows = seen(ctx, slot, player, taunts && !s.picked ? s.from : s.to - 1, s.to); // (of the others: the pose he comes to)
            if (taunts) select_voice::taunt(slot, s.clip, static_cast<int>(s.from) - kHidden); // (the intro's are silent)
            s.turned = s.turn[0] = wrapped(s.picked ? -std::atan2(ldf(matrix + 32), ldf(matrix + 40)) : middle * 0.3f - shows.chest);
            turn(player, s);
            put(ctx, player, s, usual_place(slot));
            const uint32_t time = ld(player + kTime), time2 = ld(player + kTime + 4);
            for (uint32_t i = 0; i < kThroughShows; ++i) {
                const float frame = static_cast<float>(s.from) + static_cast<float>((s.to - s.from) * i) / (kThroughShows - 1);
                stf(player + kTime, frame), stf(player + kTime + 4, frame);
                plain_pose(ctx, slot, player);
                keep_pose(ctx, player, s, true);
            }
            st(player + kTime, time), st(player + kTime + 4, time2);
            s.strikes = best.way < kMoves; // (nothing but a pose, Kazuya's: he goes into it from his stance)
            if (s.strikes) start(0), s.from = 1, s.to = std::min(kStrikes, s.to);
        }
    }
    s.turned = s.turned_from = s.turns_to = s.turn[s.clip && !s.strikes ? 0 : 1];
    s.looks = s.looks_from = s.clip ? 0.0f : 1.0f;
    const Seen& at_first = s.strikes || !s.clip ? stance : shows;
    std::copy(at_first.off, at_first.off + 2, s.off);
    // A tall or broad one stands further back, else he hides his partner; his
    // head is as high in the picture as others'. A short one stands higher: his
    // legs are behind the screen's lower half.
    const float top = std::max(stance.head, shows.head) + 150, tall = top - 1810;
    float broad = stance.shoulders;
    for (const auto& [id, width] : kBroader)
        if (id == ld(player + kId)) broad = width;
    s.back = std::max({0.0f, 2.3f * tall, 2.6f * (broad - 560)});
    if (s.back > 0) s.up = 0.1f * s.back - std::max(0.0f, tall);
    else s.up = std::max(0.0f, 1500 - top) * 0.8f;
    const float z = usual_place(slot)[1] - s.back, eyes_at = picture_y(std::max(stance.eyes, shows.eyes) + s.up, z);
    if (eyes_at < kEyesAt[slot]) s.up -= (kEyesAt[slot] - eyes_at) * kPicture.wide(z) / 640;
    s.over = stance.over;
    if (trace())
        std::fprintf(stderr, "ttt2: select models: slot %u, fighter %u: shows himself with %.*s (%u to %u of %u); chest %.0f, stance %.0f, he %.0f; head %.0f, %.0f; eyes at %.0f; back %.0f up %.0f; off %.0f %.0f\n",
                     slot, ld(player + kId), s.clip ? static_cast<int>(name_of(s.clip).size()) : 4, s.clip ? name_of(s.clip).data() : "none",
                     s.from, s.to, s.clip ? ld(s.clip + 60) : 0, static_cast<double>(shows.chest) * 57.3, static_cast<double>(stance.chest) * 57.3, static_cast<double>(std::atan2(ldf(matrix + 32), ldf(matrix + 40))) * 57.3,
                     static_cast<double>(shows.head), static_cast<double>(stance.head), static_cast<double>(eyes_at), static_cast<double>(s.back), static_cast<double>(s.up),
                     static_cast<double>(s.off[0]), static_cast<double>(s.off[1]));
}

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

uint32_t root_of(PPCContext& ctx, uint32_t movie) { return call(ctx, 0x08C6E260, {ld(ld(movie + 84) + 4)}); }
void take_arts(PPCContext& ctx, uint32_t movie, const uint32_t (&arts)[4], bool names);

// The title draws a picture with the 3D scene in it (`layers`: what else).
// What it does to a scene's whole picture (sunbeams, glare, its brightness)
// is the stage's, and the coming one is there before the VS screen: they are
// taken out for this picture, by the title's own reset, and put back.
void draw(PPCContext& ctx, uint32_t device, uint32_t layers) {
    constexpr uint32_t kSettings = 0x107C70A0, kWords = 1370;
    static std::array<uint32_t, kWords> before, plain;
    const uint32_t settings = ld(kSettings);
    if (settings) {
        for (uint32_t i = 0; i < kWords; ++i) before[i] = ld(settings + 4 * i);
        call(ctx, 0x04E92274, {settings});
        for (uint32_t i = 0; i < kWords; ++i) plain[i] = ld(settings + 4 * i);
    }
    cafe::gpu::put_models_before_background(); // (the movie's background goes behind it: gpu/vulkan/backdrop.cpp)
    ctx.r[3] = device;
    ctx.r[4] = layers | kScene;
    sub_085195C0_orig(ctx, guest_base());
    for (uint32_t i = 0; settings && i < kWords; ++i)
        if (before[i] != plain[i] && ld(settings + 4 * i) == plain[i]) st(settings + 4 * i, before[i]);
}

// A draw: whether the screen has faded to black and is over. The title's fade
// runs until the picture is black, and the next picture is uncovered again:
// the scene, which is drawn for as long as a frame may still come, was there
// once more in full light.
struct Fade {
    bool runs = false, ended = false; // in the picture before
};
bool faded(Fade& fade) {
    const uint32_t object = ld(kMatchObject), at = object ? ld(object + 208) : 0;
    const bool runs = at && ld(at + 20) == 1, over = fade.ended && !runs && g_runs < 3; // (no frame of the screen since then)
    fade.ended = fade.runs && !runs, fade.runs = runs;
    return over;
}

void reset() { // (another visit to the screen)
    g_scene = false;
    g_art_there[0] = g_art_there[1] = false;
    g_runs = 0;
    g_ask.nobody();
    for (Slot& s : g_slots) s = {};
}

// A frame with the fighters of `records`, by slot; on the select screen each
// shows himself first, on the VS screen (`versus`) they are ready to fight.
void frame(PPCContext& ctx, const uint32_t (&records)[4], bool versus) {
    const uint32_t models = ld(kModels), system = ld(kSystem);
    if (!models || !loader() || !system) return;
    const uint32_t random[2] = {ld(system + 16), ld(system + 20)};
    if (!versus) select_voice::frame(ctx, records, kNoRecord);
    g_ask.nobody();
    // Hair, coat tails and skirts swing (sub_03905B54, after this frame) while
    // the fight's frame says that the fight goes on: a fight left by the pause
    // menu leaves a no, and they stood out stiff as they were modelled.
    guest_base()[ld(kSprings) + 560] = 1;
    bool changes = false, measured[4] = {};
    for (uint32_t slot = 0; slot < 4; ++slot) {
        const uint32_t record = records[slot], player = call(ctx, 0x05C5EF74, {slot});
        Slot& s = g_slots[slot];
        if (record != s.record) changes = changes || s.placed, s = {record};
        if (!s.placed) {
            st(player + kShown, 0); // (a dummy, or a fighter on the way)
            if (record == kNoRecord || !loaded(ctx, slot, record)) continue;
            place(ctx, slot, player, !versus);
            changes = true;
        } else if (!s.poses.empty() && s.frames >= kMeasured && takes_room(ctx, slot, player, s)) {
            measured[slot] = changes = true;
        }
    }
    for (uint32_t side : {0u, 1u}) {
        const bool beside = !versus && g_slots[side].placed && !g_slots[side + 2].placed && g_art_there[side];
        changes = std::exchange(g_beside_art[side], beside) != beside || changes;
    }
    if (changes) arrange();
    for (uint32_t slot = 0; slot < 4; ++slot)
        if (measured[slot]) rests(ctx, call(ctx, 0x05C5EF74, {slot})); // (he may be somewhere else now)
    for (uint32_t slot = 0; slot < 4; ++slot) {
        const uint32_t player = call(ctx, 0x05C5EF74, {slot});
        Slot& s = g_slots[slot];
        if (!s.placed) continue;
        if (s.clip && s.frames < kHidden) st(player + kProgress, s.from << 12); // (with the next step he is one on)
        run(ctx, player);
        keep_facing(ctx, player, s.facing, false);
        if (s.moves < kInto) {
            const float part = smooth(static_cast<float>(++s.moves) / kInto);
            for (uint32_t i : {0u, 1u}) s.at[i] = s.from_at[i] + (s.goes[i] - s.from_at[i]) * part;
        }
        const std::array<float, 2> chest_at = s.at;
        put(ctx, player, s, chest_at);
        const int into = s.into < kInto ? ++s.into : 0;
        const float part = into > 0 ? smooth(static_cast<float>(into) / kInto) : 1;
        s.turned = s.turned_from + wrapped(s.turns_to - s.turned_from) * part;
        s.looks = s.looks_from + ((s.clip ? 0.0f : 1.0f) - s.looks_from) * part;
        stf(player + kRaised, s.up + (into == 1 ? 0 : s.stood * (1 - part))); // (added to his hips' height)
        turn(player, s);
        run_properties(ctx, player);
        st(player + kShown, 1); // (from the start, at first quite transparent: only of one who is shown the hair and clothes move)
        const bool tries_now = s.frames < kHidden && gpu::light_wait().served() && g_ask.wants(s.tried, s.frames == kTries);
        if (tries_now) s.tried = g_ask.ask();
        stf(player + kColour + 12, s.frames < kHidden && !tries_now ? 0.0f : 1.0f);
        const float gain = 1 + 14 * std::pow(std::max(0.0f, 1 - static_cast<float>(std::max(0, s.frames - kHidden)) / kFlash), 2.0f);
        for (uint32_t i = 0; i < 3; ++i) stf(player + kColour + 4 * i, gain);
        blended_pose(ctx, slot, player, looks_to(slot, chest_at, s.looks).data(), into, chest_at);
        const Bone chest = bone(ctx, player, kChest); // (for the next frame)
        s.heads = heading(chest, s.heads), s.chest[2] = chest.at[1];
        for (uint32_t i : {0u, 1u}) {
            s.chest[i] = chest.at[2 * i];
            const float off = chest.at[2 * i] - ldf(player + 8 * i), far = off - s.off[i];
            s.off[i] += std::fabs(far) > 600 ? far : far * (into > 0 ? 0.08f + 0.32f * std::min(1.0f, static_cast<float>(into) / 12) : 0.08f); // (the way a move has gone is over within the blend)
        }
        const uint32_t move = ld(player + kMove), length = move ? ld(move + 60) : 0, at = ld(player + kMoveFrame);
        const auto goes_into = [&](uint32_t next, int turn) {
            start_move(ctx, player, next);
            s.into = 0, s.turned_from = s.turned, s.turns_to = s.turn[turn], s.looks_from = s.looks;
        };
        if (s.strikes && s.frames >= kHidden + kSeen) {
            s.strikes = false;
            goes_into(move_number(player, s.clip), 0);
        } else if (s.clip && !s.strikes && s.frames > kHidden && (move != s.clip || at >= s.to)) { // (it is over)
            if (trace()) std::fprintf(stderr, "ttt2: select models: slot %u: %d frames, to %u of %u, move %08X\n", slot, s.frames, at, ld(s.clip + 60), move);
            s.clip = 0;
            goes_into(kStance, 1);
            arrange();
        } else if ((!s.clip || s.strikes) && at >= length) {
            start_move(ctx, player, kStance); // (his stance once more: in a fight the title does that where it reads the pad)
        }
        call(ctx, 0x0348FEF0, {player});
        for (uint32_t face : {7940u, 7944u, 7948u})
            if (const uint32_t at_face = ld(player + face)) call(ctx, ld(ld(at_face + 36) + 28), {at_face});
        for (uint32_t fingers : {0x03B7E078u, 0x03B7E0C0u, 0x03B7E108u, 0x03B7E150u, 0x03B7E198u, 0x03B7E1E0u}) call(ctx, fingers, {player});
        if (s.frames == kHidden - 1 && gpu::select_ready() < s.tried && s.waited < kLongestWait) ++s.waited;
        else if (++s.frames == kHidden && s.waited != 0 && trace())
            std::fprintf(stderr, "ttt2: select models: slot %u: his shaders were there %d frames later\n", slot, s.waited);
        g_scene = true;
    }
    st(system + 16, random[0]), st(system + 20, random[1]);
    if (g_scene) {
        g_runs = 3;
        camera(ctx);
    }
}

void select_frame(PPCContext& ctx, uint32_t screen) {
    uint32_t records[4];
    for (uint32_t slot = 0; slot < 4; ++slot) records[slot] = picked(ctx, screen, slot);
    frame(ctx, records, false);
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
    g_asks = true;
    sub_0715F33C_orig(own, guest_base());
    g_asks = false;
    for (uint32_t slot = 0; slot < 4; ++slot) st(at[slot], kept[slot]);
    select_frame(ctx, screen);
    c.rest = busy() ? 0 : c.rest + 1;
    if (c.rest > 60 && c.at + 1 < c.fours.size()) ++c.at, c.rest = 0;
}

} // namespace

bool scene_on() { return g_scene; }
uint32_t trying() { return g_ask.asked(); }
void tried(uint32_t number) { g_ask.took(number); }

// The arts are clips of the screen's movie, each the art in its frame
// (depth 0), flashes over it (1, 2) and the fighter's name (from 3 on; before
// some names one of its flashes). Of a fighter who stands there the art goes.
// The select screen's names stay: they are the heads of the team bar's fields.
void arts_placed(PPCContext& ctx) {
    if (!g_scene || !g_movie) return;
    take_arts(ctx, g_movie, kArts, false);
    const uint32_t root = root_of(ctx, g_movie);
    for (uint32_t side : {0u, 1u}) {
        const uint32_t art = root ? call(ctx, 0x08C5A6F0, {root, kArts[side + 2]}) : 0;
        g_art_there[side] = art && ld8(art + 202); // (to be seen)
    }
}

namespace {
// ... and the VS screen's `names` go over the heads.
void take_arts(PPCContext& ctx, uint32_t movie, const uint32_t (&arts)[4], bool names) {
    const uint32_t root = root_of(ctx, movie);
    std::array<std::vector<uint32_t>, 4> parts; // by depth
    std::array<select_room::Name, 4> all;
    for (uint32_t slot = 0; root && slot < 4; ++slot) {
        Slot& s = g_slots[slot];
        const uint32_t clip = s.placed ? call(ctx, 0x08C5A6F0, {root, arts[slot]}) : 0, list = clip ? ld(clip + 216 + 40) : 0;
        if (!list) continue;
        const uint32_t first = ld(list + 4), count = std::min((ld(list + 8) - first) / 4, 8u);
        uint32_t last = 0;
        for (uint32_t depth = 0; depth < count; ++depth) {
            const uint32_t part = parts[slot].emplace_back(ld(first + 4 * depth));
            if (!part || depth < 3) continue;
            if (const float at = ldf(part + 56); at != s.name_put[depth]) s.name_at[depth] = at; // (else it is where it was put, also in a new part: while a movie flashes it makes one each frame)
            last = depth;
        }
        const uint32_t part = last ? parts[slot][last] : 0; // (the name itself)
        if (!names || !part) continue;
        const float side = slot & 1 ? 1.0f : -1.0f, box[2] = {ldf(part + 120), ldf(part + 128)}; // (across the picture)
        all[slot] = {kNamesAt[slot >> 1], 0, 640 * side * (s.goes[0] + s.over) / kPicture.wide(s.goes[1])};
        if (box[0] != s.name_box[0] || box[1] != s.name_box[1]) s.name_box[0] = box[0], s.name_box[1] = box[1], s.name_from = ldf(part + 56);
        if (box[1] <= box[0] || ld8(part + 205)) continue; // (while it flashes it has another size each frame)
        all[slot].at = side * (s.name_at[last] - s.name_from + (box[0] + box[1]) / 2 - 640), all[slot].wide = box[1] - box[0] - 2 * kNameEdge;
    }
    for (uint32_t side : {0u, 1u}) {
        select_room::names_apart(all[side], all[side + 2]);
        for (uint32_t slot : {side, side + 2})
            if (all[slot].wide > 0 || g_slots[slot].name_goes == 0) g_slots[slot].name_goes = all[slot].to - all[slot].at;
    }
    for (uint32_t slot = 0; slot < 4; ++slot) {
        Slot& s = g_slots[slot];
        const float t = std::min(1.0f, static_cast<float>(std::max(0, s.frames - kHidden)) / kArtFades), left = 1 - t;
        for (uint32_t depth = 0; depth < parts[slot].size(); ++depth) {
            const uint32_t part = parts[slot][depth];
            if (!part) continue;
            if (depth < 3) {
                ppc::st16(guest_base(), part + 94, static_cast<uint16_t>(256 * left)); // (its opacity)
                guest_base()[part + 205] = 1;                                          // (its colour is another)
            } else if (names) {
                s.name_put[depth] = s.name_at[depth] + s.name_goes * (slot & 1 ? 1 : -1) * t * (2 - t);
                stf(part + 56, s.name_put[depth]);
                guest_base()[part + 204] = 1; // (its place is another)
            }
        }
    }
}

// ---- the VS screen

// The match's load screen (GameMode's states "makuai") shows who fights: a
// movie of its own (tkLumen::Makuai) with the same four arts, for 240 frames
// at least. As soon as all of them are loaded they stand there; is one late,
// the arts stay. The title has set the fight up by then: the players get back
// what they had when the picture is over, and the fight is what it was.
constexpr uint32_t kPlayerSize = 10592;
struct Kept { // a player as the title had him, and as he stood there in the picture before
    uint32_t player = 0;
    std::array<uint8_t, kPlayerSize> bytes, shown;
} g_kept[4];
uint32_t g_situation = 0; // .. and the situation, meanwhile

constexpr uint32_t kHis[] = {kId, kRecord, kMoveset, kHisSprings}; // (who he is, and where his own things are)

void versus_over() {
    if (const Slot& s = g_slots[0]; s.placed && s.frames < kHidden && s.waited > 0)
        std::fprintf(stderr, "ttt2: select models: the VS screen was over before the fighters' shaders were there (%d frames): it kept its pictures\n", s.waited);
    if (g_kept[0].player != 0 && ld(kSituation) == kCustomize) { // (else the title has set the fight up since)
        for (const Kept& k : g_kept) std::memcpy(guest_base() + k.player, k.bytes.data(), kPlayerSize);
        st(kSituation, g_situation);
    }
    for (Kept& k : g_kept) k.player = 0;
    reset();
}

void versus_frame(PPCContext& ctx, uint32_t movie) {
    static uint32_t last = 0;
    static int state = -1, told = -1;
    const uint32_t mode = call(ctx, kModeManager, {}), kind = mode ? ld(mode + 444) : 2;
    if (kind == 2 || kind == 16 || kind == 17 || kind == 18 || kind == 24) return; // (the title's demonstration; online)
    if (movie != last) last = movie, state = -1, reset();
    const uint32_t root = root_of(ctx, movie);
    uint32_t records[4];
    int now = static_cast<int>(ld(movie + 20)) << 8;
    for (uint32_t slot = 0; root && slot < 4; ++slot) {
        const uint32_t clip = call(ctx, 0x08C5A6F0, {root, kVersusArts[slot]});
        records[slot] = clip && ld8(clip + 202) ? ld(mode + 428 + 4 * slot) : kNoRecord; // (not to be seen: nobody there)
        if (records[slot] == kNoRecord) continue;
        now |= 1 << slot | (loaded(ctx, slot, records[slot]) ? 16 << slot : 0);
    }
    if (const int tells = now | static_cast<int>(ld(kSituation)) << 16; trace() && std::exchange(told, tells) != tells)
        std::fprintf(stderr, "ttt2: select models: VS screen %u: state %d, there %X, loaded %X, situation %u; records %u %u %u %u\n", ld(movie + 16), now >> 8 & 255, now & 15, now >> 4 & 15, ld(kSituation),
                     records[0], records[1], records[2], records[3]);
    const bool ready = versus_stands(now == state, now & 15, now >> 4 & 15); // (all four arts are there for a moment, a solo fighter's too)
    state = now;
    if (!ready || ld(movie + 20) != 3) return;
    // The title sets the fight up once more as soon as the stage is there, half a second to more than a second after they
    // are: what it made is what the fight begins with, and here they go on as they stood. (Placed anew, all four began
    // their stance again, heads and eyes straight ahead: into the camera, in the middle of the picture.)
    const bool begins = g_kept[0].player == 0, again = !begins && ld(kSituation) != kCustomize;
    if (begins) reset(); // (nothing of the select screen's)
    if (begins || again) {
        for (uint32_t slot = 0; slot < 4; ++slot) {
            Kept& k = g_kept[slot];
            k.player = call(ctx, 0x05C5EF74, {slot});
            uint8_t* now = guest_base() + k.player;
            std::memcpy(k.bytes.data(), now, kPlayerSize);
            const bool same = again && std::all_of(std::begin(kHis), std::end(kHis), [&](uint32_t field) { return std::memcmp(now + field, k.shown.data() + field, 4) == 0; });
            if (same) std::memcpy(now, k.shown.data(), kPlayerSize);
            else g_slots[slot].placed = false;
        }
        g_situation = ld(kSituation);
        st(kSituation, kCustomize);
    }
    frame(ctx, records, true);
    for (Kept& k : g_kept) std::memcpy(k.shown.data(), guest_base() + k.player, kPlayerSize);
    g_runs = 3; // (the title may draw more than once until the next)
    if (!g_scene) return;
    take_arts(ctx, movie, kVersusArts, true);
}
} // namespace

bool lends_moves(PPCContext& ctx) {
    if (!g_asks || ctx.r[4] >= 4) return false;
    const uint32_t slot = ctx.r[4], record = ctx.r[5], entry = ctx.r[3] + 28 + 56 * slot; // (+8 the record asked for, +16 the moves to lend)
    const uint32_t id = call(ctx, 0x033D50A8, {record});
    if (id != kMokujin && id != kCombot) {
        g_lent[slot] = kNoRecord;
        return false;
    }
    if (g_lent[slot] != record || ld(entry + 8) != record) {
        g_lent[slot] = record;
        ctx.r[6] = 1;
        sub_044BE1EC_orig(ctx, guest_base());
        // Whose moves Mokujin gets the title asks the mode of the fight, and
        // there is none here: the answer was no moveset's number at times.
        // Paul's: the fight draws its own.
        if (id == kMokujin) st(entry + 16, 0);
    }
    ctx.r[3] = 0;
    return true;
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
    const bool here = on() && suits(ctx, screen);
    if (const uint32_t files = here ? loader() : 0; files && ld8(files + 320) && !ld8(files + 329)) call(ctx, 0x044C2898, {ld(kLoaderHolder)});
    if (here && !cast().fours.empty()) {
        run_cast(ctx, screen);
        return;
    }
    g_asks = here;
    sub_0715F33C_orig(ctx, base);
    g_asks = false;
    if (here) select_frame(ctx, screen);
}

// Both teams are there: the title waits 90 frames or for a button, then
// fades out. The last ones picked get to finish what they show.
PPC_FUNC(sub_07162A98_orig);
PPC_FUNC(sub_07162A98) {
    const uint32_t frames = ctx.r[3] + 20; // (in this state; the low half)
    static int held = 0;
    if (ld(frames) < 60) held = 0;
    if (scene_on() && busy() && ld(frames) >= 85 && ++held < 480) st(frames, 80); // (Miary Zo's and Clive's take 6 seconds)
    sub_07162A98_orig(ctx, base);
}

PPC_FUNC(sub_0715ECB8_orig);
PPC_FUNC(sub_0715ECB8) { // its draw: with the 3D scene
    static Fade fade;
    if (const bool over = faded(fade); scene_on() && (over || --g_runs < 0)) reset(); // (its frames are over)
    if (on()) cafe::title::select_light::screen_drawn();
    if (!scene_on()) {
        sub_0715ECB8_orig(ctx, base);
        return;
    }
    draw(ctx, ld(ld(ctx.r[3] + 4) + 104), cast().fours.empty() ? ~0u : ~0x38u); // (a test's: without the 2D layer)
}

PPC_FUNC(sub_03C7A600_orig);
PPC_FUNC(sub_03C7A600) { // where a part of a fighter is (r4 out: x, y, z): the opponent's head, for the look
    if (g_target == nullptr) {
        sub_03C7A600_orig(ctx, base);
        return;
    }
    for (uint32_t i = 0; i < 3; ++i) stf(ctx.r[4] + 4 * i, g_target[i]);
}

PPC_FUNC(sub_06F27EB4_orig);
PPC_FUNC(sub_06F27EB4) { // the VS screen's movie, each frame
    const uint32_t movie = ctx.r[3];
    sub_06F27EB4_orig(ctx, base);
    if (on()) versus_frame(ctx, movie);
}

PPC_FUNC(sub_052FBDC4_orig);
PPC_FUNC(sub_052FBDC4) { // the fight's counters draw (sprite::battle::MainTcb; Practice's DAMAGE is always there): not before the fight
    if (!g_kept[0].player) sub_052FBDC4_orig(ctx, base);
}

PPC_FUNC(sub_085195C0) { // the title draws (r4: which layers; 4 the 3D scene): the match without that one while it loads
    const bool fight = ctx.r[4] != kNoScene, lent = g_kept[0].player != 0;
    static Fade fade;
    const bool over = faded(fade);
    if (lent || (scene_on() && !fight)) {
        if (over || cafe::title::versus_ends(g_runs, fight)) versus_over(); // (its frames are over, whether they stood there or not)
        else if (scene_on()) {
            cafe::title::select_light::screen_drawn();
            draw(ctx, ctx.r[3], ctx.r[4]);
            return;
        }
    }
    sub_085195C0_orig(ctx, base);
}
