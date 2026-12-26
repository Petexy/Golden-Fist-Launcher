#pragma once

// Writes to the disk, carried out in order on a thread of their own. The gpu
// thread hands them over and goes on: a disk that stands still for seconds
// (a hard disk with other work, one that has to start turning first) would
// hold the frame it is drawing, and the title gives a frame up after a time
// (gx2/cbpool.cpp: g_timeout_ms).

#if defined(__ANDROID__)
#include "host/fast_cores.h"
#endif
#include "host/timed_wait.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <pthread.h>
#include <thread>
#include <utility>

namespace cafe::gpu::vk {

// Writes a whole file: under `path` + `ending` first, then renamed into place,
// so that the process can end at any point and `path` is the old file or the
// new one. When the disk does not take all of it (it is full), `path` stays as
// it was and the piece is deleted. Returns whether the file is in place.
inline bool write_file(const std::filesystem::path& path, const char* ending, const void* data, size_t size) {
    std::filesystem::path temporary = path;
    temporary += ending;
    std::ofstream out(temporary, std::ios::binary);
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.close();
    std::error_code ec;
    if (out) {
        std::filesystem::rename(temporary, path, ec);
        if (!ec) return true;
    }
    std::filesystem::remove(temporary, ec);
    return false;
}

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

    // Any thread; never waits for a write. (What waits is not limited: each
    // shader's SPIR-V and entries in the record once, and one save of the
    // pipelines, whose data is asked for only as it is written.)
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
    // The same for `timeout` at most; returns whether everything is written.
    bool drain_for(std::chrono::nanoseconds timeout) {
        std::unique_lock lock(mutex_);
        const unsigned long long last = done_ + queue_.size() + (busy_ ? 1 : 0);
        return host::timed_wait(changed_, lock, timeout, [&] { return done_ >= last; });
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
                try {
                    write();
                } catch (const std::exception& e) { // (no memory for it: a cache is not worth the game)
                    std::fprintf(stderr, "ttt2: GPU: a shader cache was not written: %s\n", e.what());
                }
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
