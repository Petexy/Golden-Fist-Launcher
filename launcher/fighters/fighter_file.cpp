// A file of fighters, read and put into a characters folder as fighterfile.py does (see fighter_file.h).

#include "fighter_file.h"

#include "errors.h"
#include "i18n.h"
#include "pyjson.h"
#include "sha256.h"
#include "unicode.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>

namespace fighters {

namespace {

using launcher::i18n::tr;

constexpr uint64_t kMaxManifest = 32u << 20;
constexpr size_t kMaxFiles = 5000;
constexpr uint64_t kMaxFile = 200000000;
constexpr uint64_t kMaxPack = 500000000;
constexpr uint64_t kMaxIni = 64u << 10;
constexpr size_t kMaxName = 120;
constexpr uint64_t kMaxDirectory = 256u << 20;
constexpr size_t kChunk = 1 << 20;
constexpr const char* kManifest = "manifest.json";

std::string base_name(const fs::path& p) { return p.filename().string(); }

bool part_ok(std::string_view p) {          // fighterfile.PART
    auto edge = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                    c == '_' || c == '-'; };
    if (p.empty() || !edge(p.front()) || !edge(p.back())) return false;
    return std::all_of(p.begin(), p.end(), [&](char c) { return edge(c) || c == '.'; });
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

bool reserved(std::string_view p) {         // fighterfile.RESERVED (Windows' device names)
    std::string l = lower(std::string(p.substr(0, p.find('.'))));
    if (p.find('.') != std::string_view::npos && p.substr(p.find('.')).find('\n') != std::string_view::npos)
        return false;
    if (l == "con" || l == "prn" || l == "aux" || l == "nul") return true;
    return l.size() == 4 && (l.compare(0, 3, "com") == 0 || l.compare(0, 3, "lpt") == 0) && l[3] >= '0' && l[3] <= '9';
}

std::vector<std::string> split_on(std::string_view s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t at = s.find(sep, start);
        out.emplace_back(s.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
        if (at == std::string_view::npos) return out;
        start = at + 1;
    }
}

// fighterfile._unsafe: why `name` is no pack file's name, or "".
std::string unsafe(const std::string& name) {
    auto cps = unicode::decode(name);
    auto parts = split_on(name, '/');
    const size_t deepest = parts[0] == packs::kImproved ? 4 : 3; // (improved/parts/model/900.nud)
    if (!cps || cps->size() > kMaxName || parts.size() > deepest ||
        !std::all_of(parts.begin(), parts.end(), [](const std::string& p) { return part_ok(p); }) ||
        std::any_of(parts.begin(), parts.end(), [](const std::string& p) { return reserved(p); }))
        return "a file name no pack has";
    if (parts.size() > 1 && (lower(parts[0]) == "keys" || lower(parts[0]) == packs::kShared))
        return "a folder no pack has";
    return {};
}

// fighterfile._word: a short plain text of the manifest's.
bool word(const pyjson::Value* v, size_t longest = 32) {
    if (!v || !v->is_string()) return false;
    auto cps = unicode::decode(v->str());
    return cps && !cps->empty() && cps->size() <= longest && unicode::printable(*cps);
}

// Python's `value == n` of a manifest's value and a whole number.
bool equals(const pyjson::Value* v, int64_t n) {
    if (!v) return false;
    if (v->is_bool()) return (v->as_bool() ? 1 : 0) == n;
    if (v->is_int()) return v->count_below(INT64_MAX) && v->as_int() == n;     // (n: a pack format, never below 0)
    if (v->type() == pyjson::Value::Type::kFloat) return v->as_float() == static_cast<double>(n);
    return false;
}

bool hex64(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

std::string sha256_hex(const std::string& data) {
    auto d = launcher::sha256(data);
    return launcher::hex(d.data(), d.size());
}

// '%s: %s' % (name, error) of a READ_ERRORS one, as str(error) is
std::string read_error(const std::string& name, const zip::Error& e) { return name + ": " + e.what(); }

[[noreturn]] void rethrow_os(const zip::Error& e) { throw OsError(EIO, e.what()); }

bool read_kind(const zip::Error& e) {       // fighterfile.READ_ERRORS
    return e.type() != "OSError";
}

bool disk_full(int err) {
#ifdef EDQUOT
    if (err == EDQUOT) return true;
#endif
    return err == ENOSPC;
}

// _writing(folder): a full disk said in plain words.
[[noreturn]] void write_failed(int err, const fs::path& path, const fs::path& folder) {
    if (disk_full(err)) throw InputError(full_text(folder));
    throw os_error(err, path);
}

} // namespace

const std::pair<uint64_t, std::string>* FileFighter::file(const std::string& name) const {
    for (const auto& [n, v] : files)
        if (n == name) return &v;
    return nullptr;
}

FighterFile::~FighterFile() {
    archive_.reset();
    if (file_) std::fclose(file_);
}

Refused FighterFile::bad(const std::string& why) const {
    return Refused("bad", tr("worker.file_bad", "{file} is damaged, or was not made by Golden Fist Launcher ({why}). "
                                                "Copy it again, or export it again.",
                             {{"file", name_}, {"why", why}}));
}

Refused FighterFile::not_ours() const {
    return Refused("not_ours", tr("worker.file_not_ours", "{file} is no file of fighters that Golden Fist Launcher "
                                                          "exported.", {{"file", name_}}));
}

Refused FighterFile::unreadable(const zip::Error& error) const {
    if (zip::read_at(file_, 0, 4) == std::string("PK\3\4", 4))
        return bad(std::string(error.what()).empty() ? error.type() : error.type() + ": " + error.what());
    return not_ours();
}

std::unique_ptr<FighterFile> FighterFile::open(const fs::path& given, const std::string& name) {
    fs::path path = packs::absolute(given);
    const std::string shown = name.empty() ? path.string() : name;
    if (!packs::regular_file(path))
        throw Refused("missing", tr("worker.file_missing", "There is no file {path}.", {{"path", shown}}));
    std::unique_ptr<FighterFile> f(new FighterFile);
    f->path_ = path;
    f->name_ = name.empty() ? base_name(path) : name;
    // (an inherited file, the Android app's document, through its descriptor: packs::inherited)
    const int fd = packs::inherited(path);
    const int copy = fd >= 0 ? ::dup(fd) : -1;
    f->file_ = fd >= 0 ? (copy >= 0 ? ::fdopen(copy, "rb") : nullptr) : std::fopen(path.c_str(), "rb");
    if (fd >= 0 && !f->file_ && copy >= 0) ::close(copy);
    if (!f->file_)
        throw Refused("missing", tr("worker.file_unreadable", "{path} cannot be read ({why}).",
                                    {{"path", shown}, {"why", std::strerror(errno)}}));
    struct stat st;
    if (::fstat(fileno(f->file_), &st) != 0) throw os_error(errno, path);
    f->size_ = static_cast<uint64_t>(st.st_size);
    f->check_directory();
    try {
        f->archive_ = std::make_unique<zip::Archive>(f->file_);
    } catch (const zip::Error& e) {
        if (e.type() == "OSError") rethrow_os(e);
        throw f->unreadable(e);
    }
    for (const zip::Member& m : f->archive_->members()) {
        if (m.filename != m.orig_filename) throw f->bad("a file name no pack has");
        if (f->members_.count(m.filename)) throw f->bad("a file is in it twice");
        if (f->size_ < 30 || m.header_offset > f->size_ - 30) throw f->bad("a file in it starts outside it");
        unsigned kind = (m.external_attr >> 16) & 0170000;
        if ((!m.filename.empty() && m.filename.back() == '/') || (kind != 0 && kind != 0100000) || (m.flag_bits & 1) ||
            (m.compress_type != 0 && m.compress_type != 8))
            throw f->bad("it holds something that is no plain file");
        f->members_[m.filename] = &m;
    }
    f->read_manifest();
    return f;
}

void FighterFile::check_directory() {
    uint64_t tail_size = std::min<uint64_t>(size_, 22 + 0xFFFF);
    std::string tail = zip::read_at(file_, size_ - tail_size, static_cast<size_t>(tail_size));
    size_t at = tail.rfind(std::string("PK\5\6", 4));
    if (at == std::string::npos || tail.size() - at < 22) throw unreadable(zip::Error("EOFError", "it has no end"));
    auto u32 = [](const std::string& d, size_t i) {
        uint32_t v = 0;
        for (int k = 3; k >= 0; --k) v = v << 8 | static_cast<unsigned char>(d[i + k]);
        return v;
    };
    auto u64 = [&](const std::string& d, size_t i) { return u32(d, i) | static_cast<uint64_t>(u32(d, i + 4)) << 32; };
    uint64_t length = u32(tail, at + 12);
    int64_t locator = static_cast<int64_t>(size_ - tail_size + at) - 20;
    if (length == 0xFFFFFFFFull && locator >= 0) {
        std::string found = zip::read_at(file_, static_cast<uint64_t>(locator), 20);
        if (found.size() >= 16 && found.compare(0, 4, "PK\6\7", 4) == 0) {
            std::string record = zip::read_at(file_, std::min(u64(found, 8), size_), 56);
            if (record.size() == 56) length = u64(record, 40);
        }
    }
    if (length > std::min(kMaxDirectory, size_)) throw bad("its list of files is too long");
}

std::string FighterFile::read(const std::string& name, uint64_t limit) const {
    const zip::Member& info = *members_.at(name);
    if (info.file_size > limit) throw bad(name + " is too long");
    std::string data;
    try {
        auto r = archive_->open(info);
        data = r->read(static_cast<size_t>(info.file_size + 1));
    } catch (const zip::Error& e) {
        if (!read_kind(e)) rethrow_os(e);
        throw bad(read_error(name, e));
    }
    if (data.size() != info.file_size) throw bad(name + " is not as long as said");
    return data;
}

void FighterFile::read_manifest() {
    if (!members_.count(kManifest)) throw not_ours();
    std::string data = read(kManifest, kMaxManifest);
    std::optional<pyjson::Value> parsed;
    if (unicode::decode(data)) parsed = pyjson::loads(data);
    if (!parsed) throw bad("its list cannot be read");
    const pyjson::Value& m = *parsed;
    const pyjson::Value* kind = m.is_object() ? m.get("kind") : nullptr;
    if (!m.is_object() || !kind || !kind->is_string() || kind->str() != kKind) throw not_ours();
    const pyjson::Value *version = m.get("version"), *pack_format = m.get("pack_format");
    if (!version || !version->count_below(int64_t(1) << 31) || !pack_format ||
        !pack_format->count_below(int64_t(1) << 31))
        throw bad("its list names no version");
    if (version->as_int() > kVersion || pack_format->as_int() > packs::kPackFormat)
#if defined(__ANDROID__)
        throw Refused("newer", tr("worker.file_newer_android", "{file} was exported by a newer Golden Fist Launcher: "
                                                               "update the app on this phone first.",
                                  {{"file", name_}}));
#else
        throw Refused("newer", tr("worker.file_newer", "{file} was exported by a newer Golden Fist Launcher: update "
                                                       "the launcher on this computer first.",
                                  {{"file", name_}}));
#endif
    if (pack_format->as_int() < packs::kPackFormat)
        throw Refused("older", tr("worker.file_older", "{file} was exported by an older Golden Fist Launcher, and "
                                                       "its fighters no longer work. On the computer with the "
                                                       "games, update the launcher and the fighters and export "
                                                       "them again.", {{"file", name_}}));
    if (word(m.get("launcher"))) launcher_ = m.get("launcher")->str();
    if (word(m.get("date"))) date_ = m.get("date")->str();
    const pyjson::Value* listed = m.get("fighters");
    if (!listed || !listed->is_array() || listed->items().empty() ||
        listed->items().size() > static_cast<size_t>(packs::kMaxFighters))
        throw bad("it lists no fighters");
    for (const pyjson::Value& entry : listed->items()) fighters_.push_back(fighter(entry, pack_format->as_int()));
    std::set<std::string> codes;
    std::set<int> places;
    for (const FileFighter& f : fighters_) codes.insert(f.code);
    if (codes.size() != fighters_.size()) throw bad("two of its fighters have the same code");
    for (const FileFighter& f : fighters_) places.insert(f.place);
    if (places.size() != fighters_.size()) throw bad("two of its fighters have the same place");
    std::set<std::string> expected = {kManifest};
    for (const FileFighter& f : fighters_)
        for (const auto& [name, listed_file] : f.files) {
            std::string member = "packs/" + f.code + "/" + name;
            expected.insert(member);
            auto it = members_.find(member);
            if (it == members_.end()) throw bad(member + " is missing");
            if (it->second->file_size != listed_file.first) throw bad(member + " is not as long as said");
        }
    if (expected.size() != members_.size()) throw bad("it holds files its list does not name");
    for (const FileFighter& f : fighters_) check_ini(f);
}

FileFighter FighterFile::fighter(const pyjson::Value& entry, int64_t pack_format) const {
    const pyjson::Value* code_v = entry.is_object() ? entry.get("code") : nullptr;
    if (!code_v || !code_v->is_string() || code_v->str().size() != 3 ||
        !std::all_of(code_v->str().begin(), code_v->str().end(), [](char c) { return c >= 'a' && c <= 'z'; }) ||
        reserved(code_v->str()))
        throw bad("a fighter without a code");
    FileFighter f;
    f.code = code_v->str();
    const pyjson::Value* files = entry.get("files");
    const pyjson::Value *place = entry.get("place"), *revision = entry.get("revision");
    if (!place || !place->count_below(packs::kMaxFighters) || !revision || !revision->count_below(int64_t(1) << 31) ||
        !equals(entry.get("format"), pack_format) || !word(entry.get("donor")))
        throw bad(f.code + ": no place, revision or donor");
    if (!files || !files->is_object() || files->members().empty() || files->members().size() > kMaxFiles)
        throw bad(f.code + ": no files, or too many");
    std::set<std::string> lowered, folders;
    for (const auto& [name, listed] : files->members()) {
        std::string why = unsafe(name);
        if (why.empty() &&
            !(listed.is_array() && listed.items().size() == 2 && listed.items()[0].count_below(kMaxFile + 1) &&
              listed.items()[1].is_string() && hex64(listed.items()[1].str())))
            why = "a file too long, or without its check sum";
        if (why.empty() && lowered.count(lower(name))) why = "two names that differ in case only";
        if (!why.empty()) throw bad(f.code + ": " + why);
        lowered.insert(lower(name));
        auto parts = split_on(lower(name), '/');
        std::string folder;
        for (size_t n = 0; n + 1 < parts.size(); ++n) {
            folder += (n ? "/" : "") + parts[n];
            folders.insert(folder);
        }
        f.files.emplace_back(name, std::make_pair(static_cast<uint64_t>(listed.items()[0].as_int()),
                                                  listed.items()[1].str()));
    }
    for (const std::string& l : lowered)
        if (folders.count(l)) throw bad(f.code + ": a file and a folder of one name");
    for (const auto& [n, v] : f.files) f.size += v.first;
    if (f.size > kMaxPack) throw bad(f.code + ": too much data");
    std::string missing;
    for (const char* end : packs::kFiles)
        if (missing.empty() && !f.file(f.code + end)) missing = f.code + end;
    if (!f.file("character.ini") || !missing.empty())
        throw bad(f.code + ": " + (missing.empty() ? std::string("character.ini") : missing) + " is missing");
    f.definition = by_code(f.code);
    f.name = f.definition ? f.definition->name : "";
    std::optional<pyjson::Value> shown;
    if (f.definition) shown = pyjson::Value::string(display_of(*f.definition));
    else if (const pyjson::Value* display = entry.get("display")) shown = *display;
    f.display = shown && word(&*shown, 40) ? shown->str() : f.code;
    f.place = static_cast<int>(place->as_int());
    f.donor = entry.get("donor")->str();
    f.revision = revision->as_int();
    if (word(entry.get("look"))) f.look = entry.get("look")->str();
    const pyjson::Value* outfits = entry.get("outfits");
    f.outfits = outfits && outfits->count_below(100) ? static_cast<int>(outfits->as_int()) : 0;
    f.stand_in = word(entry.get("stand_in"));
    const pyjson::Value* ws = entry.get("without_subtitles");
    f.without_subtitles = ws && ws->is_bool() && ws->as_bool();
    const pyjson::Value* languages = entry.get("subtitle_languages");
    if (languages && languages->is_array()) {
        f.subtitle_languages.emplace();
        for (const pyjson::Value& x : languages->items())
            if (word(&x)) f.subtitle_languages->push_back(x.str());
    }
    return f;
}

void FighterFile::check_ini(const FileFighter& f) const {
    std::string data = read("packs/" + f.code + "/character.ini", kMaxIni);
    auto values = packs::ini_values(packs::decode_replace(data));
    if (sha256_hex(data) != f.file("character.ini")->second) throw bad(f.code + ": character.ini is not as exported");
    auto get = [&](const char* key) -> std::optional<std::string> {
        auto it = values.find(key);
        return it == values.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    if (get("code") != f.code || get("donor") != f.donor || packs::number(values, "slot") != f.place ||
        packs::number(values, "format") != packs::kPackFormat || packs::number(values, "revision") != f.revision)
        throw bad(f.code + ": character.ini is another fighter's");
}

void FighterFile::unpack_into(const FileFighter& f, const fs::path& part, const std::function<void(uint64_t)>& tick,
                              const std::function<void()>& stop) const {
    std::vector<std::string> names;
    for (const auto& [n, v] : f.files) names.push_back(n);
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        bool ai = a == "character.ini", bi = b == "character.ini";
        return ai != bi ? bi : a < b;
    });
    for (const std::string& name : names) {
        auto [left, digest] = *f.file(name);
        fs::path path = part;
        for (const std::string& p : split_on(name, '/')) path /= p;
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        if (ec) throw os_error(ec, path.parent_path());
        std::FILE* out = std::fopen(path.c_str(), "wbx");
        if (!out) throw os_error(errno, path);
        struct Closer {
            std::FILE* f;
            ~Closer() {
                if (f) std::fclose(f);
            }
        } closer{out};
        launcher::Sha256 h;
        std::unique_ptr<zip::Reader> member;
        try {
            member = archive_->open(*members_.at("packs/" + f.code + "/" + name));
        } catch (const zip::Error& e) {
            if (!read_kind(e)) rethrow_os(e);
            throw bad(read_error(name, e));
        }
        while (true) {
            stop();
            std::string data;
            try {
                data = member->read(static_cast<size_t>(std::min<uint64_t>(kChunk, left + 1)));
            } catch (const zip::Error& e) {
                if (!read_kind(e)) rethrow_os(e);
                throw bad(read_error(name, e));
            }
            if (data.empty()) break;
            if (data.size() > left) throw bad(name + " is longer than said");
            h.update(data.data(), data.size());
            if (std::fwrite(data.data(), 1, data.size(), out) != data.size()) write_failed(errno, path, part.parent_path());
            left -= data.size();
            tick(data.size());
        }
        if (std::fflush(out) != 0) write_failed(errno, path, part.parent_path());
        if (std::fclose(out) != 0) {
            closer.f = nullptr;
            write_failed(errno, path, part.parent_path());
        }
        closer.f = nullptr;
        auto d = h.finish();
        if (left || launcher::hex(d.data(), d.size()) != digest) throw bad(f.code + "/" + name + " is not as exported");
    }
}

// ---------------------------------------------------------------------------------------------------- where they go

bool outdated_here(const FileFighter& f) { return f.definition && f.revision < f.definition->revision; }

Plan plan(const FighterFile& file, const fs::path& folder, const std::vector<std::string>* names) {
    auto all = packs::installed(folder);
    std::map<std::string, int64_t> here;
    for (const packs::Pack& p : all)
        if (p.valid && (p.current || p.newer))
            here[p.code] = std::max(here.count(p.code) ? here[p.code] : 0, p.current ? p.revision : int64_t(1) << 31);
    std::map<int64_t, std::set<std::string>> holders;
    for (auto [k, p] : packs::placed(all)) holders[k].insert(p->code);
    for (const packs::Pack& p : all)
        if (p.valid && p.slot) holders[*p.slot].insert(p.code);
    Plan out;
    std::vector<const FileFighter*> going;      // (in the file's order)
    auto is_going = [&](const std::string& code) {
        return std::any_of(going.begin(), going.end(), [&](const FileFighter* f) { return f->code == code; });
    };
    for (const FileFighter& f : file.fighters()) {
        if (names && std::find(names->begin(), names->end(), f.name) == names->end()) continue;
        const Definition* d = f.definition;
        bool has_sources = d != nullptr;
        if (d)
            for (const std::string& p : source_pictures(*d))
                if (!f.file(std::string(packs::kSource) + "/" + source_name(p))) has_sources = false;
        auto here_rev = here.count(f.code) ? here[f.code] : 0;
        if (!d || f.revision > d->revision) {
#if defined(__ANDROID__)
            out.refused[f.code] = {"launcher_older",
                                   tr("worker.file_launcher_older_android", "This launcher does not know this version "
                                                                            "of {name} yet: update the app on this "
                                                                            "phone first.", {{"name", f.display}})};
#else
            out.refused[f.code] = {"launcher_older",
                                   tr("worker.file_launcher_older", "This launcher does not know this version of {name} "
                                                                    "yet: update Golden Fist Launcher on this computer "
                                                                    "first.", {{"name", f.display}})};
#endif
        } else if (!has_sources) {
            out.refused[f.code] = {"older", tr("worker.file_fighter_older", "{name} in this file is too old. On the "
                                                                            "computer with the games, update it and "
                                                                            "export it again.", {{"name", f.display}})};
        } else if (here_rev > f.revision) {
            out.refused[f.code] = {"newer_here", tr("worker.file_newer_here", "{name} here is newer than the one in "
                                                                              "the file.", {{"name", f.display}})};
        } else {
            try {
                packs::target_of(folder, *d);
                going.push_back(&f);
            } catch (const InputError& e) {
                out.refused[f.code] = {"link", e.what()};
            }
        }
    }
    while (true) {
        std::vector<std::pair<const FileFighter*, std::string>> stuck;
        for (const FileFighter* f : going) {
            std::string other;
            auto it = holders.find(f->place);
            if (it != holders.end())
                for (const std::string& code : it->second)        // (the smallest, as min() takes it)
                    if (!is_going(code) && code != f->code) {
                        other = code;
                        break;
                    }
            if (!other.empty()) stuck.emplace_back(f, other);
        }
        if (stuck.empty()) break;
        for (auto& [f, other] : stuck) {
            const Definition* od = by_code(other);
            std::string shown = od ? display_of(*od) : other;
            out.refused[f->code] = {"place", tr("worker.file_place", "{other} has the place that the files of {name} "
                                                                     "are made for. Remove {other}, import {name}, then "
                                                                     "add {other} again.",
                                                {{"other", shown}, {"name", f->display}})};
            going.erase(std::find(going.begin(), going.end(), f));
        }
    }
    // those that change places with each other: one group
    std::map<std::string, std::shared_ptr<std::set<std::string>>> group;
    for (const FileFighter* f : going) group[f->code] = std::make_shared<std::set<std::string>>(std::set{f->code});
    for (const FileFighter* f : going) {
        auto it = holders.find(f->place);
        if (it == holders.end()) continue;
        for (const std::string& other : it->second) {
            if (other == f->code || !group.count(other)) continue;
            if (group[other] != group[f->code]) {
                auto merged = group[f->code];
                merged->insert(group[other]->begin(), group[other]->end());
                for (const std::string& c : *merged) group[c] = merged;
            }
        }
    }
    std::vector<const FileFighter*> by_place = going;
    std::stable_sort(by_place.begin(), by_place.end(), [](auto* a, auto* b) { return a->place < b->place; });
    std::set<std::string> done;
    for (const FileFighter* f : by_place) {
        if (done.count(f->code)) continue;
        std::vector<const FileFighter*> g;
        for (const std::string& c : *group[f->code]) {
            done.insert(c);
            for (const FileFighter* x : going)
                if (x->code == c) g.push_back(x);
        }
        std::stable_sort(g.begin(), g.end(), [](auto* a, auto* b) { return a->place < b->place; });
        out.groups.push_back(std::move(g));
    }
    return out;
}

void put(const FighterFile& file, const fs::path& folder, const std::vector<const FileFighter*>& group,
         const std::function<void(uint64_t, uint64_t)>& tick, const std::function<void()>& stop) {
    uint64_t total = 0, done = 0;
    for (const FileFighter* f : group) total += f->size;
    std::vector<fs::path> targets, parts;
    for (const FileFighter* f : group) targets.push_back(packs::target_of(folder, *f->definition));
    for (size_t i = 0; i < group.size(); ++i) parts.push_back(packs::make_room(targets[i], group[i]->display));
    try {
        try {
            for (size_t i = 0; i < group.size(); ++i)
                file.unpack_into(*group[i], parts[i], [&](uint64_t n) {
                    done += n;
                    tick(done, total);
                }, stop);
        } catch (const OsError& e) {
            // (_writing(folder) around all of it: a full disk while a folder or file is made, too)
            if (disk_full(e.error_number())) throw InputError(full_text(folder));
            throw;
        }
    } catch (...) {
        for (const fs::path& part : parts) {
            std::error_code ec;
            fs::remove_all(part, ec);
        }
        throw;
    }
    packs::put_in_place(targets);
}

uint64_t room_needed(const Plan& p, bool shared) {
    uint64_t n = shared ? kSharedRoom : 0;
    for (const auto& g : p.groups)
        for (const FileFighter* f : g) n += f->size;
    return n;
}

std::string size_text(uint64_t size) {
    char buf[64];
    if (size >= 1000000000ull) std::snprintf(buf, sizeof buf, "%.1f GB", size / 1e9);
    else std::snprintf(buf, sizeof buf, "%d MB", std::max(1, static_cast<int>(std::nearbyint(size / 1e6))));
    return buf;
}

std::string full_text(const fs::path& folder, std::optional<uint64_t> size) {
    if (!size)
        return tr("worker.file_disk_full", "There is no room left in {folder}: make some and try again.",
                  {{"folder", folder.string()}});
    return tr("worker.file_no_room", "{folder} needs {size} of free space for this: make room and try again.",
              {{"folder", folder.string()}, {"size", size_text(*size)}});
}

namespace {

// fighterfile._names_of: the files of a pack folder (relative, '/'), those no pack file is named as left out.
std::vector<std::string> names_of(const fs::path& path) {
    std::vector<std::string> names;
    std::function<void(const fs::path&, const std::string&)> walk = [&](const fs::path& dir, const std::string& rel) {
        std::vector<std::string> files, folders;
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            std::string n = it->path().filename().string();
            if (it->is_directory(e2)) {
                if (!it->is_symlink(e2)) folders.push_back(n);
            } else {
                files.push_back(n);
            }
        }
        std::sort(folders.begin(), folders.end());
        std::sort(files.begin(), files.end());
        for (const std::string& n : files) {
            std::string r = rel.empty() ? n : rel + "/" + n;
            std::error_code e3;
            if (unsafe(r).empty() && fs::is_regular_file(dir / n, e3)) names.push_back(r);
        }
        for (const std::string& n : folders) walk(dir / n, rel.empty() ? n : rel + "/" + n);
    };
    walk(path, "");
    return names;
}

} // namespace

bool same(const FileFighter& f, const fs::path& path) {
    auto names = names_of(path);
    std::vector<std::string> theirs;
    for (const auto& [n, v] : f.files) theirs.push_back(n);
    std::sort(names.begin(), names.end());
    std::sort(theirs.begin(), theirs.end());
    if (names != theirs) return false;
    std::ifstream ini(path / "character.ini", std::ios::binary);
    if (!ini) return false;
    std::string data((std::istreambuf_iterator<char>(ini)), std::istreambuf_iterator<char>());
    if (sha256_hex(data) != f.file("character.ini")->second) return false;
    for (const std::string& n : names) {
        std::error_code ec;
        fs::path p = path;
        for (const std::string& part : split_on(n, '/')) p /= part;
        auto size = fs::file_size(p, ec);
        if (ec || size != f.file(n)->first) return false;
    }
    return true;
}

std::string describe(const fs::path& path, const fs::path& folder, const std::string& name) {
    using pyjson::Value;
    Value out = Value::object();
    out.set("path", Value::string(packs::absolute(path).string()));
    out.set("error", Value());
    out.set("kind", Value());
    out.set("size", Value());
    out.set("launcher", Value());
    out.set("date", Value());
    auto free = packs::free_space(folder);
    out.set("free", free ? Value::integer(static_cast<int64_t>(*free)) : Value());
    out.set("shared_room", Value::integer(static_cast<int64_t>(kSharedRoom)));
    out.set("fighters", Value::array());
    try {
        auto file = FighterFile::open(path, name);
        out.set("size", Value::integer(static_cast<int64_t>(file->size())));
        out.set("launcher", file->launcher() ? Value::string(*file->launcher()) : Value());
        out.set("date", file->date() ? Value::string(*file->date()) : Value());
        Plan p = plan(*file, folder);
        auto all = packs::installed(folder);
        std::map<std::string, const packs::Pack*> here_packs;
        for (auto [k, pk] : packs::loaded(all)) here_packs[pk->code] = pk;
        std::vector<const FileFighter*> sorted;
        for (const FileFighter& f : file->fighters()) sorted.push_back(&f);
        std::stable_sort(sorted.begin(), sorted.end(), [](auto* a, auto* b) { return a->place < b->place; });
        Value list = Value::array();
        for (const FileFighter* f : sorted) {
            const packs::Pack* here = here_packs.count(f->code) ? here_packs[f->code] : nullptr;
            auto r = p.refused.find(f->code);
            bool can = r == p.refused.end();
            Value e = Value::object();
            e.set("name", Value::string(f->name.empty() ? f->code : f->name));
            e.set("display", Value::string(f->display));
            e.set("code", Value::string(f->code));
            e.set("size", Value::integer(static_cast<int64_t>(f->size)));
            e.set("outfits", Value::integer(f->outfits));
            e.set("can", Value::boolean(can));
            e.set("kind", can ? Value() : Value::string(r->second.first));
            e.set("why", can ? Value() : Value::string(r->second.second));
            e.set("older", Value::boolean(outdated_here(*f)));
            e.set("without_subtitles", Value::boolean(f->without_subtitles));
            e.set("stand_in", Value::boolean(f->stand_in));
            e.set("installed", Value::boolean(here != nullptr));
            e.set("same", Value::boolean(here != nullptr && same(*f, here->path)));
            bool better = false;
            if (can) {
                if (!here) better = true;
                else {
                    auto mine = std::make_tuple(f->revision, !f->without_subtitles, !f->stand_in);
                    auto theirs = std::make_tuple(here->revision, !here->without_subtitles, here->stand_in.empty());
                    better = mine > theirs;
                }
            }
            e.set("better", Value::boolean(better));
            list.push(std::move(e));
        }
        out.set("fighters", std::move(list));
    } catch (const Refused& error) {
        out.set("error", Value::string(error.what()));
        out.set("kind", Value::string(error.kind()));
    }
    return pyjson::dumps(out);
}

} // namespace fighters
