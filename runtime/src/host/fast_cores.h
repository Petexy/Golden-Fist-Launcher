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
#if defined(__ANDROID__)
#include <sched.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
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

#if defined(__ANDROID__)
// Phones' kernels mostly lack uclamp (prefer_fast_cores fails), and their
// scheduler leaves a thread that is busy half of the time on a slow core:
// the renderer's command processor, which turns the title's commands into
// the GPU's, ran 47 % of a fight on a Snapdragon 732G's slow cores
// (Cortex-A55) and 1 % on its two fast ones (A76), taking 14 ms a frame,
// while the GPU waited for it twice a frame; the title waits for the GPU
// before it gives the next frame. On the fast cores: 34 -> 42 frames a
// second at 1280x720, the GPU's time unchanged. So the renderer's threads
// that the GPU and the title wait for keep to the cores that are not the
// slowest (sched_setaffinity, which an app may call on its own threads:
// the fast cluster, or the middle and prime ones of three); where all cores
// are alike, or with TTT2_FAST_CORES=0, nothing changes. Returns whether
// the thread now keeps to them.
inline bool keep_to_fast_cores() {
    if (const char* v = std::getenv("TTT2_FAST_CORES"); v != nullptr && *v == '0') return false;
    uint32_t capacity[CPU_SETSIZE] = {};
    uint32_t smallest = UINT32_MAX, largest = 0;
    int cores = 0;
    for (; cores < CPU_SETSIZE; ++cores) {
        std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(cores) + "/cpu_capacity");
        if (!(f >> capacity[cores])) break;
        smallest = std::min(smallest, capacity[cores]);
        largest = std::max(largest, capacity[cores]);
    }
    if (largest == 0 || smallest == largest) return false;
    cpu_set_t fast;
    CPU_ZERO(&fast);
    for (int cpu = 0; cpu < cores; ++cpu) {
        if (capacity[cpu] > smallest) CPU_SET(cpu, &fast);
    }
    return sched_setaffinity(0, sizeof(fast), &fast) == 0;
}

// Background work that nothing waits for (the shaders' record, gpu/vulkan/
// draw.cpp) keeps to the slowest cores, away from the threads the frame waits
// for. Where all cores are alike nothing changes. Returns whether it keeps to
// them.
inline bool keep_to_slow_cores() {
    uint32_t capacity[CPU_SETSIZE] = {};
    uint32_t smallest = UINT32_MAX, largest = 0;
    int cores = 0;
    for (; cores < CPU_SETSIZE; ++cores) {
        std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(cores) + "/cpu_capacity");
        if (!(f >> capacity[cores])) break;
        smallest = std::min(smallest, capacity[cores]);
        largest = std::max(largest, capacity[cores]);
    }
    if (largest == 0 || smallest == largest) return false;
    cpu_set_t slow;
    CPU_ZERO(&slow);
    for (int cpu = 0; cpu < cores; ++cpu) {
        if (capacity[cpu] == smallest) CPU_SET(cpu, &slow);
    }
    return sched_setaffinity(0, sizeof(slow), &slow) == 0;
}

// Where the cores above the slowest are fewer than three (a Snapdragon
// 732G: two Cortex-A76 beside six A55), the three threads a frame waits for
// most, the title's game thread (its core 1), its sound (core 2) and the
// command processor (above), share them with the title's render threads (its
// core 0) and the presenter's, the display's and the window's, which the
// scheduler puts there too. Those keep to the slowest cores then (they wait
// for the GPU mostly), the title's others may run anywhere (a thread starts
// with the cores of the one that made it): a 732G fight, pre-rotated, as
// played, 44.6 -> 46.8 frames a second on the screen (three runs each), the
// game and sound threads as busy as before, the sound never short. With
// three or more cores above the slowest (a Snapdragon 8 Gen 3 has six above
// its two), fewer than four slowest, all alike, or TTT2_FAST_CORES=0,
// nothing changes.
enum class Placed {
    kAside, // the title's core-0 threads, the presenter, display and window threads: the slowest cores
    kFree,  // the title's other threads: any core
};

inline void place_thread(Placed placed) {
    static const struct Plan {
        bool aside = false;
        cpu_set_t slowest{}, all{};
    } plan = [] {
        Plan p;
        if (const char* v = std::getenv("TTT2_FAST_CORES"); v != nullptr && *v == '0') return p;
        uint32_t capacity[CPU_SETSIZE] = {};
        uint32_t smallest = UINT32_MAX, largest = 0;
        int cores = 0;
        for (; cores < CPU_SETSIZE; ++cores) {
            std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(cores) + "/cpu_capacity");
            if (!(f >> capacity[cores])) break;
            smallest = std::min(smallest, capacity[cores]);
            largest = std::max(largest, capacity[cores]);
        }
        if (largest == 0 || smallest == largest) return p;
        int slow = 0;
        CPU_ZERO(&p.slowest);
        CPU_ZERO(&p.all);
        for (int cpu = 0; cpu < cores; ++cpu) {
            CPU_SET(cpu, &p.all);
            if (capacity[cpu] == smallest) {
                CPU_SET(cpu, &p.slowest);
                ++slow;
            }
        }
        p.aside = cores - slow < 3 && slow >= 4;
        if (p.aside) {
            std::fprintf(stderr, "ttt2: CPU: %d fast cores: the title's render threads and the presenter keep to the "
                                 "%d slowest\n", cores - slow, slow);
        }
        return p;
    }();
    if (!plan.aside) return;
    const cpu_set_t& set = placed == Placed::kAside ? plan.slowest : plan.all;
    sched_setaffinity(0, sizeof(set), &set);
}
#endif

} // namespace cafe::host
