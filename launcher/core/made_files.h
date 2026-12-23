#pragma once

// Removing what Get Neural Rendering (tools/characters/ttt2char/dlss5.py) and Get FSR 4 (ttt2char/fsr4.py) made on
// this PC: their files in the data folder by name (and, for Neural Rendering, those dlss5.json lists), what a run that
// was killed left, the downloads and builds kept in the cache folder, and what the game's plugin keeps there. Each
// folder goes when nothing else is left in it. Anything else stays: a file the player put there, and whatever a
// symbolic link (Windows: a junction too) inside those folders points to: a link in the place of one of the files or
// folders is deleted itself. A path in dlss5.json that leaves the folder, or names nothing of ours, is not taken.

#include "utf8_path.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace launcher {

namespace fs = std::filesystem;

enum class Made { kDlss5, kFsr4 };

struct MadePlaces {
    fs::path folder; // the data folder's dlss5 or fsr4, or the player's ($TTT2_DLSS5_DIR, $TTT2_FSR4_DIR)
    fs::path work;   // where it was downloaded and built (empty: not known)
    fs::path cache;  // Neural Rendering: what the plugin keeps between the game's runs (empty: nothing)
    bool operator==(const MadePlaces&) const = default;
};

struct MadeProblem {
    fs::path path;
    std::string why;
    std::string text() const { return path_utf8(path) + ": " + why; }
};

struct RemoveMadeReport {
    bool changed = false;          // something was deleted (false with problems: all is as it was)
    std::vector<std::string> left; // the names of what is left in the folder (not ours)
    std::vector<MadeProblem> problems;
};

// Whether any file of ours is in the folder, whole or not.
bool made_there(Made what, const fs::path& folder);
// What removing it frees, in bytes (a file linked twice counts once).
uint64_t made_bytes(Made what, const MadePlaces& places);
// Deletes it. The library the game loads goes first: when it cannot (in use), nothing else is touched. dlss5.json or
// bridge.ini goes last, and only after everything else in the folder, so that what failed can be tried again.
RemoveMadeReport remove_made(Made what, const MadePlaces& places);

} // namespace launcher
