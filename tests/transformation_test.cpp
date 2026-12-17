// Jin, Devil Jin and Angel Jin transforming where others tag (title/transformation.h): who, which cancels, and the
// frames, against the normal tag's.

#include "title/transformation.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace t = cafe::title::transformation;

void check(bool ok, const std::string& message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message.c_str());
        std::exit(1);
    }
}

int main() {
    // Who: the title's two by their select ids, the added one by his pack's code (his id is any free one).
    check(t::form(9, "") == t::Form::kJin && t::form(27, "") == t::Form::kDevilJin, "the title's own two");
    check(t::form(61, "anj") == t::Form::kAngelJin && t::form(61, "xyz") == t::Form::kNone, "the added one");
    check(t::form(9, "xyz") == t::Form::kNone && t::form(10, "") == t::Form::kNone, "somebody else");
    const t::Form all[] = {t::Form::kJin, t::Form::kDevilJin, t::Form::kAngelJin};
    for (const t::Form a : all) {
        for (const t::Form b : all) check(t::transforms(a, b) == (a != b), "two different shapes transform");
        check(!t::transforms(a, t::Form::kNone) && !t::transforms(t::Form::kNone, a), "not with somebody else");
    }
    check(!t::transforms(t::Form::kNone, t::Form::kNone), "nor two others");

    // Which cancels: Tag on his feet, and where a run and a stagger lead.
    constexpr uint32_t kTag = 0x40000100, kPunch = 0x40000001;
    check(t::tags_out("Xx_sKAM00_", "Co_StChgOutB", kTag) && t::tags_out("cKAM__00_", "Co_StChgOutFJmp", kTag) &&
              t::tags_out("Xx_sKAM00_", "Dj_jzTransf", kTag),
          "Tag on his feet, and the title's own transformation");
    check(!t::tags_out("sRUN__00F", "Co_runchng", kTag) && t::tags_out("Co_runchng", "Co_StChgOutB", 0),
          "from a run: once he has stopped, as a tag");
    check(t::tags_out("sGrd_hara_Chg", "Co_StChgOutL", 0) && !t::tags_out("sGrd_hara_Chg", "Xx_sKAM00_", 0),
          "from a stagger: where its tag leads");
    check(!t::tags_out("Xx_sKAM00_", "Co_StChgOutB", 0) && !t::tags_out("Xx_sKAM00_", "Xx_lp00", kPunch) &&
              !t::tags_out("dwDWN_00U", "Co_AUdsChg_", kTag) && !t::tags_out("Xx_sKAM00_", "Thrmv_2ptN00", kTag),
          "no other cancel: attacks, rising tags, tag throws");

    // The frames, from the Tag on: forward through the clip from its first frame to its last, some left out.
    for (uint32_t f = 2; f < t::in_frame(1) + 100 && t::out_frame(f) <= t::kOutFrames; ++f)
        check(t::out_frame(f) > t::out_frame(f - 1), "the clip goes forward");
    check(t::out_frame(1) == 1, "from its start");
    const uint32_t out = t::kOutFrames - t::kSkipped; // the frames he takes before his other shape is there
    check(t::out_frame(out) == t::kOutFrames && t::in_frame(out + 1) == 1, "to its end, then the other's first");
    check(out + t::kInFrames + 1 <= t::kNormalTag.idle, "no longer than a tag");
    check(out + 2 == t::kNormalTag.hittable, "the other is hit on its first frame, and reels when a tag's partner does");

    // The properties: played one after another as the title does, they show exactly those frames, open to hits for as
    // long as one who tags out. (A property of frame N counts from the next frame on.)
    const auto properties = t::out_properties();
    check(properties.count <= properties.list.size(), "room for them");
    uint32_t state = t::kOpenState;
    const auto plays = [&state](const auto& of, bool launcher, uint32_t frame, bool first) {
        uint32_t next = frame;
        for (uint32_t i = 0; i < of.count; ++i) {
            const t::Property& p = of.list[i];
            if (p.frame != frame && !(p.frame == t::kAtStart && first)) continue;
            if (p.id == t::kContinueProp && t::goes_on(p.value, launcher)) next = t::goes_on(p.value, launcher);
            if (p.id == t::kHitStateProp) state = p.value;
        }
        return next + 1;
    };
    uint32_t frame = 1;
    for (uint32_t time = 1; time <= out; ++time) {
        const std::string at = " (frame " + std::to_string(time) + ")";
        check(frame == t::out_frame(time), "shows frame " + std::to_string(t::out_frame(time)) + at);
        // Hit on this frame he reels from the next: the last such frame is the one before `punishable`.
        const bool open = time < t::kNormalTag.punishable;
        check(state == (open ? t::kOpenState : t::kSafeState), std::string(open ? "open" : "safe") + at);
        frame = plays(properties, false, frame, time == 1);
    }

    // His other shape: attacks and the rest from the frames the tag's partner does, the clip as it is.
    const auto in_properties = t::in_properties();
    const t::Property attacks = in_properties.list[0];
    check(attacks.id == t::kAttackProp && (attacks.value >> 8) == 1 &&
              (attacks.value & 0xFF) + 1 == t::in_frame(t::kNormalTag.attacks),
          "attacks as the tag's partner");
    check(t::kInEnd + 1 == t::in_frame(t::kNormalTag.acts) && t::kInEnd < t::kInFrames, "acts as the tag's partner");
    for (uint32_t f = 1; f <= t::kInFrames; ++f) check(plays(in_properties, false, f, f == 1) == f + 1, "all of kIn");

    // After a launcher: the frames listed, and free on the one a launcher's partner is (he attacks and acts on the
    // frame after the clip is there for it, as after a tag).
    frame = 1;
    for (size_t i = 0; i < t::kLauncherOutShown.size(); ++i) {
        check(frame == t::kLauncherOutShown[i], "after a launcher: shows " + std::to_string(t::kLauncherOutShown[i]));
        frame = plays(properties, true, frame, i == 0);
    }
    check(frame == t::kOutFrames + 1, "after a launcher: to the end");
    uint32_t time = static_cast<uint32_t>(t::kLauncherOutShown.size()), free = 0, attack = 0;
    frame = 1;
    while (!free) {
        const uint32_t next = plays(in_properties, true, frame, frame == 1);
        ++time;
        if (!attack && next - 1 >= (attacks.value & 0xFF)) attack = time + 1;
        if (next - 1 >= t::kInEnd) free = time + 1;
        frame = next;
    }
    check(attack == t::kLauncherFree && free == t::kLauncherFree, "after a launcher: free with the partner");

    // Which calls for the partner are a launcher's.
    check(t::calls_for_launcher(0x8246, 0xFFF44816) && t::calls_for_launcher(0x8248, 0x119416) &&
              t::calls_for_launcher(0x8244, 0xFFF6A016),
          "a launcher's calls");
    check(!t::calls_for_launcher(0x8246, 0xFFF3800B) && !t::calls_for_launcher(0x8244, 0xFFF70401) &&
              !t::calls_for_launcher(0x824D, 22) && !t::calls_for_launcher(481, 22),
          "not a Tag Assault's, a tag's, or another action");

    // One body: the one in charge is drawn, and who he changes over with as they pass each other.
    using t::Place;
    t::OneBody body;
    check(body.next(0, Place::kThere, Place::kAway, 0) == 0 && !body.changed(), "the one in play");
    check(body.next(1, Place::kThere, Place::kComing, 2000) == 0 && body.next(1, Place::kThere, Place::kComing, 900) == 0 &&
              body.next(1, Place::kThere, Place::kComing, 300) == 0,
          "the one who was there, while the other comes nearer");
    check(body.next(1, Place::kThere, Place::kComing, 320) == 0, "a step apart is no passing");
    check(body.next(1, Place::kThere, Place::kComing, 400) == 1 && body.changed(), "then they have passed: the other");
    check(body.next(1, Place::kThere, Place::kThere, 900) == 1 && !body.changed(), "and he stays, changed once");
    check(body.next(0, Place::kThere, Place::kThere, 900) == 0 && body.changed(), "in charge again and there: at once");
    check(body.next(1, Place::kAway, Place::kComing, 5000) == 1 && !body.changed(), "nobody saw one who had gone");
    body = {};
    check(body.next(1, Place::kThere, Place::kComing, 500) == 0 && body.next(1, Place::kThere, Place::kThere, 490) == 1,
          "one who has landed is in");

    // After a Tag Assault the caller is drawn again when he has something to show, or the other one leaves.
    body = {};
    check(body.next(1, Place::kThere, Place::kThere, 200) == 1 && body.next(0, Place::kWaits, Place::kThere, 0) == 1 &&
              body.next(0, Place::kWaits, Place::kThere, 900) == 1 && !body.changed(),
          "the caller with nothing to show");
    check(body.next(0, Place::kThere, Place::kThere, 0) == 0 && body.changed(), "then he acts: changed on the spot");
    for (const char* name : {"Xx_sKAM00_", "sTRN_R00B", "DA_KamDash"})
        check(t::idles(name), std::string("stands there: ") + name);
    for (const char* name : {"Xx_sWALKF", "Xx_lp00", "Xx_sKAM01_", "Co_StChgOutB"})
        check(!t::idles(name), std::string("does something: ") + name);

    // The Tag Throw's parts last as long as the victim's: the other shape's blow lands as he is lifted, and he is free
    // when a normal team's partner is. (Each part's first frame follows the last of the one before.)
    for (const uint32_t lands : {11u, 15u}) { // (Jin's blow, the winged shapes')
        const uint32_t swap = t::kGrabFrames + t::kPunchCalls - t::kPunchFirst + 1;
        check(swap + t::hold_frames(lands) + lands == t::kLifted, "the blow lands on the lift");
    }
    check(t::kPunchFirst + t::kGrabFrames < 45 && t::kHoldFirst == t::kPunchCalls + 1, "the string's clip goes on");
    check(t::kThrown + t::kBlowRest + (t::kChaseEnd - t::kChaseFirst + 1) + 1 == t::kThrowFree, "free with the partner");
    // ... and is under way for the title until it lands.
    check(t::throw_under_way(t::kGrab, t::kCaught, 1) && t::throw_under_way(t::kPunch, t::kCaught, 20) &&
              t::throw_under_way(t::kBlow, t::kCaught, t::kThrown - 1),
          "the throw is under way");
    check(!t::throw_under_way(t::kBlow, t::kCaught, t::kThrown), "until it lands");
    check(!t::throw_under_way(t::kPunch, "Dj_sKAM00_", 1) && !t::throw_under_way("Co_2pt_GrpM_n", t::kCaught, 20),
          "only his own throw, of one he caught");

    // The Tag Crash: the clip goes forward, as long as the partner's dive, and the frames they leave out are skipped by
    // one property each.
    const auto shows = [](const auto& shown) {
        const auto skips = t::frames_shown(shown);
        uint32_t frame = shown.front();
        for (size_t i = 0; i < shown.size(); ++i) {
            check(frame == shown[i] && (i == 0 || shown[i] > shown[i - 1]), "the crash's frames");
            uint32_t next = frame;
            for (uint32_t k = 0; k < skips.count; ++k)
                if (skips.list[k].frame == frame || (i == 0 && skips.list[k].frame == t::kAtStart)) next = skips.list[k].value;
            frame = next + 1;
        }
    };
    shows(t::kRiseShown);
    shows(t::kCrashShown);
    shows(t::kFlyShown);
    check(1 + t::kCrashShown.size() + t::kFlyShown.size() + 1 == 62, "free as the partner who dives: on 61 from the call");

    // The scenes before and after a fight.
    for (const char* name : {"xx_srm", "xx_yy_sls", "xx_wem_1", "xx_wns_03_2", "xx_yy_win", "Male_Cnt_M1", "Xx_KAM"})
        check(t::in_scene(name), std::string("a scene: ") + name);
    for (const char* name : {"Xx_sKAM00_", "cKAM__00_", "Co_Change_Kam", "Co_ChgInStd", "dwKAM_00U", "Xx_lp00"})
        check(!t::in_scene(name), std::string("no scene: ") + name);
    check(t::scene_for_one("jz_srm") == "jz_dj_srm" && t::scene_for_one("la_wnm_1") == "la_wem_1" &&
              t::scene_for_one("la_wes_2") == "la_wes_2" && t::scene_for_one("la_srm") == "la_srm",
          "the scene with one man in it");
    check(t::winners_pose("jz_wem_1") && !t::winners_pose("jz_wem_2") && !t::partners_pose("la_wes_1") &&
              t::partners_pose("la_wes_2") && t::partners_pose("la_wes_3") && t::side_by_side("jz_wem_3") &&
              !t::side_by_side("jz_wem_2"),
          "the parts of a win");
    std::printf("ok\n");
    return 0;
}
