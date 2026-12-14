// The game's archives and executable, read-only (see archive.h).

#include "archive.h"

#include <zlib.h>

#include <algorithm>
#include <regex>
#include <stdexcept>

namespace fighters::game {

namespace fs = std::filesystem;

uint32_t be32(const std::string& d, size_t at) {
    if (at + 4 > d.size()) throw std::out_of_range("unpack requires a buffer of 4 bytes");
    auto b = [&](size_t i) { return static_cast<uint32_t>(static_cast<unsigned char>(d[at + i])); };
    return b(0) << 24 | b(1) << 16 | b(2) << 8 | b(3);
}

uint16_t be16(const std::string& d, size_t at) {
    if (at + 2 > d.size()) throw std::out_of_range("unpack requires a buffer of 2 bytes");
    return static_cast<uint16_t>(static_cast<unsigned char>(d[at]) << 8 | static_cast<unsigned char>(d[at + 1]));
}

void put_be32(std::string& d, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) d[at + i] = static_cast<char>(v >> (24 - 8 * i));
}

void put_be16(std::string& d, size_t at, uint16_t v) {
    d[at] = static_cast<char>(v >> 8);
    d[at + 1] = static_cast<char>(v);
}

std::string be32_bytes(uint32_t v) {
    std::string s(4, '\0');
    put_be32(s, 0, v);
    return s;
}

uint32_t key_of(const std::string& name) {
    // (zlib.crc32(data, 0xFFFFFFFF): the register starts at 0xFFFFFFFF ^ 0xFFFFFFFF = 0)
    return static_cast<uint32_t>(crc32(0xFFFFFFFFul, reinterpret_cast<const Bytef*>(name.data()),
                                       static_cast<uInt>(name.size())));
}

std::string scramble(std::string data, uint32_t key) {
    uint32_t state[4];
    uint32_t x = key;
    for (uint32_t& s : state) {
        x = x * 0x000BDE95u + 0x008EF345u;
        s = x;
    }
    for (size_t block = 0; block * 16 < data.size(); ++block) {
        for (int w = 0; w < 4; ++w) {
            for (int b = 0; b < 4; ++b) {
                size_t at = block * 16 + 4 * w + b;
                if (at < data.size()) data[at] = static_cast<char>(data[at] ^ (state[w] >> (24 - 8 * b)));
            }
            state[w] = state[w] * 1531u + 5011u;
        }
    }
    return data;
}

std::string unpack(const std::string& stored, uint32_t key) {
    std::string d = scramble(stored, key);
    if (d.size() >= 16 && d.compare(0, 4, "NRCZ") == 0) {
        uint32_t size = be32(d, 4);
        std::string out(size, '\0');
        z_stream z{};
        if (inflateInit(&z) != Z_OK) throw std::runtime_error("zlib");
        z.next_in = reinterpret_cast<Bytef*>(d.data() + 16);
        z.avail_in = static_cast<uInt>(d.size() - 16);
        z.next_out = reinterpret_cast<Bytef*>(out.data());
        z.avail_out = size;
        int r = inflate(&z, Z_FINISH);
        size_t got = z.total_out;
        inflateEnd(&z);
        if (r != Z_STREAM_END && r != Z_OK && r != Z_BUF_ERROR) throw std::runtime_error("Error -3 while decompressing");
        char buf[64];
        std::snprintf(buf, sizeof buf, "entry %08x: NRCZ stream ends early", key);
        if (got != size) throw std::runtime_error(buf);
        return out;
    }
    return d;
}

Archives::Archives(const fs::path& title) {
    hdd_ = title / "content" / "hdd";
    std::vector<std::string> names;
    std::error_code ec;
    static const std::regex kName("data[0-9]{3}\\.ofs");
    if (fs::is_directory(hdd_, ec))
        for (fs::directory_iterator it(hdd_, ec), end; !ec && it != end; it.increment(ec)) {
            std::string n = it->path().filename().string();
            if (std::regex_match(n, kName)) names.push_back(n.substr(0, n.size() - 4));
        }
    std::sort(names.begin(), names.end());
    if (std::find(names.begin(), names.end(), "data000") == names.end())
        throw std::runtime_error("[Errno 2] No such file or directory: '" + hdd_.string() + "'");
    for (const std::string& n : names) {
        std::FILE* f = std::fopen((hdd_ / (n + ".ofs")).c_str(), "rb");
        if (!f) throw std::runtime_error("cannot open " + n + ".ofs");
        std::string ofs;
        char buf[1 << 16];
        size_t got;
        while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) ofs.append(buf, got);
        std::fclose(f);
        // chunks {u32 size, tag, payload}: ofsi {key, word} per entry, ofsd an offset per entry plus the end
        std::map<std::string, std::pair<size_t, size_t>> chunks;
        size_t pos = 0;
        while (pos + 8 <= ofs.size()) {
            uint32_t size = be32(ofs, pos);
            if (size < 8 || pos + size > ofs.size()) break;
            chunks.emplace(ofs.substr(pos + 4, 4), std::make_pair(pos + 8, size - 8));
            pos += size;
        }
        if (!chunks.count("ofsi") || !chunks.count("ofsd")) throw std::runtime_error("not an archive index");
        auto [pi, si] = chunks["ofsi"];
        auto [po, so] = chunks["ofsd"];
        size_t count = si / 8;
        if (so / 4 != count + 1) throw std::runtime_error("archive index tables disagree");
        std::vector<Entry>& list = indices_[n];
        for (size_t i = 0; i < count; ++i) {
            uint32_t a = be32(ofs, po + 4 * i), b = be32(ofs, po + 4 * i + 4);
            uint64_t start = a & ~0xFu, end = b & ~0xFu, tail = a & 0xF;
            uint64_t size = tail == 0 ? end - start : std::max<uint64_t>(end - start, 16) - 16 + tail;
            list.push_back({be32(ofs, pi + 8 * i), start, size});
            where_[list.back().key] = {n, i};
        }
    }
}

Archives::~Archives() {
    for (auto& [n, f] : files_) std::fclose(f);
}

size_t Archives::count(const std::string& archive) const {
    auto it = indices_.find(archive);
    return it == indices_.end() ? 0 : it->second.size();
}

std::string Archives::stored(const std::string& archive, size_t index) {
    const Entry& e = indices_.at(archive).at(index);
    std::FILE*& f = files_[archive];
    if (!f) f = std::fopen((hdd_ / (archive + ".bin")).c_str(), "rb");
    if (!f) throw std::runtime_error("cannot open " + archive + ".bin");
    std::string out(e.size, '\0');
    if (fseeko(f, static_cast<off_t>(0x100 + e.start), SEEK_SET) != 0) throw std::runtime_error("seek");
    out.resize(std::fread(out.data(), 1, out.size(), f));
    return out;
}

uint32_t Archives::key_at(const std::string& archive, size_t index) const {
    return indices_.at(archive).at(index).key;
}

std::string Archives::entry(const std::string& archive, size_t index) {
    return unpack(stored(archive, index), indices_.at(archive).at(index).key);
}

std::string Archives::read(uint32_t key) {
    auto it = where_.find(key);
    if (it == where_.end()) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "the game has no archive entry %08x", key);
        throw std::out_of_range(buf);
    }
    return entry(it->second.first, it->second.second);
}

std::string Archives::raw(uint32_t key) {
    auto it = where_.find(key);
    if (it == where_.end()) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "the game has no archive entry %08x", key);
        throw std::out_of_range(buf);
    }
    return stored(it->second.first, it->second.second);
}

// ---------------------------------------------------------------------------------------------------- the executable

Rpx::Rpx(const fs::path& title) {
    fs::path path = title / "code" / "Tekken.rpx";
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) throw std::runtime_error("[Errno 2] No such file or directory: '" + path.string() + "'");
    std::string raw;
    char buf[1 << 16];
    size_t got;
    while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) raw.append(buf, got);
    std::fclose(f);
    if (raw.compare(0, 4, "\x7f" "ELF") != 0) throw std::runtime_error(path.string() + " is not an RPX file");
    uint32_t shoff = be32(raw, 32);
    uint16_t shnum = be16(raw, 48);
    for (uint32_t i = 0; i < shnum; ++i) {
        size_t h = shoff + 40 * i;
        uint32_t kind = be32(raw, h + 4), flags = be32(raw, h + 8), addr = be32(raw, h + 12), off = be32(raw, h + 16),
                 size = be32(raw, h + 20);
        if (!addr || !(flags & 2)) continue;
        std::string data;
        if (kind == 8) {
            data.assign(size, '\0');
        } else {
            data = off < raw.size() ? raw.substr(off, size) : std::string();
            if (flags & 0x08000000) {
                if (data.size() < 4) throw std::runtime_error("Error -5 while decompressing data: incomplete or truncated stream");
                uLongf n = be32(data, 0);
                std::string out(n, '\0');
                // (zlib.decompress: the whole stream)
                z_stream z{};
                inflateInit(&z);
                z.next_in = reinterpret_cast<Bytef*>(data.data() + 4);
                z.avail_in = static_cast<uInt>(data.size() - 4);
                std::string all;
                char chunk[1 << 16];
                int r;
                do {
                    z.next_out = reinterpret_cast<Bytef*>(chunk);
                    z.avail_out = sizeof chunk;
                    r = inflate(&z, Z_NO_FLUSH);
                    all.append(chunk, sizeof chunk - z.avail_out);
                } while (r == Z_OK);
                inflateEnd(&z);
                if (r != Z_STREAM_END) throw std::runtime_error("Error while decompressing data");
                data = std::move(all);
            }
        }
        sections_.emplace_back(addr, std::move(data));
    }
}

std::string Rpx::read(uint32_t address, size_t n) const {
    for (const auto& [addr, data] : sections_)
        if (addr <= address && address + n <= addr + data.size()) return data.substr(address - addr, n);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%#x is in no section of the executable", address);
    throw std::out_of_range(buf);
}

uint32_t Rpx::u32(uint32_t address) const { return be32(read(address, 4), 0); }

} // namespace fighters::game
