#pragma once

// Jin, Devil Jin and Angel Jin are one man: with game.ini's `tag_transforms
// = yes` a team of two of them transforms where another team tags
// (title/transformation.cpp). What this header holds is the choice and the
// timing, without the title's memory.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cafe {
struct PPCContext;
}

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

// ... and for a move that shows just these.
template <size_t kShown> constexpr auto frames_shown(const std::array<uint32_t, kShown>& shown) {
    Properties<kShown> out;
    for (size_t i = 0; i + 1 < kShown; ++i)
        if (shown[i + 1] != shown[i] + 1)
            out.list[out.count++] = {i == 0 ? kAtStart : shown[i], kContinueProp, shown[i + 1] - 1};
    return out;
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

// ------------------------------------------------------------------ moves of the port's own

// What two men do together in the title needs moves of one man here. They are
// put behind each moveset's own as it is loaded, made of moves it has: their
// clips, hits and cancels, other frames and properties (transformation.cpp).
//
// The tag throw (2 and Tag). In the title the thrower holds the victim from
// behind and his partner runs in and kicks. The victim's part stays as it is
// with its frames and its damage: caught on 1, open to the escape until 15,
// bent over a blow to the stomach from 25, lifted from 59, thrown on 70, the
// partner free on 127 and near. Here he does all of it as Jin's and Devil
// Jin's own string does (Jz_Dj_Mix): the catch, the punch to the stomach, the
// change of shape in that pose, the other shape's blow, which throws the
// victim back, and a run after him. The winged shapes strike with the straight
// punch they both have (their blow in the string goes upwards, and the victim
// flies back), Jin with his own of the string.
constexpr std::string_view kStraight = "Dj_gyakurp"; // (f,F+2)
constexpr std::string_view kGrab = "Tf_2pt_n", kPunch = "Tf_2pt_n2", kHold = "Tf_2pt_SB", kBlow = "Tf_2pt_SB2",
                           kChase = "Tf_2pt_SB3";
constexpr uint32_t kGrabFrames = 15;                     // (the last frame the victim can break it on)
constexpr uint32_t kPunchFirst = 13, kPunchCalls = 30;   // of the string's clip: he punches on 21, calls on 30
constexpr uint32_t kHoldFirst = 31;                      // ... and the other shape goes on from here
constexpr uint32_t kLifted = 59, kThrown = 70, kThrowFree = 127; // the victim's frames
// The other shape's blow lands on this frame of its own clip, as the victim
// is lifted: how long he waits for it,
constexpr uint32_t hold_frames(uint32_t blow_lands) {
    return kLifted - blow_lands - (kGrabFrames + kPunchCalls - kPunchFirst + 1);
}
// ... at half the clip's speed until the throw, then on to the run, which is
// the partners' run in (its last frame 35) from this frame on.
constexpr uint32_t kFollows = (kThrown - kLifted) / 2, kChaseFirst = 6, kChaseEnd = 35;
constexpr uint32_t kBlowRest = kThrowFree - kThrown - (kChaseEnd - kChaseFirst + 1) - 1;
// The title notes that a throw is under way when it catches, and counts the
// damage as a combo by that note; the note goes where the thrower lets go of
// the victim. The title's partners hold him until he is thrown, but Jin's
// hands are free from his punch on, so the port keeps the note. (Without it
// the combo is over as it lands, and Practice gives the health back there.)
constexpr std::string_view kCaught = "Co_2pt_GrpM_y"; // the victim's move
constexpr bool throw_under_way(std::string_view thrower, std::string_view victim, uint32_t frame) {
    if (victim != kCaught || frame >= kThrown) return false;
    for (const std::string_view part : {kGrab, kPunch, kHold, kBlow, kChase})
        if (thrower == part) return true;
    return false;
}

// The Tag Crash (2 and Tag on the ground, in Rage): the partner is called on
// 1, dives over the one who lies there (they pass on 10), hits from 11 to 24
// and is free on 61. A winged shape rises as in Yomigaeri instead, his fly-up
// from the ground: first, where Jin comes, up to where the dive begins; in
// the air and flying, where he is the one who comes, from where Jin lies.
constexpr std::string_view kRise = "Tf_UkeHlp", kCrash = "Tf_HelpNew", kFly = "Tf_HelpNew2";
constexpr uint32_t kCrashKind = 30; // how the title calls him
constexpr uint32_t kThrowKind = 103, kFlyKind = 104; // how the port's own moves are called: kinds the title has not
// The frames of Yomigaeri's clip they show: he lies on 1 to 4, stands on 15,
// leaps on 17 and flies from 21; a button pressed by 35 takes off from 35,
// he lands on 58 and stands on 88.
constexpr std::array<uint32_t, 26> kRiseShown{1,  5,  8,  11, 13, 15, 17, 19, 21, 23, 25, 27, 29,
                                              30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42};
constexpr std::array<uint32_t, 24> kCrashShown{1,  5,  7,  9,  11, 13, 14, 15, 16, 17, 18, 19,
                                               20, 21, 22, 23, 24, 25, 26, 28, 30, 31, 33, 35};
constexpr std::array<uint32_t, 36> kFlyShown{36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 47, 49, 51,
                                             52, 53, 55, 56, 58, 59, 61, 62, 64, 66, 67, 69, 70,
                                             72, 74, 75, 77, 79, 81, 83, 85, 86, 88};
constexpr uint32_t kCrashHits = 11; // the first frame he hits on, up to the last of kCrashShown
static_assert(kCrashShown.back() + 1 == kFlyShown.front() && kFlyShown.back() == 88);

// One man has one body: such a team is never drawn twice. Where the title has
// both in play (a Tag Assault, a throw of the two, a tag from the ground, a
// Tag Crash) the one in charge is drawn and the other one is not, and where
// they change over the lightning strikes. One who is called is in charge from
// the call on, before he is in: the other stays drawn until the two pass each
// other, or the one who comes is there. One who called for a Tag Assault is in
// charge again while he still rises from the blow that bound the opponent and
// the other one strikes: that one stays drawn until the caller does something
// of his own or the other one leaves.
enum class Place : uint8_t { kAway, kComing, kWaits, kThere }; // outside, on his way in, with nothing to show yet, in play
class OneBody {
public:
    // The next frame: the member in charge (0 or 1), where each is, and how
    // far they are from each other (mm). -> the member drawn.
    uint32_t next(uint32_t in_charge, Place first, Place second, float distance) {
        const Place place[2] = {first, second};
        changed_ = false;
        if (in_charge == shown_) {
            near_ = kFar;
        } else if (place[shown_] == Place::kAway || place[in_charge] == Place::kThere || distance > near_ + kPassed) {
            changed_ = place[shown_] != Place::kAway;
            shown_ = in_charge;
            near_ = kFar;
        } else if (place[in_charge] == Place::kComing) {
            near_ = distance < near_ ? distance : near_;
        }
        return shown_;
    }
    uint32_t shown() const { return shown_; }
    bool changed() const { return changed_; } // on this frame, before their eyes

private:
    static constexpr float kFar = 1e9f, kPassed = 40.0f; // (mm: less is their steps)
    uint32_t shown_ = 0;
    float near_ = kFar; // the closest they have been on this way in
    bool changed_ = false;
};

// Whether he just stands there: his stance, a turn towards the opponent, or the
// step by which the title keeps the caller of a Tag Assault near.
constexpr bool idles(std::string_view move) {
    return move.ends_with("_sKAM00_") || move.starts_with("sTRN_") || move == "DA_KamDash";
}

// The scenes before and after a fight: the intros, the win poses, the
// continue screen. The title has its own of them for Jin and Devil Jin, with
// one body in them; Angel Jin is none of its fighters, so his teams get the
// ones of any two and the port shows one man in those: who is in charge, and
// after a win what he turns into.
constexpr bool in_scene(std::string_view move) {
    for (const std::string_view part : {"_srm", "_srs", "_slm", "_sls", "_wnm_", "_wns_", "_wem_", "_wes_"})
        if (move.find(part) != std::string_view::npos) return true;
    return move.ends_with("_win") || move.starts_with("Male_Cnt") || (move.size() == 6 && move.ends_with("_KAM"));
}
// The move of such a scene one of these teams goes to in place of `to` (the
// same: that one). The intro is the title's for the two; the winner's pose is
// the one in parts (wem), which the two play one after the other.
constexpr std::string_view kPairScenes[][2] = {
    {"jz_srm", "jz_dj_srm"}, {"jz_slm", "jz_dj_slm"}, {"dj_srm", "dj_jz_srm"}, {"dj_slm", "dj_jz_slm"},
    {"jz_wnm_1", "jz_wem_1"}, {"dj_wnm_1", "dj_wem_1"}, {"la_wnm_1", "la_wem_1"}, // (Angel Jin has Lars's names)
    {"jz_wns_1", "jz_wes_1"}, {"dj_wns_1", "dj_wes_1"}, {"la_wns_1", "la_wes_1"}};
constexpr std::string_view scene_for_one(std::string_view to) {
    for (const auto& [pair, one] : kPairScenes)
        if (to == pair) return one;
    return to;
}
// Where a team's leader stands in the intro's first shot, beside his partner,
// and where one of the title's one-man team does (x, mm; the other side's are
// negative).
constexpr float kBesidePartner = 400.0f, kAsOne = 180.0f;
constexpr bool leads_intro(std::string_view move) { return move.ends_with("_srm") || move.ends_with("_slm"); }
// A team wins in three parts: the winner's pose (the partner waits, not seen),
// the partner's (the winner does) and both side by side. All three have to be
// played, or the scene never ends. So the winner turns into the other form
// with the partner's pose, as Jin does into Devil Jin in the title's own, and
// the other form stands alone in the last part, in the middle.
constexpr bool partners_pose(std::string_view move) { return move.ends_with("_wes_2") || move.ends_with("_wes_3"); }
constexpr bool winners_pose(std::string_view move) { return move.ends_with("_wem_1"); }
constexpr bool side_by_side(std::string_view winners) { return winners.ends_with("_wem_3"); }
constexpr float kSideBySide = 1500.0f; // mm: two who stand so are further apart (1970 and more)

// Before the title runs: whether such teams transform (game.ini).
void prepare(bool on);

// The title has loaded a moveset (its links are addresses now): the port's
// own moves behind the moves of one of the three (sub_040D1DA4).
void loaded(uint32_t moveset);

// After the fighters' frame (title/practice.cpp): who of such a team is drawn.
void fighters_frame(PPCContext& ctx, uint8_t* base);
// Whether some fighter, or this one, is not drawn (title/roster.cpp).
bool hiding();
bool hidden(uint32_t player);
// Whether a fighter is out of the picture though the title keeps him: a team's member waiting outside (his body goes
// on close behind the other's, not drawn), the partner of a fighter who plays alone.
bool outside(uint32_t player);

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

// The value an action of the fighter's move runs with: the place a partner is
// called to.
uint32_t called_with(uint32_t player, uint32_t id, uint32_t value);
// An action to run instead (a guest address).
uint32_t action(uint32_t id, uint32_t value);

} // namespace cafe::title::transformation
