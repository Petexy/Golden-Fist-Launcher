// Added fighters' improved models (runtime/src/title/improved_models.h): which files of a made-up pack are taken from
// its improved/ folder, a body's model and textures always from one side; and the choice of them, the start's for as
// long as the game runs (runtime/src/title/fighter_detail.h).

#include "title/fighter_detail.h"
#include "title/improved_models.h"

#include "host/display_settings.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <initializer_list>

namespace fs = std::filesystem;
namespace im = cafe::title::improved_models;
namespace fd = cafe::title::fighter_detail;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

void add(const fs::path& pack, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        fs::create_directories((pack / name).parent_path());
        std::ofstream(pack / name) << name;
    }
}

// The names taken, each checked to be improved/'s file of that name.
std::vector<std::string> taken(const fs::path& pack, std::vector<std::string>* incomplete = nullptr,
                               const std::vector<std::string>& outfits = {"kzx", "kzy"}) {
    std::vector<std::string> names;
    for (const auto& [name, path] : im::files(pack, "kzm", outfits, incomplete)) {
        check(path == pack / "improved" / name, name + " is improved/'s");
        names.push_back(name);
    }
    return names;
}

using Names = std::vector<std::string>;

void test_files(const fs::path& pack) {
    add(pack, {"character.ini", "kzm.nud", "kzm.nut", "kzm.bon", "kzm.xml", "kzm.moveset", "se_Chr_kzm.nus3bank",
               "parts/model/7.nud", "parts/texture/7.nut", "parts/model/900.nud", "parts/texture/900.nut",
               "parts/model/901.nud", "parts/texture/901.nut", "parts/bone/900.bon", "kzx.nud", "kzx.nut", "kzx.bon",
               "kzy.nud", "kzy.nut", "art/costumes.nut"});
    Names incomplete;
    check(taken(pack, &incomplete).empty() && incomplete.empty(), "a pack made before: its plain files, nothing said");

    // The default costume's files, but not all of its textures: a model and textures that do not belong together.
    add(pack, {"improved/kzm.nud", "improved/kzm.nut", "improved/parts/model/900.nud", "improved/parts/texture/900.nut",
               "improved/parts/model/901.nud"});
    check(taken(pack, &incomplete).empty() && incomplete == Names{"kzm"}, "some of a body's files: its plain ones");
    add(pack, {"improved/parts/texture/901.nut"});
    incomplete.clear();
    const Names body{"kzm.nud",             "kzm.nut",             "parts/model/900.nud",
                     "parts/model/901.nud", "parts/texture/900.nut", "parts/texture/901.nut"};
    check(taken(pack, &incomplete) == body && incomplete.empty(), "a whole body: every model and texture of it");

    // An outfit by itself, one side or the other; a skeleton of its own; what the pack has no plain file of; other files.
    add(pack, {"improved/kzx.nud", "improved/kzx.nut", "improved/kzx.bon", "improved/kzy.nut", "improved/kzz.nud",
               "improved/parts/model/7.nud", "improved/parts/model/902.nud", "improved/art/costumes.nut"});
    Names with(body);
    with.insert(with.begin() + 2, {"kzx.bon", "kzx.nud", "kzx.nut"});
    check(taken(pack, &incomplete) == with && incomplete == Names{"kzy"}, "each outfit from one side");
    check(taken(pack, nullptr, {}) == body, "files of an outfit the pack does not list are none of its");

    // A file that is the plain one again is empty: it counts as there, and the plain one is taken.
    std::ofstream(pack / "improved/kzm.nud", std::ios::trunc);
    std::ofstream(pack / "improved/parts/model/901.nud", std::ios::trunc);
    const Names textures{"kzm.nut", "parts/model/900.nud", "parts/texture/900.nut", "parts/texture/901.nut"};
    incomplete.clear();
    check(taken(pack, &incomplete, {}) == textures && incomplete.empty(), "empty files: the plain ones");

    // An outfit's halves are parts too: with one of them missing the outfit is plain, and the default costume is not.
    add(pack, {"improved/kzy.nud", "parts/model/908.nud", "parts/texture/908.nut", "parts/model/909.nud",
               "parts/texture/909.nut", "improved/parts/model/908.nud", "improved/parts/texture/908.nut",
               "improved/parts/model/909.nud"});
    fs::remove_all(pack / "improved/kzx.nud");
    fs::remove_all(pack / "improved/kzx.nut");
    fs::remove_all(pack / "improved/kzx.bon");
    incomplete.clear();
    check(taken(pack, &incomplete) == textures && incomplete == Names{"kzy"}, "an outfit without one of its halves");
    add(pack, {"improved/parts/texture/909.nut"});
    incomplete.clear();
    Names all{"kzm.nut", "kzy.nud", "kzy.nut"};
    all.insert(all.end(), {"parts/model/900.nud", "parts/model/908.nud", "parts/model/909.nud", "parts/texture/900.nut",
                           "parts/texture/901.nut", "parts/texture/908.nut", "parts/texture/909.nut"});
    check(taken(pack, &incomplete) == all && incomplete.empty(), "an outfit with its halves");

    check(im::body_of("kzm.nud", "kzm", {}) == "kzm" && im::body_of("parts/texture/901.nut", "kzm", {}) == "kzm" &&
              im::body_of("kzx.havok.xml", "kzm", {"kzx"}) == "kzx",
          "a file's body");
    check(im::body_of("parts/model/904.nud", "kzm", {"kzx", "kzy"}) == "kzx" &&
              im::body_of("parts/mop/909.mop", "kzm", {"kzx", "kzy"}) == "kzy",
          "an outfit's halves");
    for (const char* name : {"kzx.nud", "kzmm.nud", "parts/model/90.nud", "parts/model/902.nud", "parts/model/904.nud",
                             "parts/model/900a.nud", "alo/model/900.nud", "900.nud", "art/kzm.nut"})
        check(im::body_of(name, "kzm", {}).empty(), std::string(name) + " is of no body");
}

// A game started with the improved models has them until it ends.
void test_choice() {
    namespace display = cafe::host::display;
    ::setenv("XDG_CONFIG_HOME", "/nonexistent", 1); // (never the player's display.ini)
    ::unsetenv("TTT2_FIGHTER_DETAIL");
    display::Settings settings;
    settings.fighter_detail = display::FighterDetail::kImproved;
    display::request(settings);
    check(fd::improved() && !fd::on(), "improved at the start");
    for (const display::FighterDetail other : {display::FighterDetail::kReduced, display::FighterDetail::kStandard}) {
        settings.fighter_detail = other;
        display::request(settings);
        check(!fd::take_choice() && fd::improved() && !fd::on(), "another choice counts from the next start");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const fs::path scratch = argv[1];
    fs::remove_all(scratch);
    test_files(scratch / "kzm");
    test_choice();
    fs::remove_all(scratch);
    if (failures == 0) std::printf("improved_models_test: all passed\n");
    return failures != 0;
}
