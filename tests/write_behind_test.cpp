// The thread that writes the shader caches to the disk (gpu/vulkan/write_behind.h):
// whoever hands a write over does not wait for a slow disk, the writes happen
// in order, and none is lost when it is drained or taken down.

#include "gpu/vulkan/write_behind.h"

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <vector>

using cafe::gpu::vk::WriteBehind;

int main() {
    // A disk that stands still until told otherwise.
    std::mutex mutex;
    std::condition_variable changed;
    bool moving = false;
    std::vector<int> written; // (the writer's thread alone, until drained)
    {
        WriteBehind writer;
        writer.drain(); // nothing handed over: returns
        writer.submit([&] {
            std::unique_lock lock(mutex);
            changed.wait(lock, [&] { return moving; });
            written.push_back(0);
        });
        // Were submit() to wait for the disk, this would never end.
        for (int i = 1; i < 100; ++i) writer.submit([&written, i] { written.push_back(i); });
        {
            std::lock_guard lock(mutex);
            moving = true;
        }
        changed.notify_all();
        writer.drain();
        assert(written.size() == 100);
        for (int i = 0; i < 100; ++i) assert(written[i] == i);

        // Taken down with writes left: they are carried out.
        writer.submit([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            written.push_back(100);
        });
        writer.submit([&] { written.push_back(101); });
    }
    assert(written.size() == 102 && written[100] == 100 && written[101] == 101);
    { WriteBehind unused; }
    std::puts("write_behind_test: ok");
    return 0;
}
