#pragma once

// Android: the app gets the player's .wua through the system's document
// picker, as an open file of the provider's (a path the app could open
// itself it does not get: the file is the provider's, under shared
// storage). The app passes it on as /proc/self/fd/N; opening that path again
// would ask the provider's file's permissions anew, so the archive is read
// through the descriptor itself (pread: no shared file position).

#include <zarchive/zarchivereader.h>

#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <istream>
#include <memory>
#include <streambuf>

namespace cafe::android {

class DescriptorBuffer : public std::streambuf {
public:
    explicit DescriptorBuffer(int fd) : fd_(fd) {}
    ~DescriptorBuffer() override { close(fd_); }

protected:
    int_type underflow() override {
        const ssize_t n = pread(fd_, buffer_, sizeof buffer_, next_);
        if (n <= 0) return traits_type::eof();
        setg(buffer_, buffer_, buffer_ + n);
        next_ += n;
        return traits_type::to_int_type(buffer_[0]);
    }
    std::streamsize xsgetn(char* out, std::streamsize count) override {
        std::streamsize done = std::min<std::streamsize>(count, egptr() - gptr());
        std::memcpy(out, gptr(), static_cast<size_t>(done));
        gbump(static_cast<int>(done));
        while (done < count) { // (the rest straight from the file)
            const ssize_t n = pread(fd_, out + done, static_cast<size_t>(count - done), next_);
            if (n <= 0) break;
            done += n;
            next_ += n;
            setg(buffer_, buffer_, buffer_);
        }
        return done;
    }
    pos_type seekoff(off_type offset, std::ios_base::seekdir from, std::ios_base::openmode) override {
        off_type base = 0;
        if (from == std::ios_base::cur) {
            base = static_cast<off_type>(next_ - (egptr() - gptr()));
        } else if (from == std::ios_base::end) {
            struct stat st {};
            if (fstat(fd_, &st) != 0) return pos_type(off_type(-1));
            base = st.st_size;
        }
        return seekpos(pos_type(base + offset), std::ios_base::in);
    }
    pos_type seekpos(pos_type position, std::ios_base::openmode) override {
        if (off_type(position) < 0) return pos_type(off_type(-1));
        next_ = off_type(position);
        setg(buffer_, buffer_, buffer_);
        return position;
    }

private:
    int fd_;
    off_t next_ = 0; // the file's offset of egptr()
    char buffer_[1 << 16];
};

class DescriptorStream : public std::istream {
public:
    explicit DescriptorStream(int fd) : std::istream(nullptr), buffer_(fd) { rdbuf(&buffer_); }

private:
    DescriptorBuffer buffer_;
};

// The archive at `path`; through its descriptor when it is one of this
// process's open files (/proc/self/fd/N, which stays open: a copy is read).
inline ZArchiveReader* open_archive(const std::filesystem::path& path) {
    const std::string text = path.string();
    constexpr const char kPrefix[] = "/proc/self/fd/";
    if (text.rfind(kPrefix, 0) != 0) return ZArchiveReader::OpenFromFile(path);
    char* end = nullptr;
    const long fd = std::strtol(text.c_str() + sizeof kPrefix - 1, &end, 10);
    if (end == nullptr || *end != '\0' || fd < 0) return nullptr;
    const int copy = dup(static_cast<int>(fd));
    if (copy < 0) return nullptr;
    return ZArchiveReader::OpenFromStream(std::make_unique<DescriptorStream>(copy));
}

} // namespace cafe::android
