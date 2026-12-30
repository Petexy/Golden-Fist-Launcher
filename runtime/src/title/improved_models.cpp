// The improved models of an added fighter (improved_models.h says what and why).

#include "title/improved_models.h"

#include <charconv>
#include <cstdint>
#include <system_error>

namespace cafe::title::improved_models {

namespace {

// The importer's (convert/wardrobe.py OWN_FIRST, OWN_STEP): the numbers of the parts that are a body's own upper and
// lower halves, the pack's own body's first.
constexpr uint32_t kFirstHalf = 900;
constexpr uint32_t kHalves = 2;
constexpr uint32_t kNumbersPerBody = 4;

} // namespace

std::string body_of(const std::string& name, const std::string& code, const std::vector<std::string>& outfits) {
    const auto of = [&](const std::string& body) {
        return name.size() > body.size() && name.compare(0, body.size(), body) == 0 && name[body.size()] == '.' &&
               name.find('/') == std::string::npos;
    };
    if (of(code)) return code;
    for (const std::string& outfit : outfits)
        if (of(outfit)) return outfit;
    const fs::path path(name);
    const std::string stem = path.stem().string();
    uint32_t number = 0;
    const auto [end, error] = std::from_chars(stem.data(), stem.data() + stem.size(), number);
    if (path.parent_path().parent_path() != "parts" || error != std::errc{} || end != stem.data() + stem.size() ||
        number < kFirstHalf || (number - kFirstHalf) % kNumbersPerBody >= kHalves)
        return {};
    const uint32_t body = (number - kFirstHalf) / kNumbersPerBody;
    return body == 0 ? code : body <= outfits.size() ? outfits[body - 1] : std::string();
}

std::map<std::string, fs::path> files(const fs::path& pack, const std::string& code,
                                      const std::vector<std::string>& outfits, std::vector<std::string>* incomplete) {
    std::map<std::string, fs::path> found;
    std::error_code ec;
    const fs::path folder = pack / kFolder;
    if (!fs::is_directory(folder, ec)) return found;
    std::vector<std::string> bodies{code};
    bodies.insert(bodies.end(), outfits.begin(), outfits.end());
    std::map<std::string, std::vector<std::string>> plain; // body -> the pack's files of it
    const auto add = [&](const fs::path& from, const std::string& under) {
        for (const auto& item : fs::directory_iterator(from, ec)) {
            if (!item.is_regular_file(ec)) continue;
            const std::string name = under + item.path().filename().string();
            if (const std::string body = body_of(name, code, outfits); !body.empty()) plain[body].push_back(name);
        }
    };
    add(pack, "");
    for (const char* kind : {"model", "texture", "bone", "mop"}) add(pack / "parts" / kind, std::string("parts/") + kind + "/");
    for (const std::string& body : bodies) {
        std::vector<std::string> improved;
        bool whole = true;
        for (const std::string& name : plain[body]) {
            const std::string kind = fs::path(name).extension().string();
            if (fs::is_regular_file(folder / name, ec)) improved.push_back(name);
            else if (kind == ".nud" || kind == ".nut") whole = false;
        }
        if (whole)
            for (const std::string& name : improved) {
                if (!fs::is_empty(folder / name, ec)) found[name] = folder / name;
            }
        else if (!improved.empty() && incomplete)
            incomplete->push_back(body);
    }
    return found;
}

} // namespace cafe::title::improved_models
