#pragma once

// Importing fighters from a file (import_character.py --import FILE [names | --all] --game FOLDER --progress) and
// telling what is in one (launcher.py file FILE), in C++: for the launcher where there is no Python (Android). The
// same checks, the same files written, the same lines (@step, @progress, @added, @skipped, @error, @done and the log
// text between them) as the Python importer prints, which the launcher's own progress reader takes as they are
// (launcher/core/protocol.h). The PC's launcher still runs the Python.
//
// What it does: docs in tools/characters/ttt2char/fighterfile.py (the file, its checks, where each fighter goes) and
// shared.py (what all added fighters share, shared/, made again for the packs there once they are in).

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fighters {

struct ImportOptions {
    std::filesystem::path file;          // the file of fighters
    std::string file_name;               // the file as the player knows it (empty: its file name; --name)
    std::filesystem::path game;          // the installed game (--game): its archives, which shared/ is made from
    std::filesystem::path out;           // the characters folder; empty: packs::default_folder()
    std::vector<std::string> names;      // the importer's names of the fighters to import (lower case) ...
    bool all = false;                    // ... or every one of the file
    bool no_shared = false;              // --no-shared: leave shared/ as it is
    // Each line as import_character.py --progress prints it (without its line end), in order.
    std::function<void(const std::string&)> line;
    // Set (from any thread) to stop as the importer stops on SIGTERM: no half pack is left, an earlier one stays.
    const std::atomic<bool>* stop = nullptr;
};

// The import. -> the exit code import_character.py ends with: 0; 1 when it failed (an @error line said why); 2 when
// no fighter is named and `all` is not set (an @error line too: the Python's argparse says it on stderr alone);
// 128 + 15 when stopped.
int import_file(const ImportOptions& options);

// import_character.py --remove [names | --all] --game G --progress: the fighters' packs removed, what the packs left
// share made again first (without them: stopped or failing, everything stays as it was), or shared/ removed when none
// is left. options.file is not used. -> the exit code, as import_file's.
int remove_fighters(const ImportOptions& options);

// import_character.py --only-shared [names] --game G --progress: what the packs share made again (an add, update or
// import stopped in its last step left it); the fighters named whose packs the game loads are said added after it.
int only_shared(const ImportOptions& options);

// launcher.py file FILE: what is in the file and what of it can go into the characters folder (empty:
// packs::default_folder()), as the JSON line it prints (status.h parse_fighter_file reads it).
std::string describe_file(const std::filesystem::path& file, const std::filesystem::path& folder = {},
                          const std::string& name = {});

} // namespace fighters
