// What all added fighters share, made again (see shared_build.h).

#include "shared_build.h"

#include "archive.h"
#include "art.h"
#include "errors.h"
#include "packs.h"
#include "pyjson.h"
#include "subtitles.h"
#include "voice.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

namespace fighters::shared {

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kKey1P = 0x9CDCD24F, kKey2P = 0xA6E0A5E2, kKeyGrid = 0x05ADD6D5;
constexpr const char* kNameCall = "name_call.wav";

std::string key_name(uint32_t key, const char* ext) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "keys/%08x.%s", key, ext);
    return buf;
}

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw os_error(errno, path);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

// shared.fighters_of: the packs the port loads whose fighter the importer knows, by place, but those of codes
// `leaving` (about to be removed: as if they were gone).
std::vector<art::Fighter> fighters_of(const fs::path& folder, const std::set<std::string>& leaving = {}) {
    std::vector<art::Fighter> out;
    auto all = packs::installed(folder);
    std::erase_if(all, [&](const packs::Pack& p) { return leaving.count(p.code) != 0; });
    for (auto [k, p] : packs::loaded(all))
        if (const Definition* d = by_code(p->code)) out.push_back({k, d, p->path});
    return out;
}

// int(text) of a JSON key: Python's int() of a str (white space round it, a sign, digits with single underscores).
std::optional<long long> py_int(const std::string& s) {
    static const std::regex kInt("^[ \t\n\r\f\v]*([+-]?)([0-9](_?[0-9])*)[ \t\n\r\f\v]*$");
    std::smatch m;
    if (!std::regex_match(s, m, kInt)) return std::nullopt;
    std::string digits;
    for (char c : m[2].str())
        if (c != '_') digits += c;
    size_t nz = digits.find_first_not_of('0');
    digits = nz == std::string::npos ? "0" : digits.substr(nz);
    if (digits.size() > 15) return std::nullopt;
    long long v = std::stoll(digits);
    return m[1] == "-" ? -v : v;
}

double number_of(const pyjson::Value& v) {
    if (v.is_bool()) return v.as_bool() ? 1.0 : 0.0;
    if (v.is_int() || v.type() == pyjson::Value::Type::kFloat) return v.as_float();
    throw std::runtime_error(std::string("float() argument must be a string or a real number, not '") +
                             subtitles::type_name(v) + "'");
}

// ---------------------------------------------------------------------------------------------------- palettes

// colours.Palette: the colour grid (32 x 64 cells x 3 colours x RGB, big-endian f32) with the added fighters' colours
// in cells no palette entry uses.
class Palette {
public:
    Palette(std::string grid, const std::vector<std::string>& texts) : grid_(std::move(grid)) {
        if (grid_.size() != 32 * 64 * 9 * 4)
            throw std::runtime_error("cannot reshape the colour grid of " + std::to_string(grid_.size() / 4) +
                                     " values into shape (32,64,3,3)");
        static const std::regex kCell("x=\"([0-9]+)\" y=\"([0-9]+)\"");
        std::set<std::pair<long long, long long>> used;
        for (const std::string& text : texts)
            for (std::sregex_iterator it(text.begin(), text.end(), kCell), end; it != end; ++it)
                used.insert({std::stoll((*it)[1].str().substr(0, 15)), std::stoll((*it)[2].str().substr(0, 15))});
        for (int y = 32; y > 0; --y)
            for (int x = 64; x > 0; --x)
                if (!used.count({x, y})) free_.push_back({x, y});
    }
    std::tuple<int, int, int> place(const std::vector<double>& rgb) {
        if (free_.empty()) throw std::runtime_error("no free cell left in the colour grid");
        auto [x, y] = free_.front();
        free_.erase(free_.begin());
        if (rgb.size() != 3 && rgb.size() != 1)
            throw std::runtime_error("could not broadcast input array from shape (" + std::to_string(rgb.size()) +
                                     ",) into shape (3,3)");
        for (int c = 0; c < 3; ++c)
            for (int ch = 0; ch < 3; ++ch) {
                double v = rgb[rgb.size() == 1 ? 0 : ch];
                v = std::isnan(v) ? v : std::min(std::max(v, 0.0), 4.0);
                float f = static_cast<float>(v);
                uint32_t bits;
                std::memcpy(&bits, &f, 4);
                game::put_be32(grid_, ((((y - 1) * 64 + (x - 1)) * 3 + c) * 3 + ch) * 4, bits);
            }
        return {x, y, 9};
    }
    const std::string& bytes() const { return grid_; }

private:
    std::string grid_;
    std::vector<std::pair<int, int>> free_;
};

std::string palette_xml(const std::string& text, int select_id, const std::map<long long, std::tuple<int, int, int>>& entries) {
    std::string nl = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::vector<std::string> lines;
    for (size_t start = 0;;) {
        size_t at = text.find(nl, start);
        lines.push_back(text.substr(start, at == std::string::npos ? std::string::npos : at - start));
        if (at == std::string::npos) break;
        start = at + nl.size();
    }
    std::vector<std::string> marks;
    for (const auto& [nn, v] : entries)
        marks.push_back("<Color id=\"" + std::to_string(select_id) + "\" palette=\"" + std::to_string(nn) + "\"");
    if (entries.empty()) marks.push_back("<Color id=\"" + std::to_string(select_id) + "\" palette=\"\"");
    std::vector<std::string> kept;
    for (const std::string& l : lines)
        if (std::none_of(marks.begin(), marks.end(), [&](const std::string& m) { return l.find(m) != std::string::npos; }))
            kept.push_back(l);
    long end = -1;
    for (size_t i = 0; i < kept.size(); ++i)
        if (kept[i].find("</Colors>") != std::string::npos) end = static_cast<long>(i);
    if (end < 0) throw std::runtime_error("max() iterable argument is empty");
    std::vector<std::string> out(kept.begin(), kept.begin() + end);
    for (const auto& [nn, v] : entries) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "\t<Color id=\"%d\" palette=\"%lld\" x=\"%d\" y=\"%d\" s=\"%d\" />", select_id, nn,
                      std::get<0>(v), std::get<1>(v), std::get<2>(v));
        out.push_back(buf);
    }
    out.insert(out.end(), kept.begin() + end, kept.end());
    std::string joined;
    for (size_t i = 0; i < out.size(); ++i) joined += (i ? nl : "") + out[i];
    return joined;
}

void palettes(game::Archives& archives, const std::vector<art::Fighter>& fighters,
              art::Files& files) {
    std::vector<std::string> texts = {archives.read(kKey1P), archives.read(kKey2P)};
    Palette grid(archives.read(kKeyGrid), texts);
    bool placed = false;
    for (const art::Fighter& f : fighters) {
        fs::path path = f.pack / "colours.json";
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) continue;
        auto json = pyjson::loads(read_file(path));
        if (!json || !json->is_object()) throw std::runtime_error(std::string("colours.json of ") + f.definition->code + " cannot be read");
        std::map<long long, std::pair<std::vector<double>, std::vector<double>>> mine;
        for (const auto& [nn, v] : json->members()) {
            auto n = py_int(nn);
            if (!n) throw std::runtime_error("invalid literal for int() with base 10: '" + nn + "'");
            if (!v.is_array() || v.items().size() != 2)
                throw std::runtime_error("colours.json: not two colours");
            std::vector<double> a, b;
            for (const auto& x : v.items()[0].items()) a.push_back(number_of(x));
            for (const auto& x : v.items()[1].items()) b.push_back(number_of(x));
            mine[*n] = {a, b};
        }
        std::map<long long, std::tuple<int, int, int>> entries[2];
        for (const auto& [nn, rgb] : mine) {
            entries[0][nn] = grid.place(rgb.first);
            entries[1][nn] = grid.place(rgb.second);
        }
        int id = packs::place(f.slot).id;
        for (int which : {0, 1}) texts[which] = palette_xml(texts[which], id, entries[which]);
        placed = true;
    }
    if (!placed) return;
    files[key_name(kKeyGrid, "bin")] = grid.bytes();
    files[key_name(kKey1P, "bin")] = texts[0];
    files[key_name(kKey2P, "bin")] = texts[1];
}

// ---------------------------------------------------------------------------------------------------- name calls

void name_calls(game::Archives& archives, const std::vector<art::Fighter>& fighters,
                art::Files& files, const std::function<void(const std::string&)>& log) {
    uint32_t key = game::key_of(voice::kSelectBank);
    std::string bank = archives.raw(key);
    bool changed = false;
    for (const art::Fighter& f : fighters) {
        fs::path path = f.pack / packs::kSource / kNameCall;
        std::optional<std::string> made;
        std::error_code ec;
        if (fs::is_regular_file(path, ec)) {
            auto clip = voice::read_wave(read_file(path));
            if (!clip) throw std::runtime_error(path.string() + ": no 16-bit PCM WAVE file");
            made = voice::name_call(*clip, bank, f.definition->donor, f.definition->code);
        } else if (f.definition->name_call_join) {
            // (a call joined from TTT2's: convert/namecall.made_call, not in the C++ importer)
            log(std::string("the name call of ") + f.definition->full_name + " is not joined here: its pack has "
                "none (an older one): update it on the computer with the games and import it again");
        }
        if (made) {
            bank = *made;
            changed = true;
        } else {
            log(std::string("no name call of ") + f.definition->full_name + " on the select screen");
        }
    }
    if (changed) files[key_name(key, "bin")] = bank;
}

// ---------------------------------------------------------------------------------------------------- subtitles

void subtitle_file(game::Archives& archives, const std::vector<art::Fighter>& fighters,
                   art::Files& files, const std::function<void(const std::string&)>& log) {
    std::map<int, std::map<int, pyjson::Value>> lines;
    for (const art::Fighter& f : fighters) {
        std::map<int, pyjson::Value> mine;
        try {
            mine = subtitles::read_lines(f.pack);
        } catch (const std::exception& e) {
            log(std::string("the subtitles of ") + f.definition->full_name + " are left out (" + e.what() + ")");
        }
        if (!mine.empty()) lines[packs::place(f.slot).id] = std::move(mine);
    }
    if (lines.empty()) return;
    std::optional<std::set<uint32_t>> glyphs;
    try {
        glyphs = subtitles::glyph_codes(archives.read(subtitles::kFont));
    } catch (const std::exception&) {
    }
    try {
        files[key_name(subtitles::kKey, "bin")] =
            subtitles::table(archives.read(subtitles::kKey), lines, glyphs ? &*glyphs : nullptr);
    } catch (const std::exception& e) {
        log(std::string("no subtitles of the added fighters: the game's subtitle file cannot be read (") + e.what() + ")");
    }
}

// The files of shared/: the pictures (art.shared_files) unless `pictures` is false, then the rest.
art::Files files_of(game::Archives& archives, const game::Rpx* rpx, const std::vector<art::Fighter>& fighters,
                    bool pictures, const std::function<void(const std::string&)>& log,
                    const std::function<void(int, int)>& went, const std::function<void()>& stop) {
    art::Files files;
    std::vector<int> slots;
    for (const art::Fighter& f : fighters) slots.push_back(f.slot);
    bool new_row = packs::needs_new_row(slots);
    if (pictures) {
        std::set<std::string> closed;
        for (const art::Fighter& f : fighters) {
            std::error_code ec;
            if (!fs::is_regular_file(f.pack / packs::kShop, ec)) closed.insert(f.definition->code);
        }
        files = art::shared_files(archives, *rpx, fighters, new_row, closed, log, went, stop);
    }
    if (new_row) files["grid.ini"] = "grid = rows\n";
    palettes(archives, fighters, files);
    name_calls(archives, fighters, files, log);
    subtitle_file(archives, fighters, files, log);
    std::vector<std::tuple<int, std::string, fs::path>> made_for;
    for (const art::Fighter& f : fighters) made_for.emplace_back(f.slot, f.definition->code, f.pack);
    files[packs::kMadeFor] = packs::made_for(made_for);
    return files;
}

} // namespace

fs::path title_folder(const fs::path& folder) {
    std::error_code ec;
    // (the player's .wua, read where it is, as the game on a phone reads it: the Android app's)
    if (!folder.empty() && packs::regular_file(folder) && game::Wua::holds_title(folder)) return folder;
    if (!folder.empty() && packs::regular_file(folder))
        throw InputError("--game must be the folder Tekken Tag Tournament 2 is installed in, not the file " +
                         folder.filename().string());
    if (!folder.empty())
        for (const fs::path& title : {folder, folder / "game"})
            if (fs::is_regular_file(title / "content" / "hdd" / "data000.ofs", ec)) return title;
    throw InputError((folder.empty() ? std::string("the --game folder") : folder.string()) +
                     " is no installed Tekken Tag Tournament 2 (no content/hdd in it or its game/): --game must be "
                     "the folder the game is installed in");
}

art::Files files_but_pictures(const fs::path& game, const fs::path& folder,
                              const std::function<void(const std::string&)>& log) {
    fs::path title = title_folder(game);
    std::unique_ptr<game::Archives> archives = packs::regular_file(title)
                                                   ? std::make_unique<game::Archives>(std::make_shared<game::Wua>(title))
                                                   : std::make_unique<game::Archives>(title);
    return files_of(*archives, nullptr, fighters_of(folder), false, log, [](int, int) {}, [] {});
}

void make(const fs::path& game_folder, const fs::path& folder, const std::function<void(const std::string&)>& log,
          const std::function<void(long long, long long)>& progress, const std::function<void()>& stop,
          const std::set<std::string>& leaving) {
    fs::path title = title_folder(game_folder);
    auto start = std::chrono::steady_clock::now();
    auto step = [&](const std::string& text) {
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        char buf[32];
        std::snprintf(buf, sizeof buf, "%5.1f s  ", s);
        log(buf + text);
    };
    auto fighters = fighters_of(folder, leaving);
    for (const art::Fighter& f : fighters)
        if (!packs::carries_source(f.pack, *f.definition))
            throw InputError(std::string(f.definition->full_name) + "'s pack (made by an older version) holds no "
                             "copy of its pictures and name call, which what all added fighters share is made from: "
                             "update it on the computer with the games and import it from a file");
    step("reading the packs' copies and Tekken Tag Tournament 2 (" + title.string() + ")");
    std::unique_ptr<game::Archives> archives;
    std::unique_ptr<game::Rpx> rpx;
    std::shared_ptr<game::Wua> wua;
    try {
        if (packs::regular_file(title)) wua = std::make_shared<game::Wua>(title);
        archives = wua ? std::make_unique<game::Archives>(wua) : std::make_unique<game::Archives>(title);
    } catch (const std::exception& e) {
        throw InputError("cannot read the archives in " + title.string() + " (" + e.what() +
                         "): install Tekken Tag Tournament 2 again");
    }
    try {
        rpx = wua ? std::make_unique<game::Rpx>(*wua) : std::make_unique<game::Rpx>(title);
    } catch (const std::exception& e) {
        throw InputError("cannot read the game's executable in " + title.string() + " (" + e.what() +
                         "): install Tekken Tag Tournament 2 again");
    }
    step("what the added fighters share: their pictures in the title's screens, colours and name calls");
    auto indented = [&](const std::string& s) { log("         " + s); };
    int art_total = 0;
    auto went = [&](int done, int total) {
        art_total = total;
        stop();
        progress(done, total + 2);
    };
    fs::path target = folder / packs::kShared, part = folder / "shared.part", old = folder / "shared.old";
    std::error_code ec;
    if (!packs::lexists(target) && fs::is_directory(old, ec)) fs::rename(old, target);
    art::Files files;
    if (!fighters.empty()) {
        files = files_of(*archives, rpx.get(), fighters, true, indented, went, stop);
        progress(art_total + 1, art_total + 2);
    }
    stop();
    packs::delete_path(part);
    packs::delete_path(old);
    try {
        for (const auto& [name, data] : files) {
            fs::path path = part / name;
            fs::create_directories(path.parent_path());
            std::FILE* f = std::fopen(path.c_str(), "wb");
            if (!f) throw os_error(errno, path);
            // (a write that fails: OSError without a file name, as Python's f.write and close raise it)
            size_t n = std::fwrite(data.data(), 1, data.size(), f);
            int err = n == data.size() ? 0 : errno;
            if (std::fclose(f) != 0 && !err) err = errno;
            if (err) throw os_error(err, {});
        }
    } catch (...) {
        fs::remove_all(part, ec);
        throw;
    }
    try {
        if (packs::lexists(target)) fs::rename(target, old);
        if (!files.empty()) fs::rename(part, target);
    } catch (...) {
        try {
            packs::delete_path(old);
        } catch (...) {
        }
        throw;
    }
    try {
        packs::delete_path(old);
    } catch (...) {
    }
    if (!fighters.empty()) progress(art_total + 2, art_total + 2);
    if (!fighters.empty()) {
        std::string list;
        for (const art::Fighter& f : fighters)
            list += (list.empty() ? "" : ", ") + std::string(f.definition->full_name) + " (place " +
                    std::to_string(f.slot) + ")";
        step("wrote " + target.string() + " for " + list);
    } else {
        step("no added fighter left: " + target.string() + " is gone");
    }
}

} // namespace fighters::shared
