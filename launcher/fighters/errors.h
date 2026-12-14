#pragma once

// What the importer's Python raises, as the C++ import raises it: InputError (a reason the player reads), Refused (a
// file that is not imported, with its kind), OsError (Python's OSError, worded as str(OSError) is), Stopped (the
// launcher's Cancel).

#include <cerrno>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace fighters {

class InputError : public std::runtime_error {
public:
    explicit InputError(const std::string& what) : std::runtime_error(what) {}
};

// fighterfile.Refused: kind is 'missing', 'not_ours', 'bad', 'newer' or 'older'.
class Refused : public InputError {
public:
    Refused(std::string kind, const std::string& what) : InputError(what), kind_(std::move(kind)) {}
    const std::string& kind() const { return kind_; }

private:
    std::string kind_;
};

// OSError: errno, and the text str() of Python's gives ("[Errno 13] Permission denied: '/a'").
class OsError : public std::runtime_error {
public:
    OsError(int err, const std::string& what) : std::runtime_error(what), errno_(err) {}
    int error_number() const { return errno_; }
    // Python's error.strerror.
    std::string strerror() const;

private:
    int errno_;
};

// An OsError worded as Python's: "[Errno N] <strerror>: '<path>'" (and " -> '<other>'" for a rename).
OsError os_error(int err, const std::filesystem::path& path, const std::filesystem::path& other = {});
OsError os_error(const std::error_code& ec, const std::filesystem::path& path,
                 const std::filesystem::path& other = {});

// The launcher's Cancel (or a signal): the import stops as Python's does on SIGTERM.
struct Stopped {
    int signal = 15;
};

} // namespace fighters
