#include "gpu/stage_load.h"

#include "cafe/vfs.h"
#include "title/archive.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <future>
#include <new>
#include <vector>

namespace cafe::gpu::stage {
namespace {

constexpr uint64_t kMostStored = 64u << 20; // of one file

// The stage's files as the archive holds them, still packed.
bool read_stored(const Hand& hand, std::vector<title::archive::Entry>& entries, std::vector<File>& stored) {
    const std::string path = std::string("/vol/") + hand.archive;
    const auto ofs = vfs::read_whole(path + ".ofs");
    const auto index = ofs ? title::archive::parse_index(*ofs) : std::nullopt;
    if (!index) return false;
    const auto first = std::find_if(index->entries.begin(), index->entries.end(), [&](const auto& e) { return e.hash == hand.first_entry; });
    if (index->entries.end() - first < static_cast<std::ptrdiff_t>(hand.entries)) return false;
    entries.assign(first, first + hand.entries);
    int32_t handle = 0;
    if (vfs::open_file(path + ".bin", "r", handle) != vfs::kOk) return false;
    bool good = true;
    for (const auto& e : entries) {
        if (e.size > kMostStored) good = false;
        if (!good) break;
        File& to = stored.emplace_back(e.size);
        uint64_t got = 0;
        good = vfs::read_file(handle, to.data(), e.size, title::archive::kPayload + e.offset, got) >= 0 && got == e.size;
    }
    vfs::close_file(handle);
    return good;
}

} // namespace

static std::optional<Loaded> load_all(const Hand& hand, std::string& why) {
    std::vector<title::archive::Entry> entries;
    std::vector<File> stored;
    if (!read_stored(hand, entries, stored)) {
        why = "its files cannot be read";
        return std::nullopt;
    }
    std::vector<File> files(stored.size());
    std::atomic<size_t> next{0};
    std::atomic<bool> good{true};
    const auto unpack = [&] {
        for (size_t i; (i = next++) < stored.size();) {
            if (auto contents = title::archive::unpack(std::move(stored[i]), entries[i].hash)) files[i] = std::move(*contents);
            else good = false;
        }
    };
    std::vector<std::future<void>> helpers;
    for (int i = 0; i < 3; ++i) helpers.push_back(std::async(std::launch::async, unpack));
    unpack();
    for (auto& h : helpers) h.get();
    if (!good) {
        why = "a file of it is damaged";
        return std::nullopt;
    }
    Loaded out;
    auto show = std::async(std::launch::async, [&] { return hand.fireworks ? fireworks::Show::read(files, hand.fight) : std::nullopt; });
    const bool read = read_scene(files, hand, out.scene, why);
    out.fireworks = show.get();
    if (!read) return std::nullopt;
    if (out.fireworks) put_bursts(*out.fireworks, hand, out.scene);
    if (hand.broken != nullptr) {
        if (read_scene(files, *hand.broken, out.broken.emplace(), out.why_broken)) {
            if (out.fireworks) put_bursts(*out.fireworks, *hand.broken, *out.broken);
        } else {
            out.broken.reset();
        }
    }
    for (const std::string& what : slips(hand, out.scene, out.broken ? &*out.broken : nullptr)) std::fprintf(stderr, "ttt2: GPU: traced light: our list of stage %08X: %s\n", hand.first_entry, what.c_str());
    return out;
}

std::optional<Loaded> load(const Hand& hand, std::string& why) {
    try {
        return load_all(hand, why);
    } catch (const std::bad_alloc&) { // (or a damaged file that asks for too much)
        why = "no memory for its files";
        return std::nullopt;
    }
}

} // namespace cafe::gpu::stage
