#pragma once

// The installed game's data archives (content/hdd/dataNNN.ofs + .bin), read-only, as tools/characters/ttt2char/
// ttt2/archive.py reads them: entries by key (the CRC-32 of a name, the register starting at zero), the last archive
// loaded winning for a key held twice; each entry unscrambled (four 32-bit linear congruential streams seeded from its
// key) and, for an NRCZ record, inflated. And the title's executable (code/Tekken.rpx, ttt2/rpx.py): its tables.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fighters::game {

uint32_t key_of(const std::string& name);                   // zlib.crc32(name, 0xFFFFFFFF)
std::string scramble(std::string data, uint32_t key);       // (its own inverse)
std::string unpack(const std::string& stored, uint32_t key);

class Archives {
public:
    explicit Archives(const std::filesystem::path& title);  // std::runtime_error: no archives there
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
    std::filesystem::path hdd_;
    std::map<std::string, std::vector<Entry>> indices_;
    std::map<uint32_t, std::pair<std::string, size_t>> where_;
    std::map<std::string, std::FILE*> files_;
};

class Rpx {
public:
    explicit Rpx(const std::filesystem::path& title);       // std::runtime_error: not readable
    std::string read(uint32_t address, size_t n) const;     // std::out_of_range: in no section
    uint32_t u32(uint32_t address) const;

private:
    std::vector<std::pair<uint32_t, std::string>> sections_;
};

uint32_t be32(const std::string& d, size_t at);
uint16_t be16(const std::string& d, size_t at);
void put_be32(std::string& d, size_t at, uint32_t v);
void put_be16(std::string& d, size_t at, uint16_t v);
std::string be32_bytes(uint32_t v);

} // namespace fighters::game
