// The coming fight's models drawn once unseen, while the load screen stands.
//
// The title has one scene (NU::Scene). Everything of a match stands in it as
// soon as it is loaded, some seconds before the first intro: all fighters,
// the intros' set, the whole stage. What is not to be seen has its actor's
// flag "visible" off; nothing else keeps it from being drawn. So the shaders
// and pipelines a match will need are known by asking the title to draw what
// it hides: per pass of the scene, its own begin, each part's own render with
// the answers "visible" given for it, its own end. The commands made that way
// stand between two of ours; the renderer (gpu::Backend::draw_unseen) works
// out from each draw's registers what it would need, begins it, and draws
// nothing. The title's memory is not changed: the answers are given by the
// functions it asks, on this thread, for the time of the call.
//
// The title renders on: its own picture's commands follow ours. (Its frame's
// memory for commands and constants is limited, and it stops the program
// when that is full: only so many parts a picture, and none when little is left.)

#include "title/unseen.h"
#include "title/select_models.h"

#include "gpu/gpu.h"
#include "gpu/light_wait.h"
#include "gx2/hooks.h"

#include "cafe/export.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

PPC_FUNC(sub_089B5CB8_orig); // NU::Scene: render
PPC_FUNC(sub_089B8300); // the passes' registry: a pass begins (registry, pass, commands)
PPC_FUNC(sub_089B8588); // .. ends
PPC_FUNC(sub_089A1954); // NU::ModelRenderablePart: render (part, pass, commands)
PPC_FUNC(sub_08998844_orig); // NU::ActorObject: is it visible?
PPC_FUNC(sub_0899FD5C_orig); // NU::ModelObject: the same of a mesh
PPC_FUNC(sub_0899A758_orig); // NU::ActorObject: its level of detail
PPC_FUNC(sub_089A8008_orig); // NU::CommandBase: nothing
PPC_FUNC(sub_089C25D4_orig); // NU::SkinningInfo: where its vertices lie that the GPU skinned (this picture's, the last one's)
PPC_FUNC(sub_089C2634_orig); // .. which of the ways to skin made them (-1: none did)
PPC_FUNC(sub_089C2644_orig); // .. how many go with them
PPC_FUNC(sub_089AD644_orig); // NU::MaterialObject: its shaders
PPC_FUNC(sub_089AD650_orig); // .. and two more sets of them, by index

namespace cafe::title::unseen {
namespace {

constexpr uint32_t kActorTable = 0x106F6580, kPartTable = 0x106F6AFC;
constexpr uint32_t kNothing = 0x089A8008, kMagic = 0x756E7365; // (a command of ours: its table says "nothing", and this follows it)
constexpr uint32_t kLeast = 0x40000;                           // bytes of the frame's memory left to the title

thread_local const uint32_t* t_part = nullptr; // (the part asked for: actor, mesh, level)
thread_local uint32_t t_skin = 0, t_skinned = 0; // (its SkinningInfo where it is a skinned one that was not, and what stands for its vertices)
thread_local bool t_ways = false; // (.. which is skinned in more than one way: only then does it say which)
thread_local bool t_fight = false; // (this thread draws as in the fight: see Shaders)

std::atomic<uint32_t> g_match{1}, g_wanted{0}, g_done{0}; // which match is next, whose load screen waits, whose is all asked for
double g_since = 0; // (the title's logic: when the load screen first asked)
bool g_gave_up = false;
// (The scene's thread:)
enum Round : uint32_t { kIntros, kFight, kLast, kOver }; // (kLast: all is asked for, and on its way to the renderer)
std::unordered_set<uint64_t> g_passed; // part and pass
uint32_t g_of = 0, g_round = kIntros, g_pictures = 0, g_waited = 0, g_token = 0; // (g_of: the match)
double g_ms = 0, g_most = 0;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint32_t ld(uint32_t a) { return a >= 0x10000000 && guest_memory_committed(a, 4) ? ppc::ld32(guest_base(), a) : 0; }
uint32_t slot(uint32_t object, uint32_t at) { return ld(ld(object) + at); }
uint32_t ask(PPCContext& ctx, uint32_t object, uint32_t at) {
    const uint32_t f = slot(object, at);
    return f != 0 ? call_guest(ctx, f, {object}) : 0;
}
uint32_t left(uint32_t pool) { return ld(pool + 32) - ld(pool + 28); }

// THE FIGHT'S SHADERS. The title draws the intros with one archive of shaders and the fight with the stage's own, whose
// shaders have the same names: at the round's start it takes the first ones out of its collection, puts the others in, and
// gives every material the set of its name. The stage's archive is in memory during the load screen already. So a second pass
// asks for its shaders: those sets that the parts need are made from it by the title's loader into a collection of our own,
// and the materials answer with them for our draws alone. (The render thread asks for them too, as it carries the commands
// out: our own command tells it, see sub_089A8008.)
struct Shaders {
    std::mutex mutex;
    std::unordered_map<uint32_t, uint32_t> instead; // the material's set -> the fight's of the same name (0: it has none)
    std::unordered_map<uint32_t, uint32_t> records; // the archive: name -> where
    uint32_t collection = 0, loader = 0, made = 0;
    double ms = 0;
} g_shaders;
constexpr uint32_t kFiles = 0x1084FEF4, kArchives = 0x1082C660; // the loaded files; which archives the title uses (+40: the stage's)

uint32_t instead_of(uint32_t set) {
    if (set == 0) return set;
    std::lock_guard lock(g_shaders.mutex);
    const auto it = g_shaders.instead.find(set);
    return it == g_shaders.instead.end() || it->second == 0 ? set : it->second;
}
std::optional<uint32_t> name_of(uint32_t set) { // "0x........"
    uint32_t v = 0;
    if (ld(set + 20) >> 16 != 0x3078) return std::nullopt;
    for (uint32_t i = 2;; ++i) {
        const uint32_t at = set + 20 + i;
        const char c = static_cast<char>(ld(at & ~3u) >> (24 - 8 * (at & 3)));
        if (c == 0) return i > 2 ? std::optional(v) : std::nullopt;
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0 || i > 9) return std::nullopt;
        v = v << 4 | static_cast<uint32_t>(d);
    }
}
bool open_archive(PPCContext& ctx, uint8_t* base, uint32_t commands) {
    Shaders& s = g_shaders;
    const uint32_t file = kArchives + 40;
    if ((ld(file + 12) >> 16 & 0xFF) == 0 || s.loader == 0) return false; // (not in memory; or no loader seen yet)
    const uint32_t data = ld(call_guest(ctx, 0x0414E3C0, {kFiles, file + 4}));
    if (ld(data) != 0x4E535033) return false; // "NSP3"
    const uint32_t size = ld(data + 4), count = ld(data + 8) & 0xFFFF;
    s.records.clear();
    for (uint32_t i = 0, at = 32; i < count && at + 32 <= size; ++i) {
        s.records.emplace(ld(data + at), data + at);
        const uint32_t step = ld(data + at + 24);
        if (step < 32) break;
        at += step;
    }
    const uint32_t words = call_guest(ctx, slot(commands, 76), {commands, 16});
    ppc::st32(base, words, 0), ppc::st32(base, words + 4, 4096);
    const uint32_t system = ld(ld(kArchives + 76)); // (.. of that file's own object)
    if (system == 0 || static_cast<int32_t>(call_guest(ctx, slot(system, 100), {system, words, words + 4})) < 0) return false;
    s.collection = ld(words);
    s.made = 0, s.ms = 0;
    return s.collection != 0;
}
// The fight's set for one of a material's.
void make_set(PPCContext& ctx, uint32_t commands, uint32_t set) {
    Shaders& s = g_shaders;
    if (set == 0 || s.instead.contains(set)) return; // (only this thread writes)
    uint32_t made = 0;
    const auto name = name_of(set);
    if (const auto r = name ? s.records.find(*name) : s.records.end(); r != s.records.end()) {
        const uint32_t text = call_guest(ctx, slot(commands, 76), {commands, 32});
        call_guest(ctx, 0x08970BB0, {text, *name});
        made = call_guest(ctx, slot(s.collection, 68), {s.collection, text});
        if (made == 0 && static_cast<int32_t>(call_guest(ctx, 0x089BABDC, {s.loader, s.collection, text, r->second, 0})) >= 0) {
            made = call_guest(ctx, slot(s.collection, 68), {s.collection, text});
            ++s.made;
        }
        call_guest(ctx, 0x089F000C, {text, 2});
    }
    std::lock_guard lock(s.mutex);
    s.instead[set] = made;
}
void close_archive(PPCContext& ctx) {
    Shaders& s = g_shaders;
    {
        std::lock_guard lock(s.mutex);
        s.instead.clear();
    }
    s.records.clear();
    if (s.collection != 0) call_guest(ctx, slot(s.collection, 20), {s.collection});
    s.collection = 0;
}

// A command of our own at the list's end: when the title's render thread comes to it, it goes to the renderer (gx2::send_unseen).
bool mark(PPCContext& ctx, uint8_t* base, uint32_t commands, uint32_t as, uint32_t token = 0) {
    const uint32_t node = call_guest(ctx, slot(commands, 76), {commands, 64});
    if (node == 0) return false;
    const uint32_t words[] = {0, node + 32, kMagic, as, token, 0, 0, 0, 0, 0, 0, kNothing};
    for (uint32_t i = 0; i < std::size(words); ++i) ppc::st32(base, node + 4 * i, words[i]);
    call_guest(ctx, slot(commands, 148), {commands, node});
    return true;
}

void next_round() {
    g_passed.clear();
    g_pictures = g_waited = 0, g_ms = g_most = 0;
    ++g_round;
}

void picture(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t most) {
    const uint32_t registry = scene + 36, commands = ld(scene + 16);
    const uint32_t frame_pool = commands + 36;
    if (commands == 0 || ld(scene + 124) != 0 || ld(commands + 28) != 0) return; // (the lists are to be made again; or it failed)
    const double begun = now_ms();
    if (g_round == kFight && g_shaders.collection == 0 && !open_archive(ctx, base, commands)) {
        std::fprintf(stderr, "ttt2: unseen: the stage's shaders are not in memory\n");
        return next_round();
    }
    const uint32_t as = 1 + g_round;
    uint32_t drawn = 0, no_camera = 0;
    bool full = false, marked = false;
    std::unordered_set<uint32_t> dressed;
    std::unordered_map<uint32_t, uint32_t> skinned;
    for (uint32_t e = ld(registry + 28); e != 0 && e != registry + 24 && !full; e = ld(e + 4)) {
        const uint32_t pass = call_guest(ctx, ld(ld(e + 16) + 12), {e});
        if (pass == 0) continue;
        bool open = false;
        const uint32_t list = e + 24;
        for (uint32_t n = ld(list + 4), count = 0; n != 0 && n != list && count < 20000; n = ld(n + 4), ++count) {
            const uint32_t part = ld(n + 8);
            if (ld(part) != kPartTable) continue;
            const uint64_t name = uint64_t{pass} << 32 | part;
            if (g_passed.contains(name)) continue;
            const uint32_t actor = ld(part + 16);
            if (ld(actor) != kActorTable) continue;
            // (Only fighters are skinned in more than one way. The set of the intros is no model, and the stage's parts are not in them.)
            const bool fighter = ld(actor + 112) != 0;
            if (g_round == kIntros && !fighter) continue;
            if (drawn == most || left(frame_pool) < kLeast) { full = true; break; }
            if (!open) {
                if (ask(ctx, pass, 76) == 0) { // (no camera yet: its begin would stop the program)
                    ++no_camera;
                    break;
                }
                if (!marked && !mark(ctx, base, commands, as)) return;
                marked = true;
                call_guest(ctx, 0x089B8300, {registry, pass, commands});
                open = true;
            }
            g_passed.insert(name);
            const uint32_t of[3] = {actor, ld(part + 20), ld(part + 32)};
            // A fighter who is not seen is not skinned either: the title would draw it from its file's vertices, with other
            // fetch programs. Any buffer the GPU skins into stands for its own: nothing reads it.
            // (One who stood on the select screen still has what it was skinned with there, and that is not the fight's way.)
            const uint32_t skin = ld(actor + 116), manager = ld(skin + 68);
            t_skin = 0;
            const uint32_t model = ld(of[1] + 20), weights = ld(model + 40);
            t_ways = fighter;
            if ((fighter || (weights != 0 && ld(skin + 12) == 0)) && manager != 0) {
                uint32_t& vertices = skinned[manager];
                if (vertices == 0) {
                    vertices = call_guest(ctx, slot(commands, 76), {commands, 16});
                    const uint32_t last = ld(manager + 116); // (nobody sets it before the first fighter is skinned)
                    const uint32_t buffer = ld(last) != 0 ? last : weights != 0 ? weights : ld(model + 36);
                    ppc::st32(base, vertices, 0), ppc::st32(base, vertices + 4, buffer), ppc::st32(base, vertices + 8, 0);
                }
                t_skin = skin;
                t_skinned = vertices;
            }
            if (g_round == kFight) {
                const double t = now_ms();
                const uint32_t desc = ld(part + 28), records = ld(desc + 44);
                for (uint32_t i = 0, n = ld(desc + 40) & 0xFFFF; i < n && i < 64; ++i) {
                    const uint32_t in = ld(call_guest(ctx, slot(of[1], 100), {of[1], ld(records + 72 * i + 60), 0}) + 12);
                    for (const uint32_t at : {16u, 20u, 24u}) make_set(ctx, commands, ld(in + at));
                }
                g_shaders.ms += now_ms() - t;
                t_fight = true;
            }
            t_part = of;
            // (Its skinned vertices' buffers: put on it as for one that is seen. The title takes them off again as it goes over
            // its actors in the same picture, after this.)
            if (dressed.insert(actor).second) call_guest(ctx, slot(actor, 108), {actor, commands});
            call_guest(ctx, 0x089A1954, {part, pass, commands});
            t_part = nullptr;
            t_skin = 0;
            t_fight = false;
            ++drawn;
        }
        if (open) call_guest(ctx, 0x089B8588, {registry, pass, commands});
    }
    if (marked) mark(ctx, base, commands, 0, ++g_token);
    if (drawn != 0) {
        const double ms = now_ms() - begun;
        ++g_pictures;
        g_ms += ms;
        g_most = std::max(g_most, ms);
    }
    if (drawn != 0 || full) return;
    if (no_camera != 0 && ++g_waited < 10) return;
    std::fprintf(stderr, "ttt2: unseen: as in the %s: %zu parts in %u pictures, %.1f ms in all, %.2f ms at most", g_round == kFight ? "fight" : "intros", g_passed.size(), g_pictures, g_ms, g_most);
    if (g_round == kFight) std::fprintf(stderr, "; %u of the stage's %zu shader sets made, %.1f ms of it", g_shaders.made, g_shaders.records.size(), g_shaders.ms);
    if (no_camera != 0) std::fprintf(stderr, "; %u passes without a camera", no_camera);
    std::fputc('\n', stderr);
    next_round();
}

// (TTT2_UNSEEN=<parts a picture>, a test's: without the traced light too; 0: never)
uint32_t parts_a_picture() {
    static const int asked = [] { const char* s = std::getenv("TTT2_UNSEEN"); return s ? std::max(std::atoi(s), 0) : -1; }();
    return asked >= 0 ? static_cast<uint32_t>(asked) : gpu::light_wait().served() ? 100u : 0u;
}
} // namespace

bool holds(double now) {
    if (parts_a_picture() == 0 || g_gave_up) return false;
    const uint32_t match = g_match;
    if (g_wanted.exchange(match) != match) g_since = now;
    if (g_done == match && !gpu::light_wait().making()) return false;
    if (now - g_since <= gpu::light_wait().longest()) return true;
    std::fprintf(stderr, "ttt2: unseen: not all of the coming match is ready after %.0f s: the load screen ends without it\n", (now - g_since) / 1000);
    g_gave_up = true;
    g_wanted = 0;
    return false;
}
// (All of the scene is unseen then, the title's own render too: nothing says it is over but the picture's end.)
void select_try(PPCContext& ctx, uint8_t* base, uint32_t scene, uint32_t token) {
    const uint32_t commands = ld(scene + 16);
    if (commands == 0 || ld(scene + 124) != 0 || ld(commands + 28) != 0) return;
    const PPCContext before = ctx;
    if (mark(ctx, base, commands, gpu::kUnseenSelect, token)) select_models::tried(token);
    ctx = before;
}
void next_match() {
    ++g_match;
    g_gave_up = false;
}

// The title's scene is drawn.
void scene(PPCContext& ctx, uint8_t* base, uint32_t scene) {
    const PPCContext before = ctx;
    if (g_round == kLast) {
        // (Our shaders go when the renderer has read the last commands with them.)
        constexpr uint32_t kSpare = 2, kLost = 60;
        if (gpu::unseen_through() != g_token && g_waited < kLost) return void(++g_waited);
        g_waited = std::max(g_waited, kLost);
        if (++g_waited < kLost + kSpare) return;
        close_archive(ctx);
        ctx = before;
        g_round = kOver;
        g_done = g_of;
    }
    if (parts_a_picture() == 0) g_wanted = 0; // (the light was turned off)
    const uint32_t wanted = g_wanted;
    if (g_of != wanted) { // (another match, or nobody waits any more)
        if (g_shaders.collection != 0) return void((g_round = kLast, g_waited = 0));
        g_round = kIntros;
        g_passed.clear();
        g_pictures = g_waited = 0, g_ms = g_most = 0;
        g_of = wanted;
    }
    // (What the fight needs is known once the stage's light is there.)
    if (g_of == 0 || g_round >= kLast || (g_round == kFight && !gpu::light_wait().room())) return;
    picture(ctx, base, scene, parts_a_picture());
    ctx = before;
}

} // namespace cafe::title::unseen

namespace un = cafe::title::unseen;

PPC_FUNC(sub_089B5CB8) {
    un::scene(ctx, base, ctx.r[3]);
    if (const uint32_t token = cafe::title::select_models::trying()) un::select_try(ctx, base, ctx.r[3], token);
    sub_089B5CB8_orig(ctx, base);
}
PPC_FUNC(sub_08998844) { // is the actor visible?
    if (un::t_part != nullptr && ctx.r[3] == un::t_part[0]) {
        ctx.r[3] = 1;
        return;
    }
    sub_08998844_orig(ctx, base);
}
PPC_FUNC(sub_0899FD5C) { // is the mesh?
    if (un::t_part != nullptr && ctx.r[3] == un::t_part[1]) {
        ctx.r[3] = 1;
        return;
    }
    sub_0899FD5C_orig(ctx, base);
}
PPC_FUNC(sub_0899A758) { // the actor's level of detail
    if (un::t_part != nullptr && ctx.r[3] == un::t_part[0]) {
        ctx.r[3] = un::t_part[2];
        return;
    }
    sub_0899A758_orig(ctx, base);
}
PPC_FUNC(sub_089C25D4) {
    if (un::t_skin != 0 && ctx.r[3] == un::t_skin) {
        ctx.r[3] = un::t_skinned;
        return;
    }
    sub_089C25D4_orig(ctx, base);
}
PPC_FUNC(sub_089C2634) {
    if (un::t_skin != 0 && ctx.r[3] == un::t_skin && un::t_ways) {
        ctx.r[3] = 0;
        return;
    }
    sub_089C2634_orig(ctx, base);
}
PPC_FUNC(sub_089C2644) {
    if (un::t_skin != 0 && ctx.r[3] == un::t_skin) {
        ctx.r[3] = 2;
        return;
    }
    sub_089C2644_orig(ctx, base);
}
PPC_FUNC(sub_089AD644) {
    sub_089AD644_orig(ctx, base);
    if (un::t_fight) ctx.r[3] = un::instead_of(ctx.r[3]);
}
PPC_FUNC(sub_089AD650) {
    sub_089AD650_orig(ctx, base);
    if (un::t_fight) ctx.r[3] = un::instead_of(ctx.r[3]);
}
PPC_FUNC(sub_089BABDC_orig);
PPC_FUNC(sub_089BABDC) { // NU::ShaderLoader: one set of an archive (loader, collection, ..): there is one loader
    un::g_shaders.loader = ctx.r[3];
    sub_089BABDC_orig(ctx, base);
}
PPC_FUNC(sub_089A8008) { // a command that does nothing: ours?
    const uint32_t node = ctx.r[3];
    if (node != 0 && cafe::ppc::ld32(base, node + 8) == un::kMagic) {
        const auto w = [&](uint32_t i) { return cafe::ppc::ld32(base, node + 4 * i); };
        un::t_fight = w(3) == 1 + un::kFight;
        cafe::ppc::st32(base, ctx.r[4] + 12 + 284, 0); // (the material that is bound: the next draw's has other shaders)
        cafe::gx2::send_unseen(w(3), w(4));
        ctx.r[3] = 0;
        return;
    }
    sub_089A8008_orig(ctx, base);
}
