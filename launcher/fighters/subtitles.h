#pragma once

// The added fighters' intro and win subtitles in the title's subtitle file (title entry 917395eb), as
// tools/characters/ttt2char/convert/subtitles.py's table() makes it from each pack's source/subtitles.json: the
// file's layout, its language containers and one-text banks, each text made one the title's font can show (fit).

#include "pyjson.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace fighters::subtitles {

inline constexpr uint32_t kKey = 0x917395EB;       // the subtitle file
inline constexpr uint32_t kFont = 0x46B70814;      // the glyph table the subtitles are drawn with
inline constexpr int kLines = 30;

// read_lines: a pack's lines {line: its entry of subtitles.json} (none: {}). std::runtime_error: unreadable, with
// what Python's error says.
std::map<int, pyjson::Value> read_lines(const std::filesystem::path& pack);

// glyph_codes of an NFH glyph table (none: not one).
std::optional<std::set<uint32_t>> glyph_codes(const std::string& nfh);

// fit(text, glyphs) on UTF-8.
std::string fit(const std::string& text, const std::set<uint32_t>* glyphs);

// table(original, {select id: lines}, glyphs). std::runtime_error: the original cannot be read.
std::string table(const std::string& original, const std::map<int, std::map<int, pyjson::Value>>& fighters,
                  const std::set<uint32_t>* glyphs);

bool truthy(const pyjson::Value& v);           // Python's bool(value)
const char* type_name(const pyjson::Value& v); // type(value).__name__

} // namespace fighters::subtitles
