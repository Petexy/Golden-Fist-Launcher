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

struct Fighter {
    int slot;
    const Definition* definition;
    std::filesystem::path pack;
};

// -> {file name in shared/: bytes}. log: its lines; went(done, total): one more piece done, as the Python's
// progress() is called; stop(): called while it waits for the pictures being encoded (it throws to stop).
std::map<std::string, std::string> shared_files(game::Archives& archives, const game::Rpx& rpx,
                                                const std::vector<Fighter>& fighters, bool new_row,
                                                const std::set<std::string>& closed,
                                                const std::function<void(const std::string&)>& log,
                                                const std::function<void(int done, int total)>& went,
                                                const std::function<void()>& stop);

} // namespace fighters::art
