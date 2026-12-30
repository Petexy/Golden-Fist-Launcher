// The rows of the port's settings in the game's OPTIONS (title/graphics_rows.h): what they offer, how they change
// display.ini's settings, when they are locked, and their texts in every language.

#include "title/graphics_rows.h"
#include "title/language.h"

#include "host/game_settings.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>

using namespace cafe::title;
using namespace cafe::host::display;
using graphics::Row;
using menudata::SettingsScreen;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    ++failures;
    std::printf("FAILED: %s\n", what.c_str());
}

std::vector<Row> every_row() {
    std::vector<Row> all = graphics::rows(SettingsScreen::kDisplay);
    for (const Row r : graphics::rows(SettingsScreen::kGraphics)) all.push_back(r);
    return all;
}

void test_values() {
    const graphics::Choices choices{Settings{}};
    for (const Row row : every_row()) {
        const std::string name = "row " + std::to_string(static_cast<int>(row));
        const size_t count = graphics::values(row, choices).size();
        check(count >= 2, name + " has values");
        for (size_t v = 0; v < count; ++v) {
            Settings s;
            graphics::choose(row, choices, v, s);
            check(graphics::value_of(row, choices, s) == v, name + ": what is chosen is what is shown");
            // The settings it writes are ones the file knows.
            check(parse(format(s)).settings == s, name + ": display.ini keeps it");
        }
        Settings s, same;
        graphics::choose(row, choices, count, s);
        check(s == same, name + ": no value beyond the last");
    }
}

// Added fighters' detail, from the least to the most, in the words of the launcher.
void test_detail() {
    language::set(cafe::host::game::kLanguages[0]);
    const graphics::Choices choices{Settings{}};
    check(graphics::values(Row::kFighterDetail, choices) == std::vector<std::string>{"REDUCED", "STANDARD", "IMPROVED"},
          "reduced, standard, improved");
    Settings s;
    s.fighter_detail = FighterDetail::kStandard;
    check(graphics::value_of(Row::kFighterDetail, choices, s) == 1, "standard in the middle");
}

void test_own_values() {
    Settings start;
    start.upscaler = Upscaler::kBilinear;
    start.sharpness = 33;
    const graphics::Choices choices(start);
    const auto names = graphics::values(Row::kSharpness, choices);
    check(names[graphics::value_of(Row::kSharpness, choices, start)] == "33%", "the file's own sharpness is offered");
    check(names.size() == 6, "beside the usual ones");
    Settings s = start;
    graphics::choose(Row::kUpscaler, choices, graphics::value_of(Row::kUpscaler, choices, start), s);
    check(s.upscaler == Upscaler::kBilinear, "the file's own upscaler is offered");
    start.upscaler = Upscaler::kGsr2;
    const graphics::Choices with(start);
    check(graphics::values(Row::kUpscaler, with)[graphics::value_of(Row::kUpscaler, with, start)] == "SNAPDRAGON GSR 2", "GSR 2 by its name");
    start.upscaler = Upscaler::kBilinear;
    start.sharpness = 90; // (set by the launcher since)
    check(names[graphics::value_of(Row::kSharpness, choices, start)] == "100%", "a sharpness not in the list shows as the nearest");
}

void test_sizes() {
    const graphics::Choices choices{Settings{}};
    Settings s;
    s.upscaler = Upscaler::kGsr1;
    const auto offered = [&](Resolution r) {
        const auto at = std::find(std::begin(kUpscaleTargets), std::end(kUpscaleTargets), r) - std::begin(kUpscaleTargets);
        return graphics::offered(Row::kUpscaleTo, choices, static_cast<size_t>(at), s);
    };
    s.resolution = Resolution::k1080;
    check(offered(Resolution::kAuto) && !offered(Resolution::k720) && offered(Resolution::k1080) && offered(Resolution::k1440),
          "an upscaler makes no less than the game draws");
    s.resolution = Resolution::kAuto;
    check(offered(Resolution::k720), "any size beside an automatic one");
    for (const Resolution r : kUpscaleTargets) {
        const bool drawn = std::find(std::begin(kResolutions), std::end(kResolutions), r) != std::end(kResolutions);
        check(offered(r) == drawn, "no size that this device's Resolution does not have");
    }
    s.upscale_to = Resolution::k1080;
    const auto at = std::find(std::begin(kResolutions), std::end(kResolutions), Resolution::k1440) - std::begin(kResolutions);
    graphics::choose(Row::kResolution, choices, static_cast<size_t>(at), s);
    check(s.resolution == Resolution::k1440 && s.upscale_to == Resolution::k1440, "a larger resolution takes the upscaler's size along");
}

void test_locks() {
    language::set(cafe::host::game::kLanguages[0]);
    graphics::Facts f;
    f.hz = 144;
    Settings s;
    s.frame_rate = 60; // (a phone starts with more)
    const auto locked = [&](Row r) { return graphics::state(r, s, f).locked; };
    const auto line = [&](Row r) { return graphics::state(r, s, f).line; };
    check(locked(Row::kUpscaleTo) && locked(Row::kSharpness) && !locked(Row::kUpscaler), "upscaling off");
    s.upscaler = Upscaler::kGsr1;
    check(!locked(Row::kUpscaleTo) && locked(Row::kSharpness), "sharpening is FSR's");
    s.upscaler = Upscaler::kGsr2;
    check(!locked(Row::kUpscaleTo) && locked(Row::kSharpness), "GSR 2 has none");
    s.upscaler = Upscaler::kFsr4;
    check(!locked(Row::kSharpness), "FSR sharpens");
    const std::string about = line(Row::kUpscaler);
    using cafe::gpu::Fsr4;
    f.fsr4 = Fsr4::kCard;
    check(line(Row::kUpscaler).find("AMD Radeon") != std::string::npos && !locked(Row::kUpscaler), "FSR 4 on another make of card");
    f.fsr4 = Fsr4::kMissing;
    check(line(Row::kUpscaler).find("launcher") != std::string::npos, "FSR 4 not downloaded");
    f.gets_fsr4 = graphics::Facts::Gets::kHere;
    check(line(Row::kUpscaler).find("choose it again") != std::string::npos, "... where choosing it gets it");
    f.getting.step = cafe::host::get_fsr4::State::Step::kDownload;
    f.getting.percent = 43;
    check(line(Row::kUpscaler).find(" 40%") != std::string::npos && !locked(Row::kUpscaler), "how far it is, in steps of five");
    s.upscaler = Upscaler::kFsr3;
    check(line(Row::kUpscaler) == about, "nothing of FSR 4 while another is chosen");
    s.upscaler = Upscaler::kFsr4;
    check(locked(Row::kExtraFrames), "no extra frames at 60");
    s.frame_rate = 120;
    check(!locked(Row::kExtraFrames) && line(Row::kFrameRate).find("144") == std::string::npos, "120 on a 144 Hz display");
    s.frame_rate = 240;
    check(line(Row::kFrameRate).find("144") != std::string::npos && !locked(Row::kFrameRate), "more than the display shows is said");
    f.rays_lack = "VK_KHR_ray_query";
    check(locked(Row::kRayTracing) && line(Row::kRayTracing).find(f.rays_lack) != std::string::npos, "a card without ray tracing");
    s.ray_tracing = RayTracing::kHigh;
    check(!locked(Row::kRayTracing), "what is on can be turned off");
    f.neural = graphics::Facts::Neural::kNoFiles;
    check(locked(Row::kNeuralRendering), "Neural Rendering without its files");
    f.neural = graphics::Facts::Neural::kCan;
    const std::string neural = line(Row::kNeuralRendering);
    s.dlss5 = true;
    check(line(Row::kNeuralRendering) != neural, "it comes with the next start");
    s.frame_rate = 120;
    const std::string drawn = line(Row::kExtraFrames);
    f.neural_later = false;
    check(line(Row::kNeuralRendering) != neural && line(Row::kExtraFrames) != drawn, "it stays off after a start that failed");
    f.neural_runs = true;
    check(line(Row::kNeuralRendering) == neural, "or at once");
    s.frame_rate = 60;
    check(locked(Row::kExtraFrames), "no extra frames at 60 again");
    f.frame_rate = 120;
    check(!locked(Row::kExtraFrames), "but with TTT2_FPS");
    f.frame_rate.reset();
    f.upscaler = Upscaler::kOff;
    check(locked(Row::kUpscaleTo) && locked(Row::kSharpness), "TTT2_UPSCALER counts for the rows beside it");
    f.upscaler.reset();
    s.fighter_detail = FighterDetail::kStandard;
    const std::string detail = line(Row::kFighterDetail);
    s.fighter_detail = FighterDetail::kReduced;
    check(line(Row::kFighterDetail) == detail, "reduced and standard at once");
    s.fighter_detail = FighterDetail::kImproved;
    check(line(Row::kFighterDetail).find("next start") != std::string::npos &&
              line(Row::kFighterDetail).find("graphics memory") != std::string::npos && !locked(Row::kFighterDetail),
          "improved with the next start, and what it takes");
    f.improved_now = true;
    check(line(Row::kFighterDetail) == detail, "nothing to wait for once the game has started with it");
    s.fighter_detail = FighterDetail::kReduced;
    check(line(Row::kFighterDetail).find("next start") != std::string::npos && !locked(Row::kFighterDetail),
          "and away from it with the next start too");
    f.variables.emplace_back(Row::kFrameRate, "TTT2_FPS");
    check(locked(Row::kFrameRate) && line(Row::kFrameRate).find("TTT2_FPS") != std::string::npos, "the environment's value counts");
}

size_t letters(const std::string& s) {
    return static_cast<size_t>(std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; }));
}

// Every line in every language is there, is another one than English's, and fits its bar.
void test_texts() {
    std::vector<std::string> english;
    for (size_t l = 0; l < std::size(cafe::host::game::kLanguages); ++l) {
        language::set(cafe::host::game::kLanguages[l]);
        const std::string code(cafe::host::game::kLanguages[l].code);
        const menudata::SettingsMenu menu = graphics::menu(graphics::Choices{Settings{}});
        check(menu.graphics.size() <= menudata::kMaxSettingRows, "the screen has room for GRAPHICS' rows");
        check(menu.display.size() + menudata::kOwnDisplayRows <= 9, "and DISPLAY SETTINGS for the port's");
        std::vector<std::string> lines{menu.label, menu.description, graphics::not_saved()};
        std::vector<size_t> room{30, 60, 100};
        for (const auto* rows : {&menu.graphics, &menu.display}) {
            for (const menudata::SettingRow& row : *rows) {
                if (row.label.starts_with('#')) continue;
                lines.push_back(row.description);
                room.push_back(100);
                check(letters(row.label) <= 36, code + ": a row's name fits: " + row.label);
                for (const std::string& v : row.values) check(letters(v) <= 20, code + ": a value fits: " + v);
            }
        }
        // The reasons, by settings and facts that bring each.
        const auto say = [&](Row row, const Settings& s, const graphics::Facts& f) {
            lines.push_back(graphics::state(row, s, f).line);
            room.push_back(100);
        };
        Settings s;
        graphics::Facts f;
        f.hz = 60;
        s.frame_rate = 60;
        f.rays_lack = "VK_KHR_ray_query";
        s.fighter_detail = FighterDetail::kImproved;
        say(Row::kFighterDetail, s, f);
        say(Row::kUpscaleTo, s, f);
        say(Row::kExtraFrames, s, f);
        say(Row::kRayTracing, s, f);
        using Neural = graphics::Facts::Neural;
        for (const Neural n : {Neural::kCard, Neural::kDriver, Neural::kLacks, Neural::kNoFiles}) {
            f.neural = n;
            f.neural_need = n == Neural::kLacks ? "VK_KHR_cooperative_matrix" : "Mesa 26.2";
            say(Row::kNeuralRendering, s, f);
        }
        f.neural = Neural::kCan;
        s.upscaler = Upscaler::kGsr1;
        say(Row::kSharpness, s, f);
        s.upscaler = Upscaler::kFsr4;
        for (const auto why : {cafe::gpu::Fsr4::kCard, cafe::gpu::Fsr4::kDriver, cafe::gpu::Fsr4::kMissing, cafe::gpu::Fsr4::kBroken}) {
            f.fsr4 = why;
            say(Row::kUpscaler, s, f);
        }
        f.fsr4 = cafe::gpu::Fsr4::kMissing;
        for (const auto gets : {graphics::Facts::Gets::kHere, graphics::Facts::Gets::kLauncherUpdate}) {
            f.gets_fsr4 = gets;
            say(Row::kUpscaler, s, f);
        }
        using Get = cafe::host::get_fsr4::State;
        for (const Get g : {Get{Get::Step::kDownload, 100}, Get{Get::Step::kBuild, 100}, Get{Get::Step::kFailed, 0, Get::Why::kOther},
                            Get{Get::Step::kFailed, 0, Get::Why::kTools}, Get{Get::Step::kFailed, 0, Get::Why::kInternet}}) {
            f.getting = g;
            say(Row::kUpscaler, s, f);
        }
        s.frame_rate = 120;
        say(Row::kFrameRate, s, f);
        f.generated_lacks = true;
        s.extra_frames = ExtraFrames::kFsr;
        say(Row::kExtraFrames, s, f);
        s.extra_frames = ExtraFrames::kDrawn;
        s.dlss5 = true;
        say(Row::kExtraFrames, s, f);
        say(Row::kNeuralRendering, s, f);
        f.neural_later = false;
        say(Row::kNeuralRendering, s, f);
        for (size_t i = 0; i < lines.size(); ++i) {
            check(!lines[i].empty() && letters(lines[i]) <= room[i], code + ": a line fits: " + lines[i]);
            check(lines[i].find("{}") == std::string::npos, code + ": nothing left open: " + lines[i]);
            // (shown as a button's icon, title/text.h, or in no font of the title)
            for (const char* c : {"£", "¥", "¢", "ª", "＼", "³", "»", "┼", "„", "“", "”", "‘", "’", "–", "—", "…"})
                check(lines[i].find(c) == std::string::npos, code + ": the fonts have its letters: " + lines[i]);
            if (l != 0) check(lines[i] != english[i], code + ": a line of its own: " + lines[i]);
        }
        if (l == 0) english = lines;
        check(std::set<std::string>(lines.begin(), lines.end()).size() == lines.size(), code + ": no line twice");
    }
}

} // namespace

int main() {
    test_values();
    test_detail();
    test_own_values();
    test_sizes();
    test_locks();
    test_texts();
    if (failures == 0) std::printf("graphics_rows_test: all passed\n");
    return failures != 0;
}
