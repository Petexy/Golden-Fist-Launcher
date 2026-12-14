// Reading a zip archive as Python 3.14's zipfile reads it (see zip.h).

#include "zip.h"

#include "pyjson.h"
#include "unicode.h"

#include <zlib.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace fighters::zip {

namespace {

constexpr uint32_t kMaxComment = 0xFFFF;
constexpr int kEnd = 22, kLocator64 = 20, kEnd64 = 56, kCentral = 46, kLocal = 30;
constexpr uint64_t kMinRead = 4096;

uint16_t u16(const std::string& d, size_t at) {
    return static_cast<uint16_t>(static_cast<unsigned char>(d[at]) | static_cast<unsigned char>(d[at + 1]) << 8);
}
uint32_t u32(const std::string& d, size_t at) { return u16(d, at) | static_cast<uint32_t>(u16(d, at + 2)) << 16; }
uint64_t u64(const std::string& d, size_t at) { return u32(d, at) | static_cast<uint64_t>(u32(d, at + 4)) << 32; }

Error bad(const std::string& what) { return Error("BadZipFile", what); }

// Code page 437's upper half, as Python's cp437 codec decodes it.
const char32_t kCp437[128] = {
    0xC7, 0xFC, 0xE9, 0xE2, 0xE4, 0xE0, 0xE5, 0xE7, 0xEA, 0xEB, 0xE8, 0xEF, 0xEE, 0xEC, 0xC4, 0xC5,
    0xC9, 0xE6, 0xC6, 0xF4, 0xF6, 0xF2, 0xFB, 0xF9, 0xFF, 0xD6, 0xDC, 0xA2, 0xA3, 0xA5, 0x20A7, 0x192,
    0xE1, 0xED, 0xF3, 0xFA, 0xF1, 0xD1, 0xAA, 0xBA, 0xBF, 0x2310, 0xAC, 0xBD, 0xBC, 0xA1, 0xAB, 0xBB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C,
    0x255B, 0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566,
    0x2560, 0x2550, 0x256C, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518,
    0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580, 0x3B1, 0xDF, 0x393, 0x3C0, 0x3A3, 0x3C3, 0xB5, 0x3C4, 0x3A6,
    0x398, 0x3A9, 0x3B4, 0x221E, 0x3C6, 0x3B5, 0x2229, 0x2261, 0xB1, 0x2265, 0x2264, 0x2320, 0x2321, 0xF7, 0x2248,
    0xB0, 0x2219, 0xB7, 0x221A, 0x207F, 0xB2, 0x25A0, 0xA0};

// A member's name as zipfile decodes it: UTF-8 (UnicodeDecodeError) or code page 437.
std::string decode_name(const std::string& raw, bool utf8) {
    if (utf8) {
        if (!unicode::decode(raw)) throw Error("UnicodeDecodeError", "'utf-8' codec can't decode the name");
        return raw;
    }
    std::string out;
    for (unsigned char c : raw) unicode::append(out, c < 0x80 ? c : kCp437[c - 0x80]);
    return out;
}

// bytes' repr as Python writes it (b'abc').
std::string bytes_repr(const std::string& raw) {
    bool single = raw.find('\'') != std::string::npos && raw.find('"') == std::string::npos;
    char q = single ? '"' : '\'';
    std::string out = "b";
    out.push_back(q);
    for (unsigned char c : raw) {
        if (c == static_cast<unsigned char>(q) || c == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20 || c >= 0x7F) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\x%02x", c);
            out += buf;
        } else out.push_back(static_cast<char>(c));
    }
    out.push_back(q);
    return out;
}

struct EndRecord {
    bool zip64 = false;
    uint64_t size = 0, offset = 0;
    int64_t location = 0;
};

} // namespace

uint64_t file_size(std::FILE* f) {
    if (std::fseek(f, 0, SEEK_END) != 0) throw Error("OSError", std::strerror(errno));
    long long at = ftello(f);
    if (at < 0) throw Error("OSError", std::strerror(errno));
    return static_cast<uint64_t>(at);
}

std::string read_at(std::FILE* f, uint64_t offset, size_t n) {
    if (fseeko(f, static_cast<off_t>(offset), SEEK_SET) != 0) throw Error("OSError", std::strerror(errno));
    std::string out(n, '\0');
    size_t got = n ? std::fread(out.data(), 1, n, f) : 0;
    if (got < n && std::ferror(f)) throw Error("OSError", std::strerror(errno));
    out.resize(got);
    return out;
}

namespace {

// _EndRecData64: the zip64 records before the end record at `offset`, which update it.
void end_record64(std::FILE* f, int64_t offset, EndRecord& rec) {
    offset -= kLocator64;
    if (offset < 0) return;
    std::string data = read_at(f, static_cast<uint64_t>(offset), kLocator64);
    if (data.size() != kLocator64) throw Error("OSError", "Unknown I/O error");
    if (data.compare(0, 4, "PK\6\7", 4) != 0) return;
    uint32_t diskno = u32(data, 4), disks = u32(data, 16);
    uint64_t reloff = u64(data, 8);
    if (diskno != 0 || disks > 1) throw bad("zipfiles that span multiple disks are not supported");
    offset -= kEnd64;
    if (offset < 0 || reloff > static_cast<uint64_t>(offset))
        throw bad("Corrupt zip64 end of central directory locator");
    int64_t extrasz = offset - static_cast<int64_t>(reloff);
    data = read_at(f, reloff, kEnd64);
    if (data.size() != kEnd64) throw Error("OSError", "Unknown I/O error");
    if (data.compare(0, 4, "PK\6\6", 4) != 0 && reloff != static_cast<uint64_t>(offset)) {
        extrasz = 0;
        data = read_at(f, static_cast<uint64_t>(offset), kEnd64);
        if (data.size() != kEnd64) throw Error("OSError", "Unknown I/O error");
    }
    if (data.compare(0, 4, "PK\6\6", 4) != 0) throw bad("Zip64 end of central directory record not found");
    uint64_t sz = u64(data, 4), dirsize = u64(data, 40), diroffset = u64(data, 48);
    if (diroffset + dirsize != reloff || sz + 12 != static_cast<uint64_t>(kEnd64 + extrasz))
        throw bad("Corrupt zip64 end of central directory record");
    rec.zip64 = true;
    rec.size = dirsize;
    rec.offset = diroffset;
    rec.location = offset - extrasz;
}

// _EndRecData: none when there is no end record.
bool end_record(std::FILE* f, uint64_t filesize, EndRecord& rec) {
    if (filesize < static_cast<uint64_t>(kEnd)) return false;
    std::string data = read_at(f, filesize - kEnd, kEnd);
    if (data.size() == kEnd && data.compare(0, 4, "PK\5\6", 4) == 0 && data[20] == 0 && data[21] == 0) {
        rec.size = u32(data, 12);
        rec.offset = u32(data, 16);
        rec.location = static_cast<int64_t>(filesize - kEnd);
        end_record64(f, rec.location, rec);
        return true;
    }
    uint64_t max_comment_start = filesize > kMaxComment + kEnd ? filesize - kMaxComment - kEnd : 0;
    data = read_at(f, max_comment_start, kMaxComment + kEnd);
    size_t start = data.rfind(std::string("PK\5\6", 4));
    if (start == std::string::npos) return false;
    if (data.size() - start < static_cast<size_t>(kEnd)) return false;
    rec.size = u32(data, start + 12);
    rec.offset = u32(data, start + 16);
    rec.location = static_cast<int64_t>(max_comment_start + start);
    end_record64(f, rec.location, rec);
    return true;
}

} // namespace

Archive::Archive(std::FILE* file) : file_(file) {
    size_ = file_size(file);
    EndRecord rec;
    bool found;
    try {
        found = end_record(file, size_, rec);
    } catch (const Error& e) {
        if (e.type() != "OSError") throw;
        found = false;
    }
    if (!found) throw bad("File is not a zip file");
    int64_t concat = rec.location - static_cast<int64_t>(rec.size) - static_cast<int64_t>(rec.offset);
    int64_t start_dir = static_cast<int64_t>(rec.offset) + concat;
    if (start_dir < 0) throw bad("Bad offset for central directory");
    // (zipfile reads the whole list at once: _check_directory first made sure it is no longer than the file)
    std::string data = read_at(file, static_cast<uint64_t>(start_dir), static_cast<size_t>(std::min<uint64_t>(rec.size, size_)));
    uint64_t total = 0;
    size_t pos = 0;
    auto take = [&](size_t n) {
        std::string out = data.substr(std::min(pos, data.size()), n);
        pos += out.size();
        return out;
    };
    while (total < rec.size) {
        std::string cd = take(kCentral);
        if (cd.size() != static_cast<size_t>(kCentral)) throw bad("Truncated central directory");
        if (cd.compare(0, 4, "PK\1\2", 4) != 0) throw bad("Bad magic number for central directory");
        Member m;
        m.create_version = static_cast<unsigned char>(cd[4]);
        m.create_system = static_cast<unsigned char>(cd[5]);
        m.extract_version = static_cast<unsigned char>(cd[6]);
        m.flag_bits = u16(cd, 8);
        m.compress_type = u16(cd, 10);
        m.crc = u32(cd, 16);
        m.compress_size = u32(cd, 20);
        m.file_size = u32(cd, 24);
        uint16_t name_len = u16(cd, 28), extra_len = u16(cd, 30), comment_len = u16(cd, 32);
        m.external_attr = u32(cd, 38);
        m.header_offset = u32(cd, 42);
        std::string raw = take(name_len);
        uint32_t raw_crc = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(raw.data()),
                                                       static_cast<uInt>(raw.size())));
        m.orig_filename = decode_name(raw, m.flag_bits & 0x800);
        m.filename = m.orig_filename.substr(0, m.orig_filename.find('\0'));
        std::string extra = take(extra_len);
        take(comment_len);
        if (m.extract_version > 63) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "zip file version %.1f", m.extract_version / 10.0);
            throw Error("NotImplementedError", buf);
        }
        // _decodeExtra: zip64's sizes and offset, and a Unicode path
        while (extra.size() >= 4) {
            uint16_t tp = u16(extra, 0), ln = u16(extra, 2);
            if (static_cast<size_t>(ln) + 4 > extra.size()) {
                char buf[64];
                std::snprintf(buf, sizeof buf, "Corrupt extra field %04x (size=%d)", tp, ln);
                throw bad(buf);
            }
            std::string field = extra.substr(4, ln);
            if (tp == 0x0001) {
                size_t at = 0;
                auto q = [&](const char* what) {
                    if (field.size() < at + 8) throw bad(std::string("Corrupt zip64 extra field. ") + what + " not found.");
                    uint64_t v = u64(field, at);
                    at += 8;
                    return v;
                };
                if (m.file_size == 0xFFFFFFFFull || m.file_size == 0xFFFFFFFFFFFFFFFFull) m.file_size = q("File size");
                if (m.compress_size == 0xFFFFFFFFull) m.compress_size = q("Compress size");
                if (m.header_offset == 0xFFFFFFFFull) m.header_offset = q("Header offset");
            } else if (tp == 0x7075) {
                if (field.size() < 5) throw bad("Corrupt unicode path extra field (0x7075)");
                if (static_cast<unsigned char>(field[0]) == 1 && u32(field, 1) == raw_crc) {
                    std::string name = field.substr(5);
                    if (!unicode::decode(name))
                        throw bad("Corrupt unicode path extra field (0x7075): invalid utf-8 bytes");
                    if (!name.empty()) m.filename = name.substr(0, name.find('\0'));
                }
            }
            extra = extra.substr(static_cast<size_t>(ln) + 4);
        }
        m.header_offset = static_cast<uint64_t>(static_cast<int64_t>(m.header_offset) + concat);
        members_.push_back(std::move(m));
        total += kCentral + name_len + extra_len + comment_len;
    }
    // each member's end: the next member's start, by their starts (the last one's: the list's)
    std::vector<size_t> order(members_.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return members_[a].header_offset < members_[b].header_offset; });
    uint64_t end = static_cast<uint64_t>(start_dir);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        members_[*it].end_offset = end;
        end = members_[*it].header_offset;
    }
}

struct Reader::Inflate {
    z_stream z{};
    bool ended = false;
    std::string input;      // (read and not consumed yet)
    ~Inflate() { inflateEnd(&z); }
};

Reader::~Reader() = default;

std::unique_ptr<Reader> Archive::open(const Member& m) const {
    std::string header = read_at(file_, m.header_offset, kLocal);
    if (header.size() != static_cast<size_t>(kLocal)) throw bad("Truncated file header");
    if (header.compare(0, 4, "PK\3\4", 4) != 0) throw bad("Bad magic number for file header");
    uint16_t flags = u16(header, 6), name_len = u16(header, 26), extra_len = u16(header, 28);
    std::string raw = read_at(file_, m.header_offset + kLocal, name_len);
    if (m.flag_bits & 0x20) throw Error("NotImplementedError", "compressed patched data (flag bit 5)");
    if (m.flag_bits & 0x40) throw Error("NotImplementedError", "strong encryption (flag bit 6)");
    if (decode_name(raw, flags & 0x800) != m.orig_filename)
        throw bad("File name in directory " + pyjson::str_repr(m.orig_filename) + " and header " + bytes_repr(raw) +
                  " differ.");
    uint64_t data_at = m.header_offset + kLocal + raw.size() + extra_len;
    if (data_at + m.compress_size > m.end_offset && m.end_offset != m.header_offset)
        throw bad("Overlapped entries: " + pyjson::str_repr(m.orig_filename) + " (possible zip bomb)");
    std::unique_ptr<Reader> r(new Reader);
    r->file_ = file_;
    r->member_ = &m;
    r->pos_ = data_at;
    r->compress_left_ = m.compress_size;
    r->left_ = m.file_size;
    r->crc_ = static_cast<uint32_t>(crc32(0, nullptr, 0));
    r->deflated_ = m.compress_type == 8;
    if (r->deflated_) {
        r->z_ = std::make_unique<Reader::Inflate>();
        if (inflateInit2(&r->z_->z, -15) != Z_OK) throw Error("error", "Error -2 while preparing to decompress data");
    }
    return r;
}

// ZipExtFile._read2: up to n more stored bytes of the member (EOFError when the file ends before them).
static std::string read_stored(std::FILE* f, uint64_t& pos, uint64_t& left, uint64_t n) {
    if (left == 0) return {};
    n = std::min(std::max(n, kMinRead), left);
    std::string data = read_at(f, pos, static_cast<size_t>(n));
    pos += data.size();
    left -= data.size();
    if (data.empty()) throw Error("EOFError", "");
    return data;
}

void Reader::fill(size_t n) {
    // ZipExtFile._read1, as far as what it gives and raises goes
    std::string data;
    if (!deflated_) {
        data = read_stored(file_, pos_, compress_left_, n);
        eof_ = compress_left_ == 0;
    } else {
        Inflate& in = *z_;
        if (n > in.input.size()) in.input += read_stored(file_, pos_, compress_left_, n - in.input.size());
        size_t want = std::max<size_t>(n, kMinRead);
        data.resize(want);
        in.z.next_in = reinterpret_cast<Bytef*>(in.input.data());
        in.z.avail_in = static_cast<uInt>(in.input.size());
        in.z.next_out = reinterpret_cast<Bytef*>(data.data());
        in.z.avail_out = static_cast<uInt>(want);
        int err = inflate(&in.z, Z_SYNC_FLUSH);
        if (err == Z_STREAM_END) in.ended = true;
        else if (err != Z_OK && err != Z_BUF_ERROR) {
            std::string msg = in.z.msg ? in.z.msg : err == Z_DATA_ERROR ? "invalid input data"
                                                  : err == Z_STREAM_ERROR ? "inconsistent stream state" : "";
            throw Error("error", "Error " + std::to_string(err) + " while decompressing data" +
                                     (msg.empty() ? "" : ": " + msg));
        }
        data.resize(want - in.z.avail_out);
        in.input.erase(0, in.input.size() - in.z.avail_in);
        eof_ = in.ended || (compress_left_ == 0 && in.input.empty());
    }
    if (data.size() > left_) data.resize(static_cast<size_t>(left_));
    left_ -= data.size();
    if (left_ == 0) eof_ = true;
    crc_ = static_cast<uint32_t>(crc32(crc_, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
    if (eof_ && crc_ != member_->crc) throw bad("Bad CRC-32 for file " + pyjson::str_repr(member_->filename));
    pending_ += data;
}

std::string Reader::read(size_t n) {
    while (pending_.size() < n && !eof_) fill(n - pending_.size());
    std::string out = pending_.substr(0, n);
    pending_.erase(0, out.size());
    return out;
}

} // namespace fighters::zip
