// The fighters the importer knows (see definitions.h).

#include "definitions.h"

namespace fighters {

const std::vector<Definition>& definitions() {
    static const std::vector<Definition> all = {
#include "generated/definitions.inc"
    };
    return all;
}

const Definition* definition(std::string_view name) {
    for (const Definition& d : definitions())
        if (name == d.name) return &d;
    return nullptr;
}

const Definition* by_code(std::string_view code) {
    for (const Definition& d : definitions())
        if (code == d.code) return &d;
    return nullptr;
}

std::string display_of(const Definition& d) {
    std::string_view n = d.full_name;
    return std::string(n.substr(0, n.find(" (")));
}

std::vector<std::string> source_pictures(const Definition& d) { return {d.bust.path, d.body.path, d.name_picture}; }

std::string source_name(std::string_view path) {
    size_t slash = path.rfind('/');
    std::string_view base = slash == std::string_view::npos ? path : path.substr(slash + 1);
    return std::string(base.substr(0, base.find('.'))) + ".png";
}

std::string game_name(std::string_view game) {
    return game == "tekken8" ? "Tekken 8" : game == "tekken3" ? "Tekken 3" : "Tekken 7";
}

} // namespace fighters
