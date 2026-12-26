// The thread that writes the shader caches to the disk (gpu/vulkan/write_behind.h):
// whoever hands a write over does not wait for a slow disk, the writes happen
// in order, and none is lost when it is drained or taken down. And
// write_file: a file that was there stays whole when the disk is full.

#include "gpu/vulkan/write_behind.h"

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

using cafe::gpu::vk::WriteBehind;
using cafe::gpu::vk::write_file;

namespace fs = std::filesystem;

std::string content(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_write_file() {
    const fs::path dir = fs::temp_directory_path() /
                         ("write_behind_test" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    const fs::path file = dir / "cache.bin", temporary = dir / "cache.bin.tmp";
    assert(write_file(file, ".tmp", "first", 5) && content(file) == "first");
    assert(write_file(file, ".tmp", "2nd", 3) && content(file) == "2nd" && !fs::exists(temporary)); // over the old one
    // A full disk.
    std::error_code ec;
    if (fs::exists("/dev/full", ec)) fs::create_symlink("/dev/full", temporary, ec);
    if (fs::is_symlink(temporary, ec)) {
        const std::string large(100'000, 'x');
        assert(!write_file(file, ".tmp", large.data(), large.size()));
        assert(content(file) == "2nd" && !fs::is_symlink(temporary));
        assert(write_file(file, ".tmp", large.data(), large.size()) && content(file) == large);
    }
    // No folder to write to.
    assert(!write_file(dir / "none" / "cache.bin", ".tmp", "x", 1));
    fs::remove_all(dir);
}

int main() {
    test_write_file();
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
        assert(!writer.drain_for(std::chrono::milliseconds(20))); // the end of the game does not wait for ever
        // Were submit() to wait for the disk, this would never end.
        for (int i = 1; i < 100; ++i) writer.submit([&written, i] { written.push_back(i); });
        {
            std::lock_guard lock(mutex);
            moving = true;
        }
        changed.notify_all();
        // A write that fails takes nothing else with it.
        writer.submit([] { throw std::runtime_error("the test's"); });
        writer.drain();
        assert(writer.drain_for(std::chrono::seconds(0)));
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
