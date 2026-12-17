// Guest memory is shared between guest threads. Generated code polls it in
// loops such as
//
//   loop: lwz r0, 0(r31); cmpwi r0, 0; bne loop
//
// waiting for another thread's store. If guest loads were ordinary C++
// loads, the compiler could read once and drop the loop (an infinite loop
// without side effects is undefined behaviour), and the thread would never
// wait. This compiles such loops exactly as cafe-recomp emits them, with the
// port's optimisation flags, and checks they see another thread's store.
//
// Then the order: the game writes data, then a flag, with ordinary stores,
// and the thread polling the flag reads the data next. x86-64 keeps that
// order; ARM64 does only as the port asks for it (host/memory_order.h).
// Where it can be switched off, the test shows that it would notice.

#include "cafe/ppc_ops.h"
#include "host/memory_order.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

extern "C" cafe::PPCFunc* cafe_ppc_lookup(uint32_t) { std::abort(); }
extern "C" void cafe_ppc_bad_return(cafe::PPCContext&, uint32_t) { std::abort(); }

// while (*(u32*)r31 != 0) {}
PPC_FUNC(poll_word) {
loc_loop:
    ctx.r[0] = PPC_LOAD_U32(ctx.r[31]);
    ::cafe::ppc::cmp_signed(ctx.cr[0], static_cast<int32_t>(ctx.r[0]), 0, ctx.xer_so);
    if (!ctx.cr[0].eq) { goto loc_loop; }
    return;
}

// while (*(u8*)r31 == 0) {}, then store 1 to the word at r30.
PPC_FUNC(wait_byte_then_ack) {
loc_loop:
    ctx.r[0] = PPC_LOAD_U8(ctx.r[31]);
    ::cafe::ppc::cmp_signed(ctx.cr[0], static_cast<int32_t>(ctx.r[0]), 0, ctx.xer_so);
    if (ctx.cr[0].eq) { goto loc_loop; }
    ctx.r[0] = 1;
    PPC_STORE_U32(ctx.r[30], ctx.r[0]);
    return;
}

namespace {

// The loop must still be waiting before `release` and finish after it.
bool waits_then_finishes(void (*body)(cafe::PPCContext&, uint8_t*), uint8_t* base, cafe::PPCContext ctx,
                         void (*release)(uint8_t*)) {
    std::atomic<bool> done{false};
    std::thread guest([&] {
        body(ctx, base);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (done) {
        guest.join();
        return false; // returned without waiting: the loop was compiled away
    }
    release(base);
    for (int i = 0; i < 200 && !done; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!done) {
        // The loop cannot see the store: leave the thread spinning and fail.
        guest.detach();
        return false;
    }
    guest.join();
    return true;
}

// ------------------------------------------------------------- the order
//
// Counters in guest memory, each on a cache line of its own. One thread
// counts them up in program order, the others look in the opposite order: who
// sees a counter at n sees the ones written before it at n or more.

constexpr uint32_t kData = 0x1000, kFlag = 0x3000, kThird = 0x5000, kCount = 0x7000;
constexpr uint32_t kRounds = 8'000'000;

// Data, then flag; the other thread flag, then data.
template <int width>
uint64_t message_passing(uint8_t* base, uint32_t rounds) {
    std::atomic<bool> started{false};
    std::thread writer([&] {
        while (!started) {}
        for (uint32_t i = 1; i <= rounds; ++i) {
            if constexpr (width == 1) {
                PPC_STORE_U64(kData, uint64_t{i});
            } else {
                PPC_STORE_U32(kData, i);
            }
            PPC_STORE_U32(kFlag, i);
        }
    });
    uint64_t wrong = 0;
    started = true;
    for (uint32_t flag = 0; flag < rounds;) {
        flag = PPC_LOAD_U32(kFlag);
        const uint32_t data = width == 1 ? static_cast<uint32_t>(PPC_LOAD_U64(kData)) : PPC_LOAD_U32(kData);
        wrong += data < flag;
    }
    writer.join();
    return wrong;
}

// The same over three threads: the second passes on what it saw of the first.
uint64_t chain(uint8_t* base, uint32_t rounds) {
    std::thread first([&] {
        for (uint32_t i = 1; i <= rounds; ++i) PPC_STORE_U32(kData, i);
    });
    std::thread second([&] {
        for (uint32_t seen = 0; seen < rounds;) {
            seen = PPC_LOAD_U32(kData);
            PPC_STORE_U32(kThird, seen);
        }
    });
    uint64_t wrong = 0;
    for (uint32_t passed = 0; passed < rounds;) {
        passed = PPC_LOAD_U32(kThird);
        wrong += PPC_LOAD_U32(kData) < passed;
    }
    first.join();
    second.join();
    return wrong;
}

// Two threads in turn, each reading what the other left before its flag.
uint64_t handshake(uint8_t* base, uint32_t turns) {
    std::atomic<uint64_t> wrong{0};
    const auto player = [&](uint32_t mine, uint32_t theirs, uint32_t data, uint32_t other_data, bool first) {
        for (uint32_t i = 1; i <= turns; ++i) {
            if (!first || i > 1) {
                while (PPC_LOAD_U32(theirs) < (first ? i - 1 : i)) {}
                if (PPC_LOAD_U32(other_data) != (first ? i - 1 : i)) ++wrong;
            }
            PPC_STORE_U32(data, i);
            PPC_STORE_U32(mine, i);
        }
    };
    std::thread a([&] { player(kFlag, kThird, kData, kCount, true); });
    std::thread b([&] { player(kThird, kFlag, kCount, kData, false); });
    a.join();
    b.join();
    return wrong;
}

// lwarx/stwcx. from four threads lose no count.
uint64_t counting(uint8_t* base, uint32_t each) {
    std::vector<std::thread> threads;
    for (int n = 0; n < 4; ++n) {
        threads.emplace_back([&] {
            cafe::PPCContext ctx{};
            for (uint32_t i = 0; i < each; ++i) {
                uint32_t value;
                do { value = cafe::ppc::lwarx(ctx, base, kCount); } while (!cafe::ppc::stwcx(ctx, base, kCount, value + 1));
            }
        });
    }
    for (auto& t : threads) t.join();
    return uint64_t{4} * each - PPC_LOAD_U32(kCount);
}

// How often the order was broken.
uint64_t disorder(uint8_t* base, bool say) {
    uint64_t all = 0;
    const auto run = [&](const char* what, auto&& test) {
        std::memset(base + 0x1000, 0, 0x8000);
        const uint64_t wrong = test();
        if (say && wrong != 0) std::printf("  %s: %llu times\n", what, static_cast<unsigned long long>(wrong));
        all += wrong;
    };
    run("data, then flag (32-bit)", [&] { return message_passing<0>(base, kRounds); });
    run("data, then flag (64-bit)", [&] { return message_passing<1>(base, kRounds); });
    run("over three threads", [&] { return chain(base, kRounds); });
    run("two threads in turn", [&] { return handshake(base, kRounds / 16); });
    run("counting", [&] { return counting(base, kRounds / 16); });
    return all;
}

} // namespace

int main() {
    // (On cache lines as in guest memory.)
    std::vector<uint8_t> memory(0xA000 + 256, 0);
    uint8_t* base = memory.data() + (256 - reinterpret_cast<uintptr_t>(memory.data()) % 256) % 256;
    int failures = 0;

    // What the test finds when nothing keeps the order (nothing, on x86-64).
    if (cafe::host::set_x86_memory_order(false)) {
        const uint64_t wrong = disorder(base, true);
        std::printf("without the order of x86-64: broken %llu times\n", static_cast<unsigned long long>(wrong));
        if (CAFE_ORDERED_MEMORY && wrong != 0) {
            std::printf("FAIL: the code was compiled to keep it itself\n");
            ++failures;
        }
    }
    if (!cafe::host::set_x86_memory_order(true)) {
        std::printf("this computer cannot order memory as x86-64 does: the order is not tested\n");
    } else {
        bool inherited = false;
        std::thread([&] { inherited = cafe::host::x86_memory_order(); }).join();
        if (!inherited) {
            std::printf("FAIL: a new thread does not have the order of the one that started it\n");
            ++failures;
        }
        if (const uint64_t wrong = disorder(base, true); wrong != 0) {
            std::printf("FAIL: the order was broken %llu times\n", static_cast<unsigned long long>(wrong));
            ++failures;
        }
    }
    std::memset(base, 0, 0x1000);

    cafe::ppc::st32(base, 0x100, 1);
    cafe::PPCContext a{};
    a.r[31] = 0x100;
    if (!waits_then_finishes(poll_word, base, a, [](uint8_t* b) { cafe::ppc::st32(b, 0x100, 0); })) {
        std::printf("FAIL: a word-polling loop did not wait for the other thread's store\n");
        ++failures;
    }

    cafe::PPCContext b{};
    b.r[31] = 0x200;
    b.r[30] = 0x204;
    if (!waits_then_finishes(wait_byte_then_ack, base, b, [](uint8_t* m) { cafe::ppc::st8(m, 0x200, 1); }) ||
        cafe::ppc::ld32(base, 0x204) != 1) {
        std::printf("FAIL: a byte-polling loop did not wait for the other thread's store\n");
        ++failures;
    }

    std::printf("%s\n", failures == 0 ? "memory model: guest polling loops observe other threads" : "memory model: FAILED");
    std::fflush(stdout);
    std::_Exit(failures == 0 ? 0 : 1);
}
