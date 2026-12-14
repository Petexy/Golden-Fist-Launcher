#pragma once

// A file of fighters (import_character.py --export wrote it), read and put into a characters folder as
// tools/characters/ttt2char/fighterfile.py does: open_file() checks all of it before anything is written (Refused:
// why it is not imported), plan() says which of its fighters can go into the folder (and why the others cannot),
// put() makes each group's packs whole beside their places and swaps them in, describe() is launcher.py file's answer.

#include "definitions.h"
#include "packs.h"
#include "errors.h"
#include "pyjson.h"
#include "zip.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fighters {

namespace fs = std::filesystem;

inline constexpr const char* kKind = "golden-fist-fighters";
inline constexpr int kVersion = 1;
inline constexpr uint64_t kSharedRoom = 300000000;    // bytes: shared/ made again beside the one there

// A fighter of a file, as the manifest says it once checked.
struct FileFighter {
    std::string code;
    const Definition* definition = nullptr;   // none: a fighter this importer does not know
    std::string name;                         // the importer's ("" for none)
    std::string display;
    int place = 0;
    std::string donor;
    int64_t revision = 0;
    std::optional<std::string> look;
    int outfits = 0;
    bool stand_in = false, without_subtitles = false;
    std::optional<std::vector<std::string>> subtitle_languages;
    uint64_t size = 0;
    // its files in the manifest's order: name -> (bytes, SHA-256)
    std::vector<std::pair<std::string, std::pair<uint64_t, std::string>>> files;
    const std::pair<uint64_t, std::string>* file(const std::string& name) const;
};

class FighterFile {
public:
    // fighterfile.open_file: the file at `path`, checked (Refused).
    // name: the file as the player knows it, in what is said of it (the Android app's document, which is
    // /proc/self/fd/N here); empty: its file name.
    static std::unique_ptr<FighterFile> open(const fs::path& path, const std::string& name = {});
    ~FighterFile();

    const fs::path& path() const { return path_; }
    uint64_t size() const { return size_; }
    const std::optional<std::string>& launcher() const { return launcher_; }
    const std::optional<std::string>& date() const { return date_; }
    const std::vector<FileFighter>& fighters() const { return fighters_; }

    // The files of fighter f written into the new folder `part` (character.ini last), each one's check sum checked;
    // tick(bytes) as they come; stop() between pieces (it throws to stop).
    void unpack_into(const FileFighter& f, const fs::path& part, const std::function<void(uint64_t)>& tick,
                     const std::function<void()>& stop) const;

private:
    FighterFile() = default;
    Refused bad(const std::string& why) const;
    Refused unreadable(const zip::Error& error) const;
    Refused not_ours() const;
    void check_directory();
    std::string read(const std::string& name, uint64_t limit) const;
    void read_manifest();
    FileFighter fighter(const pyjson::Value& entry, int64_t pack_format) const;
    void check_ini(const FileFighter& f) const;

    fs::path path_;
    std::string name_;
    std::FILE* file_ = nullptr;
    uint64_t size_ = 0;
    std::unique_ptr<zip::Archive> archive_;
    std::map<std::string, const zip::Member*> members_;
    std::optional<std::string> launcher_, date_;
    std::vector<FileFighter> fighters_;
};

// plan(): the groups that can go in (each in the order of their places; a group goes in at once) and {code: (kind,
// why)} of those that cannot. names: only those (the importer's names); none: all.
struct Plan {
    std::vector<std::vector<const FileFighter*>> groups;
    std::map<std::string, std::pair<std::string, std::string>> refused;
};
Plan plan(const FighterFile& file, const fs::path& folder, const std::vector<std::string>* names = nullptr);

// put(): a group's packs into the characters folder; tick(done, total) bytes unpacked.
void put(const FighterFile& file, const fs::path& folder, const std::vector<const FileFighter*>& group,
         const std::function<void(uint64_t, uint64_t)>& tick, const std::function<void()>& stop);

uint64_t room_needed(const Plan& plan, bool shared);
bool outdated_here(const FileFighter& f);
std::string size_text(uint64_t size);
std::string full_text(const fs::path& folder, std::optional<uint64_t> size = std::nullopt);
// The pack at `path` is fighter f of the file (fighterfile.same).
bool same(const FileFighter& f, const fs::path& path);

// launcher.py file: what is in the file at `path` and what of it can go into characters folder `folder`, as the JSON
// it prints.
std::string describe(const fs::path& path, const fs::path& folder, const std::string& name = {});

} // namespace fighters
