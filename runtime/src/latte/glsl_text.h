#pragma once

// Reading the translator's GLSL (translate.h) line by line: which variables an
// expression reads. For what looks through a whole shader: shadow_lookup.cpp,
// traced_light.cpp.

#include <cctype>
#include <cstring>
#include <string_view>
#include <vector>

namespace cafe::latte::text {

inline bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The translation's variables in an expression: R[n].c, PV.c, r.c, PSv, tx .. tt, red.
inline std::vector<std::string_view> variables(std::string_view e) {
    std::vector<std::string_view> found;
    for (size_t i = 0; i < e.size();) {
        if (!word(e[i])) {
            ++i;
            continue;
        }
        const size_t start = i;
        while (i < e.size() && word(e[i])) ++i;
        std::string_view name = e.substr(start, i - start);
        if (start > 0 && e[start - 1] == '.') continue; // (a component)
        const auto component = [&](size_t at) {
            return at + 1 < e.size() && e[at] == '.' && std::strchr("xyzw", e[at + 1]) != nullptr &&
                   (at + 2 == e.size() || !word(e[at + 2]));
        };
        if (name == "R" && i < e.size() && e[i] == '[') {
            const size_t close = e.find(']', i);
            if (close == std::string_view::npos || !component(close + 1)) continue;
            found.push_back(e.substr(start, close + 3 - start));
            i = close + 3;
        } else if ((name == "PV" || name == "r") && component(i)) {
            found.push_back(e.substr(start, i + 2 - start));
            i += 2;
        } else if (name == "PSv" || name == "red" || (name.size() == 2 && name[0] == 't' && std::strchr("xyzwt", name[1]))) {
            found.push_back(name);
        }
    }
    return found;
}

inline std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

inline size_t count(std::string_view text, std::string_view what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string_view::npos; at = text.find(what, at + what.size())) ++n;
    return n;
}

} // namespace cafe::latte::text
