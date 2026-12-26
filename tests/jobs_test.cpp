// Threads that finish each other's jobs (gpu/vulkan/jobs.h).
#include "gpu/vulkan/jobs.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <thread>
#include <vector>
using cafe::gpu::vk::JobPool;

int main() {
    JobPool few, many;
    std::atomic<int> begun{0}, ran{0};
    few.start(1);
    many.start(4, [&] { ++begun; });

    // A job runs once, whoever finishes it.
    std::vector<JobPool::Ref> jobs;
    for (int i = 0; i < 100; ++i) jobs.push_back((i & 1 ? few : many).submit([&] { ++ran; }));
    for (const auto& j : jobs) JobPool::finish(j);
    assert(ran == 100);
    for (const auto& j : jobs) assert(JobPool::done(j));

    // One pool's job waits for one another pool's thread is at: it is woken.
    std::atomic<bool> running{false}, go{false};
    const auto slow = few.submit([&] {
        running = true;
        while (!go) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ++ran;
    });
    while (!running) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::atomic<int> after{0};
    const auto waits = many.submit([&] {
        JobPool::finish(slow);
        after = ran.load();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    go = true;
    JobPool::finish(waits);
    assert(after == 101);
    assert(begun >= 1);

    // Jobs still queued as a pool stops are dropped, and can still be run.
    JobPool none;
    const auto left = none.submit([&] { ++ran; });
    none.stop();
    assert(!JobPool::done(left) && JobPool::finish(left) && ran == 102);
    return 0;
}
