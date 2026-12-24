#pragma once

// Writes to the disk, carried out in order on a thread of their own. The gpu
// thread hands them over and goes on: a disk that stands still for seconds
// (a hard disk with other work, one that has to start turning first) would
// hold the frame it is drawing, and the title gives a frame up after a time
// (gx2/cbpool.cpp: g_timeout_ms).

#if defined(__ANDROID__)
#include "host/fast_cores.h"
#endif

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <pthread.h>
#include <thread>

namespace cafe::gpu::vk {

class WriteBehind {
public:
    WriteBehind() = default;
    WriteBehind(const WriteBehind&) = delete;
    WriteBehind& operator=(const WriteBehind&) = delete;
    // What was handed over is still written.
    ~WriteBehind() {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    // Any thread; never waits for a write.
    void submit(std::function<void()> write) {
        {
            std::lock_guard lock(mutex_);
            queue_.push_back(std::move(write));
            if (!thread_.joinable()) thread_ = std::thread([this] { work(); });
        }
        changed_.notify_all();
    }

    // Returns once everything handed over before is written.
    void drain() {
        std::unique_lock lock(mutex_);
        const unsigned long long last = done_ + queue_.size() + (busy_ ? 1 : 0);
        changed_.wait(lock, [&] { return done_ >= last; });
    }

private:
    void work() {
        pthread_setname_np(pthread_self(), "cache writer"); // (else the gpu thread's name)
#if defined(__ANDROID__)
        host::place_thread(host::Placed::kAside);
#endif
        std::unique_lock lock(mutex_);
        for (;;) {
            changed_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) return;
            {
                const std::function<void()> write = std::move(queue_.front());
                queue_.pop_front();
                busy_ = true;
                lock.unlock();
                write();
            }
            lock.lock();
            busy_ = false;
            ++done_;
            changed_.notify_all();
        }
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::function<void()>> queue_;
    std::thread thread_;
    unsigned long long done_ = 0;
    bool busy_ = false, stopping_ = false;
};

} // namespace cafe::gpu::vk
