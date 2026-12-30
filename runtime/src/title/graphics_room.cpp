// Graphics memory for added fighters: the title's graphics heap made larger (title/graphics_room.h says why, and how
// large).
//
// The graphics library's start (sub_087F1D74) asks the default heap for 384 MiB and names them, with their size, to
// sub_08982284 (r4: +8 the block, +12 its size), which makes the heap there. Between the two the block is given back
// and a larger one taken: nothing was written to it yet, and nothing else keeps its address.

#include "title/graphics_room.h"

#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "os/kernel.h"
#include "title/fighter_detail.h"
#include "title/roster.h"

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
