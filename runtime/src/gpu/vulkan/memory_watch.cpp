#include "gpu/vulkan/memory_watch.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace cafe::gpu::vk {

void LivingMemory::born(uint64_t address, uint64_t size) {
    if (address == 0 || size == 0) return;
    std::lock_guard lock(mutex_);
    // (Memory given back is given out again: what lay there is forgotten.)
    for (auto it = gone_.lower_bound(address); it != gone_.end() && it->first < address + size;) it = gone_.erase(it);
    if (auto it = gone_.lower_bound(address); it != gone_.begin() && std::prev(it)->first + std::prev(it)->second.size > address) gone_.erase(std::prev(it));
    living_[address] = size;
}

void LivingMemory::dead(uint64_t address) {
    std::lock_guard lock(mutex_);
    const auto it = living_.find(address);
    if (it == living_.end()) return;
    gone_[address] = {it->second, ++deaths_};
    living_.erase(it);
}

bool LivingMemory::lives(uint64_t address, uint64_t bytes, std::string* why) const {
    std::lock_guard lock(mutex_);
    char text[200];
    const auto next = living_.upper_bound(address);
    if (next != living_.begin()) {
        const auto& [start, size] = *std::prev(next);
        if (address - start < size) {
            if (bytes <= size - (address - start)) return true;
            if (why != nullptr) {
                std::snprintf(text, sizeof(text), "%llu bytes from byte %llu of a buffer of %llu: it ends before", static_cast<unsigned long long>(bytes),
                              static_cast<unsigned long long>(address - start), static_cast<unsigned long long>(size));
                *why = text;
            }
            return false;
        }
    }
    if (why == nullptr) return false;
    const auto after = gone_.upper_bound(address);
    if (after != gone_.begin() && address - std::prev(after)->first < std::prev(after)->second.size) {
        const auto& [start, was] = *std::prev(after);
        std::snprintf(text, sizeof(text), "byte %llu of a buffer of %llu that was GIVEN BACK (%llu buffers ago)", static_cast<unsigned long long>(address - start),
                      static_cast<unsigned long long>(was.size), static_cast<unsigned long long>(deaths_ - was.when));
        *why = text;
    } else {
        *why = address == 0 ? "no address at all" : "in no buffer there is or was";
    }
    return false;
}

void LivingMemory::structure_born(uint64_t address) {
    std::lock_guard lock(mutex_);
    structures_.insert(address);
}
void LivingMemory::structure_dead(uint64_t address) {
    std::lock_guard lock(mutex_);
    structures_.erase(address);
}
bool LivingMemory::structure_lives(uint64_t address) const {
    std::lock_guard lock(mutex_);
    return structures_.contains(address);
}
size_t LivingMemory::size() const {
    std::lock_guard lock(mutex_);
    return living_.size();
}

int memory_watched() {
    static const int how = [] {
        const char* v = std::getenv("TTT2_CHECK_ADDRESSES");
        return v == nullptr ? 0 : std::clamp(std::atoi(v), 0, 3);
    }();
    return how;
}

LivingMemory& living_memory() {
    static LivingMemory* const all = new LivingMemory; // (threads outlive the program's end)
    return *all;
}

} // namespace cafe::gpu::vk
