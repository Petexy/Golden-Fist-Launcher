// A fighter's springs with any number of swinging bones (title/spring_bones.h says why).
//
// sub_0398E3C8 makes a fighter's tables, all empty; sub_0491B558 fills them from its spring files once it returns. Where
// the title's count holds the bones its block stays; where it does not, the block is given back and one for all of them
// made. The tables' holder (r3):
//   +0 the bones, +12 the capsules, +8 what each touches, +4 what each is tied to: the tables' places
//   +16, +28, +32, +20 their sizes, +36 and +24 one bone's room in the last two
//   +48 the block, +52 its size, +72 the fighter's springs (+60 .. +64 its files, null for a part without one)
// A spring file: +32 the entries, from +48 on 96 bytes each: +0 the bone's number, +52 the capsules it touches, +56 its
// ties. The skeleton (r6): +24 the number of its extra bones.

#include "title/spring_bones.h"

#include "cafe/ppc_ops.h"

#include <cstdio>
#include <cstring>
#include <tuple>

namespace {
using namespace cafe;
namespace spring_bones = cafe::title::spring_bones;

constexpr uint32_t kManager = 0x1084FEF0;           // the resource manager (its pool: title/effect_room.h)
constexpr uint32_t kKind = 10, kName = 0x101B8468;  // as the title asks for this block
} // namespace

PPC_FUNC(sub_08A7C600); // (r3 the manager, r4 the size, r5 on what, r6 the kind, r7 the name, r8 0) -> the block
PPC_FUNC(sub_08AF8DC4); // (r3 the block)
PPC_FUNC(sub_0398E3C8_orig);
PPC_FUNC(sub_0398E3C8) {
    const uint32_t holder = ctx.r[3], bones = ppc::ld32(base, ctx.r[6] + 24);
    sub_0398E3C8_orig(ctx, base);
    if (bones <= spring_bones::kTitleMost) return;
    const auto at = [&](uint32_t field) { return ppc::ld32(base, holder + field); };
    const auto set = [&](uint32_t field, uint32_t value) { ppc::st32(base, holder + field, value); };
    spring_bones::Widest most;
    const uint32_t end = ppc::ld32(base, at(72) + 64);
    for (uint32_t place = ppc::ld32(base, at(72) + 60); place < end; place += 4) {
        const uint32_t file = ppc::ld32(base, place);
        if (file == 0) continue;
        most = spring_bones::widest(most, ppc::ld32(base, file + 32), [&](uint32_t i) {
            const uint32_t entry = file + 48 + 96 * i;
            return std::tuple(ppc::ld32(base, entry), ppc::ld32(base, entry + 52), ppc::ld32(base, entry + 56));
        });
    }
    const auto t = spring_bones::tables(bones, at(28), most);
    const PPCContext saved = ctx;
    ctx.r[3] = at(48);
    sub_08AF8DC4(ctx, base);
    ctx.r[3] = kManager, ctx.r[4] = t.size(), ctx.r[5] = 16, ctx.r[6] = kKind, ctx.r[7] = kName, ctx.r[8] = 0;
    sub_08A7C600(ctx, base);
    const uint32_t block = ctx.r[3];
    ctx = saved;
    std::memset(base + block, 0, t.size());
    set(48, block), set(52, t.size());
    set(0, block), set(16, t.bones);
    set(12, block + t.bones), set(28, t.capsules);
    set(8, block + t.bones + t.capsules), set(32, t.touched), set(36, most.touched * spring_bones::kTouched);
    set(4, block + t.bones + t.capsules + t.touched), set(20, t.tied), set(24, most.tied * spring_bones::kTied);
}
