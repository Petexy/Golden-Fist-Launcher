#include "gpu/dlss5.h"

#include "host/digest.h"
#include "host/file_io.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <span>
#include <stdexcept>

namespace cafe::gpu::dlss5 {
namespace {

namespace fs = std::filesystem;

std::string hex(const std::array<uint8_t, 32>& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string s;
    for (const uint8_t b : bytes) s += digits[b >> 4], s += digits[b & 15];
    return s;
}

// What of JSON the manifest needs: everything but numbers with a sign, a
// point or an exponent; letters beyond ASCII come through as they are.
struct Json {
    enum class Kind : uint8_t { kNone, kWord, kNumber, kText, kList, kObject } kind = Kind::kNone;
    std::string text; // kText, kWord
    uint64_t number = 0;
    std::vector<std::string> names; // kObject
    std::vector<Json> items;        // kObject, kList
    const Json* find(std::string_view name) const {
        for (size_t i = 0; i < names.size(); ++i) {
            if (names[i] == name) return &items[i];
        }
        return nullptr;
    }
    std::string_view word(std::string_view name) const {
        const Json* v = find(name);
        return v != nullptr && v->kind == Kind::kText ? std::string_view(v->text) : std::string_view();
    }
};

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}
    bool read(Json& out) {
        if (text_.starts_with("\xEF\xBB\xBF")) at_ = 3;
        if (!value(out, 0)) return false;
        space();
        return at_ == text_.size();
    }

private:
    void space() {
        while (at_ < text_.size() && std::string_view(" \t\r\n").find(text_[at_]) != std::string_view::npos) ++at_;
    }
    bool take(char c) {
        space();
        if (at_ >= text_.size() || text_[at_] != c) return false;
        ++at_;
        return true;
    }
    bool string(std::string& out) {
        if (!take('"')) return false;
        while (at_ < text_.size()) {
            const char c = text_[at_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ >= text_.size()) return false;
            const char e = text_[at_++];
            constexpr std::string_view kFrom = "\"\\/bfnrt", kTo = "\"\\/\b\f\n\r\t";
            if (const size_t i = kFrom.find(e); i != std::string_view::npos) {
                out += kTo[i];
            } else if (e == 'u') {
                uint32_t code = 0;
                if (!unit(code)) return false;
                if (code >= 0xD800 && code < 0xDC00) {
                    uint32_t low = 0;
                    if (text_.substr(at_, 2) != "\\u") return false;
                    at_ += 2;
                    if (!unit(low) || low < 0xDC00 || low > 0xDFFF) return false;
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                }
                if (code < 0x80) {
                    out += static_cast<char>(code);
                } else {
                    const int more = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
                    out += static_cast<char>("\0\xC0\xE0\xF0"[more] | static_cast<int>(code >> (6 * more)));
                    for (int i = more - 1; i >= 0; --i) out += static_cast<char>(0x80 | (code >> (6 * i) & 0x3F));
                }
            } else {
                return false;
            }
        }
        return false;
    }
    bool unit(uint32_t& code) {
        if (at_ + 4 > text_.size()) return false;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[at_++];
            const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (v < 0) return false;
            code = code * 16 + static_cast<uint32_t>(v);
        }
        return true;
    }
    bool value(Json& out, int depth) {
        space();
        if (at_ >= text_.size() || depth > 16) return false;
        const char c = text_[at_];
        if (c == '"') {
            out.kind = Json::Kind::kText;
            return string(out.text);
        }
        if (c == '{' || c == '[') {
            const bool object = c == '{';
            const char end = object ? '}' : ']';
            out.kind = object ? Json::Kind::kObject : Json::Kind::kList;
            ++at_;
            if (take(end)) return true;
            do {
                if (object && (!string(out.names.emplace_back()) || !take(':'))) return false;
                if (!value(out.items.emplace_back(), depth + 1)) return false;
            } while (take(','));
            return take(end);
        }
        const size_t begin = at_;
        while (at_ < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[at_])) || text_[at_] == '.' ||
                                      text_[at_] == '-' || text_[at_] == '+')) {
            ++at_;
        }
        const std::string_view word = text_.substr(begin, at_ - begin);
        if (word.empty()) return false;
        if (word.size() < 19 && std::all_of(word.begin(), word.end(), [](char d) { return d >= '0' && d <= '9'; })) {
            out.kind = Json::Kind::kNumber;
            for (const char d : word) out.number = out.number * 10 + static_cast<uint64_t>(d - '0');
            return true;
        }
        out.kind = Json::Kind::kWord; // (true, null, -1.5: no key here has one)
        out.text = word;
        return true;
    }
    std::string_view text_;
    size_t at_ = 0;
};

// A file of the folder by its name in the manifest: a relative path that
// stays inside.
bool inside(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.find_first_of("\\:") != std::string_view::npos) return false;
    for (size_t at = 0; at <= name.size();) {
        const size_t end = std::min(name.find('/', at), name.size());
        const std::string_view part = name.substr(at, end - at);
        if (part.empty() || part == "." || part == "..") return false;
        at = end + 1;
    }
    return true;
}

// Empty when the file has this size and (with `whole`) this SHA-256; else why not.
std::string wrong(const fs::path& path, std::string_view name, uint64_t size, std::string_view sha256, bool whole) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return std::string(name) + " is missing";
    const uint64_t has = fs::file_size(path, ec);
    if (ec) return "cannot read " + std::string(name);
    if (has != size) return std::string(name) + " has " + std::to_string(has) + " bytes, not " + std::to_string(size);
    if (!whole) return {};
    std::string bytes;
    if (host::io::read_whole(path, bytes) != 0) return "cannot read " + std::string(name);
    std::string digest;
    try {
        digest = hex(host::digest<32>(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size())));
    } catch (const std::exception&) {
        return "cannot compute a SHA-256";
    }
    return digest == sha256 ? std::string() : std::string(name) + " is not the file that was made (its SHA-256 is another)";
}

std::string quote(std::string_view text) {
    std::string s = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') s += '\\', s += c;
        else if (static_cast<unsigned char>(c) < 0x20) s += ' ';
        else s += c;
    }
    return s + "\"";
}

std::mutex g_marker_mutex;
fs::path g_marker; // the one this run wrote

} // namespace

bool version_of(std::string_view text, int (&version)[3]) {
    version[0] = version[1] = version[2] = 0;
    size_t at = 0;
    const auto digit = [&](size_t i) { return i < text.size() && text[i] >= '0' && text[i] <= '9'; };
    while (at < text.size() && !digit(at)) ++at;
    if (at >= text.size()) return false;
    for (int part = 0; part < 3; ++part) {
        while (digit(at) && version[part] < 1000000) version[part] = version[part] * 10 + (text[at++] - '0');
        if (at + 1 >= text.size() || text[at] != '.' || !digit(at + 1)) return true;
        ++at;
    }
    return true;
}

Backend backend_of(const Card& card) { return card.vendor == 0x10de ? Backend::kNvidia : Backend::kAmd; }

Verdict passes(const Card& card) {
    const std::string name = card.name.empty() ? "this graphics card" : card.name;
#ifndef _WIN32
    if (backend_of(card) == Backend::kNvidia) {
        // By name: Turing's "Quadro RTX 4000" must not count, so GeForce 40 to 60, "... Ada Generation" and "RTX PRO" only.
        bool ada = card.name.find(" Ada ") != std::string::npos || card.name.find("RTX PRO ") != std::string::npos;
        constexpr std::string_view kGeForce = "GeForce RTX ";
        if (const size_t at = card.name.find(kGeForce); at != std::string::npos && at + kGeForce.size() + 4 <= card.name.size()) {
            const std::string_view model = std::string_view(card.name).substr(at + kGeForce.size(), 4);
            ada = ada || (model[0] >= '4' && model[0] <= '6' &&
                          std::all_of(model.begin(), model.end(), [](char d) { return d >= '0' && d <= '9'; }));
        }
        if (!ada) return {false, "architecture", {}, name + " is of an older generation: GeForce RTX 40 or newer is needed"};
        return {true, "ok", {}, name};
    }
#endif
    if (card.vendor != 0x1002) return {false, "vendor", {}, name + " is not an AMD card: RDNA 4 (AMD Radeon RX 9000 series) is needed"};
    // Navi 48 (RX 9070 family, Radeon AI PRO R9700) and Navi 44 (RX 9060 XT); newer ones by what Mesa or AMD call them.
    bool rdna4 = card.device == 0x7550 || card.device == 0x7551 || card.device == 0x7590 ||
                 card.name.find("GFX120") != std::string::npos || card.name.find("R9700") != std::string::npos;
    if (const size_t rx = card.name.find("RX 90"); rx != std::string::npos) {
        rdna4 = rdna4 || (rx + 7 <= card.name.size() && std::isdigit(static_cast<unsigned char>(card.name[rx + 5])) &&
                          std::isdigit(static_cast<unsigned char>(card.name[rx + 6])));
    }
    if (!rdna4) return {false, "architecture", {}, name + " is of another generation: RDNA 4 (AMD Radeon RX 9000 series) is needed"};
    return {true, "ok", {}, name};
}

Verdict judge(const Card& card) {
    Verdict v = passes(card);
    if (!v.ok) return v;
    if (backend_of(card) == Backend::kNvidia) {
        // NVIDIA's own driver (not NVK). No version floor: the extensions asked of it decide.
        if (card.kind != Card::Driver::kNvidia) return {false, "feature", {}, "NVIDIA's own graphics driver is needed"};
        if (!card.missing.empty()) return {false, "feature", {}, "the graphics driver (" + card.driver + ") lacks " + card.missing};
        return v;
    }
    // AMD: VK_EXT_shader_float8 came with 25.10.2; Mesa: the network runs from 26.2 on.
    const int amd[3] = {25, 10, 2}, mesa[3] = {26, 2, 0};
    const int(&least)[3] = card.kind == Card::Driver::kAmd ? amd : mesa;
    // (AMD's PRO drivers count otherwise, "25.Q4": those go by what they have, like an unknown one.)
    int has[3];
    if (card.kind != Card::Driver::kOther && card.driver.find(".Q") == std::string::npos && version_of(card.driver, has) &&
        std::lexicographical_compare(has, has + 3, least, least + 3)) {
        const bool windows = card.kind == Card::Driver::kAmd;
        const std::string need = windows ? "25.10.2" : "26.2";
        return {false, "driver", need,
                "the graphics driver is too old (" + card.driver + "): " + (windows ? "AMD Software " : "Mesa ") + need +
                    " or newer is needed"};
    }
    if (!card.missing.empty()) return {false, "feature", {}, "the graphics driver (" + card.driver + ") lacks " + card.missing};
    return v;
}

std::string utf8(const fs::path& path) {
    const std::u8string s = path.u8string();
    return std::string(s.begin(), s.end());
}

fs::path from_utf8(std::string_view text) { return fs::path(std::u8string(text.begin(), text.end())); }

fs::path path_variable(const char* name) {
#ifdef _WIN32
    const wchar_t* v = _wgetenv(std::wstring(name, name + std::char_traits<char>::length(name)).c_str());
#else
    const char* v = std::getenv(name);
#endif
    return v != nullptr && *v != 0 ? fs::path(v) : fs::path();
}

fs::path directory() {
    if (fs::path d = path_variable("TTT2_DLSS5_DIR"); !d.empty()) return d;
#ifdef _WIN32
    if (const fs::path d = path_variable("LOCALAPPDATA"); !d.empty()) return d / L"TTT2Ultimate" / L"dlss5";
#else
    if (const fs::path d = path_variable("XDG_DATA_HOME"); d.is_absolute()) return d / "ttt2/dlss5";
    if (const fs::path d = path_variable("HOME"); !d.empty()) return d / ".local/share/ttt2/dlss5";
#endif
    return {};
}

fs::path cache_directory() {
#ifdef _WIN32
    if (const fs::path d = path_variable("LOCALAPPDATA"); !d.empty()) return d / L"TTT2Ultimate" / L"cache" / L"nr";
#else
    if (const fs::path d = path_variable("XDG_CACHE_HOME"); d.is_absolute()) return d / "ttt2/nr";
    if (const fs::path d = path_variable("HOME"); !d.empty()) return d / ".cache/ttt2/nr";
#endif
    return {};
}

Folder check(const fs::path& directory, uint32_t interface_version, bool files, Backend backend) {
    Folder f;
    const auto is = [&](Folder::State state, const std::string& why) {
        f.state = state;
        f.why = why;
        return f;
    };
    using State = Folder::State;
    std::error_code ec;
    if (directory.empty()) return is(State::kMissing, "there is no folder for its files on this system");
    if (!fs::is_regular_file(directory / kManifest, ec)) {
        return is(State::kMissing, "no " + std::string(kManifest) + " in " + utf8(directory) + " (the launcher's Get Neural Rendering makes it)");
    }
    constexpr const char* kAgain = ": Get Neural Rendering in the launcher makes it again";
    std::string text;
    Json json;
    if (fs::file_size(directory / kManifest, ec) > 1u << 20 || ec || host::io::read_whole(directory / kManifest, text) != 0 ||
        !Reader(text).read(json) || json.kind != Json::Kind::kObject) {
        return is(State::kBroken, std::string(kManifest) + " cannot be read" + kAgain);
    }
    const auto number = [&](const char* name) {
        const Json* v = json.find(name);
        return v != nullptr && v->kind == Json::Kind::kNumber ? v->number : UINT64_MAX;
    };
    if (number("format") != 1 || json.word("system") != kSystem) {
        return is(State::kBroken, std::string(kManifest) + " is not of this kind or for another system" + kAgain);
    }
    if (number("interface") != interface_version) {
        return is(State::kInterface, "made for another version of the game (interface " + std::to_string(number("interface")) +
                                         ", this one has " + std::to_string(interface_version) + ")" + kAgain);
    }
    f.engine = json.word("engine");
    const std::string plugin(json.word("plugin"));
    const Json* list = json.find("files");
    if (!inside(plugin) || plugin.find('/') != std::string::npos || list == nullptr || list->kind != Json::Kind::kList) {
        return is(State::kBroken, std::string(kManifest) + " does not name the plugin and the files" + kAgain);
    }
    const auto listed = [&](std::string_view name) {
        return std::any_of(list->items.begin(), list->items.end(), [&](const Json& i) { return i.word("path") == name; });
    };
    const bool nvidia = backend == Backend::kNvidia;
    const std::vector<std::string> required =
        nvidia ? std::vector<std::string>{plugin, "root/shaders/fused_block32.spv", kNvidiaModel, kNvidiaWeights}
               : std::vector<std::string>{plugin, "root/dlssnr-amd/shaders/shader-constants.txt", kLargeModel};
    for (const std::string& needed : required) {
        if (!listed(needed)) return is(State::kBroken, std::string(kManifest) + " does not list " + needed + kAgain);
    }
    for (const Json& file : list->items) {
        const std::string name(file.word("path")), sha256(file.word("sha256"));
        const Json* size = file.find("size");
        if (!inside(name) || sha256.size() != 64 || size == nullptr || size->kind != Json::Kind::kNumber) {
            return is(State::kBroken, std::string(kManifest) + " has a file without a usable path, size or SHA-256" + kAgain);
        }
        if (const std::string why = wrong(directory / from_utf8(name), name, size->number, sha256, files); !why.empty()) {
            return is(State::kBroken, why + kAgain);
        }
    }
    f.state = State::kReady;
    f.plugin = directory / from_utf8(plugin);
    f.root = directory / "root";
    f.large_model = directory / (nvidia ? kNvidiaModel : kLargeModel);
    if (!nvidia && listed(kSmallModel)) f.small_model = directory / kSmallModel;
    return f;
}

bool stopped(const fs::path& directory) {
    std::error_code ec;
    return !directory.empty() && fs::exists(directory / kMarker, ec);
}

bool starting(const fs::path& directory, std::string_view text) {
    std::lock_guard lock(g_marker_mutex);
    const fs::path file = directory / kMarker;
    const int fd = host::io::open(file, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return false;
    const bool written = host::io::pwrite(fd, text.data(), text.size(), 0) == static_cast<int64_t>(text.size());
    host::io::flush(fd); // (a driver may take the whole system with it)
    host::io::close(fd);
    g_marker = file;
    return written;
}

void started() {
    std::lock_guard lock(g_marker_mutex);
    if (g_marker.empty()) return;
    std::error_code ec;
    std::filesystem::remove(g_marker, ec);
    g_marker.clear();
}

std::string check_line(const Card& card, const Verdict& verdict, std::string_view folder, std::string_view text, std::string_view rays_lack) {
    return std::string("{\"dlss5\": 1, \"ok\": ") + (verdict.ok ? "true" : "false") + ", \"reason\": " + quote(verdict.reason) +
           ", \"gpu\": " + quote(card.name) + ", \"driver\": " + quote(card.driver) + ", \"need\": " + quote(verdict.need) +
           ", \"folder\": " + quote(folder) + ", \"text\": " + quote(text) + ", \"rays\": " + (rays_lack.empty() ? "1" : "0") + ", \"rays_lack\": " + quote(rays_lack) + "}";
}

} // namespace cafe::gpu::dlss5
