// Removing what Get Neural Rendering and Get FSR 4 made (see made_files.h).

#include "made_files.h"

#include "json.h"

#ifdef _WIN32
#include "win32.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <thread>

namespace launcher {
namespace {

constexpr int kMaxDepth = 32;

enum class Kind { kNone, kFile, kFolder, kLink };

// What a path is, a link never followed. (Neither C++ library of the Windows builds knows a junction.)
Kind kind_of(const fs::path& path) {
#ifdef _WIN32
    WIN32_FIND_DATAW found;
    const HANDLE h = FindFirstFileW(path.c_str(), &found); // (no wildcard can be in a name)
    if (h == INVALID_HANDLE_VALUE) return Kind::kNone;
    FindClose(h);
    if ((found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        (found.dwReserved0 == IO_REPARSE_TAG_SYMLINK || found.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT))
        return Kind::kLink;
    return found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? Kind::kFolder : Kind::kFile;
#else
    std::error_code ec;
    switch (fs::symlink_status(path, ec).type()) {
    case fs::file_type::symlink: return Kind::kLink;
    case fs::file_type::directory: return Kind::kFolder;
    case fs::file_type::regular: return Kind::kFile;
    default: return Kind::kNone;
    }
#endif
}

// A file or a link (never what it points to), or an empty folder. "" when it is gone, else why not.
std::string delete_one(const fs::path& path) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return {};
    if (attributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    const BOOL done = attributes & FILE_ATTRIBUTE_DIRECTORY ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str());
    return done ? std::string() : win32::last_error_text();
#else
    std::error_code ec;
    fs::remove(path, ec);
    return ec ? ec.message() : std::string();
#endif
}

std::vector<fs::path> entries(const fs::path& folder) {
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) found.push_back(it->path());
    std::sort(found.begin(), found.end());
    return found;
}

// Python's tempfile.mkdtemp(prefix=...): the prefix and eight of these characters.
bool temporary(const std::string& name, std::string_view prefix) {
    return name.size() == prefix.size() + 8 && name.starts_with(prefix) &&
           std::all_of(name.begin() + static_cast<long>(prefix.size()), name.end(), [](char c) {
               return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
           });
}

// A file of the downloads folder: "<the first 16 digits of its SHA-256>-<name>".
bool download(const std::string& name) {
    return name.size() > 17 && name[16] == '-' && std::all_of(name.begin(), name.begin() + 16, [](char c) {
               return (c >= 'a' && c <= 'f') || (c >= '0' && c <= '9');
           });
}

struct Names {
    std::vector<const char*> libraries; // what the game loads
    std::vector<const char*> files;
    const char* record; // dlss5.json, bridge.ini
};

const Names& names_of(Made what) {
    static const Names dlss5 = {{"libttt2_nr.so", "ttt2_nr.dll"},
                                {"DLSSNR-AMD-LICENSE", "DLSSNR-AMD-THIRD_PARTY.md", "starting.txt"},
                                "dlss5.json"};
    static const Names fsr4 = {{"libffx_vk_linux.so"},
                               {"amd_fidelityfx_loader_vk.dll", "amd_fidelityfx_upscaler_vk.dll",
                                "AMD-FidelityFX-SDK-license.md", "ffx-vk-linux-LICENSE"},
                               "bridge.ini"};
    return what == Made::kDlss5 ? dlss5 : fsr4;
}

// A path of dlss5.json as its parts, when it names a file below root/ or model/ by plain names. (Not "..", a drive, a
// stream, or a name Windows reads as another: "x." is "x".)
std::vector<std::string> listed_parts(const std::string& path) {
    std::vector<std::string> parts;
    std::stringstream in(path);
    for (std::string part; std::getline(in, part, '/');) {
        const bool plain = !part.empty() && part.back() != '.' && part.back() != ' ' &&
                           std::none_of(part.begin(), part.end(), [](unsigned char c) {
                               return c < 32 || c > 126 || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
                                      c == '>' || c == '|';
                           });
        if (!plain) return {};
        parts.push_back(part);
    }
    if (parts.size() < 2 || path.back() == '/' || (parts[0] != "root" && parts[0] != "model")) return {};
    return parts;
}

struct Plan {
    std::vector<fs::path> files;     // in the order they are deleted; links as they are
    std::vector<fs::path> libraries; // ... those of `files` that are tried first
    fs::path record;                 // dlss5.json / bridge.ini of the folder, last ("" when not there)
    std::set<fs::path> folders;      // deleted when empty

    void file(const fs::path& path) {
        if (seen_.insert(path).second) files.push_back(path);
    }

    // `parts` below `top`, whose own folder is ours to empty: the file, or the first link on the way to it.
    void below(const fs::path& top, const std::vector<std::string>& parts) {
        fs::path at = top;
        for (size_t i = 0; i < parts.size(); ++i) {
            at /= utf8_path(parts[i]);
            const Kind kind = kind_of(at);
            const bool last = i + 1 == parts.size();
            if (kind == Kind::kLink || (kind == Kind::kFile && last)) return file(at);
            if (kind != Kind::kFolder || last) return;
            folders.insert(at);
        }
    }

    // Everything in a folder that is all ours (a build, the plugin's cache), itself last.
    void tree(const fs::path& path, int depth = 0) {
        const Kind kind = kind_of(path);
        if (kind == Kind::kFile || kind == Kind::kLink) return file(path);
        if (kind != Kind::kFolder || depth > kMaxDepth) return;
        folders.insert(path);
        for (const fs::path& e : entries(path)) tree(e, depth + 1);
    }

    // The files a Get puts in `folder`; its record is not among them (returned: "" when not there). half_made: a
    // folder of a run that was killed, with no record yet.
    fs::path made(Made what, const fs::path& folder, bool half_made = false) {
        const Names& names = names_of(what);
        const size_t before = files.size();
        for (const char* n : names.libraries) {
            if (const Kind k = kind_of(folder / n); k == Kind::kFile || k == Kind::kLink) {
                file(folder / n);
                libraries.push_back(folder / n);
            }
        }
        for (const char* n : names.files) below(folder, {n});
        if (what == Made::kDlss5) network(folder, half_made || files.size() > before);
        const Kind k = kind_of(folder / names.record);
        return k == Kind::kFile || k == Kind::kLink ? folder / names.record : fs::path();
    }

private:
    void network(const fs::path& folder, bool ours) {
        const fs::path list = folder / names_of(Made::kDlss5).record;
        std::optional<json::Value> made;
        if (kind_of(list) == Kind::kFile) {
            std::ifstream in(list, std::ios::binary);
            std::stringstream text;
            text << in.rdbuf();
            made = json::parse(text.str());
        }
        const bool readable = made && made->is_object() && !(*made)["files"].items().empty();
        if (readable) {
            for (const json::Value& e : (*made)["files"].items())
                if (const auto parts = listed_parts(e["path"].string()); !parts.empty()) below(folder, parts);
        }
        below(folder, {"root", "ttt2-nr-root.txt"});
        for (const char* n : {"CC_SILVER_AARDWOLD.bin", "CC_SMALL_FP8.bin"}) below(folder, {"model", n});
        // (Without its list: the engine's shaders, by the names its build gives them, beside other files of ours.)
        const bool by_name = !readable && (ours || kind_of(list) == Kind::kFile);
        for (const char* sub : {"", "runtime", "temporal"}) {
            std::vector<std::string> parts = {"root", "dlssnr-amd", "shaders"};
            if (*sub) parts.push_back(sub);
            bool plain = true;
            fs::path at = folder;
            for (const std::string& p : parts) {
                at /= p;
                if (const Kind k = kind_of(at); k != Kind::kFolder) {
                    if (k == Kind::kLink) file(at);
                    plain = false;
                    break;
                }
                folders.insert(at);
            }
            if (!plain || !by_name) continue;
            for (const fs::path& e : entries(at)) {
                const std::string name = path_utf8(e.filename());
                const bool known = name.ends_with(".spv") || name == "shader-constants.txt" ||
                                   name == "accumulation.txt" || name == "coherent-act.txt" ||
                                   name == "swin-bias-storage.txt";
                if (known && kind_of(e) != Kind::kFolder) file(e);
            }
        }
        for (const char* n : {"root", "model"})
            if (kind_of(folder / n) == Kind::kFolder) folders.insert(folder / n);
    }

    std::set<fs::path> seen_;
};

// The folder itself, then everything beside it. `main`: how many of the plan's files are the folder's.
Plan plan_of(Made what, const MadePlaces& places, size_t* main) {
    Plan plan;
    if (!places.folder.empty()) plan.record = plan.made(what, places.folder);
    if (main) *main = plan.files.size();
    const std::vector<fs::path> libraries = plan.libraries;
    // What a run that was killed left beside the folder: a half-made one, or the one it was replacing.
    const std::string name = what == Made::kDlss5 ? "dlss5" : "fsr4";
    const fs::path beside = places.folder.parent_path();
    if (!beside.empty()) {
        for (const fs::path& e : entries(beside)) {
            const std::string n = path_utf8(e.filename());
            const bool old = temporary(n, "." + name + "-old-");
            if ((!old && !temporary(n, "." + name + "-")) || kind_of(e) != Kind::kFolder) continue;
            const fs::path at = old ? e / name : e;
            if (kind_of(at) == Kind::kFolder) {
                if (const fs::path record = plan.made(what, at, true); !record.empty()) plan.file(record);
                plan.folders.insert(at);
            }
            plan.folders.insert(e);
        }
    }
    plan.libraries = libraries;
    if (!places.work.empty()) {
        for (const fs::path& e : entries(places.work))
            if (temporary(path_utf8(e.filename()), "build-")) plan.tree(e);
        const fs::path downloads = places.work / "downloads";
        if (kind_of(downloads) == Kind::kFolder) {
            for (const fs::path& e : entries(downloads))
                if (download(path_utf8(e.filename())) && kind_of(e) != Kind::kFolder) plan.file(e);
            plan.folders.insert(downloads);
        }
        const fs::path lock = places.work / "lock"; // (of two Get FSR 4 at once: ttt2char/fsr4.py)
        if (what == Made::kFsr4 && kind_of(lock) == Kind::kFile) plan.file(lock);
        plan.folders.insert(places.work);
    }
    if (!places.cache.empty()) {
        plan.tree(places.cache / "engine");
        plan.folders.insert(places.cache);
    }
    return plan;
}

// (A separator at the end: a link would be taken for its folder, and the folder's own place not found.)
fs::path without_end(const fs::path& path) { return path.has_filename() ? path : path.parent_path(); }

} // namespace

bool made_there(Made what, const fs::path& folder) {
    if (folder.empty()) return false;
    Plan plan;
    return !plan.made(what, folder).empty() || !plan.files.empty();
}

uint64_t made_bytes(Made what, const MadePlaces& given) {
    MadePlaces places = given;
    places.folder = without_end(places.folder);
    Plan plan = plan_of(what, places, nullptr);
    if (!plan.record.empty()) plan.file(plan.record);
    uint64_t bytes = 0;
    std::vector<fs::path> linked;
    for (const fs::path& f : plan.files) {
        std::error_code ec;
        if (kind_of(f) != Kind::kFile) continue;
        const uintmax_t size = fs::file_size(f, ec);
        if (ec) continue;
        if (fs::hard_link_count(f, ec) > 1 && !ec) {
            if (std::any_of(linked.begin(), linked.end(), [&](const fs::path& o) { return fs::equivalent(f, o, ec); }))
                continue;
            linked.push_back(f);
        }
        bytes += size;
    }
    return bytes;
}

RemoveMadeReport remove_made(Made what, const MadePlaces& given) {
    MadePlaces places = given;
    places.folder = without_end(places.folder);
    RemoveMadeReport report;
    size_t main = 0;
    const Plan plan = plan_of(what, places, &main);
    // (Windows: the game's question about this PC or a virus scanner may hold a file for a moment.)
    const auto patience = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    const auto gone = [&](const fs::path& path) {
        std::string why = delete_one(path);
#ifdef _WIN32
        while (!why.empty() && std::chrono::steady_clock::now() < patience) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            why = delete_one(path);
        }
#else
        (void)patience;
#endif
        if (why.empty()) return report.changed = true;
        report.problems.push_back({path, why});
        return false;
    };
    for (const fs::path& library : plan.libraries)
        if (!gone(library)) return report;
    for (size_t i = 0; i < plan.files.size(); ++i) {
        if (i == main && report.problems.empty() && !plan.record.empty()) gone(plan.record);
        if (std::find(plan.libraries.begin(), plan.libraries.end(), plan.files[i]) == plan.libraries.end())
            gone(plan.files[i]);
    }
    if (main == plan.files.size() && report.problems.empty() && !plan.record.empty()) gone(plan.record);

    // (The deepest first: a folder's path is shorter than its folders'.)
    std::vector<fs::path> folders(plan.folders.begin(), plan.folders.end());
    std::stable_sort(folders.begin(), folders.end(), [](const fs::path& a, const fs::path& b) {
        return a.native().size() > b.native().size();
    });
    for (const fs::path& f : folders)
        if (kind_of(f) == Kind::kFolder && entries(f).empty()) delete_one(f);

    // The folder: one reached through a link (the player keeps it on another drive) goes with the link.
    if (places.folder.empty() || kind_of(places.folder) == Kind::kNone) return report;
    for (const fs::path& e : entries(places.folder)) {
        const std::string name = path_utf8(e.filename());
        const bool failed = std::any_of(report.problems.begin(), report.problems.end(), [&](const MadeProblem& p) {
            const auto below = p.path.lexically_relative(e);
            return !below.empty() && *below.begin() != "..";
        });
        if (!failed && e != plan.record) report.left.push_back(name);
    }
    std::error_code ec;
    if (entries(places.folder).empty() && report.problems.empty()) {
        const bool link = kind_of(places.folder) == Kind::kLink;
        const fs::path real = link ? fs::canonical(places.folder, ec) : places.folder;
        if (!ec && fs::is_directory(real, ec) && delete_one(real).empty() && link) delete_one(places.folder);
    }
    return report;
}

} // namespace launcher
