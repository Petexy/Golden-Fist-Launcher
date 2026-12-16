#pragma once

// Reading a zip archive as the importer's Python reads a file of fighters (zipfile, Python 3.14): its end record
// (zip64 too), the list of its members with their names as zipfile gives them (UTF-8 when the member says so, else
// code page 437), and a member's bytes (stored or deflate, with zlib) checked against its CRC-32 at the end.
// What zipfile raises for a damaged archive is raised here as Error, with zipfile's type and words, so that the
// refusals read the same.

#include <cstdint>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace fighters::zip {

// What zipfile raises: type "BadZipFile", "EOFError", "NotImplementedError", "UnicodeDecodeError", "error" (zlib's),
// "OSError"; what() its message.
class Error : public std::runtime_error {
public:
    Error(std::string type, const std::string& what) : std::runtime_error(what), type_(std::move(type)) {}
    const std::string& type() const { return type_; }

private:
    std::string type_;
};

struct Member {
    std::string filename;       // as zipfile's ZipInfo.filename (UTF-8; cut at a NUL)
    std::string orig_filename;  // ... orig_filename (not cut)
    bool decodable = true;      // (false: the name is not valid UTF-8 though it says it is: zipfile fails on it)
    uint16_t create_version = 0, create_system = 0, extract_version = 0, flag_bits = 0, compress_type = 0;
    uint32_t crc = 0, external_attr = 0;
    uint64_t compress_size = 0, file_size = 0, header_offset = 0, end_offset = 0;
};

class Archive;

// A member being read (Archive::open), up to its file_size bytes.
class Reader {
public:
    // Up to n bytes (fewer only at the end); its CRC-32 is checked when the end is reached (Error BadZipFile).
    std::string read(size_t n);
    bool eof() const { return eof_; }
    ~Reader();

private:
    friend class Archive;
    Reader() = default;
    void fill(size_t n);
    std::FILE* file_ = nullptr;
    const Member* member_ = nullptr;
    uint64_t pos_ = 0, compress_left_ = 0, left_ = 0;
    uint32_t crc_ = 0;
    bool eof_ = false, deflated_ = false;
    struct Inflate;
    std::unique_ptr<Inflate> z_;
    std::string pending_;       // (decompressed and not taken yet)
};

class Archive {
public:
    // Reads the archive's list of members (Error as zipfile's ZipFile(stream) raises).
    explicit Archive(std::FILE* file);
    const std::vector<Member>& members() const { return members_; }
    // A member's reader (Error as ZipFile.open raises).
    std::unique_ptr<Reader> open(const Member& member) const;

private:
    std::FILE* file_;
    uint64_t size_ = 0;
    std::vector<Member> members_;
};

// The file's size; seek and read helpers (OSError as Error).
uint64_t file_size(std::FILE* f);
std::string read_at(std::FILE* f, uint64_t offset, size_t n);

} // namespace fighters::zip
