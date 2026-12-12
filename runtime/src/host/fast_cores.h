#pragma once

// Processors with two kinds of cores (Apple's M1: four fast, four that
// save power) leave it to the kernel's scheduler which a thread runs on.
// It judges by how busy each thread is, and the game's threads are all
// moderately busy: on an M1 at 120 frames a second it put them on the
// slow cores, where the title's frame and its extra frame took longer
// than a frame's time (54 frames a second instead of 60, 1080p). A
// minimum utilisation of the whole (uclamp, Linux 5.3) tells it they need
// a fast core at full speed: 59-60 frames a second, half the CPU time.
// Threads take it over from the one that starts them, so main() asks
// first thing, for all of them.
//
// Only on such processors: the kernel names the cores' sizes
// (/sys/devices/system/cpu/cpu*/cpu_capacity, ARM's), and where all are
// alike the request would only keep the clock up (a Steam Deck's power
// would go to its processor instead of its GPU).

#if defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>

#include <cstdint>
#include <fstream>
#include <string>
#endif

namespace cafe::host {

// Whether the cores differ and the scheduler now prefers the fast ones.
inline bool prefer_fast_cores() {
#if defined(__linux__) && defined(SYS_sched_setattr)
    uint32_t smallest = UINT32_MAX, largest = 0;
    for (int cpu = 0; cpu < 1024; ++cpu) {
        std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpu_capacity");
        uint32_t capacity = 0;
        if (!(f >> capacity)) break;
        smallest = std::min(smallest, capacity);
        largest = std::max(largest, capacity);
    }
    if (largest == 0 || smallest == largest) return false;
    // struct sched_attr (<linux/sched/types.h>, not in every C library).
    struct {
        uint32_t size, policy;
        uint64_t flags;
        int32_t nice;
        uint32_t priority;
        uint64_t runtime, deadline, period;
        uint32_t util_min, util_max;
    } attr{};
    attr.size = sizeof(attr);
    attr.flags = 0x08 | 0x10 | 0x20; // SCHED_FLAG_KEEP_POLICY | KEEP_PARAMS | UTIL_CLAMP_MIN
    attr.util_min = 1024;            // SCHED_CAPACITY_SCALE: the fastest core, at full speed
    return syscall(SYS_sched_setattr, 0, &attr, 0) == 0;
#else
    return false;
#endif
}

} // namespace cafe::host
