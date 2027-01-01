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
    // The fullest match measured: four Improved fighters on the fullest stage while it loads need 471 MiB of the heap
    // and 281 MiB of the rest of MEM2.
    assert(heap(measured) >= 471 * kMiB + 28 * kMiB + 64 * kMiB); // (28: the larger buffers of today)
    assert(measured - heap(measured) >= 281 * kMiB + 40 * kMiB);

    // Less room (packs with very many effects): the rest is kept, the heap gets what is left, whole MiB.
    assert(heap(kTitleHeap + kRest + kMore) == kTitleHeap + kMore);
    assert(heap(kTitleHeap + kRest + kMore - 1) == kTitleHeap + kMore - kMiB);
    assert(heap(kTitleHeap + kRest + 100 * kMiB + 12345) == kTitleHeap + 100 * kMiB);
    // Never less than the title's own, which it then has as before.
    assert(heap(kTitleHeap + kRest) == kTitleHeap && heap(kTitleHeap + kRest - 1) == kTitleHeap);
    assert(heap(kTitleHeap) == kTitleHeap && heap(0) == kTitleHeap);
    // Within MEM2 always.
    for (uint32_t room = kTitleHeap; room < 1024 * kMiB; room += 7 * kMiB + 3) assert(heap(room) <= room);

    // The buffers the fighters are skinned into: 28 MiB of the title's for four, 80 bytes a vertex, four fighters in one.
    constexpr uint32_t title = 28 * kMiB, buffers = 4, vertex = 80;
    const auto room = [&](bool improved) { return uint64_t{skinning(improved)} * title / buffers / vertex; };
    constexpr uint64_t worn = 25000; // the most a player can put on one fighter
    assert(room(false) >= 249000 + 4 * worn);    // Standard's heaviest four
    assert(room(true) >= 4 * (80000 + worn));    // Improved ones
    assert(room(false) < 4 * (80000 + worn));    // .. which the smaller do not hold
    return 0;
}
