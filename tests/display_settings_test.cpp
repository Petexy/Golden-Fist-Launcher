// The display settings from display.ini (runtime/src/host/display_settings.h):
// what a file says and what is ignored, the text the launcher and the game
// write, where the file is, one setting of it changed, the environment's
// values over the file's, what the player chooses while the game runs, the
// automatic scale, the upscaler's scales and the window's size. Files go to a
// scratch folder.

#include "host/display_settings.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace display = cafe::host::display;
using display::Resolution;

int g_failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("FAIL %s\n", what.c_str());
        ++g_failures;
    }
}

bool has_warning(const display::Parsed& parsed, size_t line, const std::string& part) {
    for (const display::Warning& w : parsed.warnings) {
        if (w.line == line && w.text.find(part) != std::string::npos) return true;
    }
    return false;
}

std::string joined(const std::vector<std::string>& lines) {
    std::string all;
    for (const std::string& line : lines) all += line + "\n";
    return all;
}

std::string text_of(const display::Settings& s) {
    return std::string(s.fullscreen ? "fullscreen" : "windowed") + ", " + std::string(display::name_of(s.resolution)) +
           ", upscaler " + std::string(display::name_of(s.upscaler)) + " to " +
           std::string(display::name_of(s.upscale_to)) + ", " + std::to_string(s.frame_rate) + " fps" +
           (s.input_delay ? ", input delay" : ", no input delay") +
           (s.async_shaders ? ", shaders in the background" : "") +
           (s.precompile_shaders ? ", shaders prepared" : "");
}

std::string text_of(const display::Active& a) {
    char text[192];
    std::snprintf(text, sizeof(text), "%s, scale %g, output scale %g, upscaler %s, %u fps, input delay %s%s",
                  a.fullscreen ? "fullscreen" : "windowed", static_cast<double>(a.scale),
                  static_cast<double>(a.output_scale), std::string(display::name_of(a.upscaler)).c_str(),
                  static_cast<unsigned>(a.fps), a.input_delay ? std::to_string(*a.input_delay).c_str() : "the game's",
                  a.async_shaders ? ", shaders in the background" : "");
    return text;
}

// What resolve gives without an upscaler: the player sees the render size.
display::Active drawn(bool fullscreen, float scale, uint32_t fps, std::optional<uint32_t> input_delay = 0,
                      bool async_shaders = false) {
    display::Active a{fullscreen, scale, fps, input_delay, async_shaders};
    a.output_scale = scale;
    return a;
}

// The same with TTT2_FPS set: whatever the display.
display::Active forced(display::Active a) {
    a.fps_forced = true;
    return a;
}

std::string text_of(const display::Scales& s) {
    return "render " + std::to_string(s.render) + ", output " + std::to_string(s.output);
}

std::string text_of(std::pair<int, int> size) { return std::to_string(size.first) + "x" + std::to_string(size.second); }

void write(const fs::path& file, const std::string& text) {
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

void test_resolutions() {
    const struct {
        Resolution resolution;
        const char* name;
        float scale;
    } expected[] = {
#if !defined(__ANDROID__)
        {Resolution::kAuto, "auto", 0.0f},      {Resolution::k360, "640x360", 0.5f},
        {Resolution::k480, "854x480", 2.0f / 3}, {Resolution::k540, "960x540", 0.75f},
        {Resolution::k720, "1280x720", 1.0f},   {Resolution::k1080, "1920x1080", 1.5f},
        {Resolution::k1440, "2560x1440", 2.0f}, {Resolution::k2160, "3840x2160", 3.0f},
        {Resolution::k2880, "5120x2880", 4.0f},
#else
        {Resolution::kAuto, "auto", 0.0f},      {Resolution::k360, "640x360", 0.5f},
        {Resolution::k540, "960x540", 0.75f},   {Resolution::k720, "1280x720", 1.0f},
        {Resolution::k1080, "1920x1080", 1.5f}, {Resolution::k1440, "2560x1440", 2.0f},
#endif
    };
    check(std::size(display::kResolutions) == std::size(expected),
          "the launcher's resolutions: " + std::to_string(std::size(display::kResolutions)));
    for (size_t i = 0; i < std::size(expected) && i < std::size(display::kResolutions); ++i) {
        const Resolution r = display::kResolutions[i];
        const std::string what = std::string("resolution ") + expected[i].name;
        check(r == expected[i].resolution, what + ": in the launcher's order");
        check(display::name_of(r) == expected[i].name, what + ": name");
        check(display::scale_of(r) == expected[i].scale, what + ": scale");
        check(display::resolution_named(expected[i].name) == r, what + ": named");
    }

    // Every system reads every name (the numbers kept from before: Android's
    // 360 and 540 were 6 and 7).
    for (const auto& [r, name] : std::vector<std::pair<Resolution, const char*>>{
             {Resolution::k360, "640x360"}, {Resolution::k480, "854x480"}, {Resolution::k540, "960x540"},
             {Resolution::k2160, "3840x2160"}, {Resolution::k2880, "5120x2880"}}) {
        check(display::resolution_named(name) == r && display::name_of(r) == name,
              std::string("resolution ") + name + " read everywhere");
    }
    check(static_cast<int>(Resolution::k2880) == 5 && static_cast<int>(Resolution::k360) == 6 &&
              static_cast<int>(Resolution::k540) == 7 && static_cast<int>(Resolution::k480) == 8,
          "the resolutions keep their numbers");

    // Letters in either case; nothing else is a resolution.
    check(display::resolution_named("AUTO") == Resolution::kAuto && display::resolution_named("Auto") ==
              Resolution::kAuto && display::resolution_named("1920X1080") == Resolution::k1080,
          "resolution names in either case");
    for (const char* name : {"", "native", "1366x768", "1920 x 1080", "1920*1080", "1080p", "1920x1080p", "1.5",
                             "2", "1920x1080x", "x1920x1080"}) {
        check(!display::resolution_named(name), std::string("no resolution named \"") + name + "\"");
    }

    // TTT2_SCALE's values.
    const struct {
        const char* text;
        Resolution resolution;
    } scales[] = {
        {"1", Resolution::k720},     {"1.5", Resolution::k1080},  {"2", Resolution::k1440},
        {"3", Resolution::k2160},    {"4", Resolution::k2880},    {"2.0", Resolution::k1440},
        {"1.50", Resolution::k1080}, {"4.0", Resolution::k2880},  {"1.0", Resolution::k720},
        {"0.5", Resolution::k360},   {"0.75", Resolution::k540},  {"0.667", Resolution::k480},
        {"0.6667", Resolution::k480}, {"0.66667", Resolution::k480}, {" 0.5 ", Resolution::k360},
    };
    for (const auto& s : scales) {
        check(display::resolution_of_scale(s.text) == s.resolution, std::string("scale \"") + s.text + "\"");
    }
    for (const char* text : {"", "0", "0.0", "0.25", "0.6", "0.66", "0.67", "1.25", "2.5", "5", "8", "16", "-1", "-2",
                             "-0.5", "1,5", "two", "2x", "x2", "1.5.0", "nan", "inf", "auto", "1280x720", "2/3"}) {
        check(!display::resolution_of_scale(text), std::string("no scale \"") + text + "\"");
    }
}

void test_auto_scale() {
    // Enough to cover the display: 1080p and 1440p get 2560x1440, 4K
    // 3840x2160, at most 5120x2880.
    const struct {
        uint32_t height;
        float scale;
    } expected[] = {
        {0, 1},    {480, 1},  {720, 1},  {721, 2},  {768, 2},  {800, 2},  {1080, 2},
        {1200, 2}, {1440, 2}, {1441, 3}, {1600, 3}, {2160, 3}, {2161, 4}, {2880, 4},
        {4320, 4}, {std::numeric_limits<uint32_t>::max(), 4},
    };
    for (const auto& e : expected) {
        const float scale = display::auto_scale(e.height);
        check(scale == e.scale, "auto scale on " + std::to_string(e.height) + " pixels: " + std::to_string(scale));
    }
}

void test_window_size() {
    const struct {
        const char* what;
        int width, height;
        float density, scale;
        std::pair<int, int> size;
    } expected[] = {
        // 1080p: only 1280x720 fits with room to spare.
        {"1080p, automatic", 1920, 1080, 1.0f, 0.0f, {1280, 720}},
        {"1080p, 1280x720", 1920, 1080, 1.0f, 1.0f, {1280, 720}},
        {"1080p, 1920x1080 does not fit", 1920, 1080, 1.0f, 1.5f, {1280, 720}},
        {"1080p, 2560x1440 does not fit", 1920, 1080, 1.0f, 2.0f, {1280, 720}},
        // 1440p at 125 %: the desktop is 2048x1152 units.
        {"1440p at 1.25, automatic", 2048, 1152, 1.25f, 0.0f, {1280, 720}},
        {"1440p at 1.25, 1280x720", 2048, 1152, 1.25f, 1.0f, {1024, 576}},
        {"1440p at 1.25, 1920x1080", 2048, 1152, 1.25f, 1.5f, {1536, 864}},
        {"1440p at 1.25, 2560x1440 does not fit", 2048, 1152, 1.25f, 2.0f, {1280, 720}},
        {"1440p, automatic", 2560, 1440, 1.0f, 0.0f, {1920, 1080}},
        {"1440p, 1920x1080", 2560, 1440, 1.0f, 1.5f, {1920, 1080}},
        {"1440p, 1280x720", 2560, 1440, 1.0f, 1.0f, {1280, 720}},
        {"1440p, 2560x1440 does not fit", 2560, 1440, 1.0f, 2.0f, {1920, 1080}},
        // 4K: today's rule leaves 3200x1800.
        {"4K, automatic", 3840, 2160, 1.0f, 0.0f, {3200, 1800}},
        {"4K, 2560x1440", 3840, 2160, 1.0f, 2.0f, {2560, 1440}},
        {"4K, 3840x2160 does not fit", 3840, 2160, 1.0f, 3.0f, {3200, 1800}},
        {"4K, 5120x2880 does not fit", 3840, 2160, 1.0f, 4.0f, {3200, 1800}},
        {"4K at 2, automatic", 1920, 1080, 2.0f, 0.0f, {1280, 720}},
        {"4K at 2, 1280x720", 1920, 1080, 2.0f, 1.0f, {640, 360}},
        {"4K at 2, 2560x1440", 1920, 1080, 2.0f, 2.0f, {1280, 720}},
        {"4K at 2, 3840x2160 does not fit", 1920, 1080, 2.0f, 3.0f, {1280, 720}},
        // Exactly 64 units across and 128 down to spare, and one less (at 1.25:
        // the multiples of 640x360 are other sizes).
        {"room to spare, exactly", 1600, 992, 1.25f, 1.5f, {1536, 864}},
        {"one unit too narrow", 1599, 992, 1.25f, 1.5f, {1280, 720}},
        {"one unit too low", 1600, 991, 1.25f, 1.5f, {1280, 720}},
        // A small desktop still gets the smallest multiple.
        {"1366x768", 1366, 768, 1.0f, 0.0f, {640, 360}},
        {"no desktop", 0, 0, 1.0f, 0.0f, {640, 360}},
        {"no density", 3840, 2160, 0.0f, 2.0f, {3200, 1800}},
        // Drawn smaller than the title without an upscaler: a window that size.
        {"1080p, 640x360", 1920, 1080, 1.0f, 0.5f, {640, 360}},
        {"1080p, 854x480", 1920, 1080, 1.0f, 2.0f / 3, {853, 480}},
        {"1080p, 960x540", 1920, 1080, 1.0f, 0.75f, {960, 540}},
    };
    for (const auto& e : expected) {
        const std::pair<int, int> size = display::window_size(e.width, e.height, e.density, e.scale);
        check(size == e.size, std::string("window on ") + e.what + ": " + text_of(size));
    }

#if !defined(__ANDROID__)
    // With an upscaler the window has the size it makes, never the render size.
    std::vector<std::string> log;
    display::Settings up;
    up.resolution = Resolution::k360;
    up.upscaler = display::Upscaler::kFsr3;
    up.upscale_to = Resolution::k1080;
    const display::Active active = display::resolve(up, nullptr, nullptr, nullptr, nullptr, nullptr, log);
    check(display::window_size(2560, 1440, 1.0f, active.output_scale) == std::pair<int, int>{1920, 1080},
          "window on 1440p, 640x360 upscaled to 1920x1080: " +
              text_of(display::window_size(2560, 1440, 1.0f, active.output_scale)));
    up.upscale_to = Resolution::kAuto;
    const display::Active automatic = display::resolve(up, nullptr, nullptr, nullptr, nullptr, nullptr, log);
    check(display::window_size(2560, 1440, 1.0f, automatic.output_scale) == std::pair<int, int>{1920, 1080},
          "window on 1440p, upscaled to the display's size: the largest multiple of 640x360");
    up.upscaler = display::Upscaler::kOff;
    const display::Active off = display::resolve(up, nullptr, nullptr, nullptr, nullptr, nullptr, log);
    check(display::window_size(2560, 1440, 1.0f, off.output_scale) == std::pair<int, int>{640, 360},
          "window on 1440p, 640x360 without an upscaler: 640x360");
#endif
}

// The render and output scales of a run (display::scales): the upscaler's
// automatic target is the display's height over 720 exactly, its automatic
// render scale half of that, and the game never draws more than it shows.
void test_scales() {
    using display::Upscaler;
    const auto active = [](Upscaler upscaler, float scale, float output_scale) {
        display::Active a;
        a.upscaler = upscaler;
        a.scale = scale;
        a.output_scale = upscaler == Upscaler::kOff ? scale : output_scale;
        return a;
    };
    const struct {
        const char* what;
        display::Active active;
        uint32_t height;
        display::Scales scales;
    } expected[] = {
        // Off: as before (auto_scale: 2 on 1080p, 3 on 4K; phones less), output the same.
        {"off, automatic on 1080p", active(Upscaler::kOff, 0, 0), 1080,
         {display::auto_scale(1080), display::auto_scale(1080)}},
        {"off, automatic on 4K", active(Upscaler::kOff, 0, 0), 2160,
         {display::auto_scale(2160), display::auto_scale(2160)}},
        {"off, 1920x1080", active(Upscaler::kOff, 1.5f, 0), 2160, {1.5f, 1.5f}},
        {"off, 640x360", active(Upscaler::kOff, 0.5f, 0), 1080, {0.5f, 0.5f}},
        // On, both automatic: the display's height, and half of it.
        {"fsr3, automatic on 1080p", active(Upscaler::kFsr3, 0, 0), 1080, {0.75f, 1.5f}},
        {"fsr3, automatic on 1440p", active(Upscaler::kFsr3, 0, 0), 1440, {1, 2}},
        {"fsr4, automatic on 4K", active(Upscaler::kFsr4, 0, 0), 2160, {1.5f, 3}},
        {"fsr3, automatic on 720p", active(Upscaler::kFsr3, 0, 0), 720, {0.5f, 1}},
        {"fsr3, automatic on 1200 lines", active(Upscaler::kFsr3, 0, 0), 1200, {1200.0f / 720 / 2, 1200.0f / 720}},
        {"fsr3, automatic, display not known", active(Upscaler::kFsr3, 0, 0), 0, {0.5f, 1}},
        {"fsr3, automatic on 600 lines", active(Upscaler::kFsr3, 0, 0), 600, {0.5f, 1}},
        {"fsr3, automatic on 8K", active(Upscaler::kFsr3, 0, 0), 4320, {2, 4}},
        // Chosen sizes.
        {"fsr3, 640x360 to 1920x1080", active(Upscaler::kFsr3, 0.5f, 1.5f), 2160, {0.5f, 1.5f}},
        {"fsr3, 854x480 to automatic on 1440p", active(Upscaler::kFsr3, 2.0f / 3, 0), 1440, {2.0f / 3, 2}},
        {"fsr3, automatic to 3840x2160 on 1080p", active(Upscaler::kFsr3, 0, 3), 1080, {1.5f, 3}},
        // Never drawn larger than shown.
        {"fsr3, 3840x2160 to automatic on 1080p", active(Upscaler::kFsr3, 3, 0), 1080, {1.5f, 1.5f}},
        {"fsr4, 1280x720 to 1280x720", active(Upscaler::kFsr4, 1, 1), 1080, {1, 1}},
        // The upscalers of one picture: the same.
        {"gsr1, automatic on 1080p", active(Upscaler::kGsr1, 0, 0), 1080, {0.75f, 1.5f}},
        {"bilinear, 1280x720 to 1920x1080", active(Upscaler::kBilinear, 1, 1.5f), 2160, {1, 1.5f}},
#if defined(__ANDROID__)
        {"gsr1, automatic on a phone's 1440 lines", active(Upscaler::kGsr1, 0, 0), 1440, {0.75f, 1.5f}},
#endif
    };
    for (const auto& e : expected) {
#if defined(__ANDROID__)
        // (Phones: an automatic target is 1920x1080 at most, below.)
        if (e.active.output_scale == 0 && e.scales.output > 1.5f && e.active.upscaler != Upscaler::kOff) continue;
#endif
        const display::Scales got = display::scales(e.active, e.height);
        check(got == e.scales, std::string("scales, ") + e.what + ": " + text_of(got));
    }
}

void test_parse_good() {
    const display::Parsed parsed = display::parse("# my settings\n"
                                                  "fullscreen = yes\n"
                                                  "\n"
                                                  "resolution=1920x1080   # comment\n"
                                                  "\tinterpolation\t=\tno\t\n"
                                                  "input_delay = yes\n"
                                                  "async_shaders = yes\n"
                                                  "precompile_shaders = yes\n");
    check(parsed.warnings.empty(), "good file: no warnings");
    check(parsed.given == 6, "good file: 6 given");
    check(parsed.settings.upscaler == display::Upscaler::kOff && parsed.settings.upscale_to == Resolution::kAuto,
          "good file: no upscaler unless told");
    check(parsed.settings == display::Settings{true, Resolution::k1080, 60, true, true, true},
          "good file: " + text_of(parsed.settings));

    // Every value, in either case.
    const struct {
        const char* value;
        bool on;
    } values[] = {
        {"yes", true},  {"true", true},   {"on", true},   {"1", true},   {"YES", true},  {"True", true},
        {"On", true},   {"no", false},    {"false", false}, {"off", false}, {"0", false}, {"NO", false},
        {"FALSE", false}, {"Off", false},
    };
    for (const auto& v : values) {
        const display::Parsed full = display::parse(std::string("fullscreen = ") + v.value + "\n");
        check(full.warnings.empty() && full.given == 1 && full.settings.fullscreen == v.on &&
                  full.settings.resolution == Resolution::kAuto && full.settings.frame_rate == 60,
              std::string("fullscreen = ") + v.value);
        const display::Parsed interpolation = display::parse(std::string("interpolation = ") + v.value + "\n");
        check(interpolation.warnings.empty() && interpolation.given == 1 &&
                  interpolation.settings.frame_rate == (v.on ? 120 : 60) && !interpolation.settings.fullscreen &&
                  interpolation.settings.resolution == Resolution::kAuto,
              std::string("interpolation = ") + v.value);
        const display::Parsed delay = display::parse(std::string("input_delay = ") + v.value + "\n");
        check(delay.warnings.empty() && delay.given == 1 && delay.settings.input_delay == v.on &&
                  !delay.settings.fullscreen && delay.settings.frame_rate == 60,
              std::string("input_delay = ") + v.value);
        const display::Parsed shaders = display::parse(std::string("async_shaders = ") + v.value + "\n");
        check(shaders.warnings.empty() && shaders.given == 1 && shaders.settings.async_shaders == v.on &&
                  !shaders.settings.fullscreen && shaders.settings.frame_rate == 60 && !shaders.settings.input_delay,
              std::string("async_shaders = ") + v.value);
        const display::Parsed prepared = display::parse(std::string("precompile_shaders = ") + v.value + "\n");
        check(prepared.warnings.empty() && prepared.given == 1 && prepared.settings.precompile_shaders == v.on &&
                  !prepared.settings.async_shaders && prepared.settings.frame_rate == 60,
              std::string("precompile_shaders = ") + v.value);
    }
    for (const Resolution r : display::kResolutions) {
        std::string name(display::name_of(r));
        for (int upper = 0; upper < 2; ++upper) {
            if (upper) {
                for (char& c : name) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
            }
            const display::Parsed one = display::parse("resolution = " + name + "\n");
            check(one.warnings.empty() && one.given == 1 && one.settings.resolution == r &&
                      !one.settings.fullscreen && one.settings.frame_rate == 60,
                  "resolution = " + name);
        }
    }

    for (const display::Upscaler u : display::kUpscalers) {
        std::string name(display::name_of(u));
        for (int upper = 0; upper < 2; ++upper) {
            if (upper) {
                for (char& c : name) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
            }
            const display::Parsed one = display::parse("upscaler = " + name + "\n");
            check(one.warnings.empty() && one.given == 1 && one.settings.upscaler == u &&
                      one.settings.resolution == Resolution::kAuto,
                  "upscaler = " + name);
        }
    }
    for (const Resolution r : display::kUpscaleTargets) {
        std::string name(display::name_of(r));
        for (int upper = 0; upper < 2; ++upper) {
            if (upper) {
                for (char& c : name) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
            }
            const display::Parsed one = display::parse("upscale_to = " + name + "  # target\n");
            check(one.warnings.empty() && one.given == 1 && one.settings.upscale_to == r &&
                      one.settings.upscaler == display::Upscaler::kOff,
                  "upscale_to = " + name);
        }
    }
    check(display::name_of(display::Upscaler::kOff) == "off" && display::name_of(display::Upscaler::kFsr3) == "fsr3" &&
              display::name_of(display::Upscaler::kFsr4) == "fsr4" &&
              display::name_of(display::Upscaler::kBilinear) == "bilinear" &&
              display::name_of(display::Upscaler::kGsr1) == "gsr1" && display::name_of(display::Upscaler::kGsr2) == "gsr2",
          "upscaler names");

    for (const char* empty : {"", "\n\n", "# nothing\n   \n\t# else\n"}) {
        const display::Parsed nothing = display::parse(empty);
        check(nothing.warnings.empty() && nothing.given == 0 && nothing.settings == display::Settings{},
              "no settings: defaults");
    }
    const display::Parsed windows = display::parse("\xEF\xBB\xBF"
                                                   "fullscreen = yes\r\n"
                                                   "\r\n"
                                                   "resolution = 3840x2160 # 4K\r\n");
    check(windows.warnings.empty() && windows.given == 2 &&
              windows.settings == display::Settings{true, Resolution::k2160},
          "byte order mark and CRLF: " + text_of(windows.settings));
    const display::Parsed last = display::parse("frame_rate = 180");
    check(last.warnings.empty() && last.given == 1 && last.settings.frame_rate == 180, "no newline at the end");
}

void test_comments() {
    const display::Parsed parsed = display::parse("#fullscreen = yes\n"                 // 1
                                                  "   # resolution = 1280x720\n"        // 2
                                                  "fullscreen = yes#\n"                 // 3
                                                  "resolution = 1280x720 #1920x1080\n"  // 4
                                                  "interpolation = # no\n"              // 5
                                                  "interpolation\t# = no\n");           // 6
    check(!parsed.settings.fullscreen, "commented-out line");
    check(has_warning(parsed, 3, "fullscreen: \"yes#\" is not yes or no"), "# inside a word is no comment");
    check(parsed.settings.resolution == Resolution::k720, "comment after a space");
    check(has_warning(parsed, 5, "interpolation: \"\" is not yes or no") && parsed.settings.frame_rate == 60,
          "only a comment as value");
    check(has_warning(parsed, 6, "not \"name = value\": \"interpolation\""), "the = inside a comment");
    check(parsed.given == 1 && parsed.warnings.size() == 3, "comments: counts " + std::to_string(parsed.given) +
                                                                " given, " + std::to_string(parsed.warnings.size()) +
                                                                " warnings");
}

void test_bad() {
    const display::Parsed parsed = display::parse("fullscreen yes\n"                // 1: no =
                                                  "= yes\n"                         // 2: no name
                                                  "vsync = yes\n"                   // 3: unknown setting
                                                  "Fullscreen = yes\n"              // 4: names are exact
                                                  "RESOLUTION = 1920x1080\n"        // 5
                                                  "fullscreen = maybe\n"            // 6
                                                  "fullscreen = 2\n"                // 7
                                                  "fullscreen = y\n"                // 8
                                                  "interpolation =\n"               // 9
                                                  "interpolation = yes please\n"    // 10
                                                  "resolution = 1366x768\n"         // 11
                                                  "resolution = 1920 x 1080\n"      // 12
                                                  "resolution = 1080p\n"            // 13
                                                  "resolution = 1.5\n"              // 14: a scale, not a size
                                                  "resolution = 1920x1080 = big\n"  // 15
                                                  "resolution =\n"                  // 16
                                                  "upscaler = fsr\n"                // 17
                                                  "upscaler = dlss\n"               // 18
                                                  "upscaler = yes\n"                // 19
                                                  "upscale_to = 640x360\n"          // 20: not a target
                                                  "upscale_to = 854x480\n"          // 21
                                                  "upscale_to = 1.5\n"              // 22: a scale, not a size
                                                  "upscale_to = 1366x768\n"         // 23
                                                  "upscale_to =\n");                // 24
    check(has_warning(parsed, 1, "not \"name = value\": \"fullscreen yes\""), "line without =");
    check(has_warning(parsed, 2, "unknown setting \"\""), "line without a name");
    check(has_warning(parsed, 3, "unknown setting \"vsync\""), "unknown setting");
    check(has_warning(parsed, 4, "unknown setting \"Fullscreen\"") &&
              has_warning(parsed, 5, "unknown setting \"RESOLUTION\""),
          "names are case-sensitive");
    check(has_warning(parsed, 6, "fullscreen: \"maybe\" is not yes or no"), "maybe");
    check(has_warning(parsed, 7, "fullscreen: \"2\" is not yes or no"), "2");
    check(has_warning(parsed, 8, "fullscreen: \"y\" is not yes or no"), "y");
    check(has_warning(parsed, 9, "interpolation: \"\" is not yes or no"), "no value");
    check(has_warning(parsed, 10, "interpolation: \"yes please\" is not yes or no"), "two words");
    for (const auto& [line, value] : std::vector<std::pair<size_t, std::string>>{
             {11, "1366x768"}, {12, "1920 x 1080"}, {13, "1080p"}, {14, "1.5"}, {15, "1920x1080 = big"}, {16, ""}}) {
        check(has_warning(parsed, line, "resolution: \"" + value + "\" is not auto, 640x360, 854x480, 960x540, "
                                                                   "1280x720, 1920x1080, 2560x1440, 3840x2160 or "
                                                                   "5120x2880"),
              "resolution \"" + value + "\"");
    }
    for (const auto& [line, value] :
         std::vector<std::pair<size_t, std::string>>{{17, "fsr"}, {18, "dlss"}, {19, "yes"}}) {
        check(has_warning(parsed, line, "upscaler: \"" + value + "\" is not off, bilinear, gsr1, gsr2, fsr3 or fsr4"),
              "upscaler \"" + value + "\"");
    }
    for (const auto& [line, value] : std::vector<std::pair<size_t, std::string>>{
             {20, "640x360"}, {21, "854x480"}, {22, "1.5"}, {23, "1366x768"}, {24, ""}}) {
        check(has_warning(parsed, line, "upscale_to: \"" + value + "\" is not auto, 1280x720, 1920x1080, 2560x1440, "
                                                                   "3840x2160 or 5120x2880"),
              "upscale_to \"" + value + "\"");
    }
    check(parsed.warnings.size() == 24, "bad file: one warning per bad line, " +
                                            std::to_string(parsed.warnings.size()));
    check(parsed.settings == display::Settings{} && parsed.given == 0, "bad lines keep the defaults");
}

void test_duplicates() {
    const display::Parsed twice = display::parse("fullscreen = yes\nresolution = auto\nfullscreen = no\n");
    check(!twice.settings.fullscreen, "a setting given twice takes the later value");
    check(twice.given == 2, "a setting given twice counts once");
    check(twice.warnings.size() == 1 && has_warning(twice, 1, "fullscreen: given again on line 3"),
          "a setting given twice is told on the earlier line");

    const display::Parsed thrice = display::parse("resolution = 1280x720\nresolution = 1920x1080\n"
                                                  "resolution = 2560x1440\n");
    check(thrice.settings.resolution == Resolution::k1440 && thrice.given == 1, "three times: the last value");
    check(thrice.warnings.size() == 2 && has_warning(thrice, 1, "resolution: given again on line 2") &&
              has_warning(thrice, 2, "resolution: given again on line 3"),
          "three times: the two earlier lines are told");

    const display::Parsed bad_again = display::parse("fullscreen = yes\nfullscreen = nope\n");
    check(bad_again.settings.fullscreen && bad_again.given == 1, "a bad repeat keeps the good value");
    check(bad_again.warnings.size() == 1 && has_warning(bad_again, 2, "is not yes or no"),
          "a bad repeat: only its own warning");
    const display::Parsed bad_first = display::parse("fullscreen = nope\nfullscreen = yes\n");
    check(bad_first.settings.fullscreen && bad_first.given == 1 && bad_first.warnings.size() == 1 &&
              has_warning(bad_first, 1, "is not yes or no"),
          "a bad line, then a good one");

    const display::Parsed order = display::parse("interpolation = no\nvsync = 1\ninterpolation = yes\n");
    check(order.warnings.size() == 2 && order.warnings[0].line == 1 && order.warnings[1].line == 2,
          "warnings in line order");
}

void test_format() {
    const std::string text = display::format(display::Settings{});
    std::vector<std::string> lines;
    for (size_t start = 0; start < text.size();) {
        const size_t end = text.find('\n', start);
        lines.push_back(text.substr(start, end - start));
        start = end == std::string::npos ? text.size() : end + 1;
    }
    check(!text.empty() && text.back() == '\n', "the text ends with a newline");
    check(lines.size() == 19, "a header of two lines and seventeen settings: " + std::to_string(lines.size()) + " lines");
    check(display::Settings{}.precompile_shaders, "the launcher prepares shaders before Play unless told not to");
    check(!display::Settings{}.async_shaders, "shaders compile as they are needed unless the player chooses otherwise");
    if (lines.size() == 18) {
        check(lines[0].starts_with("# ") && lines[1].starts_with("# "), "the header is a comment");
        check(text.find("Tekken Tag Tournament 2") != std::string::npos && text.find("ttt2") == std::string::npos,
              "the header names the game as players know it");
        check(lines[2].starts_with("fullscreen = no  # "), "fullscreen line: " + lines[2]);
        check(lines[3].starts_with("resolution = auto  # "), "resolution line: " + lines[3]);
        check(lines[4].starts_with("upscaler = off  # "), "upscaler line: " + lines[4]);
        check(lines[5].starts_with("upscale_to = auto  # "), "upscale_to line: " + lines[5]);
        check(lines[6].starts_with("sharpness = 50  # "), "sharpness line: " + lines[6]);
        check(lines[7].starts_with("frame_rate = 60  # "), "frame rate line: " + lines[7]);
        check(lines[8].starts_with("interpolation = no  # "), "interpolation line: " + lines[8]);
        check(lines[9].starts_with("extra_frames = drawn  # "), "extra frames line: " + lines[9]);
        check(lines[10].starts_with("input_delay = no  # "), "input delay line: " + lines[10]);
        check(lines[11].starts_with("async_shaders = no  # "), "shaders line: " + lines[11]);
        check(lines[12].starts_with("precompile_shaders = yes  # "), "prepared shaders line: " + lines[12]);
        check(lines[13].starts_with("picture = fill  # "), "picture line: " + lines[13]);
        check(lines[14].starts_with("fighter_detail = standard  # "), "fighters' detail line: " + lines[14]);
        check(lines[15].starts_with("deep_snow = yes  # "), "deep snow line: " + lines[15]);
        check(lines[16].starts_with("select_models = yes  # "), "3D fighters on the select screen line: " + lines[16]);
        check(lines[17].starts_with("dlss5 = off  # "), "dlss5 line: " + lines[17]);
        check(lines[18].starts_with("ray_tracing = off  # "), "ray tracing line: " + lines[18]);
    }

    // Everything the launcher can write is read back as it was meant.
    for (const bool fullscreen : {false, true}) {
        for (const Resolution resolution : display::kResolutions) {
            for (const uint32_t frame_rate : display::kFrameRates) {
                for (const bool input_delay : {false, true}) {
                    for (const display::Picture picture : display::kPictures) {
                        for (const display::FighterDetail detail : display::kFighterDetails) {
                            for (const bool deep_snow : {false, true}) {
                                display::Settings settings{fullscreen, resolution, frame_rate, input_delay};
                                settings.picture = picture;
                                settings.fighter_detail = detail;
                                settings.deep_snow = deep_snow;
                                const display::Parsed parsed = display::parse(display::format(settings));
                                check(parsed.settings == settings && parsed.given == 17 && parsed.warnings.empty(),
                                      "round trip of " + text_of(settings) + ", picture " +
                                          std::string(display::name_of(picture)) + ", fighters' detail " +
                                          std::string(display::name_of(detail)) +
                                          (deep_snow ? ", deep snow" : ", flat snow"));
                            }
                        }
                    }
                }
            }
        }
    }
}

// Every upscaler with every target and every resolution, read back as written.
void test_format_upscaler() {
    for (const display::Upscaler upscaler : display::kUpscalers) {
        for (const Resolution target : display::kUpscaleTargets) {
            for (const Resolution resolution : display::kResolutions) {
                display::Settings settings;
                settings.resolution = resolution;
                settings.upscaler = upscaler;
                settings.upscale_to = target;
                const display::Parsed parsed = display::parse(display::format(settings));
                check(parsed.settings == settings && parsed.given == 17 && parsed.warnings.empty(),
                      "round trip of " + text_of(settings));
            }
        }
    }
}

// How the frames between the title's are made (display.ini's extra_frames, TTT2_EXTRA_FRAMES).
void test_extra_frames() {
    using display::ExtraFrames;
    check(display::Settings{}.extra_frames == ExtraFrames::kDrawn, "extra frames are drawn unless the player chooses otherwise");
    check(display::name_of(ExtraFrames::kDrawn) == "drawn" && display::name_of(ExtraFrames::kFsr) == "fsr",
          "extra frames' names");
    check(display::extra_frames_named("FSR") == ExtraFrames::kFsr && display::extra_frames_named(" drawn ") == ExtraFrames::kDrawn,
          "extra frames named, either case");
    for (const char* name : {"", "yes", "fsr3", "generated"}) {
        check(!display::extra_frames_named(name), std::string("no extra frames named \"") + name + "\"");
    }
    display::Settings settings;
    settings.extra_frames = ExtraFrames::kFsr;
    const display::Parsed back = display::parse(display::format(settings));
    check(back.settings == settings && back.warnings.empty(), "extra_frames = fsr read back");
    const display::Parsed bad = display::parse("extra_frames = dlss\n");
    check(bad.settings.extra_frames == ExtraFrames::kDrawn && bad.warnings.size() == 1 &&
              bad.warnings[0].text == "extra_frames: \"dlss\" is not drawn or fsr",
          "extra_frames = dlss left out with a warning");
    std::vector<std::string> log;
    const auto resolved = [&](const display::Settings& s, const char* extra_frames) {
        log.clear();
        return display::resolve(s, nullptr, nullptr, nullptr, nullptr, nullptr, log, nullptr, nullptr, nullptr, extra_frames)
            .extra_frames;
    };
#if defined(__ANDROID__)
    check(resolved(settings, nullptr) == ExtraFrames::kDrawn && log.size() == 1, "Android: always drawn");
    return;
#endif
    check(resolved(settings, nullptr) == ExtraFrames::kFsr && log.empty(), "the file's");
    check(resolved(settings, "drawn") == ExtraFrames::kDrawn &&
              log == std::vector<std::string>{"display: TTT2_EXTRA_FRAMES=drawn"},
          "TTT2_EXTRA_FRAMES=drawn over fsr: " + joined(log));
    check(resolved({}, "fsr") == ExtraFrames::kFsr, "TTT2_EXTRA_FRAMES=fsr over drawn");
    check(resolved({}, "fsr4") == ExtraFrames::kDrawn &&
              log == std::vector<std::string>{"display: TTT2_EXTRA_FRAMES=fsr4 is not drawn or fsr, ignored"},
          "TTT2_EXTRA_FRAMES=fsr4: " + joined(log));
}

// The frame rate: display.ini's frame_rate, or interpolation in a file from before it; what older versions read of a
// file with both; and what a display is fast enough for.
void test_frame_rate() {
    check(display::Settings{}.frame_rate == 60, "60 fps unless the player chooses more");
    check(display::parse("").settings.frame_rate == 60 && display::parse("resolution = 1920x1080\n").settings.frame_rate == 60,
          "a file without a frame rate: 60");
    for (const uint32_t rate : {60u, 120u, 180u, 240u}) {
        const std::string line = "frame_rate = " + std::to_string(rate) + "\n";
        const display::Parsed one = display::parse(line);
        check(one.settings.frame_rate == rate && one.given == 1 && one.warnings.empty(), line);
        // (Whatever interpolation says, on either side of it.)
        for (const char* old : {"interpolation = yes\n", "interpolation = no\n"}) {
            check(display::parse(line + old).settings.frame_rate == rate &&
                      display::parse(old + line).settings.frame_rate == rate && display::parse(old + line).warnings.empty(),
                  line + old);
        }
        // What a version before frame_rate reads of it: 120 for more than 60.
        display::Settings settings;
        settings.frame_rate = rate;
        check(display::format(settings).find(rate > 60 ? "\ninterpolation = yes  #" : "\ninterpolation = no  #") !=
                  std::string::npos,
              line + "for older versions");
    }
    // A choice saved before frame_rate stays what it was.
    check(display::parse("interpolation = yes\n").settings.frame_rate == 120, "a saved 120 fps stays on");
    check(display::parse("interpolation = no\n").settings.frame_rate == 60, "a saved 60 fps stays");
    for (const char* bad : {"", "0", "90", "-120", "120fps", "120.0", "yes", "auto", "99999999999"}) {
        const display::Parsed p = display::parse(std::string("frame_rate = ") + bad + "\ninterpolation = yes\n");
        check(p.settings.frame_rate == 120 && p.given == 1 &&
                  has_warning(p, 1, "frame_rate: \"" + std::string(bad) + "\" is not 60, 120, 180 or 240"),
              std::string("frame_rate = ") + bad + " left out, interpolation read");
    }
    const struct {
        uint32_t chosen;
        float hz;
        uint32_t shown;
    } fits[] = {{60, 240, 60},     {120, 60, 60},      {120, 0, 60},       {120, 99.98f, 60},  {120, 100, 120},
                {120, 240, 120},   {180, 120, 120},    {180, 144, 120},    {180, 149.9f, 120}, {180, 150, 180},
                {180, 165, 180},   {240, 60, 60},      {240, 144, 120},    {240, 165, 180},    {240, 199.9f, 180},
                {240, 200, 240},   {240, 239.76f, 240}, {240, 360, 240}};
    for (const auto& f : fits) {
        check(display::fitted_rate(f.chosen, f.hz) == f.shown,
              std::to_string(f.chosen) + " fps at " + std::to_string(f.hz) + " Hz: " +
                  std::to_string(display::fitted_rate(f.chosen, f.hz)));
    }
}

// The upscaler's sharpening (display.ini's sharpness, in percent).
void test_sharpness() {
    check(display::Settings{}.sharpness == 50 && display::Active{}.sharpness == 0.5f, "sharpness: 50 % unless chosen");
    std::vector<std::string> log;
    for (const uint32_t percent : {0u, 1u, 25u, 50u, 75u, 100u}) {
        display::Settings settings;
        settings.sharpness = percent;
        const display::Parsed back = display::parse(display::format(settings));
        check(back.settings == settings && back.warnings.empty(), "sharpness " + std::to_string(percent) + " read back");
        const display::Active a = display::resolve(settings, nullptr, nullptr, nullptr, nullptr, nullptr, log);
        check(std::abs(a.sharpness - static_cast<float>(percent) / 100) < 1e-6f,
              "sharpness " + std::to_string(percent) + " of the run");
    }
    for (const char* bad : {"", "101", "-1", "0.5", "50 %", "50%", "yes", "off"}) {
        const display::Parsed p = display::parse(std::string("sharpness = ") + bad + "\n");
        check(p.settings.sharpness == 50 && p.given == 0 &&
                  has_warning(p, 1, "sharpness: \"" + std::string(bad) + "\" is not 0 to 100"),
              std::string("sharpness = ") + bad + " left out");
    }
}

// How added fighters are drawn (display.ini's fighter_detail; title/fighter_detail.h).
void test_fighter_detail() {
    check(display::Settings{}.fighter_detail == display::FighterDetail::kStandard,
          "added fighters drawn as standard unless the player chooses otherwise");
    check(display::name_of(display::FighterDetail::kStandard) == "standard" &&
              display::name_of(display::FighterDetail::kReduced) == "reduced" &&
              display::name_of(display::FighterDetail::kImproved) == "improved",
          "fighters' detail names");
    check(display::fighter_detail_named("Reduced") == display::FighterDetail::kReduced &&
              display::fighter_detail_named(" standard ") == display::FighterDetail::kStandard &&
              display::fighter_detail_named("IMPROVED") == display::FighterDetail::kImproved,
          "fighters' detail named, either case");
    // (Before 0.12.0 standard was called full: a file from then keeps its meaning, and the next change writes the name now.)
    const display::Parsed old = display::parse("fighter_detail = full       # full, or reduced\n");
    check(old.settings.fighter_detail == display::FighterDetail::kStandard && old.given == 1 && old.warnings.empty(),
          "fighter_detail = full read as standard");
    check(display::format(old.settings).find("\nfighter_detail = standard  # ") != std::string::npos, "and written so");
    for (const char* name : {"", "low", "half", "reduce", "yes"}) {
        check(!display::fighter_detail_named(name), std::string("no fighters' detail named \"") + name + "\"");
    }
    const display::Parsed p = display::parse("fighter_detail = reduced  # lighter\n");
    check(p.settings.fighter_detail == display::FighterDetail::kReduced && p.given == 1 && p.warnings.empty(),
          "fighter_detail = reduced read");
    const display::Parsed bad = display::parse("fighter_detail = low\n");
    check(bad.settings.fighter_detail == display::FighterDetail::kStandard && bad.warnings.size() == 1 &&
              bad.warnings[0].text.find("is not reduced, standard or improved") != std::string::npos,
          "fighter_detail = low left out with a warning");
}

// DLSS 5's neural rendering (display.ini's dlss5; gpu/dlss5.h).
void test_dlss5() {
    check(!display::Settings{}.dlss5, "dlss5 off unless the player chooses it");
    check(display::format(display::Settings{}).find("\ndlss5 = off  # ") != std::string::npos, "dlss5 = off written");
    display::Settings settings;
    settings.dlss5 = true;
    const display::Parsed back = display::parse(display::format(settings));
    check(back.settings == settings && back.warnings.empty(), "dlss5 = on written and read back");
    const display::Parsed yes = display::parse("dlss5 = yes\n");
    check(yes.settings.dlss5 && yes.warnings.empty(), "dlss5 = yes read as on");
    const display::Parsed bad = display::parse("dlss5 = best\n");
    check(!bad.settings.dlss5 && bad.warnings.size() == 1, "dlss5 = best left out with a warning");
}

// Light by rays (display.ini's ray_tracing; gpu/vulkan/ray_light.cpp).
void test_ray_tracing() {
    using display::RayTracing;
    check(display::Settings{}.ray_tracing == RayTracing::kOff, "ray tracing off unless the player chooses it");
    for (const RayTracing rays : display::kRayTracings) {
        display::Settings settings;
        settings.ray_tracing = rays;
        const display::Parsed back = display::parse(display::format(settings));
        check(back.settings == settings && back.warnings.empty(), "ray_tracing = " + std::string(display::name_of(rays)) + " read back");
    }
    check(display::parse("ray_tracing = High\n").settings.ray_tracing == RayTracing::kHigh, "ray_tracing = High read in any case");
    const display::Parsed bad = display::parse("ray_tracing = yes\n");
    check(bad.settings.ray_tracing == RayTracing::kOff && bad.warnings.size() == 1 &&
              bad.warnings[0].text == "ray_tracing: \"yes\" is not off, low or high",
          "ray_tracing = yes left out with a warning");
}

// Arctic Dream's deep snow (display.ini's deep_snow; title/snow_field.cpp).
void test_deep_snow() {
    check(display::Settings{}.deep_snow, "the deep snow on unless the player chooses otherwise (on a computer)");
    const display::Parsed off = display::parse("deep_snow = no  # flat\n");
    check(!off.settings.deep_snow && off.given == 1 && off.warnings.empty(), "deep_snow = no read");
    const display::Parsed on = display::parse("Deep_Snow = yes\n");
    check(on.settings.deep_snow && on.warnings.size() == 1 && on.given == 0,
          "the name is in lower case: Deep_Snow is unknown");
    const display::Parsed bad = display::parse("deep_snow = deep\n");
    check(bad.settings.deep_snow && bad.warnings.size() == 1 &&
              bad.warnings[0].text.find("is not yes or no") != std::string::npos,
          "deep_snow = deep left out with a warning");
}

// The picked fighters as models on the select screen (display.ini's select_models; title/select_models.cpp).
void test_select_models() {
    check(display::Settings{}.select_models, "the models on the select screen unless the player chooses otherwise");
    check(display::parse("").settings.select_models, "a file from before the setting: with them");
    const display::Parsed off = display::parse("select_models = no\n");
    check(!off.settings.select_models && off.given == 1 && off.warnings.empty(), "select_models = no read");
    check(display::parse(display::format(off.settings)).settings == off.settings, "and written as it was read");
    const display::Parsed bad = display::parse("select_models = 3d\n");
    check(bad.settings.select_models && bad.warnings.size() == 1 &&
              bad.warnings[0].text.find("is not yes or no") != std::string::npos,
          "select_models = 3d left out with a warning");
}

// The picture's shape (display.ini's picture, TTT2_PICTURE) and TTT2_ASPECT's screen shapes.
void test_picture() {
    check(display::Settings{}.picture == display::Picture::kFill, "the picture fills a screen of another shape unless told not to");
    check(display::name_of(display::Picture::kFill) == "fill" && display::name_of(display::Picture::k16x9) == "16:9",
          "picture names");
    check(display::picture_named("FILL") == display::Picture::kFill && display::picture_named("16:9") ==
                                                                          display::Picture::k16x9,
          "picture named, either case");
    for (const char* name : {"", "16x9", "full", "16:10", "fill please"}) {
        check(!display::picture_named(name), std::string("no picture named \"") + name + "\"");
    }
    const display::Parsed p = display::parse("picture = 16:9  # bars\n");
    check(p.settings.picture == display::Picture::k16x9 && p.given == 1 && p.warnings.empty(), "picture = 16:9 read");
    const display::Parsed bad = display::parse("picture = 21:9\n");
    check(bad.settings.picture == display::Picture::kFill && bad.warnings.size() == 1 &&
              bad.warnings[0].text.find("is not fill or 16:9") != std::string::npos,
          "picture = 21:9 left out with a warning");
    std::vector<std::string> log;
    display::Settings bars;
    bars.picture = display::Picture::k16x9;
    check(display::resolve(display::Settings{}, nullptr, nullptr, nullptr, nullptr, nullptr, log).fill,
          "fill from the file's default");
    check(!display::resolve(bars, nullptr, nullptr, nullptr, nullptr, nullptr, log).fill, "16:9 from the file");
    log.clear();
    check(display::resolve(bars, nullptr, nullptr, nullptr, nullptr, nullptr, log, "fill").fill &&
              log.size() == 1 && log[0] == "display: TTT2_PICTURE=fill",
          "TTT2_PICTURE=fill wins");
    log.clear();
    check(!display::resolve(bars, nullptr, nullptr, nullptr, nullptr, nullptr, log, "wide").fill && log.size() == 1 &&
              log[0].find("is not fill or 16:9, ignored") != std::string::npos,
          "TTT2_PICTURE=wide ignored");
    // Screen shapes: W:H, WxH or a number.
    const auto near = [](std::optional<float> a, double b) { return a && std::abs(*a - b) < 1e-5; };
    check(near(display::aspect_of("20:9"), 20.0 / 9), "aspect 20:9");
    check(near(display::aspect_of("2560x1080"), 2560.0 / 1080), "aspect 2560x1080");
    check(near(display::aspect_of(" 1.6 "), 1.6), "aspect 1.6");
    for (const char* text : {"", "x", "16:", ":9", "0:9", "16:0", "-2", "abc", "16:9:1"}) {
        check(!display::aspect_of(text), std::string("no aspect \"") + text + "\"");
    }
}

void test_path(const fs::path& scratch) {
    const char* old_home = std::getenv("HOME");
    const char* old_config = std::getenv("XDG_CONFIG_HOME");
    const std::string home = old_home ? old_home : "", config = old_config ? old_config : "";

    setenv("HOME", (scratch / "home").c_str(), 1);
    setenv("XDG_CONFIG_HOME", (scratch / "config").c_str(), 1);
    check(display::file_path() == scratch / "config/ttt2/display.ini", "XDG_CONFIG_HOME");
    setenv("XDG_CONFIG_HOME", "relative/config", 1);
    check(display::file_path() == scratch / "home/.config/ttt2/display.ini", "a relative XDG_CONFIG_HOME is ignored");
    setenv("XDG_CONFIG_HOME", "", 1);
    check(display::file_path() == scratch / "home/.config/ttt2/display.ini", "an empty XDG_CONFIG_HOME is ignored");
    unsetenv("XDG_CONFIG_HOME");
    check(display::file_path() == scratch / "home/.config/ttt2/display.ini", "no XDG_CONFIG_HOME");
    unsetenv("HOME");
    check(display::file_path() == "/.config/ttt2/display.ini", "no HOME either: " + display::file_path().string());

    if (old_home) setenv("HOME", home.c_str(), 1);
    if (old_config) setenv("XDG_CONFIG_HOME", config.c_str(), 1);
}

void test_load(const fs::path& scratch) {
    const fs::path file = scratch / "display.ini";
    const std::string name = file.string();
    const std::string defaults = "fullscreen no, resolution auto, upscaler off, upscale to auto, sharpness 50, "
                                 "frame rate 60, extra frames drawn, input delay no, "
                                 "shaders in the background no, shaders prepared by the launcher yes, picture fill, fighters' "
                                 "detail standard, deep snow yes, 3D fighters on select yes";
    fs::remove(file);
    const display::Loaded missing = display::load(file);
    check(missing.settings == display::Settings{} && missing.error.empty(), "missing file: defaults, no error");
    check(missing.log == std::vector<std::string>{"display: defaults (no " + name + ")"},
          "missing file: log " + joined(missing.log));
    const fs::path not_folder = scratch / "plain";
    write(not_folder, "");
    const fs::path under = not_folder / "display.ini";
    const display::Loaded under_file = display::load(under);
    check(under_file.settings == display::Settings{} && under_file.error.empty() &&
              under_file.log == std::vector<std::string>{"display: defaults (no " + under.string() + ")"},
          "a file where the folder should be: missing " + joined(under_file.log));

    write(file, "fullscreen = on\nvsync = yes\nresolution = 2560x1440\n");
    const display::Loaded loaded = display::load(file);
    check(loaded.settings == display::Settings{true, Resolution::k1440} && loaded.error.empty(),
          "file: " + text_of(loaded.settings));
    const std::vector<std::string> log{
        "display: " + name + ":2: unknown setting \"vsync\", line ignored",
        "display: fullscreen yes, resolution 2560x1440, upscaler off, upscale to auto, sharpness 50, frame rate 60, extra frames drawn, input delay no, "
        "shaders in the background no, shaders prepared by the launcher yes, picture fill, fighters' detail standard, deep "
        "snow yes, 3D fighters on select yes (from " + name + ")"};
    check(loaded.log == log, "file: log " + joined(loaded.log));

    const display::Settings written{true, Resolution::k1080, 180, true, true, true};
    write(file, display::format(written));
    const display::Loaded launcher = display::load(file);
    check(launcher.settings == written && launcher.error.empty() &&
              launcher.log == std::vector<std::string>{"display: fullscreen yes, resolution 1920x1080, upscaler off, "
                                                       "upscale to auto, sharpness 50, frame rate 180, extra frames drawn, input delay yes, shaders in "
                                                       "the background yes, "
                                                       "shaders prepared by the launcher yes, picture fill, fighters' detail standard, deep snow yes, 3D fighters on select yes (from " +
                                                           name + ")"},
          "the launcher's file: " + joined(launcher.log));

    const fs::path link = scratch / "link.ini";
    fs::create_symlink(file, link);
    check(display::load(link).settings == written, "a link to the file");

    write(file, "");
    const display::Loaded empty = display::load(file);
    check(empty.settings == display::Settings{} && empty.error.empty() &&
              empty.log == std::vector<std::string>{"display: " + defaults + " (from " + name + ")"},
          "empty file: " + joined(empty.log));

    // Present but never opened: a folder, a pipe (reading one would wait for
    // a writer), a file too large to be settings. The error says why, and the
    // log has the same in one line.
    const auto refused = [](const display::Loaded& l, const std::string& why, const std::string& what) {
        check(l.settings == display::Settings{} && l.error.find(why) != std::string::npos &&
                  l.log == std::vector<std::string>{"display: defaults (" + l.error + ")"},
              what + ": error \"" + l.error + "\", log " + joined(l.log));
    };
    const fs::path folder = scratch / "folder.ini";
    fs::create_directories(folder);
    refused(display::load(folder), folder.string() + " is not a file", "a folder");
    const fs::path pipe = scratch / "pipe.ini";
    fs::remove(pipe);
    if (mkfifo(pipe.c_str(), 0600) == 0) {
        refused(display::load(pipe), pipe.string() + " is not a file", "a pipe");
        fs::remove(pipe);
    } else {
        check(false, std::string("cannot make a pipe: ") + std::strerror(errno));
    }

    // 64 KiB is still read, a byte more is not.
    const std::string first = "fullscreen = yes\n#";
    write(file, first + std::string(64 * 1024 - first.size(), '#'));
    const display::Loaded largest = display::load(file);
    check(largest.settings.fullscreen && largest.error.empty(), "a file of 64 KiB: " + joined(largest.log));
    write(file, first + std::string(64 * 1024 + 1 - first.size(), '#'));
    refused(display::load(file), name + " is larger than 64 KiB", "a file over 64 KiB");

    // Unreadable: the file itself, or the folder it is in. Root reads them
    // anyway.
    const fs::path unreadable = scratch / "unreadable.ini";
    write(unreadable, "fullscreen = yes\n");
    fs::permissions(unreadable, fs::perms::none);
    const fs::path locked = scratch / "locked";
    fs::create_directories(locked);
    write(locked / "display.ini", "fullscreen = yes\n");
    fs::permissions(locked, fs::perms::none);
    if (getuid() != 0) {
        const std::string denied = std::strerror(EACCES);
        refused(display::load(unreadable), "cannot read " + unreadable.string() + ": " + denied, "an unreadable file");
        const fs::path inside = locked / "display.ini";
        refused(display::load(inside), "cannot read " + inside.string() + ": " + denied,
                "a file in an unreadable folder");
    }
    fs::permissions(locked, fs::perms::owner_all);
    fs::permissions(unreadable, fs::perms::owner_read | fs::perms::owner_write);

    // Opened, but the read fails (EIO, as from a failing disk): Linux's
    // /proc/self/mem is a regular file whose first bytes are never mapped.
    if (std::ifstream("/proc/self/mem").is_open()) {
        refused(display::load("/proc/self/mem"), std::string("cannot read /proc/self/mem: ") + std::strerror(EIO),
                "a failed read");
    }
}

void test_resolve() {
    const display::Settings windowed{};
    const display::Settings chosen{true, Resolution::k1080, 180};
    std::vector<std::string> log;
    const auto resolved = [&](const display::Settings& s, const char* fullscreen, const char* scale, const char* fps,
                              const char* input_delay = nullptr, const char* async_shaders = nullptr) {
        log.clear();
        return display::resolve(s, fullscreen, scale, fps, input_delay, async_shaders, log);
    };

    // The file's settings when the environment says nothing.
    display::Active active = resolved(windowed, nullptr, nullptr, nullptr);
    check(active == drawn(false, 0.0f, 60) && log.empty(), "defaults: " + text_of(active));
    active = resolved(chosen, nullptr, nullptr, nullptr);
    check(active == drawn(true, 1.5f, 180) && log.empty(), "the file's settings: " + text_of(active));
    for (const Resolution r : display::kResolutions) {
        active = resolved({false, r, 120}, nullptr, nullptr, nullptr);
        check(active == drawn(false, display::scale_of(r), 120),
              "resolution " + std::string(display::name_of(r)) + ": " + text_of(active));
    }
    active = resolved(chosen, "", "", "", "");
    check(active == drawn(true, 1.5f, 180) && log.empty(), "empty values are not set: " + text_of(active));
    active = resolved({false, Resolution::kAuto, 60, true}, nullptr, nullptr, nullptr);
    check(active == drawn(false, 0.0f, 60, std::nullopt) && log.empty(),
          "input_delay = yes: the game's own: " + text_of(active));

    // TTT2_FULLSCREEN: 1 is fullscreen, anything else windowed.
    active = resolved(windowed, "1", nullptr, nullptr);
    check(active == drawn(true, 0.0f, 60) &&
              log == std::vector<std::string>{"display: TTT2_FULLSCREEN=1: fullscreen"},
          "TTT2_FULLSCREEN=1: " + text_of(active) + ", " + joined(log));
    active = resolved(chosen, "0", nullptr, nullptr);
    check(active == drawn(false, 1.5f, 180) &&
              log == std::vector<std::string>{"display: TTT2_FULLSCREEN=0: windowed"},
          "TTT2_FULLSCREEN=0: " + text_of(active) + ", " + joined(log));
    for (const char* other : {"yes", "true", "2", "10", "1 ", " 1"}) {
        active = resolved(chosen, other, nullptr, nullptr);
        check(!active.fullscreen && log.size() == 1 && log[0].ends_with(": windowed"),
              std::string("TTT2_FULLSCREEN=") + other + ": " + text_of(active) + ", " + joined(log));
    }

    // TTT2_SCALE: 0.5, 0.667, 0.75, 1, 1.5, 2, 3 or 4; other values leave the file's.
    active = resolved(windowed, nullptr, "0.667", nullptr);
    check(active == drawn(false, 2.0f / 3, 60) && log == std::vector<std::string>{"display: TTT2_SCALE=0.667: 854x480"},
          "TTT2_SCALE=0.667: " + text_of(active) + ", " + joined(log));
    active = resolved(windowed, nullptr, "1.5", nullptr);
    check(active == drawn(false, 1.5f, 60) &&
              log == std::vector<std::string>{"display: TTT2_SCALE=1.5: 1920x1080"},
          "TTT2_SCALE=1.5: " + text_of(active) + ", " + joined(log));
    active = resolved({false, Resolution::k2880}, nullptr, "1", nullptr);
    check(active.scale == 1.0f && log == std::vector<std::string>{"display: TTT2_SCALE=1: 1280x720"},
          "TTT2_SCALE=1 over 5120x2880: " + text_of(active));
    active = resolved(windowed, nullptr, "2.0", nullptr);
    check(active.scale == 2.0f, "TTT2_SCALE=2.0: " + text_of(active));
    for (const char* bad : {"0", "5", "2.5", "-1", "abc", "1,5", "0.25", "1280x720"}) {
        active = resolved(chosen, nullptr, bad, nullptr);
        check(active == drawn(true, 1.5f, 180) &&
                  log == std::vector<std::string>{std::string("display: TTT2_SCALE=") + bad +
                                                  " is not 0.5, 0.667, 0.75, 1, 1.5, 2, 3 or 4, ignored"},
              std::string("TTT2_SCALE=") + bad + ": " + text_of(active) + ", " + joined(log));
        active = resolved(windowed, nullptr, bad, nullptr);
        check(active.scale == 0.0f, std::string("TTT2_SCALE=") + bad + " stays automatic: " + text_of(active));
    }

    // TTT2_FPS: any rate, over frame_rate either way and whatever the display.
    active = resolved(chosen, nullptr, nullptr, "120");
    check(active == forced(drawn(true, 1.5f, 120)) && log == std::vector<std::string>{"display: TTT2_FPS=120"},
          "TTT2_FPS=120 over frame_rate = 180: " + text_of(active) + ", " + joined(log));
    active = resolved(windowed, nullptr, nullptr, "60");
    check(active == forced(drawn(false, 0.0f, 60)) && log == std::vector<std::string>{"display: TTT2_FPS=60"},
          "TTT2_FPS=60 over frame_rate = 60: " + text_of(active));
    for (const uint32_t fps : {90u, 180u, 240u}) {
        active = resolved(windowed, nullptr, nullptr, std::to_string(fps).c_str());
        check(active.fps == fps && active.fps_forced, "TTT2_FPS=" + std::to_string(fps) + ": " + text_of(active));
    }
    for (const char* bad : {"0", "-60", "abc", "120fps", "1e2", "12.5", "99999999999"}) {
        active = resolved(chosen, nullptr, nullptr, bad);
        check(active.fps == 180 && !active.fps_forced &&
                  log == std::vector<std::string>{std::string("display: TTT2_FPS=") + bad +
                                                                  " is not a frame rate, ignored"},
              std::string("TTT2_FPS=") + bad + " over frame_rate = 180: " + text_of(active) + ", " + joined(log));
        active = resolved(windowed, nullptr, nullptr, bad);
        check(active.fps == 60, std::string("TTT2_FPS=") + bad + " over frame_rate = 60: " + text_of(active));
    }

    // TTT2_INPUT_DELAY: 0 to 15 frames, over input_delay either way.
    const display::Settings delayed{false, Resolution::kAuto, 60, true};
    active = resolved(delayed, nullptr, nullptr, nullptr, "0");
    check(active.input_delay == 0u && log == std::vector<std::string>{"display: TTT2_INPUT_DELAY=0"},
          "TTT2_INPUT_DELAY=0 over input_delay = yes: " + text_of(active) + ", " + joined(log));
    active = resolved(windowed, nullptr, nullptr, nullptr, "2");
    check(active.input_delay == 2u && log == std::vector<std::string>{"display: TTT2_INPUT_DELAY=2"},
          "TTT2_INPUT_DELAY=2 over input_delay = no: " + text_of(active));
    active = resolved(windowed, nullptr, nullptr, nullptr, "15");
    check(active.input_delay == display::kMaxInputDelay, "TTT2_INPUT_DELAY=15: " + text_of(active));
    for (const char* bad : {"16", "-1", "abc", "2f", "1.5", "99999999999"}) {
        active = resolved(delayed, nullptr, nullptr, nullptr, bad);
        check(!active.input_delay && log == std::vector<std::string>{std::string("display: TTT2_INPUT_DELAY=") + bad +
                                                                     " is not 0 to 15 frames, ignored"},
              std::string("TTT2_INPUT_DELAY=") + bad + " over input_delay = yes: " + text_of(active) + ", " +
                  joined(log));
        active = resolved(windowed, nullptr, nullptr, nullptr, bad);
        check(active.input_delay == 0u, std::string("TTT2_INPUT_DELAY=") + bad + " over input_delay = no: " +
                                            text_of(active));
    }

    // TTT2_ASYNC_SHADERS: 1 or 0, over async_shaders either way.
    display::Settings background;
    background.async_shaders = true;
    active = resolved(background, nullptr, nullptr, nullptr);
    check(active.async_shaders && log.empty(), "async_shaders = yes: " + text_of(active));
    active = resolved(background, nullptr, nullptr, nullptr, nullptr, "0");
    check(!active.async_shaders &&
              log == std::vector<std::string>{"display: TTT2_ASYNC_SHADERS=0: shaders compile as they are needed"},
          "TTT2_ASYNC_SHADERS=0 over async_shaders = yes: " + text_of(active) + ", " + joined(log));
    active = resolved(windowed, nullptr, nullptr, nullptr, nullptr, "1");
    check(active.async_shaders &&
              log == std::vector<std::string>{"display: TTT2_ASYNC_SHADERS=1: shaders compile in the background"},
          "TTT2_ASYNC_SHADERS=1 over async_shaders = no: " + text_of(active) + ", " + joined(log));
    active = resolved(background, nullptr, nullptr, nullptr, nullptr, "yes");
    check(active.async_shaders &&
              log == std::vector<std::string>{"display: TTT2_ASYNC_SHADERS=yes is not 1 or 0, ignored"},
          "TTT2_ASYNC_SHADERS=yes: " + text_of(active) + ", " + joined(log));

    // All five, in that order in the log, after what it had.
    log = {"display: earlier"};
    active = display::resolve({false, Resolution::k720, 60, false}, "1", "3", "240", "1", "1", log);
    check(active == forced(drawn(true, 3.0f, 240, 1, true)), "all five: " + text_of(active));
    check(log == std::vector<std::string>{"display: earlier", "display: TTT2_FULLSCREEN=1: fullscreen",
                                          "display: TTT2_SCALE=3: 3840x2160", "display: TTT2_FPS=240",
                                          "display: TTT2_INPUT_DELAY=1",
                                          "display: TTT2_ASYNC_SHADERS=1: shaders compile in the background"},
          "all five: log " + joined(log));
    active = resolved({true, Resolution::k1080, 120}, "0", "8", "fast", "slow");
    check(active == drawn(false, 1.5f, 120) && log.size() == 4, "all four, three of them bad: " +
                                                                           text_of(active) + ", " + joined(log));
}

// The upscaler and its target from the file and from TTT2_UPSCALER and
// TTT2_UPSCALE_TO; the output scale is the render scale when it is off.
void test_resolve_upscaler() {
    using display::Upscaler;
    std::vector<std::string> log;
    const auto resolved = [&](const display::Settings& s, const char* scale, const char* upscaler,
                              const char* upscale_to) {
        log.clear();
        return display::resolve(s, nullptr, scale, nullptr, nullptr, nullptr, log, nullptr, upscaler, upscale_to);
    };
    const auto settings = [](Resolution resolution, Upscaler upscaler, Resolution upscale_to) {
        display::Settings s;
        s.resolution = resolution;
        s.upscaler = upscaler;
        s.upscale_to = upscale_to;
        return s;
    };

#if defined(__ANDROID__)
    // Phones have no FSR: off, whatever the file or TTT2_UPSCALER says.
    const display::Active phone =
        resolved(settings(Resolution::k360, Upscaler::kFsr3, Resolution::k1080), nullptr, "fsr4", "2");
    check(phone.upscaler == Upscaler::kOff && phone.scale == 0.5f && phone.output_scale == 0.5f && log.size() == 3 &&
              log.back() == "display: upscaler fsr4: computers only, off",
          "Android: no FSR: " + text_of(phone) + ", " + joined(log));
#endif
    // Everywhere: the upscalers of one picture, with the same sizes.
    for (const Upscaler u : {Upscaler::kBilinear, Upscaler::kGsr1, Upscaler::kGsr2}) {
        const std::string name(display::name_of(u));
        display::Active one = resolved(settings(Resolution::k540, u, Resolution::k1080), nullptr, nullptr, nullptr);
        check(!display::is_fsr(u) && one.upscaler == u && one.scale == 0.75f && one.output_scale == 1.5f && log.empty(),
              name + ", 960x540 to 1920x1080: " + text_of(one));
        one = resolved(settings(Resolution::k1440, u, Resolution::k1080), nullptr, nullptr, nullptr);
        check(one.scale == 1.5f && one.output_scale == 1.5f, name + ", never drawn larger than shown: " + text_of(one));
        one = resolved(settings(Resolution::k720, Upscaler::kOff, Resolution::k1080), "0.75", name.c_str(), nullptr);
        check(one.upscaler == u && one.scale == 0.75f && one.output_scale == 1.5f &&
                  log.back() == "display: TTT2_UPSCALER=" + name,
              "TTT2_UPSCALER=" + name + ": " + text_of(one) + ", " + joined(log));
    }
#if defined(__ANDROID__)
    return;
#endif
    // The file's.
    display::Active a = resolved(settings(Resolution::k360, Upscaler::kFsr3, Resolution::k1080), nullptr, nullptr,
                                 nullptr);
    check(a.upscaler == Upscaler::kFsr3 && a.scale == 0.5f && a.output_scale == 1.5f && log.empty(),
          "fsr3, 640x360 to 1920x1080: " + text_of(a));
    a = resolved(settings(Resolution::kAuto, Upscaler::kFsr4, Resolution::kAuto), nullptr, nullptr, nullptr);
    check(a.upscaler == Upscaler::kFsr4 && a.scale == 0 && a.output_scale == 0, "fsr4, automatic: " + text_of(a));
    a = resolved(settings(Resolution::k720, Upscaler::kOff, Resolution::k2160), nullptr, nullptr, nullptr);
    check(a.upscaler == Upscaler::kOff && a.scale == 1 && a.output_scale == 1,
          "off: upscale_to is not read: " + text_of(a));
    a = resolved(settings(Resolution::kAuto, Upscaler::kOff, Resolution::k2160), nullptr, nullptr, nullptr);
    check(a.scale == 0 && a.output_scale == 0, "off, automatic: both automatic: " + text_of(a));
    // Never drawn larger than shown.
    a = resolved(settings(Resolution::k2160, Upscaler::kFsr3, Resolution::k1080), nullptr, nullptr, nullptr);
    check(a.scale == 1.5f && a.output_scale == 1.5f, "fsr3, 3840x2160 to 1920x1080 draws at 1920x1080: " + text_of(a));
    a = resolved(settings(Resolution::k720, Upscaler::kFsr3, Resolution::k720), nullptr, nullptr, nullptr);
    check(a.scale == 1 && a.output_scale == 1, "fsr3, 1280x720 to 1280x720 (edges only): " + text_of(a));
    a = resolved(settings(Resolution::k2160, Upscaler::kFsr3, Resolution::kAuto), nullptr, nullptr, nullptr);
    check(a.scale == 3 && a.output_scale == 0, "fsr3, 3840x2160 to automatic: scales() decides: " + text_of(a));

    // TTT2_UPSCALER.
    const display::Settings plain = settings(Resolution::k540, Upscaler::kOff, Resolution::k1440);
    a = resolved(plain, nullptr, "fsr4", nullptr);
    check(a.upscaler == Upscaler::kFsr4 && a.scale == 0.75f && a.output_scale == 2 &&
              log == std::vector<std::string>{"display: TTT2_UPSCALER=fsr4"},
          "TTT2_UPSCALER=fsr4 over off: " + text_of(a) + ", " + joined(log));
    a = resolved(plain, nullptr, "FSR3", nullptr);
    check(a.upscaler == Upscaler::kFsr3 && log == std::vector<std::string>{"display: TTT2_UPSCALER=FSR3"},
          "TTT2_UPSCALER=FSR3, either case: " + text_of(a));
    a = resolved(settings(Resolution::k540, Upscaler::kFsr3, Resolution::k1440), nullptr, "off", nullptr);
    check(a.upscaler == Upscaler::kOff && a.scale == 0.75f && a.output_scale == 0.75f,
          "TTT2_UPSCALER=off over fsr3: " + text_of(a));
    for (const char* bad : {"dlss", "fsr", "1", "fsr 3"}) {
        a = resolved(plain, nullptr, bad, nullptr);
        check(a.upscaler == Upscaler::kOff && a.output_scale == a.scale &&
                  log == std::vector<std::string>{std::string("display: TTT2_UPSCALER=") + bad +
                                                  " is not off, bilinear, gsr1, gsr2, fsr3 or fsr4, ignored"},
              std::string("TTT2_UPSCALER=") + bad + ": " + text_of(a) + ", " + joined(log));
    }

    // TTT2_UPSCALE_TO: auto, a target's size or its scale.
    const display::Settings fsr = settings(Resolution::k360, Upscaler::kFsr3, Resolution::k1080);
    for (const auto& [text, output, name] : std::vector<std::tuple<const char*, float, const char*>>{
             {"2560x1440", 2.0f, "2560x1440"}, {"3840X2160", 3.0f, "3840x2160"}, {"1.5", 1.5f, "1920x1080"},
             {"4", 4.0f, "5120x2880"}, {"auto", 0.0f, "auto"}, {"1280x720", 1.0f, "1280x720"}}) {
        a = resolved(fsr, nullptr, nullptr, text);
        check(a.output_scale == output && a.scale == 0.5f &&
                  log == std::vector<std::string>{std::string("display: TTT2_UPSCALE_TO=") + text + ": " + name},
              std::string("TTT2_UPSCALE_TO=") + text + ": " + text_of(a) + ", " + joined(log));
    }
    for (const char* bad : {"640x360", "0.5", "0.667", "854x480", "8", "big", "1366x768"}) {
        a = resolved(fsr, nullptr, nullptr, bad);
        check(a.output_scale == 1.5f &&
                  log == std::vector<std::string>{std::string("display: TTT2_UPSCALE_TO=") + bad +
                                                  " is not auto, 1280x720, 1920x1080, 2560x1440, 3840x2160 or "
                                                  "5120x2880, 1, 1.5, 2, 3 or 4, ignored"},
              std::string("TTT2_UPSCALE_TO=") + bad + ": " + text_of(a) + ", " + joined(log));
    }
    a = resolved(plain, nullptr, nullptr, "2160");
    check(a.upscaler == Upscaler::kOff && a.output_scale == a.scale, "TTT2_UPSCALE_TO without an upscaler: " +
                                                                         text_of(a));
    a = resolved(plain, nullptr, nullptr, "3");
    check(a.upscaler == Upscaler::kOff && a.scale == 0.75f && a.output_scale == 0.75f && log.size() == 1,
          "TTT2_UPSCALE_TO=3 without an upscaler: not read: " + text_of(a));

    // TTT2_SCALE over the file's resolution, then never above the target; the
    // log in the order the variables are read.
    a = resolved(fsr, "3", "fsr4", "1.5");
    check(a.upscaler == Upscaler::kFsr4 && a.scale == 1.5f && a.output_scale == 1.5f &&
              log == std::vector<std::string>{"display: TTT2_SCALE=3: 3840x2160", "display: TTT2_UPSCALER=fsr4",
                                              "display: TTT2_UPSCALE_TO=1.5: 1920x1080"},
          "TTT2_SCALE=3, TTT2_UPSCALER=fsr4, TTT2_UPSCALE_TO=1.5: " + text_of(a) + ", " + joined(log));
    a = resolved(fsr, "0.75", nullptr, nullptr);
    check(a.scale == 0.75f && a.output_scale == 1.5f, "TTT2_SCALE=0.75 under the file's target: " + text_of(a));
}

void test_active() {
    check(display::active() == display::Active{}, "before the window sets it: defaults");
    display::set_active({true, 1.5f, 120, std::nullopt});
    check(display::active() == display::Active{true, 1.5f, 120, std::nullopt}, "what the window set");
    display::set_active({});
    check(display::active() == display::Active{}, "set again");
}

// The target that goes with a resolution.
void test_target_for() {
    const Resolution none = Resolution::kAuto;
    for (const Resolution r : display::kResolutions)
        check(display::target_for(r, none) == none,
              "an automatic target stays with " + std::string(display::name_of(r)));
    for (const Resolution t : display::kUpscaleTargets)
        check(display::target_for(none, t) == t,
              "with an automatic resolution " + std::string(display::name_of(t)) + " stays");
    const std::tuple<Resolution, Resolution, Resolution> cases[] = {
        {Resolution::k1440, Resolution::k1080, Resolution::k1440},
        {Resolution::k1080, Resolution::k1080, Resolution::k1080},
        {Resolution::k540, Resolution::k1080, Resolution::k1080},
        {Resolution::k2880, Resolution::k720, Resolution::k2880},
        {Resolution::k2160, Resolution::k2880, Resolution::k2880},
        {Resolution::k1080, Resolution::k720, Resolution::k1080}};
    for (const auto& [resolution, target, wanted] : cases) {
        const Resolution got = display::target_for(resolution, target);
        check(got == wanted, std::string(display::name_of(target)) + " with " +
                                 std::string(display::name_of(resolution)) + " drawn: " +
                                 std::string(display::name_of(got)));
    }
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// One setting changed in a file two programs write.
void test_change_file(const fs::path& scratch) {
    const fs::path folder = scratch / "change", file = folder / "ttt2" / "display.ini";
    const auto snow_off = [](display::Settings& s) { s.deep_snow = false; };
    std::string error;

    // No file yet: nothing to write where nothing changes, else the folder and the file made.
    auto now = display::change_file(file, [](display::Settings&) {}, &error);
    check(now && *now == display::Settings{} && error.empty() && !fs::exists(folder), "no file, no change: none made");
    now = display::change_file(file, snow_off, &error);
    display::Settings wanted;
    wanted.deep_snow = false;
    check(now && *now == wanted && error.empty() && display::load(file).settings == wanted,
          "no file: made with the change");

    // The other settings are the file's as it is then, whoever wrote them.
    write(file, "resolution = 1920x1080\ninput_delay = yes\nframe_rate = 60\nprecompile_shaders = no\n");
    now = display::change_file(file, snow_off, &error);
    wanted.resolution = Resolution::k1080;
    wanted.input_delay = true;
    wanted.frame_rate = 60;
    wanted.precompile_shaders = false;
    check(now && *now == wanted && display::load(file).settings == wanted, "the other settings kept: " + read(file));

    // Nothing changes: the file is not written (what a player wrote in it stays).
    const std::string own = "# mine\ndeep_snow = no\n";
    write(file, own);
    now = display::change_file(file, snow_off, &error);
    check(now && !now->deep_snow && error.empty() && read(file) == own, "no change: the file as it was: " + read(file));

    // A link is followed and stays one; the file it leads to keeps its mode.
    const fs::path kept = folder / "dotfiles" / "display.ini";
    fs::create_directories(kept.parent_path());
    write(kept, "fullscreen = yes\n");
    fs::permissions(kept, fs::perms::owner_read | fs::perms::owner_write);
    fs::remove(file);
    fs::create_symlink(fs::path("..") / "dotfiles" / "display.ini", file);
    now = display::change_file(file, snow_off, &error);
    check(now && now->fullscreen && !now->deep_snow && fs::is_symlink(file) && display::load(kept).settings == *now,
          "a link: the file it leads to changed");
    check(fs::status(kept).permissions() == (fs::perms::owner_read | fs::perms::owner_write), "its mode kept");
    size_t left = 0;
    for (const auto& item : fs::directory_iterator(kept.parent_path())) left += item.path() != kept;
    check(left == 0, "nothing left beside it");

    // A file that is there and cannot be read stays as it is, and so does a folder in its place.
    const std::string large = "deep_snow = yes\n" + std::string(70 * 1024, '#');
    write(kept, large);
    bool asked = false;
    now = display::change_file(file, [&](display::Settings&) { asked = true; }, &error);
    check(!now && !asked && error.find("larger than 64 KiB") != std::string::npos && read(kept) == large,
          "an unreadable file is not written: " + error);
    fs::remove(file);
    fs::create_directories(file);
    error.clear();
    check(!display::change_file(file, snow_off, &error) && error.find("is not a file") != std::string::npos &&
              fs::is_directory(file),
          "a folder in its place: " + error);
    check(!display::change_file(file, snow_off), "without `error`");
}

// What the player chooses while the game runs. (Before anything else here asks for chosen(): it reads the player's
// file at its first call, the scratch folder's.)
void test_chosen(const fs::path& scratch) {
    const fs::path config = scratch / "chosen";
    ::setenv("XDG_CONFIG_HOME", config.c_str(), 1);
#ifndef _WIN32
    const fs::path file = display::file_path();
    fs::create_directories(file.parent_path());
    write(file, "resolution = 2560x1440\ndeep_snow = no\n");
    display::Settings first;
    first.resolution = Resolution::k1440;
    first.deep_snow = false;
    check(display::chosen() == first, "chosen: the file's at the first call");
    write(file, "fullscreen = yes\n");
    check(display::chosen() == first, "chosen: the file is read once");
#endif
    check(!display::take_request(), "nothing asked for yet");

    // The renderer takes the newest, once; what is chosen is there at once.
    display::Settings one = display::chosen(), two = one;
    one.frame_rate = 60;
    one.sharpness = 25;
    two.sharpness = 75;
    display::request(one);
    check(display::chosen() == one, "chosen: what was asked for");
    display::request(two);
    const auto taken = display::take_request();
    check(taken && *taken == two, "the newest request is taken");
    check(!display::take_request(), "it is taken once");
    check(display::chosen() == two, "chosen stays after it is taken");
    display::request(two);
    check(display::take_request() == two, "the same asked for again is a request");
    check(display::active() == display::Active{}, "what the run uses is the renderer's to change");
    ::unsetenv("XDG_CONFIG_HOME");
}

} // namespace

int main(int argc, char** argv) {
    // The scratch folder: the build tree's, never the player's config.
    const fs::path scratch = fs::absolute(argc > 1 ? fs::path(argv[1]) : fs::path("display_settings_test.d"));
    // A run stopped inside test_load leaves a folder nobody can enter.
    std::error_code ignored;
    fs::permissions(scratch / "locked", fs::perms::owner_all, ignored);
    fs::remove_all(scratch);
    fs::create_directories(scratch);

    test_active();
    test_chosen(scratch);
    test_target_for();
    test_change_file(scratch);
    test_resolutions();
    test_auto_scale();
    test_window_size();
    test_scales();
    test_parse_good();
    test_comments();
    test_bad();
    test_duplicates();
    test_format();
    test_format_upscaler();
    test_picture();
    test_extra_frames();
    test_frame_rate();
    test_sharpness();
    test_fighter_detail();
    test_deep_snow();
    test_select_models();
    test_dlss5();
    test_ray_tracing();
    test_path(scratch);
    test_load(scratch);
    test_resolve();
    test_resolve_upscaler();

    fs::remove_all(scratch);
    if (g_failures == 0) std::printf("display_settings_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
