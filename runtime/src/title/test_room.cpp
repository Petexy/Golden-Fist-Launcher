// Developer switch TTT2_TEST_ROOM=<n>[,<n>..] (off unless set), for test runs:
// Special Stage 2 of the stage screen stands for the rooms that no field of it
// has (the title's stage numbers: 51 52 53 Tekken Ball's courts, 36 Fight
// Lab's laboratory, 37 its disco), one after another, the last one for good.
//
// The stage screen (sub_033E51A8, run every frame) writes the number of the
// stage chosen into the mode manager (sub_0335BB10, +768).

#include "title/stage_light.h"

#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

PPC_FUNC(sub_0335BB10); // -> the mode manager
PPC_FUNC(sub_033E51A8_orig);
PPC_FUNC(sub_0459ABA0_orig);

namespace {

constexpr uint32_t kStage = 768, kSpecialStage2 = 50, kStages = 51;

std::vector<uint32_t> read_rooms() {
    std::vector<uint32_t> list;
    const char* s = std::getenv("TTT2_TEST_ROOM");
    while (s && *s) {
        char* end;
        const unsigned long n = std::strtoul(s, &end, 10);
        if (end == s) break;
        list.push_back(static_cast<uint32_t>(n));
        s = *end == ',' ? end + 1 : end;
    }
    return list;
}

const std::vector<uint32_t>& rooms() {
    static const std::vector<uint32_t> list = read_rooms();
    return list;
}

} // namespace

// May this stage be played (r3 -> its number)? The title's table ends with the
// stage screen's last; a court is asked about as the first of them.
PPC_FUNC(sub_0459ABA0) {
    const uint32_t at = ctx.r[3], stage = cafe::ppc::ld32(base, at);
    const bool past = stage >= kStages && !rooms().empty();
    if (past) cafe::ppc::st32(base, at, 0);
    sub_0459ABA0_orig(ctx, base);
    if (past) cafe::ppc::st32(base, at, stage);
}

static void test_room(cafe::PPCContext& ctx, uint8_t* base) {
    const std::vector<uint32_t>& list = rooms();
    if (list.empty()) return;
    const cafe::PPCContext after = ctx;
    sub_0335BB10(ctx, base);
    const uint32_t mode = ctx.r[3];
    ctx = after;
    if (!mode || cafe::ppc::ld32(base, mode + kStage) != kSpecialStage2) return;
    static size_t next = 0;
    static std::chrono::steady_clock::time_point last;
    const auto now = std::chrono::steady_clock::now();
    if (next && now - last < std::chrono::seconds(10)) --next; // (the same choice, written once more)
    last = now;
    const uint32_t room = list[next < list.size() ? next : list.size() - 1];
    ++next;
    cafe::ppc::st32(base, mode + kStage, room);
    std::fprintf(stderr, "ttt2: test: stage %u for Special Stage 2\n", room);
}

PPC_FUNC(sub_033E51A8) {
    sub_033E51A8_orig(ctx, base);
    test_room(ctx, base);
    cafe::title::stage_screen_done(ctx, base);
}
