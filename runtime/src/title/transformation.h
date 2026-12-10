#pragma once

// Jin, Devil Jin and Angel Jin are one man: with game.ini's `tag_transforms
// = yes` a team of two of them transforms where another team tags
// (title/transformation.cpp). What this header holds is the choice and the
// timing, without the title's memory.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cafe::title::transformation {

// The shapes the man takes; kNone: somebody else.
enum class Form : uint8_t { kNone, kJin, kDevilJin, kAngelJin };

constexpr uint32_t kJinId = 9, kDevilJinId = 27;
constexpr std::string_view kAngelJinCode = "anj"; // an added fighter (title/roster.h), by his pack's code

// The shape of the fighter with this select id, `code` an added fighter's
// (empty: one of the title's own).
constexpr Form form(uint32_t select_id, std::string_view code) {
    if (!code.empty()) return code == kAngelJinCode ? Form::kAngelJin : Form::kNone;
    return select_id == kJinId ? Form::kJin : select_id == kDevilJinId ? Form::kDevilJin : Form::kNone;
}

// Whether a team of these two transforms: two different shapes of him (two
// Jins tag as everybody does).
constexpr bool transforms(Form a, Form b) { return a != Form::kNone && b != Form::kNone && a != b; }

// The moves of the transformation, as the title names them: the one who
// leaves plays kOut, his other shape kIn in its place.
constexpr std::string_view kOut = "Dj_jzTransf", kIn = "Dj_ChgIn_trans";

constexpr uint32_t kTagButton = 0x100; // of a cancel row's buttons

// Whether the cancel from the move `from` to the move `to` on `buttons` is a
// fighter on his feet tagging out: the Tag button's rows to the tag-outs and
// the title's own transformation (up-back and Tag, which the option makes as
// quick), and where a Tag pressed in a run or a guard stagger leads once he
// has stopped or the stagger is over. The tags that rise from the ground,
// tech rolls, Tag Assaults and the throws the two do together stay as they
// are. (Launchers with Tag: below.)
constexpr bool tags_out(std::string_view from, std::string_view to, uint32_t buttons) {
    const bool out = to.starts_with("Co_StChgOut");
    if (from == "Co_runchng" || from.starts_with("sGrd_hara_Chg")) return out;
    return (buttons & kTagButton) != 0 && (out || to == kOut);
}

// The normal tag's timing, measured in the game (frames from the Tag on, its
// first is 1, near and far alike): a hit he reels from by frame 10 stops it
// (a 10 frame jab begun a frame before the Tag; one begun with it comes too
// late: the partner is called). The partner reels from a hit from 26 on (open
// from 21, but still out of reach), attacks from 31, guards, moves or tags
// from 46 and stands idle from 56.
struct Timing {
    uint32_t punishable, hittable, attacks, acts, idle;
};
constexpr Timing kNormalTag{10, 26, 31, 46, 56};

// The title's kOut takes 50 frames and kIn 30 (he doubles over and stays so
// for 35, the lightning strikes, he stands up and changes shape). Here kOut
// takes 24, so that his other shape is hit from the frame the tag's partner
// is, and the two together take no longer than the tag: he doubles over
// within the frames he can be punished in, these frames of the clip shown one
// after the other (all of his way forward in them, none of the long hold),
// and the lightning follows them.
constexpr std::array<uint32_t, 11> kOutShown{1, 3, 6, 9, 13, 18, 25, 34, 35, 36, 37};
constexpr uint32_t kOutFrames = 50, kInFrames = 30;
constexpr uint32_t kSkipped = kOutShown.back() - static_cast<uint32_t>(kOutShown.size());
// The frame of kOut shown `t` frames from the Tag on, and of kIn.
constexpr uint32_t out_frame(uint32_t t) { return t <= kOutShown.size() ? kOutShown[t - 1] : t + kSkipped; }
constexpr uint32_t in_frame(uint32_t t) { return t - (kOutFrames - kSkipped); }

// A launcher that hits with Tag pressed (the EWGF: Dj_shoryu_S), or a throw
// that leaves the victim in the air, goes on into a move of its own for the
// tag (Dj_shoryu_SChg), which calls the partner a few frames on, at
// kLauncherKind, and the juggle goes on without the tag's 46 frames: whatever
// the launcher, the partner is there on the frame after the call and attacks,
// walks or guards from his 21st (measured in the game). Here the launcher and
// its own move stay as they are, and the call starts the transformation
// instead, on the frame the partner would be there: kOut in
// kLauncherOutShown, then kIn in kLauncherInShown, so his other shape is free
// on the partner's frame, the last of these (left alone he stands up to the
// end of the clip).
constexpr uint32_t kCall = 0x8244, kCallAtPlace = 0x8246, kCallAtVictim = 0x8248; // actions: place << 8 | kind
constexpr uint32_t kSwap = 0x824E; // ... and, behind a call: the partner is the one who fights from now on
constexpr uint32_t kLauncherKind = 22;
constexpr uint32_t kLauncherFree = 21; // the partner's first free frame
constexpr std::array<uint32_t, 14> kLauncherOutShown{1, 25, 34, 35, 36, 37, 38, 39, 40, 42, 44, 46, 48, 50};
constexpr std::array<uint32_t, 7> kLauncherInShown{1, 2, 3, 4, 5, 6, 22};

// Whether an action is a launcher's call for the partner.
constexpr bool calls_for_launcher(uint32_t id, uint32_t value) {
    return (id == kCall || id == kCallAtPlace || id == kCallAtVictim) && (value & 0xFF) == kLauncherKind;
}

// A move property: `id` gets `value` at the move's `frame`.
struct Property {
    uint32_t frame, id, value;
};
constexpr uint32_t kAtStart = 0x8001;      // a property's frame: whatever frame the move starts at
constexpr uint32_t kHitStateProp = 0x80FA; // where the fighter can be hit: the move's own word
constexpr uint32_t kSafeState = 0xA000;    // ... nowhere
constexpr uint32_t kOpenState = 0x842;     // ... as one who tags out: hit, not guarding (kOut's own word guards)
constexpr uint32_t kAttackProp = 0x8261;   // from << 8 | out: a button from `from` on attacks at `out`
constexpr uint32_t kContinueProp = 0x822A; // the port's own: the move goes on from this frame (title/roster.cpp)

// kContinueProp's value in these two moves: the frame to go on from after a
// tag (the low half) and after a launcher (the high half), 0: no other.
constexpr uint32_t goes_on(uint32_t value, bool launcher) { return launcher ? value >> 16 : value & 0xFFFF; }

template <size_t kMax> struct Properties {
    std::array<Property, kMax> list{};
    uint32_t count = 0;
};
// The kContinueProps that show the frames `tag` and then one after another,
// or `launcher`. (The frame after the property's is the one after its value.)
template <size_t kMax, size_t kTag, size_t kLauncher>
constexpr void add_frames(Properties<kMax>& out, const std::array<uint32_t, kTag>& tag,
                          const std::array<uint32_t, kLauncher>& launcher, uint32_t frames) {
    const auto after = [](const auto& shown, uint32_t frame) {
        for (size_t i = 0; i + 1 < shown.size(); ++i)
            if (shown[i] == frame && shown[i + 1] != frame + 1) return shown[i + 1] - 1;
        return 0u;
    };
    for (uint32_t frame = 1; frame <= frames; ++frame) {
        const uint32_t value = after(launcher, frame) << 16 | after(tag, frame);
        if (value) out.list[out.count++] = {frame == 1 ? kAtStart : frame, kContinueProp, value};
    }
}

// The properties kOut gets besides its own: the frames it leaves out, and
// where it can be hit: open to hits at first (kOpenState, the move's own word
// then), nowhere once the punishable frames are over, as one who tags out. (A
// hit state counts from the frame after its property's, and who is hit on a
// frame reels from the next: the last frame he can be hit on is the one
// before `punishable`.) kIn is open from its first frame, as in the title.
constexpr size_t kMaxOutProperties = kOutShown.size() + kLauncherOutShown.size();
constexpr auto out_properties() {
    Properties<kMaxOutProperties> out;
    add_frames(out, kOutShown, kLauncherOutShown, kOutFrames);
    out.list[out.count++] = {out_frame(kNormalTag.punishable - 1), kHitStateProp, kSafeState};
    return out;
}
// ... and kIn: from when he attacks, and the frames a launcher's leaves out.
constexpr auto in_properties() {
    Properties<1 + kLauncherInShown.size()> in;
    in.list[in.count++] = {kAtStart, kAttackProp, 1u << 8 | (in_frame(kNormalTag.attacks) - 1)};
    add_frames(in, std::array<uint32_t, 1>{1}, kLauncherInShown, kInFrames);
    return in;
}
// kIn's end, from which he does as he likes (the title's: 30, its last frame).
constexpr uint32_t kInEnd = in_frame(kNormalTag.acts) - 1;

static_assert(in_frame(kNormalTag.hittable) == 2); // (hit on kIn's first frame)
static_assert(in_frame(kNormalTag.idle) >= kInFrames + 1);
static_assert(kLauncherOutShown.size() + kLauncherInShown.size() == kLauncherFree);

// kOut's shock wave hits nobody. In the title it does (on 10 to 43, no
// damage): it cannot be blocked and holds whoever stands near for 60 frames,
// which is harmless where the transformation takes 80. Here he attacks from
// 31, so it would give him a free combo, and nobody near could hit him in
// the frames a tag's partner is open in.

// Before the title runs: whether such teams transform (game.ini).
void prepare(bool on);

// Whether the fighter's move is kOut or kIn as `prepare` has them, and the
// frame it goes on from there for kContinueProp's `value` (title/roster.cpp:
// the property is for the added fighters' moves otherwise).
bool quickened(uint32_t player);
uint32_t continued(uint32_t player, uint32_t value);

// The cancel row `row` the title chose for `player`, or the one that
// transforms in its place (guest addresses; title/roster.cpp, sub_0414E7E4).
uint32_t choose(uint32_t player, uint32_t row);

// Whether this action of the fighter's move is a launcher's call that
// transforms him instead (title/roster.cpp, sub_03AE86A0: it does not run).
bool takes_call(uint32_t player, uint32_t id, uint32_t value);

} // namespace cafe::title::transformation
