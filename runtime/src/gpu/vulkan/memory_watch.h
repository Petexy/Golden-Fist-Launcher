#pragma once

// A standing check, for tests: does everything the card is told to read still
// exist? Tables, structures and push constants name memory by address, and no
// validation layer looks behind an address that a table holds: one that was
// given back ends in a page fault and a reset of the card.
//
// TTT2_CHECK_ADDRESSES=1: every buffer is noted when it is made and when it is
//   given back; before a submission each address in the tables of the traced
//   light and of the ray traced shadows is looked up (Renderer::check_addresses).
//   One that does not live ends the program BEFORE the card sees it, with its
//   name, the buffer it was in and how long that has been gone. Buffers given
//   back are kept for a while besides (2 GiB of them), so that what the check
//   does not know of reads old numbers and does not fault.
// =2: for a processor's driver, where an address is the program's own: what
//   was given back cannot be read any more (a crash at the very instruction).
// =3: as 2, but only says what it finds, and goes on.

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <unordered_set>

namespace cafe::gpu::vk {

// The part that needs no device (tests/ray_shadow_test.cpp).
class LivingMemory {
public:
    void born(uint64_t address, uint64_t size);
    void dead(uint64_t address);
    // Whether all of [address, address + bytes) is in one living buffer; else why not.
    bool lives(uint64_t address, uint64_t bytes, std::string* why = nullptr) const;
    // Structures live in larger buffers: each has its own place in here.
    void structure_born(uint64_t address);
    void structure_dead(uint64_t address);
    bool structure_lives(uint64_t address) const;
    size_t size() const;

private:
    struct Gone {
        uint64_t size, when;
    };
    mutable std::mutex mutex_;
    std::map<uint64_t, uint64_t> living_; // address -> size
    std::map<uint64_t, Gone> gone_;
    std::unordered_set<uint64_t> structures_;
    uint64_t deaths_ = 0;
};

// TTT2_CHECK_ADDRESSES (0: off, the usual: nothing below is called then).
int memory_watched();
LivingMemory& living_memory();

} // namespace cafe::gpu::vk
