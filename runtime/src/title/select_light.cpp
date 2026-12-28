// The light of the select screen's fighters (title/select_models.cpp).
//
// The title lights each fighter by what its light manager says: with one of
// its sets of light on, by three directional lights (the first throws the
// shadows and draws the bright line round a body), a little light from all
// around and some faint ones of a picture-like kind; without, by the stage's
// own numbers, whatever stage was there last. On the select screen that is
// nothing fit to look at. So here the manager has a set of ours: a key light
// from over the middle, a line of light in the team's colour on the side that
// looks away from the other team, a faint one from the front.
//
// The title asks fighter by fighter (sub_065A537C writes one's light into his
// shaders' numbers), and once for the way the shadows fall (sub_0517D234).
// The set is there for as long as those two run and put back at once, so
// each fighter can have his own, and nothing is left of it for the fight.
//
// Where the lamps are and their colours: gpu/studio.h, which has them for the
// traced light too.

#include "title/select_light.h"

#include "title/select_models.h"

#include "gpu/studio.h"
#include "gx2/hooks.h"

#include "cafe/export.h"
#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace cafe::title::select_light {
namespace {

constexpr uint32_t kManager = 0x10832BA0, kManagerMade = 0x1085B068; // the light manager, and whether it was made
constexpr uint32_t kOn = 0, kNumber = 4, kSets = 16, kCut = 9296;    // a set is on (a byte); which pair; the sets; one of a scene's cuts is on instead (a byte)
constexpr uint32_t kSetSize = 464, kPair = 2 * kSetSize;             // (a pair: before and after the stage broke)
// In a set: a light's direction (the way it goes) and 16 bytes on its colour, 32 bytes each; the light from all around;
// four faint directional ones, as the first; four at places, 48 bytes each: place, colour, reach.
constexpr uint32_t kLight = 16, kAround = 128, kFaint = 144, kPlaced = 272;

// How bright each is here: the title has no lamp that stands somewhere and gets weaker with the way.
constexpr float kKey = 0.9f, kFill = 0.2f, kEdge = 1.4f;

std::mutex g_mutex;
std::atomic<int> g_pictures{0}; // the select screen's: how many more swaps it counts as shown

void st(uint32_t at, uint32_t value) { ppc::st32(guest_base(), at, value); }
void stf(uint32_t at, float value) {
    uint32_t word;
    std::memcpy(&word, &value, 4);
    st(at, word);
}
float ldf(uint32_t at) {
    const uint32_t word = ppc::ld32(guest_base(), at);
    float value;
    std::memcpy(&value, &word, 4);
    return value;
}
void row(uint32_t at, const float (&v)[3], float times, float last) {
    for (uint32_t i = 0; i < 3; ++i) stf(at + 4 * i, v[i] * times);
    stf(at + 12, last);
}

// The set for a fighter at x, z on the left (-1) or right (1); 0: for the way the shadows fall.
void write_set(uint32_t at, float x, float z, int side) {
    using namespace gpu::studio;
    const float here[3] = {x, Light::kChest, z};
    const auto light = [&](uint32_t to, const StandLamp& s, float gives) {
        float way[3], far = 0;
        for (int c = 0; c < 3; ++c) way[c] = here[c] - s.place[c], far += way[c] * way[c];
        row(to, way, 1 / std::sqrt(far), 0);
        row(to + 16, s.tint, gives, 1);
    };
    light(at + kLight, kStand[kStandKey], kKey);
    light(at + kLight + 32, kStand[side > 0 ? kStandBlue : kStandRed], kEdge);
    light(at + kLight + 64, kStand[kStandFill], kFill);
    row(at + kAround, {0.05f, 0.045f, 0.055f}, 1, 1);
    for (uint32_t i = 0; i < 4; ++i) {
        row(at + kFaint + 32 * i, {0, -1, 0}, 1, 0);
        row(at + kFaint + 32 * i + 16, {0, 0, 0}, 1, 1);
        row(at + kPlaced + 48 * i, {0, 1000, 0}, 1, 1);
        row(at + kPlaced + 48 * i + 16, {0, 0, 0}, 1, 1);
        stf(at + kPlaced + 48 * i + 32, 1);
    }
}

// The manager with our set in it, for as long as this is there.
class Ours {
public:
    Ours(float x, float z, int side) : lock_(g_mutex) {
        uint8_t* const m = guest_base() + kManager;
        std::memcpy(head_, m, sizeof(head_));
        std::memcpy(sets_, m + kSets, sizeof(sets_));
        cut_ = m[kCut];
        for (uint32_t i = 0; i < 2; ++i) write_set(kManager + kSets + i * kSetSize, x, z, side);
        m[kOn] = 1, m[kCut] = 0;
        st(kManager + kNumber, 0);
    }
    ~Ours() {
        uint8_t* const m = guest_base() + kManager;
        std::memcpy(m, head_, sizeof(head_));
        std::memcpy(m + kSets, sets_, sizeof(sets_));
        m[kCut] = cut_;
    }
    Ours(const Ours&) = delete;
    Ours& operator=(const Ours&) = delete;

private:
    std::lock_guard<std::mutex> lock_;
    uint8_t head_[8], sets_[kPair], cut_;
};

bool lit() {
    return g_pictures.load(std::memory_order_relaxed) > 0 && select_models::scene_on() && ppc::ld32(guest_base(), kManagerMade) != 0;
}

bool shown() {
    if (g_pictures.load(std::memory_order_relaxed) <= 0) return false;
    g_pictures.fetch_sub(1, std::memory_order_relaxed);
    return true;
}
[[maybe_unused]] const bool g_hooked = (gx2::set_select_hook(shown), true);

} // namespace

// (A swap may come late or twice for one picture: a few are waited for.)
void screen_drawn() { g_pictures.store(4, std::memory_order_relaxed); }

} // namespace cafe::title::select_light

namespace sl = cafe::title::select_light;

PPC_FUNC(sub_065A537C_orig);
PPC_FUNC(sub_065A537C) { // the light of one fighter (r4: his slot) into his shaders' numbers
    const uint32_t slot = ctx.r[4];
    if (slot >= 4 || !sl::lit()) {
        sub_065A537C_orig(ctx, base);
        return;
    }
    cafe::PPCContext asks = ctx;
    const uint32_t player = cafe::call_guest(asks, 0x05C5EF74, {slot});
    const sl::Ours ours(sl::ldf(player), sl::ldf(player + 8), slot & 1 ? 1 : -1);
    sub_065A537C_orig(ctx, base);
}

PPC_FUNC(sub_0517D234_orig);
PPC_FUNC(sub_0517D234) { // the way the shadows fall
    if (!sl::lit()) {
        sub_0517D234_orig(ctx, base);
        return;
    }
    const sl::Ours ours(0, -300, 0);
    sub_0517D234_orig(ctx, base);
}
