// The added fighters' subtitles in the title's subtitle file (see subtitles.h).

#include "subtitles.h"

#include "archive.h"
#include "unicode.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fighters::subtitles {

namespace {

namespace fs = std::filesystem;
using game::be32;
using game::put_be32;

constexpr int kWinLine = 10;
constexpr int kLanguages = 16;
constexpr int kEnglish = 1;
constexpr size_t kBankHeader = 0x70;
constexpr int kLastUnit = 0xD7FF;
const std::string kEmpty("\xff\xff\xff\xff", 4);

const std::map<std::string, int>& entry_of() {
    static const std::map<std::string, int> m = {{"ja", 0}, {"en", 1}, {"fr", 3}, {"it", 4}, {"de", 5},
                                                 {"es", 6}, {"ko", 7}, {"zh", 8}, {"ru", 9}, {"pl", 10}};
    return m;
}

const std::map<char32_t, std::u32string>& plain_forms() {        // subtitles.PLAIN_FORMS
    static const std::map<char32_t, std::u32string> m = {
        {0x2018, U"'"}, {0x2019, U"'"}, {0x201A, U"'"}, {0x201B, U"'"}, {0x2032, U"'"}, {0x00B4, U"'"},
        {0x201C, U"\""}, {0x201D, U"\""}, {0x201E, U"\""}, {0x201F, U"\""}, {0x2033, U"\""}, {0x00AB, U"\""},
        {0x00BB, U"\""}, {0x2039, U"'"}, {0x203A, U"'"}, {0x2026, U"..."}, {0x2014, U"-"}, {0x2013, U"-"},
        {0x2012, U"-"}, {0x2010, U"-"}, {0x2011, U"-"}, {0x2015, U"-"}, {0x2212, U"-"}, {0x00A0, U" "},
        {0x2009, U" "}, {0x202F, U" "}, {0x3000, U" "}, {0x301C, U"~"}, {0xFF5E, U"~"}};
    return m;
}

bool carrier(char32_t c) {          // subtitles.CARRIERS
    return c == 0xA3 || c == 0xA5 || c == 0xA2 || c == 0xAA || c == 0xFF3C || c == 0xB3 || c == 0xBB;
}

bool ascii_space(char32_t c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

// SPACES.sub(' ', text).strip(' ')
std::u32string one_line(const std::u32string& text) {
    std::u32string out;
    for (size_t i = 0; i < text.size();) {
        if (ascii_space(text[i])) {
            while (i < text.size() && ascii_space(text[i])) ++i;
            out.push_back(' ');
        } else {
            out.push_back(text[i++]);
        }
    }
    size_t a = out.find_first_not_of(U' ');
    if (a == std::u32string::npos) return {};
    return out.substr(a, out.find_last_not_of(U' ') - a + 1);
}

// TAG.sub('', text): <[#/]?[A-Za-z_][^<>]*>
std::u32string untagged(const std::u32string& t) {
    std::u32string out;
    auto letter = [](char32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; };
    size_t i = 0;
    while (i < t.size()) {
        if (t[i] == '<') {
            size_t j = i + 1;
            if (j < t.size() && (t[j] == '#' || t[j] == '/')) ++j;
            if (j < t.size() && letter(t[j])) {
                size_t k = j + 1;
                while (k < t.size() && t[k] != '<' && t[k] != '>') ++k;
                if (k < t.size() && t[k] == '>') {
                    i = k + 1;
                    continue;
                }
            }
        }
        out.push_back(t[i++]);
    }
    return out;
}

bool all_space(const std::u32string& t, size_t from, size_t to) {   // not t[from:to].strip()
    for (size_t i = from; i < to; ++i)
        if (!unicode::space(t[i])) return false;
    return true;
}

std::u32string quoted(const std::u32string& text) {
    auto partner = [](char32_t c) -> char32_t { return c == 0xAB ? 0xBB : c == 0xBB ? 0xAB : 0; };
    if (std::none_of(text.begin(), text.end(), [&](char32_t c) { return partner(c) != 0; })) return text;
    std::vector<std::pair<size_t, char32_t>> opened;
    std::vector<std::pair<size_t, size_t>> pairs;
    for (size_t i = 0; i < text.size(); ++i) {
        if (!partner(text[i])) continue;
        if (!opened.empty() && text[i] == opened.back().second) {
            pairs.emplace_back(opened.back().first, i);
            opened.pop_back();
        } else {
            opened.emplace_back(i, partner(text[i]));
        }
    }
    std::vector<bool> dropped(text.size(), false);
    auto drop = [&](long i, long step, long end) {
        while (i != end && unicode::space(text[static_cast<size_t>(i)])) {
            dropped[static_cast<size_t>(i)] = true;
            i += step;
        }
    };
    for (auto [a, b] : pairs) {
        drop(static_cast<long>(a) + 1, 1, static_cast<long>(b));
        drop(static_cast<long>(b) - 1, -1, static_cast<long>(a));
    }
    for (auto [i, _] : opened) {
        if (all_space(text, 0, i)) drop(static_cast<long>(i) + 1, 1, static_cast<long>(text.size()));
        else if (all_space(text, i + 1, text.size())) drop(static_cast<long>(i) - 1, -1, -1);
    }
    std::u32string out;
    for (size_t i = 0; i < text.size(); ++i)
        if (!dropped[i]) out.push_back(partner(text[i]) ? U'"' : text[i]);
    return out;
}

void pad(std::string& out, size_t align = 16) { out.append((align - out.size() % align) % align, '\0'); }

std::vector<std::optional<std::string>> read_table(const std::string& data) {
    uint32_t count = be32(data, 0);
    std::vector<std::optional<std::string>> out;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t offset = be32(data, 4 + 8 * i), size = be32(data, 8 + 8 * i);
        if (size <= 4) out.emplace_back();
        else out.emplace_back(offset < data.size() ? data.substr(offset, size) : std::string());
    }
    return out;
}

std::string write_table(const std::vector<std::optional<std::string>>& entries) {
    std::string out = game::be32_bytes(static_cast<uint32_t>(entries.size())) + std::string(8 * entries.size(), '\0');
    pad(out);
    for (size_t i = 0; i < entries.size(); ++i) {
        const std::string& data = entries[i] ? *entries[i] : kEmpty;
        put_be32(out, 4 + 8 * i, static_cast<uint32_t>(out.size()));
        put_be32(out, 8 + 8 * i, static_cast<uint32_t>(data.size()));
        out += data;
        pad(out);
    }
    return out;
}

std::vector<std::string> read_container(const std::string& entry) {
    uint32_t count = be32(entry, 0);
    std::vector<std::string> out;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t o = be32(entry, 4 + 8 * i), z = be32(entry, 8 + 8 * i);
        out.push_back(o < entry.size() ? entry.substr(o, z) : std::string());
    }
    return out;
}

std::string container(const std::map<int, std::string>& banks) {
    std::string out = game::be32_bytes(kLanguages) + std::string(8 * kLanguages, '\0');
    pad(out);
    std::vector<int> order;
    for (const auto& [i, b] : banks) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [](int a, int b) {
        return std::make_pair(a != kEnglish, a) < std::make_pair(b != kEnglish, b);
    });
    std::map<int, std::pair<uint32_t, uint32_t>> at;
    for (int i : order) {
        at[i] = {static_cast<uint32_t>(out.size()), static_cast<uint32_t>(banks.at(i).size())};
        out += banks.at(i);
        pad(out);
    }
    for (int i = 0; i < kLanguages; ++i) {
        auto p = at.count(i) ? at[i] : at.at(kEnglish);
        put_be32(out, 4 + 8 * i, p.first);
        put_be32(out, 8 + 8 * i, p.second);
    }
    return out;
}

bool is_template(const std::string& bank) {
    if (bank.size() <= kBankHeader + 8 || bank.compare(0, 4, "NTXB") != 0) return false;
    const uint32_t words[] = {0x30, 0x30, 0x50, 0x60, 0x70};
    for (int i = 0; i < 5; ++i)
        if (be32(bank, 0x0C + 4 * i) != words[i]) return false;
    return be32(bank, 0x30) == 1;
}

std::string template_of(const std::vector<std::optional<std::string>>& entries) {
    for (const auto& entry : entries) {
        if (!entry) continue;
        for (const std::string& bank : read_container(*entry))
            if (is_template(bank)) return bank.substr(0, kBankHeader);
    }
    throw std::runtime_error("the subtitle file has no text bank of one text");
}

uint16_t crc16(const std::string& data) {
    uint32_t c = 0xFFFF;
    for (unsigned char b : data) {
        c ^= static_cast<uint32_t>(b) << 8;
        for (int k = 0; k < 8; ++k) c = c & 0x8000 ? ((c << 1) ^ 0x1021) & 0xFFFF : (c << 1) & 0xFFFF;
    }
    return static_cast<uint16_t>(c);
}

std::string bank(const std::string& header, int entry, const std::u32string& text) {
    std::string raw = unicode::encode(text);
    size_t units = text.size();                       // (all of the BMP: fit keeps no other)
    std::string body = raw + std::string(2 + (4 - (raw.size() + 2) % 4) % 4, '\0');
    std::string record(8, '\0');
    game::put_be16(record, 4, crc16(raw));
    game::put_be16(record, 6, static_cast<uint16_t>(units));
    record += body;
    uint32_t key = static_cast<uint32_t>(record.size());
    record += std::string("0\0\0\0", 4) + std::string(4, '\0') + kEmpty;
    put_be32(record, 0, static_cast<uint32_t>(record.size()));
    std::string out = header + record;
    out += kEmpty;
    out.append((16 - out.size() % 16) % 16, '\xff');
    out[6] = static_cast<char>(entry + 1);
    put_be32(out, 8, static_cast<uint32_t>(out.size()));
    put_be32(out, 0x38, key);
    put_be32(out, 0x3C, key + 4);
    return out;
}

// int(x) of a line's show or hide
int64_t whole(const pyjson::Value* v, const char* key) {
    if (!v) throw std::runtime_error(std::string("'") + key + "'");
    if (v->is_bool()) return v->as_bool();
    if (v->is_int()) return v->as_int();
    if (v->type() == pyjson::Value::Type::kFloat) return static_cast<int64_t>(std::trunc(v->as_float()));
    throw std::runtime_error(std::string("int() argument must be a string, a bytes-like object or a real number, not '") +
                             type_name(*v) + "'");
}

std::u32string markup(const std::u32string& text, int64_t show, int64_t hide) {
    show = std::min<int64_t>(std::max<int64_t>(1, show), kLastUnit - 1);
    hide = std::min<int64_t>(std::max<int64_t>(show + 1, hide), kLastUnit);
    std::u32string out;
    out += U'￻';
    out += static_cast<char32_t>(show);
    out += U'￼';
    out += static_cast<char32_t>(hide);
    out += U'￵';
    out += U'\x01';
    out += text;
    out += U"￻\x01￼￿";
    return out;
}

} // namespace

bool truthy(const pyjson::Value& v) {
    switch (v.type()) {
        case pyjson::Value::Type::kNull: return false;
        case pyjson::Value::Type::kBool: return v.as_bool();
        case pyjson::Value::Type::kInt: return !v.count_below(1) || v.as_int() != 0;
        case pyjson::Value::Type::kFloat: return v.as_float() != 0.0;
        case pyjson::Value::Type::kString: return !v.str().empty();
        case pyjson::Value::Type::kArray: return !v.items().empty();
        case pyjson::Value::Type::kObject: return !v.members().empty();
    }
    return false;
}

const char* type_name(const pyjson::Value& v) {
    switch (v.type()) {
        case pyjson::Value::Type::kNull: return "NoneType";
        case pyjson::Value::Type::kBool: return "bool";
        case pyjson::Value::Type::kInt: return "int";
        case pyjson::Value::Type::kFloat: return "float";
        case pyjson::Value::Type::kString: return "str";
        case pyjson::Value::Type::kArray: return "list";
        case pyjson::Value::Type::kObject: return "dict";
    }
    return "object";
}

std::map<int, pyjson::Value> read_lines(const fs::path& pack) {
    fs::path path = pack / "source" / "subtitles.json";
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return {};
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    std::string data = s.str();
    if (!unicode::decode(data)) throw std::runtime_error("'utf-8' codec can't decode the file");
    auto got = pyjson::loads(data);
    if (!got) throw std::runtime_error("the file is no JSON");
    auto no_get = [](const pyjson::Value& v) {
        return std::runtime_error(std::string("'") + type_name(v) + "' object has no attribute 'get'");
    };
    if (!got->is_object()) throw no_get(*got);
    std::map<int, pyjson::Value> out;
    const pyjson::Value* lines = got->get("lines");
    if (!lines) return out;
    if (!lines->is_object()) throw std::runtime_error(std::string("'") + type_name(*lines) +
                                                      "' object has no attribute 'items'");
    for (const auto& [line, v] : lines->members()) {
        if (line.empty() || !std::all_of(line.begin(), line.end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        if (line.size() > 4 || std::stoi(line) >= kLines) continue;
        if (!v.is_object()) throw no_get(v);
        const pyjson::Value* text = v.get("text");
        if (!text || !truthy(*text)) continue;
        if (!text->is_object()) throw no_get(*text);
        const pyjson::Value* en = text->get("en");
        if (en && truthy(*en)) out[std::stoi(line)] = v;
    }
    return out;
}

std::optional<std::set<uint32_t>> glyph_codes(const std::string& nfh) {
    if (nfh.size() < 0x450 || nfh.compare(0, 3, "NFH") != 0) return std::nullopt;
    uint32_t count = nfh[4] == 0 ? be32(nfh, 8)
                                 : (static_cast<uint32_t>(static_cast<unsigned char>(nfh[8])) |
                                    static_cast<uint32_t>(static_cast<unsigned char>(nfh[9])) << 8 |
                                    static_cast<uint32_t>(static_cast<unsigned char>(nfh[10])) << 16 |
                                    static_cast<uint32_t>(static_cast<unsigned char>(nfh[11])) << 24);
    if (0x450 + 32ull * count > nfh.size()) return std::nullopt;
    std::set<uint32_t> out;
    for (uint32_t i = 0; i < count; ++i)
        out.insert(static_cast<uint32_t>(static_cast<unsigned char>(nfh[0x450 + 32 * i + 22])) << 8 |
                   static_cast<unsigned char>(nfh[0x450 + 32 * i + 23]));
    return out;
}

std::string fit(const std::string& utf8, const std::set<uint32_t>* glyphs) {
    std::u32string text = quoted(one_line(untagged(*unicode::decode(utf8))));
    std::u32string out;
    const auto& forms = plain_forms();
    auto has = [&](char32_t c) { return glyphs->count(c) != 0; };
    for (char32_t ch : text) {
        if (ch > 0xFFFF || unicode::control_format_private_surrogate(ch)) continue;
        auto form = forms.find(ch);
        if (!glyphs && !carrier(ch)) {
            out += form != forms.end() ? form->second : std::u32string(1, ch);
            continue;
        }
        if (glyphs && has(ch) && !carrier(ch)) {
            out += ch;
            continue;
        }
        std::optional<std::u32string> tries[2];
        if (form != forms.end()) tries[0] = form->second;
        tries[1] = unicode::plain_form(ch);
        for (const auto& plain : tries) {
            if (!plain || plain->empty() || *plain == std::u32string(1, ch)) continue;
            if (std::any_of(plain->begin(), plain->end(), carrier)) continue;
            if (glyphs && !std::all_of(plain->begin(), plain->end(), has)) continue;
            out += *plain;
            break;
        }
    }
    return unicode::encode(one_line(out));
}

std::string table(const std::string& original, const std::map<int, std::map<int, pyjson::Value>>& fighters,
                  const std::set<uint32_t>* glyphs) {
    auto entries = read_table(original);
    std::string header = template_of(entries);
    size_t need = fighters.empty() ? 0 : static_cast<size_t>(fighters.rbegin()->first + 1) * kLines;
    if (entries.size() < need) entries.resize(need);
    for (const auto& [select_id, lines] : fighters) {
        for (const auto& [line, v] : lines) {
            std::map<int, std::string> banks;
            std::vector<std::pair<std::string, const pyjson::Value*>> texts;
            for (const auto& [lang, t] : v.get("text")->members()) texts.emplace_back(lang, &t);
            std::stable_sort(texts.begin(), texts.end(), [](auto& a, auto& b) { return a.first < b.first; });
            for (const auto& [lang, t] : texts) {
                if (!t->is_string()) throw std::runtime_error("expected string or bytes-like object, got '" +
                                                              std::string(type_name(*t)) + "'");
                std::string text = fit(t->str(), glyphs);
                auto e = entry_of().find(lang);
                if (e != entry_of().end() && !text.empty())
                    banks[e->second] = bank(header, e->second,
                                            markup(*unicode::decode(text), whole(v.get("show"), "show"),
                                                   whole(v.get("hide"), "hide")));
            }
            entries[static_cast<size_t>(select_id) * kLines + line] =
                banks.count(kEnglish) ? std::optional<std::string>(container(banks)) : std::nullopt;
        }
    }
    return write_table(entries);
}

} // namespace fighters::subtitles
