// Importing fighters from a file as import_character.py --import does (see fighters.h).

#include "fighters.h"

#include "errors.h"
#include "fighter_file.h"
#include "packs.h"
#include "shared_build.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <set>

namespace fighters {

namespace {

// import_character.py's Progress: the --progress lines, and how a run that failed ends.
class Progress {
public:
    explicit Progress(const ImportOptions& o) : o_(o) {}

    void text(const std::string& line) const {
        if (o_.line) o_.line(line);
    }
    void operator()(std::initializer_list<std::string> words) const {
        std::string out = "@";
        bool first = true;
        for (const std::string& w : words) {
            if (!first) out += ' ';
            out += w;
            first = false;
        }
        std::replace(out.begin(), out.end(), '\n', ' ');
        text(out);
    }
    struct Failed {
        int code;
    };
    [[noreturn]] void fail(const std::string& why, int code = 1) const {
        (*this)({"error", why});
        throw Failed{code};
    }
    void stop() const {
        if (o_.stop && o_.stop->load()) throw Stopped{15};
    }

private:
    const ImportOptions& o_;
};

std::string n(uint64_t v) { return std::to_string(v); }

// The name of the OSError subclass Python raises for errno `err` (PEP 3151).
const char* os_error_name(int err) {
    static const std::pair<int, const char*> names[] = {
        {EAGAIN, "BlockingIOError"}, {EALREADY, "BlockingIOError"}, {EINPROGRESS, "BlockingIOError"},
        {ECHILD, "ChildProcessError"}, {EPIPE, "BrokenPipeError"},
#ifdef ESHUTDOWN
        {ESHUTDOWN, "BrokenPipeError"},
#endif
        {ECONNABORTED, "ConnectionAbortedError"}, {ECONNREFUSED, "ConnectionRefusedError"},
        {ECONNRESET, "ConnectionResetError"}, {EEXIST, "FileExistsError"}, {ENOENT, "FileNotFoundError"},
        {EINTR, "InterruptedError"}, {EISDIR, "IsADirectoryError"}, {ENOTDIR, "NotADirectoryError"},
        {EACCES, "PermissionError"}, {EPERM, "PermissionError"}, {ESRCH, "ProcessLookupError"},
        {ETIMEDOUT, "TimeoutError"}};
    for (const auto& [e, name] : names)
        if (e == err) return name;
    return "OSError";
}


void run(const ImportOptions& o, const Progress& progress) {
    std::vector<std::string> fighters;
    if (o.all) {
        for (const Definition& d : definitions()) fighters.push_back(d.name);
    } else {
        for (std::string name : o.names) {
            for (char& c : name)
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            if (std::find(fighters.begin(), fighters.end(), name) == fighters.end()) fighters.push_back(name);
        }
    }
    if (fighters.empty()) progress.fail("name the fighters to import, or --all", 2);
    for (const std::string& f : fighters)
        if (!definition(f)) {
            std::string known;
            for (const Definition& d : definitions()) known += (known.empty() ? "" : ", ") + std::string(d.name);
            progress.fail("no fighter \"" + f + "\" to import; the importer knows: " + known);
        }
    fs::path folder = packs::absolute(o.out.empty() ? packs::default_folder() : o.out);
    fs::path game;
    try {
        auto file = FighterFile::open(o.file);
        packs::recover(folder);
        std::set<std::string> in_file;
        for (const FileFighter& f : file->fighters()) in_file.insert(f.name);
        Plan plan = fighters::plan(*file, folder, o.all ? nullptr : &fighters);
        std::vector<std::string> whys;
        for (const FileFighter& f : file->fighters()) {
            auto r = plan.refused.find(f.code);
            if (r == plan.refused.end()) continue;
            whys.push_back(r->second.second);
            progress.text("Skipped " + f.display + ": " + whys.back());
            progress({"skipped", f.name.empty() ? f.code : f.name, whys.back()});
        }
        if (!o.all)
            for (const std::string& f : fighters)
                if (!in_file.count(f)) {
                    whys.push_back("it is not in the file");
                    progress.text("Skipped " + std::string(definition(f)->full_name) + ": " + whys.back());
                    progress({"skipped", f, whys.back()});
                }
        if (plan.groups.empty()) {
            if (whys.size() == 1) progress.fail(whys[0]);
            std::string some;
            for (size_t i = 0; i < whys.size() && i < 3; ++i) some += (i ? "; " : "") + whys[i];
            progress.fail("none of these fighters can be imported here (" + some + ")");
        }
        if (!o.no_shared) {
            game = shared::title_folder(o.game);
            // (packs here that keep no copy of their pictures need their games, which this device has not)
            std::set<std::string> leaving;
            for (const auto& g : plan.groups)
                for (const FileFighter* f : g) leaving.insert(f->code);
            std::map<std::string, std::vector<std::string>> needing;
            auto all_packs = packs::installed(folder);
            for (auto [k, p] : packs::loaded(all_packs)) {
                const Definition* d = by_code(p->code);
                if (d && !leaving.count(p->code) && !packs::carries_source(p->path, *d))
                    needing[d->game].push_back(display_of(*d));
            }
            for (const auto& [g, names] : needing) {
                std::string list;
                for (const std::string& x : names) list += (list.empty() ? "" : ", ") + x;
                progress.fail(game_name(g) + " is not on this device, and the " + game_name(g) + " fighters added (" +
                              list + ") need it: what all added fighters share is made again when one is added or "
                              "removed, and their packs (made by an older version) hold no copy of their pictures "
                              "and name calls. Nothing was changed: remove " +
                              (names.size() == 1 ? "that fighter" : "those fighters (all at once)") +
                              " first, or update them on the computer with the games and import them from a file");
            }
        }
        uint64_t needed = room_needed(plan, !o.no_shared);
        auto free = packs::free_space(folder);
        if (free && *free < needed) progress.fail(full_text(folder, needed));
        size_t count = 0, i = 0;
        for (const auto& g : plan.groups) count += g.size();
        for (const auto& group : plan.groups) {
            uint64_t total = 0;
            for (const FileFighter* f : group) total += f->size;
            ++i;
            progress({"step", "fighter", group[0]->name, n(i), n(count)});
            put(*file, folder, group, [&](uint64_t done, uint64_t) {
                progress({"progress", n(done >> 10), n(std::max<uint64_t>(1, total >> 10)), "unpacking"});
            }, [&] { progress.stop(); });
            for (size_t k = 0; k < group.size(); ++k) {
                const FileFighter* f = group[k];
                if (k) {
                    ++i;
                    progress({"step", "fighter", f->name, n(i), n(count)});
                }
                progress.text("Imported " + f->display + ".");
                if (outdated_here(*f))
                    progress.text("WARNING: " + f->display + " in this file was made by an older version: it works as "
                                  "it is; for the newest, update it on the computer with the games, export it again "
                                  "there and import that file here");
                progress({"added", f->name});
            }
        }
    } catch (const InputError& e) {
        progress.fail(e.what());
    } catch (const OsError& e) {
        progress.fail(e.what());
    }
    if (o.no_shared) {
        progress.text("What the packs share was left as it is: import_character.py --only-shared makes it again, "
                      "which the game needs to show these fighters' pictures.");
        return;
    }
    progress({"step", "shared"});
    try {
        shared::make(game, folder, [&](const std::string& line) { progress.text(line); },
                     [&](long long done, long long total) {
                         progress({"progress", std::to_string(done), std::to_string(total)});
                     },
                     [&] { progress.stop(); });
    } catch (const InputError& e) {
        progress.fail(e.what());
    }
    progress.text("Start the game. The packs (in " + folder.string() + ") are for your own use: never share them.");
}

} // namespace

int import_file(const ImportOptions& options) {
    Progress progress(options);
    try {
        run(options, progress);
    } catch (const Progress::Failed& f) {
        return f.code;
    } catch (const Stopped& s) {
        return 128 + s.signal;
    } catch (const OsError& e) {
        // (the disk or the system failed: 'the importer failed: %s: %s' % (type(error).__name__, error))
        progress({"error", std::string("the importer failed: ") + os_error_name(e.error_number()) + ": " + e.what()});
        return 1;
    } catch (const std::exception& e) {
        // (a bug: the launcher shows what it was, as the Python importer's last line says it)
        progress({"error", std::string("the importer failed: ") + e.what()});
        return 1;
    }
    progress({"done"});
    return 0;
}

std::string describe_file(const fs::path& file, const fs::path& folder) {
    return describe(file, packs::absolute(folder.empty() ? packs::default_folder() : folder));
}

} // namespace fighters
