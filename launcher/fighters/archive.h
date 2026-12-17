#pragma once

// The installed game's data archives (content/hdd/dataNNN.ofs + .bin), read-only, as tools/characters/ttt2char/
// ttt2/archive.py reads them: entries by key (the CRC-32 of a name, the register starting at zero), the last archive
// loaded winning for a key held twice; each entry unscrambled (four 32-bit linear congruential streams seeded from its
// key) and, for an NRCZ record, inflated. And the title's executable (code/Tekken.rpx, ttt2/rpx.py): its tables.
// Both are read from the installed title's folder, or (where the game is read from the player's .wua as it is: the
// Android app, which never unpacks it) from that .wua: the title's folder in it, its update's files over the base
// game's (runtime/src/wua.h).

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fighters::game {

// The player's .wua: the game's title in it (TTT2_FIGHTERS_WUA: a build with ZArchive; std::runtime_error: no such
// archive, or no title in it).
class Wua {
public:
    explicit Wua(const std::filesystem::path& file);
    ~Wua();
    Wua(const Wua&) = delete;
    Wua& operator=(const Wua&) = delete;
    // The names of the files in one of the title's folders ("content/hdd"), each once; empty when there is none.
    std::vector<std::string> names(const std::string& folder);
    // A file of the title ("code/Tekken.rpx"), or `size` bytes of it from `offset` (fewer at its end); none when the
    // title has no such file. std::runtime_error: the archive is damaged.
    std::optional<std::string> read(const std::string& path, uint64_t offset = 0, uint64_t size = UINT64_MAX);
    // Whether `file` is such an archive with the game in it (no exception).
    static bool holds_title(const std::filesystem::path& file);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

uint32_t key_of(const std::string& name);                   // zlib.crc32(name, 0xFFFFFFFF)
std::string scramble(std::string data, uint32_t key);       // (its own inverse)
std::string unpack(const std::string& stored, uint32_t key);

class Archives {
public:
    explicit Archives(const std::filesystem::path& title);  // std::runtime_error: no archives there
    explicit Archives(std::shared_ptr<Wua> wua);             // ... in the .wua's title
    ~Archives();
    bool has(uint32_t key) const { return where_.count(key) != 0; }
    std::string read(uint32_t key);                         // std::out_of_range: no such entry
    std::string raw(uint32_t key);                          // (its stored bytes)
    std::string entry(const std::string& archive, size_t index);
    std::string stored(const std::string& archive, size_t index);
    size_t count(const std::string& archive) const;
    uint32_t key_at(const std::string& archive, size_t index) const;    // (archive.indices[archive][index][0])

private:
    struct Entry {
        uint32_t key;
        uint64_t start, size;
    };
    void index(const std::string& name, const std::string& ofs); // dataNNN.ofs's entries
    std::filesystem::path hdd_;
    std::shared_ptr<Wua> wua_;
    std::map<std::string, std::vector<Entry>> indices_;
    std::map<uint32_t, std::pair<std::string, size_t>> where_;
    std::map<std::string, std::FILE*> files_;
};

class Rpx {
public:
    explicit Rpx(const std::filesystem::path& title);       // std::runtime_error: not readable
    explicit Rpx(Wua& wua);                                 // ... in the .wua's title
    std::string read(uint32_t address, size_t n) const;     // std::out_of_range: in no section
    uint32_t u32(uint32_t address) const;

private:
    void sections(const std::string& raw, const std::string& path);
    std::vector<std::pair<uint32_t, std::string>> sections_;
};

uint32_t be32(const std::string& d, size_t at);
uint16_t be16(const std::string& d, size_t at);
void put_be32(std::string& d, size_t at, uint32_t v);
void put_be16(std::string& d, size_t at, uint16_t v);
std::string be32_bytes(uint32_t v);

} // namespace fighters::game
