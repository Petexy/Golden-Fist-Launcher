// The traced light of the next fight's stage is made while the title loads
// (gpu/light_wait.h): it is begun when the stage is decided, and the load
// screen stays until it is there.
//
// THE STAGE: its number stands in the mode manager (+768). VS Battle and
// Practice write it as the stage screen is confirmed (sub_033E51A8), about
// 4.5 s before the title reads the stage's first file: it loads the fighters
// before the stage. Every other mode has a "next match" of its own (its table
// of functions at +776, slot +36), which the first state of the load screen
// calls through sub_06ECC86C; and Fight Lab's bosses get theirs later still,
// before the loader is asked for it (sub_044C2634). With the fighters' records
// (+428, side + 2 * member) it says which shaders the fight is going to need.
//
// THE LOAD SCREEN (GameMode's states "makuai"): its picture, the fighters
// face to face, goes when sub_07262208 says so: after its 240 frames, or a
// button, with everything loaded. That also starts its fade to black. So while
// the light is awaited it is not asked, and the answer is no: the picture
// stays and goes on moving, sounds and music are loaded meanwhile. A load
// screen without that picture (a flag of the match, or a match begun again)
// asks the loader alone whether it is busy, sub_044C2AC4, and so does a
// replay's: there the answer is yes. Everybody else who asks the loader (the
// menus, the load screen's own beginning) gets its own answer.
//
// What the light's shaders are is another matter: which of them the match needs
// is known once its models are asked to draw (title/unseen.cpp). That is done
// under the same picture, and it stays for them too.
//
// Not online, where the other player's game does not wait, and not in the
// title's own demonstration. With the light off all of it does nothing.

#include "title/stage_light.h"
#include "title/unseen.h"

#include "gpu/light_wait.h"
#include "gpu/stage_scene.h"

#include "cafe/runtime.h"

#include <chrono>
#include <cstdint>
#include <cstdio>

PPC_FUNC(sub_06ECC86C_orig);
PPC_FUNC(sub_044C2634_orig);
PPC_FUNC(sub_07262208_orig);
PPC_FUNC(sub_044C2AC4_orig);

namespace {

using cafe::gpu::light_wait;
namespace ppc = cafe::ppc;

constexpr uint32_t kMatchObject = 0x10872CB8; // *(*(*it + 228) + 228) = the mode manager (sub_06ECB1B0)
constexpr uint32_t kModeKind = 444, kModeRecords = 428, kModeStage = 768;
constexpr uint32_t kAttract = 2, kOnline[] = {16, 17, 18, 24};
// Of the match (GameMode's own object):
constexpr uint32_t kMatchAgain = 108, kFading = 115, kMatchFlags = 516, kNoPicture = 2;
// Who asks the loader: the load screen's "wait for the models", and a replay's.
constexpr uint32_t kFightWaits = 0x072697D8, kReplayWaits = 0x0459F504;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

uint32_t mode_manager(const uint8_t* base) {
    const uint32_t object = ppc::ld32(base, kMatchObject);
    const uint32_t match = object ? ppc::ld32(base, object + 228) : 0;
    return match ? ppc::ld32(base, match + 228) : 0;
}

void decided(const uint8_t* base) {
    if (!light_wait().served()) return;
    const uint32_t mode = mode_manager(base);
    if (mode == 0) return;
    cafe::gpu::LightWait::Fighters fighters{};
    // (Record 0 is Paul's, and what stands for a second member where there is none: he counts as the first of a side only.)
    for (uint32_t i = 0; i < fighters.size(); ++i) {
        const uint32_t record = ppc::ld32(base, mode + kModeRecords + 4 * i);
        fighters[i] = i < 2 || record != 0 ? record + 1 : 0;
    }
    light_wait().decide(cafe::gpu::stage::hand_of(ppc::ld32(base, mode + kModeStage)), fighters);
}

bool has_picture(const uint8_t* base, uint32_t match) {
    return ppc::ld8(base, match + kMatchAgain) == 0 && (ppc::ld32(base, match + kMatchFlags) & kNoPicture) == 0;
}

// Not online, not in the demonstration.
bool may_stay(const uint8_t* base) {
    const uint32_t mode = mode_manager(base);
    const uint32_t kind = mode ? ppc::ld32(base, mode + kModeKind) : kAttract;
    if (kind == kAttract) return false;
    for (const uint32_t online : kOnline) {
        if (kind == online) return false;
    }
    return true;
}

// The load screen would end now: is it to stay for the light?
bool stays(const uint8_t* base) {
    if (!light_wait().served() || !may_stay(base)) return false;
    const bool before = light_wait().gave_up();
    const bool holds = light_wait().holds(now_ms());
    static bool held = false;
    if (!before && light_wait().gave_up()) {
        std::fprintf(stderr, "ttt2: the stage's traced light is not there after %.0f s: the load screen ends without it\n", light_wait().held_for() / 1000);
    } else if (held && !holds) {
        std::fprintf(stderr, "ttt2: the stage's traced light was there %.1f s after the load screen first asked for it\n", light_wait().held_for() / 1000);
    }
    held = holds;
    return holds;
}

} // namespace

void cafe::title::stage_screen_done(PPCContext& ctx, uint8_t* base) {
    if (ctx.r[3] == 1) decided(base);
}

// The next match is set up.
PPC_FUNC(sub_06ECC86C) {
    sub_06ECC86C_orig(ctx, base);
    cafe::title::unseen::next_match();
    decided(base);
}

// The loader is asked for the match's stage.
PPC_FUNC(sub_044C2634) {
    decided(base);
    sub_044C2634_orig(ctx, base);
}

// May the load screen's picture go?
PPC_FUNC(sub_07262208) {
    const uint32_t match = ctx.r[3];
    if (has_picture(base, match) && ppc::ld8(base, match + kFading) == 0) {
        const bool unseen = may_stay(base) && cafe::title::unseen::holds(now_ms()), light = stays(base);
        if (unseen || light) {
            ctx.r[3] = 0;
            return;
        }
    }
    sub_07262208_orig(ctx, base);
}

// Is the loader busy?
PPC_FUNC(sub_044C2AC4) {
    const uint32_t asked_by = ctx.lr;
    // (The load screen's state keeps the match in r29. One with the picture stays by that, above.)
    const bool alone = asked_by == kReplayWaits || (asked_by == kFightWaits && !has_picture(base, ctx.r[29]));
    sub_044C2AC4_orig(ctx, base);
    if (alone && ctx.r[3] == 0 && stays(base)) ctx.r[3] = 1;
}
