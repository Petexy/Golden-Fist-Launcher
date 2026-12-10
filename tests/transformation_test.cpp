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
    const t::OutProperties properties = t::out_properties();
    check(properties.count <= properties.list.size(), "room for them");
    uint32_t frame = 1, state = t::kOpenState;
    for (uint32_t time = 1; time <= out; ++time) {
        const std::string at = " (frame " + std::to_string(time) + ")";
        check(frame == t::out_frame(time), "shows frame " + std::to_string(t::out_frame(time)) + at);
        // Hit on this frame he reels from the next: the last such frame is the one before `punishable`.
        const bool open = time < t::kNormalTag.punishable;
        check(state == (open ? t::kOpenState : t::kSafeState), std::string(open ? "open" : "safe") + at);
        uint32_t next = frame;
        for (uint32_t i = 0; i < properties.count; ++i) {
            const t::Property& p = properties.list[i];
            if (p.frame != frame && !(p.frame == t::kAtStart && time == 1)) continue;
            if (p.id == t::kContinueProp) next = p.value;
            if (p.id == t::kHitStateProp) state = p.value;
        }
        frame = next + 1;
    }

    // His other shape: attacks and the rest from the frames the tag's partner does.
    check((t::kInAttacks.value >> 8) == 1 && (t::kInAttacks.value & 0xFF) + 1 == t::in_frame(t::kNormalTag.attacks),
          "attacks as the tag's partner");
    check(t::kInEnd + 1 == t::in_frame(t::kNormalTag.acts) && t::kInEnd < t::kInFrames, "acts as the tag's partner");
    std::printf("ok\n");
    return 0;
}
