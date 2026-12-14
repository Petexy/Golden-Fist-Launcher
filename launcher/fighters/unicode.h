#pragma once

// Text as the importer's Python sees it: UTF-8 decoded to code points, and the Unicode properties its checks and the
// subtitles use (str.isprintable, str.isspace, unicodedata's categories, combining marks and NFKD), from the tables
// tools/characters/cpp_tables.py writes from that Python's unicodedata (generated/unicode.inc).

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace fighters::unicode {

// The code points of UTF-8 `text`, or none when it is not UTF-8 as Python's strict decoder takes it (no overlong
// forms, no surrogates, nothing past U+10FFFF).
std::optional<std::u32string> decode(std::string_view text);
// Code points (lone surrogates too, as Python's "surrogatepass" writes them) as UTF-8.
std::string encode(std::u32string_view text);
void append(std::string& out, char32_t c);

bool printable(char32_t c);   // str.isprintable() of one character
bool space(char32_t c);       // str.isspace() of one character
bool control_format_private_surrogate(char32_t c); // unicodedata.category in Cc, Cf, Co, Cs
bool combining(char32_t c);   // unicodedata.combining(c) != 0
// ''.join(x for x in unicodedata.normalize('NFKD', c) if not unicodedata.combining(x)) of a BMP character.
std::u32string plain_form(char32_t c);

bool printable(std::u32string_view text);   // str.isprintable()
// Python's str.isspace() of a whole text (false for an empty one).
bool space(std::u32string_view text);

const char* version();

} // namespace fighters::unicode
