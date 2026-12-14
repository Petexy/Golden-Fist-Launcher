#pragma once

// Character packs in a characters folder, as tools/characters/ttt2char/pack.py reads, places and replaces them (the
// parts an import from a file and making what the packs share use): installed(), placed(), loaded(), the hidden
// folders a pack is made in and swapped in from (make_room, put_in_place), recover(), target_of(), the stamps shared/
// says it was made for (shared_stamp, made_for) and the select grid's places (place).

#include "definitions.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fighters::packs {

namespace fs = std::filesystem;

inline constexpr int kPackFormat = 1;         // character.ini `format` of the packs made now (roster.cpp kPackFormat)
inline constexpr int kMaxFighters = 128;      // (the port's kMaxFighters)
inline constexpr const char* kShared = "shared";
inline constexpr const char* kSource = "source";
inline constexpr const char* kMadeFor = "made_for.json";
inline constexpr const char* kShop = "shop.bxml";
inline constexpr const char* kFiles[] = {".xml", ".nud", ".nut", ".bon", ".moveset", ".motion"};

// pack.place(k): select id, motion row and select grid cell of added fighter k (no cell: has_cell false).
struct Place {
    int id = 0, row = 0;
    bool has_cell = false;
    int column = 0, grid_row = 0, columns = 0;
    std::string anchor;
};
Place place(int k);
int cell_count();                                    // len(CELLS): places past it need the grid's new top row
bool needs_new_row(const std::vector<int>& slots);

// $TTT2_CHARACTERS, else $TTT2_DATA_DIR/characters, else $XDG_DATA_HOME/ttt2/characters, else
// ~/.local/share/ttt2/characters (pack.default_folder).
fs::path default_folder();
// os.path.abspath(os.path.expanduser(path)).
fs::path absolute(const fs::path& path);

// A character.ini's values as the port reads them (pack.ini_values), and its numbers (pack.number).
std::map<std::string, std::string> ini_values(std::string_view text);
std::map<std::string, std::string> read_ini(const fs::path& path);
std::optional<int64_t> number(const std::map<std::string, std::string>& values, const std::string& key);
// bytes.decode('utf-8', 'replace').
std::string decode_replace(std::string_view bytes);
// str.split() (Unicode white space).
std::vector<std::string> split(std::string_view text);

struct Pack {
    fs::path path;
    std::string code, donor;
    std::optional<int64_t> slot;
    int64_t format = 0, revision = 0;
    std::string stand_in, look;
    bool without_subtitles = false;
    std::optional<std::vector<std::string>> subtitle_languages;
    int outfits = 0;
    bool valid = false, current = false, newer = false;
};

std::vector<Pack> installed(const fs::path& folder);
// [(place, pack)] as the port gives them (pack.placed), and of the packs it loads (pack.loaded).
std::vector<std::pair<int, const Pack*>> placed(const std::vector<Pack>& packs);
std::vector<std::pair<int, const Pack*>> loaded(const std::vector<Pack>& packs);

// pack.recover: an earlier pack left as .<code>.old by a stopped write put back.
void recover(const fs::path& folder);
// pack.target_of: the folder a pack of d replaces (InputError: a link to another folder, a newer importer's pack).
fs::path target_of(const fs::path& folder, const Definition& d);
// pack.make_room: the hidden folder a new pack for `real` is made in (what a stopped write left there goes).
fs::path make_room(const fs::path& real, const std::string& name);
// pack.put_in_place: the packs made whole in their hidden folders take their places, all of them or none.
void put_in_place(const std::vector<fs::path>& targets);
// The hidden folders a pack folder is made in and swapped through: .<name>.part, .<name>.old.
std::pair<fs::path, fs::path> working(const fs::path& target);
void delete_path(const fs::path& path);
void delete_pack(const fs::path& path);

// pack.carries_source: whether the pack keeps its copy of every picture shared/ takes from d's game.
bool carries_source(const fs::path& path, const Definition& d);
// pack.shared_stamp of a pack folder (hex).
std::string shared_stamp(const fs::path& path);
// pack.made_for: shared/'s made_for.json for [(place, code, pack folder)] (bytes, as Python's json writes them).
std::string made_for(const std::vector<std::tuple<int, std::string, fs::path>>& fighters);
// os.path.lexists.
bool lexists(const fs::path& path);
// shutil.disk_usage(...).free of the folder or the nearest one above it that is there; none when it cannot be told.
std::optional<uint64_t> free_space(const fs::path& folder);

} // namespace fighters::packs
