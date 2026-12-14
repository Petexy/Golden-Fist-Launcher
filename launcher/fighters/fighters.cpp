// Importing fighters from a file as import_character.py --import does (see fighters.h).

#include "fighters.h"

#include "errors.h"
#include "fighter_file.h"
#include "packs.h"
#include "shared_build.h"

#include "i18n.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <map>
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


// The fighters named (lower case, each once), or every one the importer knows (--all); each checked as
// characters.definition checks it.
std::vector<std::string> named(const ImportOptions& o, const Progress& progress, const char* verb, bool none_ok) {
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
    if (fighters.empty() && !none_ok) progress.fail(std::string("name the fighters to ") + verb + ", or --all", 2);
    for (const std::string& f : fighters)
        if (!definition(f)) {
            std::string known;
            for (const Definition& d : definitions()) known += (known.empty() ? "" : ", ") + std::string(d.name);
            progress.fail("no fighter \"" + f + "\" to import; the importer knows: " + known);
        }
    return fighters;
}

// /proc/meminfo's KEY (MemTotal, MemAvailable) in bytes; none where it is not there.
std::optional<uint64_t> meminfo(const std::string& key) {
    std::ifstream in("/proc/meminfo");
    for (std::string line; std::getline(in, line);) {
        if (line.compare(0, key.size() + 1, key + ":") != 0) continue;
        return std::strtoull(line.c_str() + key.size() + 1, nullptr, 10) * 1024;
    }
    return std::nullopt;
}

// The memory making what `fighters` added fighters share takes at most (its pictures held together): measured with
// this importer on x86-64 (2026-12-14), 0.86 GB for one fighter and 2.66 GB for 24, 78 MB more for each.
uint64_t shared_memory(size_t fighters) { return 800'000'000ull + 80'000'000ull * fighters; }

// A device whose memory is too small for it (more than 70% of all of it: a phone keeps the rest for itself and the
// app) is refused before anything changes: the system would end the importer halfway. Less free now than it takes is
// only said: Android closes other apps to make room.
void memory_enough(size_t fighters, const Progress& progress) {
    if (fighters == 0) return;
    const uint64_t needed = shared_memory(fighters);
    const auto total = meminfo("MemTotal");
    if (total && needed > *total / 10 * 7)
        progress.fail(launcher::i18n::tr("worker.memory_short",
                                         "This device has {total} of memory, and making what the added fighters "
                                         "({n}) share takes about {needed}: remove some of them first, or import "
                                         "fewer.",
                                         {{"total", size_text(*total)},
                                          {"n", std::to_string(fighters)},
                                          {"needed", size_text(needed)}}));
    const auto free = meminfo("MemAvailable");
    if (free && *free < needed)
        progress.text("Memory: " + size_text(*free) + " free now, about " + size_text(needed) +
                      " needed for what the added fighters share (the system closes other apps for it)");
}

// Packs here that keep no copy of their pictures (made by an older version) need their games for shared/, which this
// importer never reads (shared::make refuses them): refused before anything changes, naming them by game.
void games_needed(const fs::path& folder, const std::set<std::string>& leaving, const Progress& progress) {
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
        progress.fail(game_name(g) + " is not on this device, and the " + game_name(g) + " fighters added (" + list +
                      ") need it: what all added fighters share is made again when one is added or removed, and "
                      "their packs (made by an older version) hold no copy of their pictures and name calls. Nothing "
                      "was changed: remove " +
                      (names.size() == 1 ? "that fighter" : "those fighters (all at once)") +
                      " first, or update them on the computer with the games and import them from a file");
    }
}

void run(const ImportOptions& o, const Progress& progress) {
    std::vector<std::string> fighters = named(o, progress, "import", false);
    fs::path folder = packs::absolute(o.out.empty() ? packs::default_folder() : o.out);
    fs::path game;
    try {
        auto file = FighterFile::open(o.file, o.file_name);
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
            games_needed(folder, leaving, progress);
            std::set<std::string> after = leaving; // (what shared/ is made for: the file's and the rest here)
            const auto here = packs::installed(folder);
            for (auto [k, p] : packs::loaded(here))
                if (by_code(p->code)) after.insert(p->code);
            memory_enough(after.size(), progress);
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

// import_character.py remove().
void run_remove(const ImportOptions& o, const Progress& progress) {
    std::vector<std::string> fighters = named(o, progress, "remove", false);
    fs::path out = packs::absolute(o.out.empty() ? packs::default_folder() : o.out);
    packs::recover(out);
    std::map<std::string, std::vector<fs::path>> here;
    std::vector<std::string> order; // (codes as installed() gives them)
    auto all = packs::installed(out);
    for (const packs::Pack& p : all) {
        if (!here.count(p.code)) order.push_back(p.code);
        here[p.code].push_back(p.path);
    }
    std::set<std::string> current;
    for (auto [k, p] : packs::loaded(all)) current.insert(p->code);
    std::vector<std::string> going;
    for (const std::string& f : fighters) {
        const Definition* d = definition(f);
        if (here.count(d->code)) {
            going.push_back(f);
        } else if (!o.all) {
            progress.text("Skipped " + std::string(d->full_name) + ": it is not added (no pack of " + d->code + " in " +
                          out.string() + ").");
            progress({"skipped", f, "it is not added"});
        }
    }
    if (going.empty()) {
        progress.text("No pack to remove in " + out.string() + ".");
        return;
    }
    std::set<std::string> gone;
    for (const std::string& f : going) gone.insert(definition(f)->code);
    std::vector<std::string> left;
    bool gone_shown = false; // (a fighter shared/ holds goes)
    for (const std::string& code : order)
        if (by_code(code) && current.count(code) && !gone.count(code)) left.push_back(code);
    for (const std::string& code : gone) gone_shown = gone_shown || (current.count(code) && by_code(code));
    const bool remake = !left.empty() && gone_shown && !o.no_shared;
    if (remake) {
        games_needed(out, gone, progress);
        memory_enough(left.size(), progress);
        try {
            shared::title_folder(o.game);
        } catch (const InputError& e) {
            progress.fail(std::string(e.what()) + "; nothing was removed");
        }
        progress({"step", "shared"});
        try {
            shared::make(o.game, out, [&](const std::string& line) { progress.text(line); },
                         [&](long long done, long long total) {
                             progress({"progress", std::to_string(done), std::to_string(total)});
                         },
                         [&] { progress.stop(); }, gone);
        } catch (const InputError& e) {
            progress.fail(std::string(e.what()) + "; nothing was removed");
        } catch (const OsError& e) {
            progress.fail(std::string(e.what()) + "; nothing was removed");
        }
    }
    // (from here on a stop waits for every pack named to go, as Python's signals.deferred: shared/ is made without
    // them now)
    bool changed = false;
    try {
        for (const std::string& f : going) {
            const Definition* d = definition(f);
            for (const fs::path& path : here[d->code]) {
                changed = true;
                try {
                    packs::remove(path);
                } catch (const OsError& e) {
                    progress.fail("cannot remove " + path.string() + ": " + e.what());
                }
                progress.text("Removed " + std::string(d->full_name) + " (" + path.string() + ").");
            }
            progress({"removed", f});
        }
        if (o.no_shared || !left.empty()) {
            progress.stop();
            return;
        }
        progress({"step", "shared"});
        try {
            packs::remove_shared(out);
        } catch (const OsError& e) {
            progress.fail("cannot remove " + (out / packs::kShared).string() + ": " + e.what());
        }
        progress.text("No added fighter is left: removed " + (out / packs::kShared).string() + ".");
    } catch (...) {
        // (stopped or failing with no fighter left, before shared/ went: it would show the removed fighters)
        if (changed && left.empty() && !o.no_shared) try {
                packs::remove_shared(out);
            } catch (const OsError&) {
            }
        throw;
    }
    progress.stop();
}

// import_character.py only_shared().
void run_only_shared(const ImportOptions& o, const Progress& progress) {
    std::vector<std::string> fighters = named(o, progress, "add", true);
    fs::path out = packs::absolute(o.out.empty() ? packs::default_folder() : o.out);
    packs::recover(out);
    games_needed(out, {}, progress);
    {
        size_t count = 0;
        const auto here = packs::installed(out);
        for (auto [k, p] : packs::loaded(here)) count += by_code(p->code) != nullptr;
        memory_enough(count, progress);
    }
    progress({"step", "shared"});
    try {
        shared::make(o.game, out, [&](const std::string& line) { progress.text(line); },
                     [&](long long done, long long total) {
                         progress({"progress", std::to_string(done), std::to_string(total)});
                     },
                     [&] { progress.stop(); });
    } catch (const InputError& e) {
        progress.fail(e.what());
    }
    std::set<std::string> shown;
    auto all = packs::installed(out);
    for (auto [k, p] : packs::loaded(all)) shown.insert(p->code);
    for (const std::string& f : fighters) {
        const Definition* d = definition(f);
        if (shown.count(d->code)) {
            progress({"added", f});
        } else {
            progress.text("Skipped " + std::string(d->full_name) + ": it is not added.");
            progress({"skipped", f, "it is not added"});
        }
    }
}

// A run as import_character.py's main() ends it: @done, or the exit code of a failure (its @error line said why).
int finish(const ImportOptions& options, const std::function<void(const Progress&)>& body) {
    Progress progress(options);
    try {
        body(progress);
    } catch (const Progress::Failed& f) {
        return f.code;
    } catch (const Stopped& s) {
        return 128 + s.signal;
    } catch (const OsError& e) {
        progress({"error", std::string("the importer failed: ") + os_error_name(e.error_number()) + ": " + e.what()});
        return 1;
    } catch (const std::exception& e) {
        progress({"error", std::string("the importer failed: ") + e.what()});
        return 1;
    }
    progress({"done"});
    return 0;
}

} // namespace

int remove_fighters(const ImportOptions& options) {
    return finish(options, [&](const Progress& p) { run_remove(options, p); });
}

int only_shared(const ImportOptions& options) {
    return finish(options, [&](const Progress& p) { run_only_shared(options, p); });
}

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

std::string describe_file(const fs::path& file, const fs::path& folder, const std::string& name) {
    return describe(file, packs::absolute(folder.empty() ? packs::default_folder() : folder), name);
}

} // namespace fighters
