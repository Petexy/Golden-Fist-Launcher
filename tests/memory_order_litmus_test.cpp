// Litmus tests of x86-64's memory order (TSO) as an ARM64 processor without
// it gets it from the code (CAFE_ORDERED_MEMORY, cafe/ppc_ops.h): through the
// game's own guest accesses, PPC_LOAD_* / PPC_STORE_* in functions shaped as
// cafe-recomp emits them (guest registers in ctx, -O2 as the port compiles
// them), and the runtime's cafe::be<T> with cafe::guest_barriers on, as
// main.cpp sets it.
//
// Each instance of a test has fresh locations (zero). Its threads start it at
// the same tick of the processor's timer, each after a few spins of its own,
// so that their accesses overlap in many different ways, and its outcome is
// counted. Forbidden: an outcome x86-64 never shows; the test fails on one.
// Allowed but not sequentially consistent (a store passed by a later load:
// SB, R): counted, to show the threads really overlap.
//
//   memory_order_litmus_test [N [CPUS2 CPUS3 CPUS4 [TEST [LAYOUT]]]]
// N instances per test and layout (default 20000); CPUSk: the processors the
// k threads of a test run on, e.g. 6,7 (default: unpinned).

#include "cafe/guest.h"
#include "cafe/ppc_ops.h"
#include "host/memory_order.h"

#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sched.h>
#include <string>
#include <thread>
#include <vector>

extern "C" cafe::PPCFunc* cafe_ppc_lookup(uint32_t) { std::abort(); }
extern "C" void cafe_ppc_bad_return(cafe::PPCContext&, uint32_t) { std::abort(); }

// ---------------------------------------------------------------- roles
// r3 = x, r4 = y, r8 = z (guest addresses); r5 = 1, r9 = 2 (values to store);
// what a role loads goes to r6, then r7.
#define ROLES(S, LD, ST)                                                                                               \
    PPC_FUNC(w_x1_y1_##S) { ST(ctx.r[3], ctx.r[5]); ST(ctx.r[4], ctx.r[5]); }                                       \
    PPC_FUNC(r_y_x_##S) { ctx.r[6] = LD(ctx.r[4]); ctx.r[7] = LD(ctx.r[3]); }                                       \
    PPC_FUNC(w_x1_r_y_##S) { ST(ctx.r[3], ctx.r[5]); ctx.r[6] = LD(ctx.r[4]); }                                     \
    PPC_FUNC(w_y1_r_x_##S) { ST(ctx.r[4], ctx.r[5]); ctx.r[6] = LD(ctx.r[3]); }                                     \
    PPC_FUNC(r_x_w_y1_##S) { ctx.r[6] = LD(ctx.r[3]); ST(ctx.r[4], ctx.r[5]); }                                     \
    PPC_FUNC(r_y_w_x1_##S) { ctx.r[6] = LD(ctx.r[4]); ST(ctx.r[3], ctx.r[5]); }                                     \
    PPC_FUNC(w_x1_y2_##S) { ST(ctx.r[3], ctx.r[5]); ST(ctx.r[4], ctx.r[9]); }                                       \
    PPC_FUNC(w_y1_x2_##S) { ST(ctx.r[4], ctx.r[5]); ST(ctx.r[3], ctx.r[9]); }                                       \
    PPC_FUNC(w_x2_y1_##S) { ST(ctx.r[3], ctx.r[9]); ST(ctx.r[4], ctx.r[5]); }                                       \
    PPC_FUNC(w_y2_r_x_##S) { ST(ctx.r[4], ctx.r[9]); ctx.r[6] = LD(ctx.r[3]); }                                     \
    PPC_FUNC(w_x1_##S) { ST(ctx.r[3], ctx.r[5]); }                                                                    \
    PPC_FUNC(w_y1_##S) { ST(ctx.r[4], ctx.r[5]); }                                                                    \
    PPC_FUNC(r_x_y_##S) { ctx.r[6] = LD(ctx.r[3]); ctx.r[7] = LD(ctx.r[4]); }                                       \
    PPC_FUNC(r_x_x_##S) { ctx.r[6] = LD(ctx.r[3]); ctx.r[7] = LD(ctx.r[3]); }                                       \
    PPC_FUNC(r_y_w_z1_##S) { ctx.r[6] = LD(ctx.r[4]); ST(ctx.r[8], ctx.r[5]); }                                     \
    PPC_FUNC(r_z_x_##S) { ctx.r[6] = LD(ctx.r[8]); ctx.r[7] = LD(ctx.r[3]); }

#define LD8(a) PPC_LOAD_U8(a)
#define ST8(a, v) PPC_STORE_U8(a, static_cast<uint8_t>(v))
#define LD16(a) PPC_LOAD_U16(a)
#define ST16(a, v) PPC_STORE_U16(a, static_cast<uint16_t>(v))
#define LD32(a) PPC_LOAD_U32(a)
#define ST32(a, v) PPC_STORE_U32(a, v)
#define LD64(a) static_cast<uint32_t>(PPC_LOAD_U64(a))
#define ST64(a, v) PPC_STORE_U64(a, uint64_t{v})
#define LDBE(a) (reinterpret_cast<const ::cafe::be<uint32_t>*>(base + (a))->value())
#define STBE(a, v) (*reinterpret_cast<::cafe::be<uint32_t>*>(base + (a)) = (v))
ROLES(8, LD8, ST8)
ROLES(16, LD16, ST16)
ROLES(32, LD32, ST32)
ROLES(64, LD64, ST64)
ROLES(be, LDBE, STBE)

// The runtime and the generated code passing data to each other.
PPC_FUNC(w_x1_y1_be_gen) { STBE(ctx.r[3], ctx.r[5]); PPC_STORE_U32(ctx.r[4], ctx.r[5]); }
PPC_FUNC(w_x1_y1_gen_be) { PPC_STORE_U32(ctx.r[3], ctx.r[5]); STBE(ctx.r[4], ctx.r[5]); }
PPC_FUNC(r_y_x_be_gen) { ctx.r[6] = LDBE(ctx.r[4]); ctx.r[7] = PPC_LOAD_U32(ctx.r[3]); }
PPC_FUNC(r_y_x_gen_be) { ctx.r[6] = PPC_LOAD_U32(ctx.r[4]); ctx.r[7] = LDBE(ctx.r[3]); }

// A guest call to the runtime, whose own load is plain (as memcpy's), then
// the generated code's load: in order only with CAFE_ORDERED_MEMORY=2, whose
// calls end with a barrier (PPC_CHECK_RETURN); the first way's barrier comes
// after the generated load, so there the two may pass each other.
extern "C" __attribute__((noinline)) void runtime_load_y(cafe::PPCContext& ctx, uint8_t* base) {
    ctx.r[6] = __builtin_bswap32(*reinterpret_cast<const volatile uint32_t*>(base + ctx.r[4]));
}
PPC_FUNC(call_r_y_r_x) {
    ctx.lr = 0x1000;
    runtime_load_y(ctx, base);
    PPC_CHECK_RETURN(0x1000);
    ctx.r[7] = PPC_LOAD_U32(ctx.r[3]);
}

namespace {

using Fn = void(cafe::PPCContext&, uint8_t*);

struct Outcome {
    uint32_t r[4][2]; // each thread's r6, r7
    uint32_t fx, fy;  // x and y at the end
};
struct Test {
    std::string name;
    int threads;
    int size; // bytes per access
    Fn* roles[4];
    bool (*forbidden)(const Outcome&);
    bool (*relaxed)(const Outcome&); // allowed, not sequentially consistent
    const char* what = "store passed by a later load"; // (relaxed)
};

bool mp(const Outcome& o) { return o.r[1][0] == 1 && o.r[1][1] == 0; }
bool sb(const Outcome& o) { return o.r[0][0] == 0 && o.r[1][0] == 0; }
bool lb(const Outcome& o) { return o.r[0][0] == 1 && o.r[1][0] == 1; }
bool w22(const Outcome& o) { return o.fx == 1 && o.fy == 1; }
bool s(const Outcome& o) { return o.r[1][0] == 1 && o.fx == 2; }
bool r(const Outcome& o) { return o.r[1][0] == 0 && o.fy == 2; }
bool corr(const Outcome& o) { return o.r[1][0] == 1 && o.r[1][1] == 0; }
bool wrc(const Outcome& o) { return o.r[1][0] == 1 && o.r[2][0] == 1 && o.r[2][1] == 0; }
bool iriw(const Outcome& o) { return o.r[2][0] == 1 && o.r[2][1] == 0 && o.r[3][0] == 1 && o.r[3][1] == 0; }

#define SUITE(S, SIZE)                                                                                                 \
    Test{"MP." #S, 2, SIZE, {w_x1_y1_##S, r_y_x_##S}, mp, nullptr},                                                 \
    Test{"SB." #S, 2, SIZE, {w_x1_r_y_##S, w_y1_r_x_##S}, nullptr, sb},                                             \
    Test{"LB." #S, 2, SIZE, {r_x_w_y1_##S, r_y_w_x1_##S}, lb, nullptr},                                             \
    Test{"2+2W." #S, 2, SIZE, {w_x1_y2_##S, w_y1_x2_##S}, w22, nullptr},                                            \
    Test{"S." #S, 2, SIZE, {w_x2_y1_##S, r_y_w_x1_##S}, s, nullptr},                                                \
    Test{"R." #S, 2, SIZE, {w_x1_y1_##S, w_y2_r_x_##S}, nullptr, r},                                                \
    Test{"CoRR." #S, 2, SIZE, {w_x1_##S, r_x_x_##S}, corr, nullptr},                                                \
    Test{"WRC." #S, 3, SIZE, {w_x1_##S, r_x_w_y1_##S, r_y_x_##S}, wrc, nullptr},                                    \
    Test{"ISA2." #S, 3, SIZE, {w_x1_y1_##S, r_y_w_z1_##S, r_z_x_##S}, wrc, nullptr},                                \
    Test{"IRIW." #S, 4, SIZE, {w_x1_##S, w_y1_##S, r_x_y_##S, r_y_x_##S}, iriw, nullptr}

std::vector<Test> tests() {
    std::vector<Test> all = {SUITE(32, 4), SUITE(8, 1), SUITE(16, 2), SUITE(64, 8), SUITE(be, 4)};
    all.push_back({"MP.be>gen", 2, 4, {w_x1_y1_be_gen, r_y_x_32}, mp, nullptr});
    all.push_back({"MP.gen>be", 2, 4, {w_x1_y1_gen_be, r_y_x_32}, mp, nullptr});
    all.push_back({"MP.r(be>gen)", 2, 4, {w_x1_y1_32, r_y_x_be_gen}, mp, nullptr});
    all.push_back({"MP.r(gen>be)", 2, 4, {w_x1_y1_32, r_y_x_gen_be}, mp, nullptr});
#if CAFE_ORDERED_MEMORY == 2 && defined(__aarch64__)
    all.push_back({"MP.r(call)", 2, 4, {w_x1_y1_32, call_r_y_r_x}, mp, nullptr});
#else
    all.push_back({"MP.r(call)", 2, 4, {w_x1_y1_32, call_r_y_r_x}, nullptr, mp, "plain load passed by a later load"});
#endif
    return all;
}

// Where x, y and z are in an instance's 256 bytes: on lines of their own, on
// one line, all off their natural alignment (cafe/ppc_ops.h's other way), or
// x off it and y, z on it.
struct Layout {
    const char* name;
    uint32_t x, y, z;
};
std::vector<Layout> layouts(int size) {
    std::vector<Layout> all = {{"lines", 0, 64, 128}, {"line", 0, 8, 16}};
    if (size > 1) {
        const uint32_t off = static_cast<uint32_t>(size / 2);
        all.push_back({"unaligned", off, 64 + off, 128 + off});
        all.push_back({"mixed", off, 64, 128});
    }
    return all;
}

uint64_t ticks() {
#if defined(__aarch64__)
    uint64_t t;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t));
    return t;
#else
    return static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) / 64;
#endif
}

struct Barrier {
    alignas(64) std::atomic<uint32_t> count{0};
    alignas(64) std::atomic<uint32_t> round{0};
    uint32_t n = 0;
    void wait() {
        const uint32_t r = round.load(std::memory_order_acquire);
        if (count.fetch_add(1, std::memory_order_acq_rel) == n - 1) {
            count.store(0, std::memory_order_relaxed);
            round.store(r + 1, std::memory_order_release);
        } else {
            while (round.load(std::memory_order_acquire) == r) {}
        }
    }
};

void pin(int cpu) {
    if (cpu < 0) return;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    if (sched_setaffinity(0, sizeof set, &set) != 0) {
        std::perror("sched_setaffinity");
        std::exit(2);
    }
}

struct Count {
    uint64_t n = 0, forbidden = 0, relaxed = 0;
};

uint32_t final_value(const uint8_t* p, int size) {
    uint32_t v = 0;
    for (int i = 0; i < size; ++i) v = v << 8 | p[i];
    return v;
}

Count run(const Test& test, const Layout& at, uint8_t* base, uint64_t instances, const std::vector<int>& cpus,
          uint32_t seed) {
    constexpr uint32_t kBatch = 2048, kSlot = 256, kArea = 0x100000, kPeriod = 4; // ticks per instance
    Count count;
    std::vector<Outcome> out(kBatch);
    Barrier batch;
    batch.n = static_cast<uint32_t>(test.threads) + 1;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> start{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < test.threads; ++t) {
        threads.emplace_back([&, t] {
            pin(cpus.empty() ? -1 : cpus[static_cast<size_t>(t) % cpus.size()]);
            uint32_t random = seed * 2654435761u + 977u * static_cast<uint32_t>(t + 1);
            cafe::PPCContext ctx{};
            Fn* volatile role = test.roles[t]; // (called, never inlined)
            for (;;) {
                batch.wait();
                if (stop.load(std::memory_order_relaxed)) return;
                const uint64_t from = start.load(std::memory_order_relaxed);
                for (uint32_t i = 0; i < kBatch; ++i) {
                    while (ticks() < from + uint64_t{i} * kPeriod) {}
                    random ^= random << 13, random ^= random >> 17, random ^= random << 5;
                    for (uint32_t spin = random & 63; spin != 0; --spin) __asm__ volatile("" ::: "memory");
                    const uint32_t slot = kArea + i * kSlot;
                    ctx.r[3] = slot + at.x;
                    ctx.r[4] = slot + at.y;
                    ctx.r[8] = slot + at.z;
                    ctx.r[5] = 1;
                    ctx.r[9] = 2;
                    ctx.r[6] = ctx.r[7] = 0xEEEEEEEE;
                    role(ctx, base);
                    out[i].r[t][0] = ctx.r[6];
                    out[i].r[t][1] = ctx.r[7];
                }
                batch.wait();
            }
        });
    }
    for (uint64_t done = 0; done < instances; done += kBatch) {
        std::memset(base + kArea, 0, kBatch * kSlot);
        start.store(ticks() + 200, std::memory_order_relaxed);
        batch.wait();
        batch.wait();
        for (uint32_t i = 0; i < kBatch; ++i) {
            Outcome& o = out[i];
            const uint8_t* slot = base + kArea + i * kSlot;
            o.fx = final_value(slot + at.x, test.size);
            o.fy = final_value(slot + at.y, test.size);
            ++count.n;
            if (test.forbidden && test.forbidden(o)) ++count.forbidden;
            if (test.relaxed && test.relaxed(o)) ++count.relaxed;
        }
    }
    stop = true;
    batch.wait();
    for (auto& thread : threads) thread.join();
    return count;
}

std::vector<int> processors(const char* list) {
    std::vector<int> cpus;
    for (const char* p = list; *p;) {
        cpus.push_back(std::atoi(p));
        while (*p && *p != ',') ++p;
        if (*p == ',') ++p;
    }
    return cpus;
}

} // namespace

int main(int argc, char** argv) {
#if CAFE_ORDERED_MEMORY == 2 && defined(__aarch64__)
    if (!cafe::host::load_acquire_pc()) {
        std::printf("this processor has no LDAPR (ARMv8.3's LRCPC): not tested\n");
        return 77;
    }
#endif
    // The order under test is the code's own: where the processor could give
    // x86-64's, it is asked not to.
    cafe::host::set_x86_memory_order(false);
#if defined(__aarch64__)
    cafe::guest_barriers = CAFE_ORDERED_MEMORY != 0; // as main.cpp: the runtime's part with the code's
#endif
    const uint64_t n = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 20000;
    const std::vector<int> c2 = argc > 2 ? processors(argv[2]) : std::vector<int>{};
    const std::vector<int> c3 = argc > 3 ? processors(argv[3]) : std::vector<int>{};
    const std::vector<int> c4 = argc > 4 ? processors(argv[4]) : std::vector<int>{};
    const std::string only = argc > 5 ? argv[5] : "", only_layout = argc > 6 ? argv[6] : "";
    std::vector<uint8_t> memory(0x200000 + 4096);
    uint8_t* base = memory.data() + (4096 - reinterpret_cast<uintptr_t>(memory.data()) % 4096) % 4096;
    std::printf("CAFE_ORDERED_MEMORY=%d, %" PRIu64 " instances per test and layout\n", CAFE_ORDERED_MEMORY, n);
    uint64_t forbidden = 0, total = 0;
    uint32_t seed = 1;
    for (const Test& test : tests()) {
        if (!only.empty() && test.name.find(only) == std::string::npos) continue;
        for (const Layout& at : layouts(test.size)) {
            if (!only_layout.empty() && only_layout != at.name) continue;
            const Count c = run(test, at, base, n, test.threads == 2 ? c2 : test.threads == 3 ? c3 : c4, seed++);
            total += c.n;
            forbidden += c.forbidden;
            std::printf("%-14s %-10s %9" PRIu64 " instances, forbidden %" PRIu64, test.name.c_str(), at.name, c.n,
                        c.forbidden);
            if (test.relaxed) std::printf(", %s %" PRIu64, test.what, c.relaxed);
            std::printf("%s\n", c.forbidden ? "  FAIL" : "");
            std::fflush(stdout);
        }
    }
    std::printf("%s: %" PRIu64 " instances, %" PRIu64 " forbidden outcomes\n",
                forbidden == 0 ? "memory order: x86-64's" : "memory order: BROKEN", total, forbidden);
    return forbidden == 0 ? 0 : 1;
}
