// Text as the importer's Python sees it (see unicode.h).

#include "unicode.h"

#include <algorithm>

namespace fighters::unicode {

namespace {

struct CodeRange {
    char32_t first, last;
};

#include "generated/unicode.inc"

template <size_t N>
bool in(const CodeRange (&table)[N], char32_t c) {
    const CodeRange* end = table + N;
    const CodeRange* it = std::upper_bound(table, end, c, [](char32_t v, const CodeRange& r) { return v < r.first; });
    return it != table && c <= (it - 1)->last;
}

} // namespace

std::optional<std::u32string> decode(std::string_view text) {
    std::u32string out;
    out.reserve(text.size());
    const auto* p = reinterpret_cast<const unsigned char*>(text.data());
    size_t n = text.size(), i = 0;
    while (i < n) {
        unsigned char b = p[i];
        if (b < 0x80) {
            out.push_back(b);
            ++i;
            continue;
        }
        int more;
        char32_t c, least;
        if (b >= 0xC2 && b <= 0xDF) more = 1, c = b & 0x1F, least = 0x80;
        else if (b >= 0xE0 && b <= 0xEF) more = 2, c = b & 0x0F, least = 0x800;
        else if (b >= 0xF0 && b <= 0xF4) more = 3, c = b & 0x07, least = 0x10000;
        else return std::nullopt;
        for (int k = 1; k <= more; ++k) {
            if (i + k >= n || (p[i + k] & 0xC0) != 0x80) return std::nullopt;
            c = (c << 6) | (p[i + k] & 0x3F);
        }
        if (c < least || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) return std::nullopt;
        out.push_back(c);
        i += more + 1;
    }
    return out;
}

void append(std::string& out, char32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

std::string encode(std::u32string_view text) {
    std::string out;
    out.reserve(text.size());
    for (char32_t c : text) append(out, c);
    return out;
}

bool printable(char32_t c) { return c < 0x110000 && !in(kNotPrintable, c); }
bool space(char32_t c) { return in(kSpace, c); }
bool control_format_private_surrogate(char32_t c) { return in(kControlFormatPrivateSurrogate, c); }
bool combining(char32_t c) { return in(kCombining, c); }

std::u32string plain_form(char32_t c) {
    if (c >= 0xAC00 && c <= 0xD7A3) {           // a Hangul syllable: its jamo (none of them combining)
        const char32_t s = c - 0xAC00, l = 0x1100 + s / 588, v = 0x1161 + (s % 588) / 28, t = 0x11A7 + s % 28;
        std::u32string out{l, v};
        if (t != 0x11A7) out.push_back(t);
        return out;
    }
    const PlainForm* end = kPlainForms + sizeof kPlainForms / sizeof kPlainForms[0];
    const PlainForm* it = std::lower_bound(kPlainForms, end, c, [](const PlainForm& f, char32_t v) { return f.code < v; });
    if (it != end && it->code == c) return *decode(it->plain);
    return std::u32string(1, c);
}

bool printable(std::u32string_view text) {
    return std::all_of(text.begin(), text.end(), [](char32_t c) { return printable(c); });
}

bool space(std::u32string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char32_t c) { return space(c); });
}

const char* version() { return kUnicodeVersion; }

} // namespace fighters::unicode
