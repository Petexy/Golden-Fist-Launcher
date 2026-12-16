#pragma once

// The added fighters' pictures in the title's screens, as tools/characters/ttt2char/convert/art.py's shared_files
// makes them: the 2D layouts with every fighter's labels and grid cell, their new texture pages, the big portraits'
// container, the HUD's pictures and the team bars' faces, from each pack's source/ pictures and the title's own.

#include "archive.h"
#include "definitions.h"

#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fighters::art {

// shared/'s files: {name: bytes} in the order each name was first given (a Python dict's), the order they are written
// in (so that a full disk stops at the file the Python stops at).
class Files {
public:
    std::string& operator[](const std::string& name) {
        auto [at, added] = at_.try_emplace(name, items_.size());
        if (added) items_.emplace_back(name, std::string());
        return items_[at->second].second;
    }
    size_t count(const std::string& name) const { return at_.count(name); }
    size_t size() const { return items_.size(); }
    bool empty() const { return items_.empty(); }
    auto begin() const { return items_.begin(); }
    auto end() const { return items_.end(); }

private:
    std::vector<std::pair<std::string, std::string>> items_;
    std::map<std::string, size_t> at_;
};

struct Fighter {
    int slot;
    const Definition* definition;
    std::filesystem::path pack;
};

// -> {file name in shared/: bytes}, in the Python's order. log: its lines; went(done, total): one more piece done, as
// the Python's progress() is called; stop(): called while it waits for the pictures being encoded (it throws to stop).
Files shared_files(game::Archives& archives, const game::Rpx& rpx, const std::vector<Fighter>& fighters,
                   bool new_row, const std::set<std::string>& closed,
                   const std::function<void(const std::string&)>& log,
                   const std::function<void(int done, int total)>& went, const std::function<void()>& stop);

} // namespace fighters::art
