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
// What the title needs of MEM2 besides the heap must stay: 238 MiB in that match, 281 with Improved fighters (display.ini
// `fighter_detail` = improved), up to 24 MiB of textures and 80,000 vertices each: a texture file is there twice while it
// is read, as it is packed and unpacked.
//
// What a player puts on a fighter in CUSTOMIZE comes on top: up to 25,000 vertices and 20 MiB of textures with a thing in
// every slot. Four Standard fighters with more on than CUSTOMIZE lets them (two suits at once, two heads of hair) leave
// 115 MiB of the heap and 72 of MEM2 free, four Improved ones 25 and 59.
#include <algorithm>
#include <cstdint>

namespace cafe::title::graphics_room {

constexpr uint32_t kMiB = 1u << 20;
constexpr uint32_t kTitleHeap = 384 * kMiB; // the heap as the title makes it
constexpr uint32_t kMore = 200 * kMiB;      // what added fighters get on top
constexpr uint32_t kRest = 320 * kMiB;      // what stays of MEM2 for all else the title loads (281 measured)

// Less than this on top, and a full stage may miss parts of its picture.
constexpr uint32_t needed(bool improved) { return (improved ? 112 : 32) * kMiB; }

// The heap's size with added fighters: `room` the largest block MEM2 has for it (the title's own request given back).
// The title's own size when there is no more to be had (added fighters with very many effects fill MEM2 before it:
// title/effect_room.h).
constexpr uint32_t heap(uint32_t room) {
    if (room < kTitleHeap + kRest) return kTitleHeap;
    return std::min(kTitleHeap + kMore, (room - kRest) / kMiB * kMiB);
}

// Times the title's 28 MiB for the four buffers the fighters are skinned into (title/roster.cpp, "skinning room"). One
// buffer holds all four fighters of a match in its first frame, 80 bytes a vertex: 28 MiB are 367,000 vertices
// (Standard's heaviest four: 249,000 as they come, 302,000 seen with very much on), 35 MiB 459,000 (four Improved ones
// of 80,000 with 25,000 on each: 420,000; 349,000 seen).
constexpr uint32_t skinning(bool improved) { return improved ? 5 : 4; }

// Whether this run draws Improved fighters (title/fighter_detail.h: the player's choice at the start, for as long as the
// game runs), so the buffers and what goes into them are always of one kind.
bool improved();

} // namespace cafe::title::graphics_room
