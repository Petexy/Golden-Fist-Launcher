// Where the fighters' heads are, for neural rendering's run of their own
// (gpu/vulkan/nr_heads.h). The title keeps 14 spheres over each fighter's
// body (+2168, 24 bytes each: the middle, half the height at +12, the radius
// at +20), which it tests hits against and puts on the bones every frame, in
// intros and win poses too; the ninth is the head's. They are read as the
// title sets up the frame's picture effects (title/fighter_vectors.cpp),
// after the fighters' frame and before the frame's drawing, and go with its
// commands. Where the title does not (an intro), they are read at the swap
// before the frame, one frame old. A fighter that is not drawn (a partner
// waiting outside, one that vanished) has none. Nothing of the title's is
// written.

#include "title/fighter_heads.h"

#include "title/transformation.h"
#include "title/warp.h"

#include "gx2/hooks.h"

#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"

#include <cmath>
#include <cstring>

namespace cafe::title {
namespace {
constexpr uint32_t kSidePlayers = 0x1087FB60, kPlayerPartner = 172; // per side: its first member; the other one
constexpr uint32_t kHeadSphere = 2168 + 8 * 24;

float ldf(uint8_t* base, uint32_t at) {
    const uint32_t bits = ppc::ld32(base, at);
    float v;
    std::memcpy(&v, &bits, 4);
    return v;
}
} // namespace

void send_fighter_heads(uint8_t* base) {
    float heads[20] = {};
    for (uint32_t side = 0; side < 2; ++side) {
        const uint32_t first = ppc::ld32(base, kSidePlayers + 4 * side);
        const uint32_t both[2] = {first, first && guest_memory_committed(first, kHeadSphere + 24) ? ppc::ld32(base, first + kPlayerPartner) : 0};
        for (uint32_t k = 0; k < 2; ++k) {
            if (!both[k] || (k == 1 && both[1] == first) || !guest_memory_committed(both[k], kHeadSphere + 24)) continue;
            if (transformation::outside(both[k]) || transformation::hidden(both[k]) || warp::vanished(both[k])) continue;
            const uint32_t at = both[k] + kHeadSphere;
            float* out = heads + 5 * (2 * side + k);
            const float v[5] = {ldf(base, at), ldf(base, at + 4), ldf(base, at + 8), ldf(base, at + 12), ldf(base, at + 20)};
            bool good = v[4] > 0;
            for (float f : v) good = good && std::isfinite(f);
            if (good) std::memcpy(out, v, sizeof v);
        }
    }
    gx2::send_heads(heads);
}

namespace {
[[maybe_unused]] const bool g_hooked = (gx2::set_heads_hook(send_fighter_heads), true);
}

} // namespace cafe::title
