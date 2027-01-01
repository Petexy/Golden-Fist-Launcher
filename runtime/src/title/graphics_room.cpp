// Graphics memory for added fighters: the title's graphics heap made larger (title/graphics_room.h says why, and how
// large).
//
// The graphics library's start (sub_087F1D74) asks the default heap for 384 MiB and names them, with their size, to
// sub_08982284 (r4: +8 the block, +12 its size), which makes the heap there. Between the two the block is given back
// and a larger one taken: nothing was written to it yet, and nothing else keeps its address.
//
// A request the heap has no room for (sub_089ED224: r3 the heap's inside, +4 its size and +8 its free bytes; r4 the bytes
// asked for; 0 back) leaves something out of the picture without a word from the title: the log says it. The title's
// small heaps are of the same kind, and full ones among them are nothing new: it asks the next.

#include "title/graphics_room.h"

#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "os/kernel.h"
#include "title/fighter_detail.h"
#include "title/roster.h"

#include <atomic>
#include <bit>
#include <cstdio>

namespace cafe::title::graphics_room {

bool improved() { return fighter_detail::improved(); }

} // namespace cafe::title::graphics_room

PPC_FUNC(sub_08982284_orig);
PPC_FUNC(sub_08982284) {
    namespace room = cafe::title::graphics_room;
    auto* const setup = cafe::guest<cafe::be<uint32_t>>(ctx.r[4]);
    if (cafe::title::any_added() && setup[3] == room::kTitleHeap) {
        const cafe::PPCContext saved = ctx; // (the default heap's functions run on the title's registers)
        cafe::os::default_heap_free(ctx, setup[2]);
        const uint32_t size = room::heap(cafe::os::default_heap_room(0x100));
        setup[2] = cafe::os::default_heap_alloc(ctx, size, 0x100);
        setup[3] = size;
        ctx = saved;
        std::fprintf(stderr, "ttt2: added fighters: %u MiB of graphics memory for the title (its own: %u)\n", size / room::kMiB,
                     room::kTitleHeap / room::kMiB);
        if (size < room::kTitleHeap + room::needed(room::improved())) {
            std::fprintf(stderr, "ttt2: warning: the added fighters' effects leave too little graphics memory: parts of a "
                                 "stage may be missing\n");
        }
    }
    sub_08982284_orig(ctx, base);
}

PPC_FUNC(sub_089ED224_orig);
PPC_FUNC(sub_089ED224) {
    static std::atomic<uint32_t> refused{0};
    const uint32_t heap = ctx.r[3], size = ctx.r[4];
    sub_089ED224_orig(ctx, base);
    if (ctx.r[3] != 0 || size == 0 || cafe::ppc::ld32(base, heap + 4) < cafe::title::graphics_room::kTitleHeap / 2) return;
    if (const uint32_t n = ++refused; std::has_single_bit(n)) // (the title asks again every frame)
        std::fprintf(stderr, "ttt2: warning: the title's graphics memory is full (%u KiB refused, %u free in pieces, "
                             "%u times so far): something is missing from the picture\n", size >> 10,
                     cafe::ppc::ld32(base, heap + 8) >> 10, n);
}
