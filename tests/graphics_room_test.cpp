// Graphics memory for added fighters (title/graphics_room.h), on what the title was measured to take.
#include "title/graphics_room.h"
#include <cassert>
#include <cstdint>
using namespace cafe::title::graphics_room;

int main() {
    // What MEM2 has for the heap when the title asks (its own 384 MiB given back): 911 MiB with the 24 fighters' packs,
    // their effects' room (60 MiB, title/effect_room.h) taken before.
    constexpr uint32_t measured = 911 * kMiB + 765 * 1024;
    assert(heap(measured) == kTitleHeap + kMore);
    // The fullest matches measured fill the title's own heap: Clive against Clive needs all of the 384 MiB and more.
    assert(heap(measured) >= kTitleHeap + kNeeded + 64 * kMiB);
    // Everything else the title loads needs 238 MiB of MEM2, 281 with texture files three times as large.
    assert(measured - heap(measured) >= 281 * kMiB + 64 * kMiB);

    // Less room (packs with very many effects): the rest is kept, the heap gets what is left, whole MiB.
    assert(heap(kTitleHeap + kRest + kMore) == kTitleHeap + kMore);
    assert(heap(kTitleHeap + kRest + kMore - 1) == kTitleHeap + kMore - kMiB);
    assert(heap(kTitleHeap + kRest + 100 * kMiB + 12345) == kTitleHeap + 100 * kMiB);
    // Never less than the title's own, which it then has as before.
    assert(heap(kTitleHeap + kRest) == kTitleHeap && heap(kTitleHeap + kRest - 1) == kTitleHeap);
    assert(heap(kTitleHeap) == kTitleHeap && heap(0) == kTitleHeap);
    // Within MEM2 always.
    for (uint32_t room = kTitleHeap; room < 1024 * kMiB; room += 7 * kMiB + 3) assert(heap(room) <= room);
    return 0;
}
