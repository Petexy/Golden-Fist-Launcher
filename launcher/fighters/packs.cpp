// Character packs in a characters folder, as pack.py handles them (see packs.h).

#include "packs.h"

#include "errors.h"
#include "pyjson.h"
#include "sha256.h"
#include "unicode.h"

#include <sys/stat.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace fighters {

std::string OsError::strerror() const { return std::strerror(errno_); }

OsError os_error(int err, const std::filesystem::path& path, const std::filesystem::path& other) {
    std::string what = "[Errno " + std::to_string(err) + "] " + std::strerror(err);
    if (!path.empty()) what += ": " + pyjson::str_repr(path.string());
    if (!other.empty()) what += " -> " + pyjson::str_repr(other.string());
    return OsError(err, what);
}

OsError os_error(const std::error_code& ec, const std::filesystem::path& path, const std::filesystem::path& other) {
    return os_error(ec.value(), path, other);
}

} // namespace fighters

namespace fighters::packs {

namespace {

constexpr int kFirstId = 64, kFirstVirtualRow = 69;
constexpr int kDirectRows[] = {58, 64, 61, 62, 65};

struct Cell {
    int column, grid_row;
    const char* anchor;
    int columns;
};

const std::vector<Cell>& cells() {          // pack.CELLS, then ROW_CELLS
    static const std::vector<Cell> all = [] {
        std::vector<Cell> v = {{19, 0, "edd", 0}, {2, 0, "bru", 0},   {20, 0, "lee", 0}, {1, 0, "rav", 0},
                               {21, 0, "lei", 0}, {0, 0, "rog", 0},   {22, 0, "kum", 0}, {23, 0, "kum", 1},
                               {-1, 0, "rog", -1}, {23, 1, "kum", 1}, {-1, 1, "rog", -1}, {23, 2, "pan", 1},
                               {-1, 2, "mok", -1}, {24, 1, "kum", 2}, {-2, 1, "rog", -2}, {24, 2, "pan", 2},
                               {-2, 2, "mok", -2}, {24, 0, "kum", 2}, {-2, 0, "rog", -2}};
        for (int right = 12, left = 10; right < 25; ++right, --left) {
            v.push_back({right, -1, "kum", right - 22});
            v.push_back({left, -1, "rog", left});
        }
        return v;
    }();
    return all;
}

std::string read_file(const fs::path& path, bool* ok = nullptr) {
    std::ifstream in(path, std::ios::binary);
    if (ok) *ok = static_cast<bool>(in);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

bool is_dir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}
bool is_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}
bool is_link(const fs::path& p) {
    std::error_code ec;
    return fs::is_symlink(p, ec);
}

std::string strip(std::string_view s) {     // str.strip(' \t\r')
    size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string_view::npos) return {};
    size_t b = s.find_last_not_of(" \t\r");
    return std::string(s.substr(a, b - a + 1));
}

bool code_like(const std::string& s) {      // pack.CODE.fullmatch: [a-z]{3}
    return s.size() == 3 && std::all_of(s.begin(), s.end(), [](char c) { return c >= 'a' && c <= 'z'; });
}

void replace_path(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::rename(from, to, ec);
    if (ec) throw os_error(ec, from, to);
}

} // namespace

Place place(int k) {
    Place p;
    p.id = kFirstId + k;
    p.row = k < 5 ? kDirectRows[k] : kFirstVirtualRow + k - 5;
    if (k >= 0 && static_cast<size_t>(k) < cells().size()) {
        const Cell& c = cells()[static_cast<size_t>(k)];
        p.has_cell = true;
        p.column = c.column;
        p.grid_row = c.grid_row;
        p.anchor = c.anchor;
        p.columns = c.columns;
    }
    return p;
}

int cell_count() { return 19; }

bool needs_new_row(const std::vector<int>& slots) {
    return std::any_of(slots.begin(), slots.end(), [](int k) { return k >= cell_count(); });
}

fs::path absolute(const fs::path& path) {
    std::string s = path.string();
    if (s == "~" || s.rfind("~/", 0) == 0) {
        const char* home = std::getenv("HOME");
        if (home && *home) s = std::string(home) + s.substr(1);
    }
    std::error_code ec;
    fs::path abs = fs::absolute(s, ec);
    return (ec ? fs::path(s) : abs).lexically_normal();
}

fs::path default_folder() {
    if (const char* c = std::getenv("TTT2_CHARACTERS"); c && *c) return c;
    if (const char* d = std::getenv("TTT2_DATA_DIR"); d && *d) return packs::absolute(d) / "characters";
    const char* x = std::getenv("XDG_DATA_HOME");
    fs::path base = x && *x ? fs::path(x) : packs::absolute("~/.local/share");
    return base / "ttt2" / "characters";
}

std::string decode_replace(std::string_view bytes) {
    // (Python's error handler: each byte that starts no valid sequence, or the valid start of one that breaks off,
    // becomes U+FFFD)
    std::string out;
    size_t i = 0;
    const auto* p = reinterpret_cast<const unsigned char*>(bytes.data());
    while (i < bytes.size()) {
        unsigned char b = p[i];
        if (b < 0x80) {
            out.push_back(static_cast<char>(b));
            ++i;
            continue;
        }
        int more = 0;
        unsigned char lo = 0x80, hi = 0xBF;
        if (b >= 0xC2 && b <= 0xDF) more = 1;
        else if (b == 0xE0) more = 2, lo = 0xA0;
        else if (b >= 0xE1 && b <= 0xEC) more = 2;
        else if (b == 0xED) more = 2, hi = 0x9F;
        else if (b >= 0xEE && b <= 0xEF) more = 2;
        else if (b == 0xF0) more = 3, lo = 0x90;
        else if (b >= 0xF1 && b <= 0xF3) more = 3;
        else if (b == 0xF4) more = 3, hi = 0x8F;
        if (!more) {
            out += "\xEF\xBF\xBD";
            ++i;
            continue;
        }
        size_t k = 1;
        for (; k <= static_cast<size_t>(more); ++k) {
            if (i + k >= bytes.size()) break;
            unsigned char c = p[i + k];
            if (k == 1 ? (c < lo || c > hi) : (c & 0xC0) != 0x80) break;
        }
        if (k > static_cast<size_t>(more)) {
            out.append(bytes.substr(i, k));
            i += k;
        } else {
            out += "\xEF\xBF\xBD";
            i += k;
        }
    }
    return out;
}

std::map<std::string, std::string> ini_values(std::string_view text) {
    std::map<std::string, std::string> out;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        std::string_view line = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        line = line.substr(0, line.find('#'));
        size_t eq = line.find('=');
        if (eq != std::string_view::npos) out[strip(line.substr(0, eq))] = strip(line.substr(eq + 1));
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return out;
}

std::map<std::string, std::string> read_ini(const fs::path& path) {
    bool ok;
    std::string data = read_file(path, &ok);
    if (!ok) throw os_error(errno ? errno : EIO, path);
    return ini_values(decode_replace(data));
}

std::optional<int64_t> number(const std::map<std::string, std::string>& values, const std::string& key) {
    auto it = values.find(key);
    if (it == values.end()) return std::nullopt;
    const std::string& s = it->second;
    if (s.empty() || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    size_t nz = s.find_first_not_of('0');
    if (nz == std::string::npos) return 0;
    if (s.size() - nz > 10) return std::nullopt;
    int64_t v = std::stoll(s.substr(nz));
    return v < (int64_t(1) << 31) ? std::optional<int64_t>(v) : std::nullopt;
}

std::vector<std::string> split(std::string_view text) {
    std::vector<std::string> out;
    auto cps = unicode::decode(text);
    if (!cps) return out;
    std::u32string word;
    for (char32_t c : *cps) {
        if (unicode::space(c)) {
            if (!word.empty()) out.push_back(unicode::encode(word)), word.clear();
        } else {
            word.push_back(c);
        }
    }
    if (!word.empty()) out.push_back(unicode::encode(word));
    return out;
}

std::vector<Pack> installed(const fs::path& folder) {
    std::vector<Pack> out;
    if (!is_dir(folder)) return out;
    std::vector<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        names.push_back(it->path().filename().string());
    if (ec) throw os_error(ec, folder);
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
        fs::path path = folder / name, ini = path / "character.ini";
        if (name[0] == '.' || !is_dir(path) || !is_file(ini)) continue;
        auto v = read_ini(ini);
        auto get = [&](const char* key) {
            auto it = v.find(key);
            return it == v.end() ? std::string() : it->second;
        };
        Pack p;
        p.path = path;
        p.code = get("code");
        p.donor = get("donor");
        p.slot = number(v, "slot");
        if (v.count("format")) p.format = number(v, "format").value_or(0);
        else p.format = is_dir(path / "keys") ? 0 : 1;
        p.revision = number(v, "revision").value_or(0);
        p.stand_in = get("stand_in");
        p.without_subtitles = get("without_subtitles") == "1";
        if (v.count("subtitle_languages")) p.subtitle_languages = split(v["subtitle_languages"]);
        p.look = get("look");
        p.outfits = static_cast<int>(split(get("outfits")).size());
        p.valid = code_like(p.code) && !p.donor.empty();
        p.current = p.valid && p.format == kPackFormat;
        p.newer = p.valid && p.format > kPackFormat;
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<std::pair<int, const Pack*>> placed(const std::vector<Pack>& packs) {
    std::map<int, const Pack*> at;
    for (const Pack& p : packs)
        if (p.valid && p.slot && *p.slot < kMaxFighters && !at.count(static_cast<int>(*p.slot)))
            at[static_cast<int>(*p.slot)] = &p;
    for (const Pack& p : packs) {
        if (!p.valid) continue;
        bool there = false;
        for (auto& [k, q] : at) there |= q == &p;
        if (there) continue;
        for (int k = 0; k < kMaxFighters; ++k)
            if (!at.count(k)) {
                at[k] = &p;
                break;
            }
    }
    return {at.begin(), at.end()};
}

std::vector<std::pair<int, const Pack*>> loaded(const std::vector<Pack>& packs) {
    std::vector<std::pair<int, const Pack*>> out;
    std::set<std::string> codes;
    for (auto [k, p] : placed(packs))
        if (p->current && codes.insert(p->code).second) out.emplace_back(k, p);
    return out;
}

std::pair<fs::path, fs::path> working(const fs::path& target) {
    fs::path parent = target.parent_path();
    std::string name = target.filename().string();
    return {parent / ("." + name + ".part"), parent / ("." + name + ".old")};
}

bool lexists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

void delete_path(const fs::path& path) {
    std::error_code ec;
    if (is_link(path) || is_file(path)) {
        if (!fs::remove(path, ec) && ec) throw os_error(ec, path);
        return;
    }
    if (!is_dir(path)) return;
    fs::remove_all(path, ec);
    if (!ec) return;
    // (read-only folders in it: made writable, then again)
    for (fs::recursive_directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_directory(e2) && !it->is_symlink(e2))
            fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, e2);
    }
    std::error_code e3;
    fs::permissions(path, fs::perms::owner_all, fs::perm_options::add, e3);
    ec.clear();
    fs::remove_all(path, ec);
    if (ec) throw os_error(ec, path);
}

void delete_pack(const fs::path& path) {
    fs::path ini = path / "character.ini";
    if (is_dir(path) && !is_link(path) && lexists(ini)) {
        std::error_code ec;
        if (!fs::remove(ini, ec) && ec) {
            fs::permissions(path, fs::perms::owner_all, fs::perm_options::add, ec);
            ec.clear();
            if (!fs::remove(ini, ec) && ec) throw os_error(ec, ini);
        }
    }
    delete_path(path);
}

int inherited(const fs::path& path) {
    constexpr std::string_view kPrefix = "/proc/self/fd/";
    const std::string text = path.string();
    if (text.rfind(kPrefix, 0) != 0 || text.size() == kPrefix.size()) return -1;
    char* end = nullptr;
    const long fd = std::strtol(text.c_str() + kPrefix.size(), &end, 10);
    if (end == nullptr || *end != '\0' || fd < 0 || fd > 1 << 20) return -1;
    return static_cast<int>(fd);
}

bool regular_file(const fs::path& path) {
    if (const int fd = inherited(path); fd >= 0) {
        struct stat st {};
        return ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
    }
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

void remove(const fs::path& path) {
    if (is_link(path)) {
        std::error_code ec;
        if (!fs::remove(path, ec) && ec) throw os_error(ec, path);
    } else {
        delete_pack(path);
    }
    for (const fs::path& left : {working(path).first, working(path).second}) try {
            delete_pack(left);
        } catch (const OsError& e) {
            std::fprintf(stderr, "import_character: warning: cannot delete %s (%s): delete it yourself (it may need "
                         "root); the game and the importer ignore it until then, but a new pack of that fighter "
                         "cannot be written\n", left.c_str(), e.strerror().c_str());
        }
}

void remove_shared(const fs::path& folder) {
    for (const char* end : {"", ".part", ".old"}) delete_path(folder / (std::string(kShared) + end));
}

std::optional<std::map<std::string, std::pair<long long, std::string>>> read_made_for(const fs::path& folder) {
    bool ok = false;
    std::string text = read_file(folder / kShared / kMadeFor, &ok);
    if (!ok) return std::nullopt;
    // (json.load of UTF-8 text: undecodable text is a ValueError, as is anything but {"fighters": [{code, place,
    // stamp}, ...]} that Python's f['code'] etc. would fail on: KeyError, TypeError)
    auto doc = pyjson::loads(text);
    if (!doc || !doc->is_object()) return std::nullopt;
    const pyjson::Value* listed = doc->get("fighters");
    if (!listed || !listed->is_array()) return std::nullopt;
    std::map<std::string, std::pair<long long, std::string>> out;
    for (const pyjson::Value& f : listed->items()) {
        if (!f.is_object()) return std::nullopt;
        const pyjson::Value *code = f.get("code"), *place = f.get("place"), *stamp = f.get("stamp");
        if (!code || !place || !stamp || !code->is_string()) return std::nullopt;
        // (a place that is no whole number, a stamp that is no string: never equal to a pack's (place, stamp))
        out[code->str()] = {place->is_int() ? place->as_int() : -1, stamp->is_string() ? stamp->str() : std::string("\n")};
    }
    return out;
}

std::set<std::string> unshared(const fs::path& folder, const std::vector<Pack>& packs) {
    auto current = loaded(packs);
    std::set<std::string> out;
    if (auto listed = read_made_for(folder)) {
        for (auto [k, p] : current) {
            auto it = listed->find(p->code);
            if (it == listed->end() || it->second != std::make_pair<long long, std::string>(k, shared_stamp(p->path)))
                out.insert(p->code);
        }
        return out;
    }
    std::optional<std::filesystem::file_time_type> oldest;
    std::error_code ec;
    if (is_dir(folder / kShared))
        for (fs::recursive_directory_iterator it(folder / kShared, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (it->is_directory(e2)) continue;
            auto when = fs::last_write_time(it->path(), e2);
            if (e2) continue;
            if (!oldest || when < *oldest) oldest = when;
        }
    for (auto [k, p] : current) {
        std::error_code e3;
        auto when = fs::last_write_time(p->path / "character.ini", e3);
        if (!oldest || e3 || when > *oldest) out.insert(p->code);
    }
    return out;
}

void recover(const fs::path& folder) {
    if (!is_dir(folder)) return;
    std::error_code ec;
    std::vector<std::string> names;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        names.push_back(it->path().filename().string());
    for (const std::string& name : names) {
        if (name.size() < 5 || name[0] != '.' || name.compare(name.size() - 4, 4, ".old") != 0) continue;
        std::string code = name.substr(1, name.size() - 5);
        if (code.empty() || code[0] == '.') continue;
        fs::path old = folder / name, real = folder / code;
        if (!lexists(real) && !is_link(old) && is_file(old / "character.ini")) {
            std::error_code e2;
            fs::rename(old, real, e2);
        }
    }
}

fs::path target_of(const fs::path& folder, const Definition& d) {
    fs::path target = folder / d.code, real = target;
    if (is_link(target) && is_dir(target)) {
        std::error_code ec;
        real = fs::canonical(target, ec);
        if (ec) real = target;
        fs::path ini = real / "character.ini";
        bool empty = false;
        fs::directory_iterator it(real, ec);
        empty = !ec && it == fs::directory_iterator();
        bool theirs = false;
        if (is_file(ini)) {
            auto v = read_ini(ini);
            theirs = v.count("code") && v["code"] == d.code;
        }
        if (!empty && !theirs)
            throw InputError(target.string() + " is a link to " + real.string() + ", which is not " + d.full_name +
                             "'s pack (it holds no character.ini of code " + d.code +
                             "): it is not replaced; delete the link, or point it at that pack's folder");
    }
    for (const Pack& p : installed(folder))
        if (p.code == d.code && p.newer)
            throw InputError(std::string(d.full_name) + "'s pack in " + p.path.string() +
                             " was made by a newer importer (pack format " + std::to_string(p.format) +
                             "; this one makes " + std::to_string(kPackFormat) +
                             "): it is not replaced by an older one; update Golden Fist Launcher");
    return real;
}

fs::path make_room(const fs::path& real, const std::string& name) {
    std::error_code ec;
    fs::create_directories(real.parent_path(), ec);
    if (ec) throw os_error(ec, real.parent_path());
    auto [part, old] = working(real);
    for (const fs::path& path : {part, old}) {
        try {
            delete_pack(path);
        } catch (const OsError& e) {
            throw InputError("cannot delete " + path.string() + ", left beside " + name + "'s pack by an earlier "
                             "import (" + e.strerror() + "): delete it yourself (it may need root), then add " + name +
                             " again");
        }
    }
    return part;
}

void put_in_place(const std::vector<fs::path>& targets) {
    std::vector<fs::path> old, put;
    try {
        try {
            for (const fs::path& real : targets)
                if (lexists(real)) {
                    replace_path(real, working(real).second);
                    old.push_back(real);
                }
            for (const fs::path& real : targets) {
                replace_path(working(real).first, real);
                put.push_back(real);
            }
        } catch (const OsError&) {
            std::error_code ec;
            for (const fs::path& real : put) fs::rename(real, working(real).first, ec);
            for (const fs::path& real : old) fs::rename(working(real).second, real, ec);
            throw;
        }
    } catch (...) {
        for (const fs::path& real : targets)
            if (lexists(real))
                for (const fs::path& path : {working(real).first, working(real).second}) try {
                        delete_pack(path);
                    } catch (const OsError&) {
                    }
        throw;
    }
    for (const fs::path& real : targets)
        if (lexists(real))
            for (const fs::path& path : {working(real).first, working(real).second}) try {
                    delete_pack(path);
                } catch (const OsError&) {
                }
}

bool has_improved(const fs::path& path, const std::string& code) {
    return is_file(path / kImproved / (code + ".nud"));
}

bool carries_source(const fs::path& path, const Definition& d) {
    for (const std::string& p : source_pictures(d))
        if (!is_file(path / kSource / source_name(p))) return false;
    return true;
}

std::string shared_stamp(const fs::path& path) {
    launcher::Sha256 h;
    auto take = [&](const std::string& name, const std::string& data) {
        std::string n = decode_replace(name);
        h.update(n.data(), n.size());
        h.update("\0", 1);
        h.update(data.data(), data.size());
        h.update("\0", 1);
    };
    for (const char* name : {"character.ini", "colours.json"}) {
        bool ok = false;
        std::string data;
        if (!is_dir(path / name)) data = read_file(path / name, &ok);
        take(name, ok ? data : "-");
    }
    take(kShop, is_file(path / kShop) ? "1" : "0");
    fs::path folder = path / kSource;
    if (is_dir(folder)) {
        std::vector<std::string> names;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
            names.push_back(it->path().filename().string());
        std::sort(names.begin(), names.end());
        for (const std::string& name : names) {
            fs::path file = folder / name;
            auto ends = [&](const char* e) {
                size_t n = std::strlen(e);
                return name.size() >= n && name.compare(name.size() - n, n, e) == 0;
            };
            std::string key = std::string(kSource) + "/" + name;
            if (ends(".json") || ends(".ini") || ends(".txt")) {
                bool ok = false;
                std::string data;
                if (!is_dir(file)) data = read_file(file, &ok);
                take(key, ok ? data : "-");
            } else {
                struct stat st;
                take(key, ::stat(file.c_str(), &st) == 0 ? std::to_string(st.st_size) : "-");
            }
        }
    }
    auto digest = h.finish();
    return launcher::hex(digest.data(), digest.size());
}

std::string made_for(const std::vector<std::tuple<int, std::string, fs::path>>& fighters) {
    pyjson::Value listed = pyjson::Value::array();
    for (const auto& [k, code, path] : fighters) {
        pyjson::Value entry = pyjson::Value::object();
        entry.set("code", pyjson::Value::string(code));
        entry.set("place", pyjson::Value::integer(k));
        entry.set("stamp", path.empty() ? pyjson::Value() : pyjson::Value::string(shared_stamp(path)));
        listed.push(std::move(entry));
    }
    pyjson::Value top = pyjson::Value::object();
    top.set("format", pyjson::Value::integer(1));
    top.set("fighters", std::move(listed));
    return pyjson::dumps(top, 1) + "\n";
}

std::optional<uint64_t> free_space(const fs::path& folder) {
    fs::path f = packs::absolute(folder);
    while (!is_dir(f) && f.parent_path() != f) f = f.parent_path();
    struct statvfs st;
    if (::statvfs(f.c_str(), &st) != 0) return std::nullopt;
    return static_cast<uint64_t>(st.f_bavail) * st.f_frsize;
}

} // namespace fighters::packs
