#pragma once

// The order in which threads see each other's writes to memory.
//
// The game hands data from one thread to another with ordinary stores and
// loads: the data first, then a flag the other thread polls. x86-64 shows
// other threads the stores in that order; ARM64 may show the flag first,
// and the other thread then reads old data. Barriers where the game has
// them do not help: these places have none.
//
// Apple's processors can order memory as x86-64 does, a switch per thread
// that Asahi Linux offers through prctl. Threads take it over from the one
// that starts them, and a new program starts without it: so the game's
// program switches it on first thing in main(), for all its threads.

#if defined(__aarch64__) && defined(__linux__)
#include <sys/prctl.h>
#endif

namespace cafe::host {

#if defined(__aarch64__) && defined(__linux__)
// <linux/prctl.h> in Asahi Linux, not in the kernel's own headers.
inline constexpr int kGetMemoryModel = 0x6d4d444c;
inline constexpr int kSetMemoryModel = 0x4d4d444c;
inline constexpr unsigned long kMemoryModelDefault = 0, kMemoryModelTso = 1;

// Whether this thread sees memory in x86-64's order.
inline bool x86_memory_order() { return prctl(kGetMemoryModel, 0, 0, 0, 0) == static_cast<int>(kMemoryModelTso); }
// Switches it on or off for this thread and those it starts later; false if the computer cannot.
inline bool set_x86_memory_order(bool on) {
    return prctl(kSetMemoryModel, on ? kMemoryModelTso : kMemoryModelDefault, 0, 0, 0) == 0 && x86_memory_order() == on;
}
#else
inline bool x86_memory_order() { return true; }
inline bool set_x86_memory_order(bool on) { return on; }
#endif

} // namespace cafe::host
