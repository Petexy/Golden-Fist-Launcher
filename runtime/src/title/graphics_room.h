#pragma once
// Graphics memory for added fighters (title/graphics_room.cpp).
//
// Everything the title draws lies in one heap, "nuGraphicsAllocator/Mem2": the stage's and the fighters' textures and
// vertices, and the buffers the fighters are skinned into. The title makes it once, at its start, 384 MiB large, for its
// own fighters. What does not fit is left out without a word. A match loads four fighters (a solo match its two twice),
// and an added one brings up to 20 MiB (textures, vertices, its effects' textures): Clive alone against Clive alone stood
// on Dusk after the Rain with only its lanterns, in Barcelona without a floor, and in Paris player 2 was not there;
// Clive with Azazel against Clive with Noctis left 4 MiB free and lost Dusk's deck and houses.
//
// The memory for more is there: the title is given all of MEM2 (1 GiB from 0x10000000), and at its fullest moment (a
// match of the four heaviest while it loads) 290 MiB of that were never asked for. So with added fighters the heap grows
// inside MEM2 and nothing else changes: the GPU has all of MEM2 already, every address stays below 0x50000000, and the
// computer has all its pages resident as it is.
//
// What the title needs of MEM2 besides the heap must stay: 238 MiB in that match, 281 for fighters whose texture files
// are three times as large (a file is there twice while it is read, as it is packed and unpacked).
#include <algorithm>
#include <cstdint>

namespace cafe::title::graphics_room {

constexpr uint32_t kMiB = 1u << 20;
constexpr uint32_t kTitleHeap = 384 * kMiB; // the heap as the title makes it
constexpr uint32_t kMore = 160 * kMiB;      // what added fighters get on top
constexpr uint32_t kRest = 320 * kMiB;      // what stays of MEM2 for all else the title loads (281 measured)
constexpr uint32_t kNeeded = 32 * kMiB;     // less than this on top, and a full stage may miss parts of its picture

// The heap's size with added fighters: `room` the largest block MEM2 has for it (the title's own request given back).
// The title's own size when there is no more to be had (added fighters with very many effects fill MEM2 before it:
// title/effect_room.h).
constexpr uint32_t heap(uint32_t room) {
    if (room < kTitleHeap + kRest) return kTitleHeap;
    return std::min(kTitleHeap + kMore, (room - kRest) / kMiB * kMiB);
}

} // namespace cafe::title::graphics_room
