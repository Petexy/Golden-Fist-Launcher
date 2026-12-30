#include "host/display_settings.h"

#include "host/file_io.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>

namespace cafe::host::display {
namespace {

namespace fs = std::filesystem;

// A hand-edited file is a few hundred bytes; anything much larger is not one.
constexpr uint64_t kMaxFileSize = 64 * 1024;

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

// `#` starts a comment at the start of a line or after a space (a `#`
// inside a word is part of it).
std::string_view strip_comment(std::string_view line) {
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '#' && (i == 0 || space(line[i - 1]))) return line.substr(0, i);
    }
    return line;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return lower(x) == lower(y);
           });
}

std::string quoted(std::string_view s) { return "\"" + std::string(s) + "\""; }

std::optional<bool> yes_no(std::string_view value) {
    for (std::string_view yes : {"yes", "true", "on", "1"}) {
        if (same(value, yes)) return true;
    }
    for (std::string_view no : {"no", "false", "off", "0"}) {
        if (same(value, no)) return false;
    }
    return std::nullopt;
}

// Digits only.
std::optional<uint32_t> whole_number(std::string_view value) {
    uint32_t number = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (value.empty() || error != std::errc{} || end != value.data() + value.size()) return std::nullopt;
    return number;
}

struct Named {
    Resolution resolution;
    std::string_view name;
    float scale;
};
// (Every system reads every name; the launcher offers kResolutions.)
constexpr std::array<Named, 9> kNamed{{
    {Resolution::kAuto, "auto", 0.0f},
    {Resolution::k720, "1280x720", 1.0f},
    {Resolution::k1080, "1920x1080", 1.5f},
    {Resolution::k1440, "2560x1440", 2.0f},
    {Resolution::k2160, "3840x2160", 3.0f},
    {Resolution::k2880, "5120x2880", 4.0f},
    {Resolution::k360, "640x360", 0.5f},
    {Resolution::k540, "960x540", 0.75f},
    {Resolution::k480, "854x480", 2.0f / 3},
}};
constexpr std::string_view kResolutionValues = "auto, 640x360, 854x480, 960x540, 1280x720, 1920x1080, 2560x1440, "
                                               "3840x2160 or 5120x2880";
constexpr std::string_view kUpscaleTargetValues = "auto, 1280x720, 1920x1080, 2560x1440, 3840x2160 or 5120x2880";

constexpr std::string_view kUpscalerValues = "off, bilinear, gsr1, gsr2, fsr3 or fsr4";

constexpr std::array<std::pair<Upscaler, std::string_view>, 6> kUpscalerNames{{
    {Upscaler::kOff, "off"},
    {Upscaler::kFsr3, "fsr3"},
    {Upscaler::kFsr4, "fsr4"},
    {Upscaler::kBilinear, "bilinear"},
    {Upscaler::kGsr1, "gsr1"},
    {Upscaler::kGsr2, "gsr2"},
}};

constexpr std::array<std::pair<Picture, std::string_view>, 2> kPictureNames{{
    {Picture::kFill, "fill"},
    {Picture::k16x9, "16:9"},
}};

const Named& named(Resolution resolution) {
    for (const Named& n : kNamed) {
        if (n.resolution == resolution) return n;
    }
    return kNamed[0];
}

std::string summary(const Settings& s) {
    return std::string("fullscreen ") + (s.fullscreen ? "yes" : "no") + ", resolution " +
           std::string(name_of(s.resolution)) + ", upscaler " + std::string(name_of(s.upscaler)) + ", upscale to " +
           std::string(name_of(s.upscale_to)) + ", sharpness " + std::to_string(s.sharpness) + ", frame rate " +
           std::to_string(s.frame_rate) + ", extra frames " + std::string(name_of(s.extra_frames)) +
           (s.dlss5 ? ", Neural Rendering on" : "") +
           (s.ray_tracing != RayTracing::kOff ? ", ray tracing " + std::string(name_of(s.ray_tracing)) : std::string()) + ", input delay " + (s.input_delay ? "yes" : "no") + ", shaders in the background " +
           (s.async_shaders ? "yes" : "no") + ", shaders prepared by the launcher " +
           (s.precompile_shaders ? "yes" : "no") + ", picture " + std::string(name_of(s.picture)) +
           ", fighters' detail " + std::string(name_of(s.fighter_detail)) + ", deep snow " +
           (s.deep_snow ? "yes" : "no") + ", 3D fighters on select " + (s.select_models ? "yes" : "no");
}

bool set(const char* value) { return value != nullptr && *value != '\0'; }

fs::path home() {
    const char* h = std::getenv("HOME");
    return h && *h ? fs::path(h) : fs::path("/");
}

// A path as UTF-8 text on every system.
std::string utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::mutex g_mutex; // (active(), chosen(), request())
Active g_active;
std::optional<Settings> g_chosen;
bool g_requested = false;

Settings& chosen_locked() {
    if (!g_chosen) g_chosen = load(file_path()).settings;
    return *g_chosen;
}

} // namespace

Resolution target_for(Resolution resolution, Resolution target) {
    if (target == Resolution::kAuto || resolution == Resolution::kAuto) return target;
    if (scale_of(target) >= scale_of(resolution)) return target;
    for (const Resolution larger : kUpscaleTargets) // (smallest first, Automatic apart)
        if (larger != Resolution::kAuto && scale_of(larger) >= scale_of(resolution)) return larger;
    return target;
}

float scale_of(Resolution resolution) { return named(resolution).scale; }

std::string_view name_of(Resolution resolution) { return named(resolution).name; }

std::optional<Resolution> resolution_named(std::string_view name) {
    for (const Named& n : kNamed) {
        if (same(name, n.name)) return n.resolution;
    }
    return std::nullopt;
}

std::optional<Resolution> resolution_of_scale(std::string_view text) {
    text = trim(text);
    float value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    for (const Named& n : kNamed) {
        // (Within half a thousandth: 2/3 as 0.667, 0.6667, ...)
        if (n.scale > 0 && std::fabs(n.scale - value) < 0.0005f) return n.resolution;
    }
    return std::nullopt;
}

std::string_view name_of(Upscaler upscaler) {
    for (const auto& [u, name] : kUpscalerNames) {
        if (u == upscaler) return name;
    }
    return kUpscalerNames[0].second;
}

std::optional<Upscaler> upscaler_named(std::string_view name) {
    for (const auto& [u, n] : kUpscalerNames) {
        if (same(trim(name), n)) return u;
    }
    return std::nullopt;
}

std::string_view name_of(ExtraFrames frames) { return frames == ExtraFrames::kFsr ? "fsr" : "drawn"; }

std::optional<ExtraFrames> extra_frames_named(std::string_view name) {
    for (const ExtraFrames frames : kExtraFrames) {
        if (same(trim(name), name_of(frames))) return frames;
    }
    return std::nullopt;
}

std::optional<Resolution> upscale_target_named(std::string_view name) {
    const std::optional<Resolution> r = resolution_named(trim(name));
    if (r && std::find(std::begin(kUpscaleTargets), std::end(kUpscaleTargets), *r) != std::end(kUpscaleTargets))
        return r;
    return std::nullopt;
}

std::optional<Resolution> upscale_target_of(std::string_view text) {
    if (const std::optional<Resolution> named = upscale_target_named(text)) return named;
    const std::optional<Resolution> r = resolution_of_scale(text);
    if (r && std::find(std::begin(kUpscaleTargets), std::end(kUpscaleTargets), *r) != std::end(kUpscaleTargets))
        return r;
    return std::nullopt;
}

constexpr std::array<std::pair<RayTracing, std::string_view>, 3> kRayTracingNames{{
    {RayTracing::kOff, "off"}, {RayTracing::kLow, "low"}, {RayTracing::kHigh, "high"}}};

std::string_view name_of(RayTracing rays) {
    for (const auto& [r, name] : kRayTracingNames) {
        if (r == rays) return name;
    }
    return kRayTracingNames[0].second;
}

std::optional<RayTracing> ray_tracing_named(std::string_view name) {
    for (const auto& [r, n] : kRayTracingNames) {
        if (same(trim(name), n)) return r;
    }
    return std::nullopt;
}

constexpr std::array<std::pair<FighterDetail, std::string_view>, 4> kDetailNames{{
    {FighterDetail::kStandard, "standard"},
    {FighterDetail::kReduced, "reduced"},
    {FighterDetail::kImproved, "improved"},
    {FighterDetail::kStandard, "full"}, // (its name before 0.12.0: read, never written)
}};

std::string_view name_of(FighterDetail detail) {
    for (const auto& [d, name] : kDetailNames) {
        if (d == detail) return name;
    }
    return kDetailNames[0].second;
}

std::optional<FighterDetail> fighter_detail_named(std::string_view name) {
    for (const auto& [d, n] : kDetailNames) {
        if (same(trim(name), n)) return d;
    }
    return std::nullopt;
}

std::string_view name_of(Picture picture) {
    for (const auto& [p, name] : kPictureNames) {
        if (p == picture) return name;
    }
    return kPictureNames[0].second;
}

std::optional<Picture> picture_named(std::string_view name) {
    for (const auto& [p, n] : kPictureNames) {
        if (same(trim(name), n)) return p;
    }
    return std::nullopt;
}

std::optional<float> aspect_of(std::string_view text) {
    text = trim(text);
    const auto number = [](std::string_view t, double& v) {
        const auto [end, error] = std::from_chars(t.data(), t.data() + t.size(), v);
        return !t.empty() && error == std::errc{} && end == t.data() + t.size() && v > 0 && std::isfinite(v);
    };
    double w = 0, h = 1;
    const size_t split = text.find_first_of(":xX");
    if (split == std::string_view::npos ? !number(text, w)
                                        : !number(text.substr(0, split), w) || !number(text.substr(split + 1), h)) {
        return std::nullopt;
    }
    return static_cast<float>(w / h);
}

float auto_scale(uint32_t display_height) {
#if !defined(__ANDROID__)
    return static_cast<float>(std::clamp<uint64_t>((uint64_t{display_height} + 719) / 720, 1, 4));
#else
    return display_height >= 1080 ? 1.5f : 1.0f;
#endif
}

uint32_t fitted_rate(uint32_t frame_rate, float hz) {
    uint32_t most = 60;
    for (const uint32_t rate : {120u, 180u, 240u}) {
        if (rate <= frame_rate && hz >= least_refresh(rate)) most = rate;
    }
    return most;
}

Scales scales(const Active& active, uint32_t display_height) {
    if (active.upscaler == Upscaler::kOff) {
        const float render = active.scale > 0 ? active.scale : auto_scale(display_height);
        return {render, render};
    }
    // (1 to 4 as auto_scale: never below the title's size, so that an
    // automatic render scale is never below 640x360.)
    // (A phone's screen is small and its GPU slow: 1920x1080 at most, as
    // auto_scale's.)
#if !defined(__ANDROID__)
    constexpr float kMost = 4.0f;
#else
    constexpr float kMost = 1.5f;
#endif
    const float output = active.output_scale > 0
                             ? active.output_scale
                             : std::clamp(static_cast<float>(display_height) / 720.0f, 1.0f, kMost);
    const float render = active.scale > 0 ? active.scale : output / 2;
    return {std::min(render, output), output};
}

std::pair<int, int> window_size(int desktop_width, int desktop_height, float density, float output_scale) {
    const int room_w = desktop_width - 64, room_h = desktop_height - 128;
    if (output_scale > 0 && density > 0) {
        const int w = static_cast<int>(std::lround(1280 * output_scale / density));
        const int h = static_cast<int>(std::lround(720 * output_scale / density));
        if (w <= room_w && h <= room_h) return {w, h};
    }
    const int fit = std::max(1, std::min(room_w / 640, room_h / 360));
    return {640 * fit, 360 * fit};
}

Parsed parse(std::string_view text) {
    enum Name : size_t {
        kFullscreen, kResolution, kInterpolation, kInputDelay, kAsyncShaders, kPrecompile, kPicture, kFighterDetail,
        kDeepSnow, kUpscaler, kUpscaleTo, kExtraFramesId, kFrameRate, kSharpness, kDlss5, kRayTracing, kSelectModels, kNames
    };
    static constexpr std::array<std::string_view, kNames> kIds{
        "fullscreen", "resolution",     "interpolation", "input_delay", "async_shaders", "precompile_shaders",
        "picture",    "fighter_detail", "deep_snow",     "upscaler",    "upscale_to",
        "extra_frames", "frame_rate",   "sharpness",     "dlss5",       "ray_tracing",
        "select_models"};
    Parsed parsed;
    std::optional<bool> interpolation; // (frame_rate's older name: only where there is no frame_rate)
    std::array<size_t, kNames> set_on{}; // the line that gave each setting its value
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3); // a byte order mark from an editor
    size_t number = 0;
    while (!text.empty()) {
        ++number;
        const size_t end = std::min(text.find('\n'), text.size());
        const std::string_view line = trim(strip_comment(text.substr(0, end)));
        text.remove_prefix(std::min(end + 1, text.size()));
        if (line.empty()) continue;

        const size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            parsed.warnings.push_back({number, "not \"name = value\": " + quoted(line)});
            continue;
        }
        const std::string_view id = trim(line.substr(0, equals));
        const std::string_view value = trim(line.substr(equals + 1));
        const auto known = std::find(kIds.begin(), kIds.end(), id);
        if (known == kIds.end()) {
            parsed.warnings.push_back({number, "unknown setting " + quoted(id)});
            continue;
        }
        const size_t which = static_cast<size_t>(known - kIds.begin());
        if (which == kResolution) {
            const std::optional<Resolution> resolution = resolution_named(value);
            if (!resolution) {
                parsed.warnings.push_back(
                    {number, "resolution: " + quoted(value) + " is not " + std::string(kResolutionValues)});
                continue;
            }
            parsed.settings.resolution = *resolution;
        } else if (which == kUpscaler) {
            const std::optional<Upscaler> upscaler = upscaler_named(value);
            if (!upscaler) {
                parsed.warnings.push_back({number, "upscaler: " + quoted(value) + " is not " + std::string(kUpscalerValues)});
                continue;
            }
            parsed.settings.upscaler = *upscaler;
        } else if (which == kUpscaleTo) {
            const std::optional<Resolution> target = upscale_target_named(value);
            if (!target) {
                parsed.warnings.push_back(
                    {number, "upscale_to: " + quoted(value) + " is not " + std::string(kUpscaleTargetValues)});
                continue;
            }
            parsed.settings.upscale_to = *target;
        } else if (which == kExtraFramesId) {
            const std::optional<ExtraFrames> frames = extra_frames_named(value);
            if (!frames) {
                parsed.warnings.push_back({number, "extra_frames: " + quoted(value) + " is not drawn or fsr"});
                continue;
            }
            parsed.settings.extra_frames = *frames;
        } else if (which == kFrameRate) {
            constexpr uint32_t kRates[] = {60, 120, 180, 240}; // (every system reads every rate)
            const std::optional<uint32_t> rate = whole_number(value);
            if (!rate || std::find(std::begin(kRates), std::end(kRates), *rate) == std::end(kRates)) {
                parsed.warnings.push_back({number, "frame_rate: " + quoted(value) + " is not 60, 120, 180 or 240"});
                continue;
            }
            // (A file from a computer: a phone's most.)
            parsed.settings.frame_rate = std::min(*rate, *(std::end(kFrameRates) - 1));
        } else if (which == kSharpness) {
            const std::optional<uint32_t> percent = whole_number(value);
            if (!percent || *percent > 100) {
                parsed.warnings.push_back({number, "sharpness: " + quoted(value) + " is not 0 to 100"});
                continue;
            }
            parsed.settings.sharpness = *percent;
        } else if (which == kPicture) {
            const std::optional<Picture> picture = picture_named(value);
            if (!picture) {
                parsed.warnings.push_back({number, "picture: " + quoted(value) + " is not fill or 16:9"});
                continue;
            }
            parsed.settings.picture = *picture;
        } else if (which == kFighterDetail) {
            const std::optional<FighterDetail> detail = fighter_detail_named(value);
            if (!detail) {
                parsed.warnings.push_back({number, "fighter_detail: " + quoted(value) + " is not reduced, standard or improved"});
                continue;
            }
            parsed.settings.fighter_detail = *detail;
        } else if (which == kRayTracing) {
            const std::optional<RayTracing> rays = ray_tracing_named(value);
            if (!rays) {
                parsed.warnings.push_back({number, "ray_tracing: " + quoted(value) + " is not off, low or high"});
                continue;
            }
            parsed.settings.ray_tracing = *rays;
        } else {
            const std::optional<bool> on = yes_no(value);
            if (!on) {
                parsed.warnings.push_back({number, std::string(id) + ": " + quoted(value) + " is not yes or no"});
                continue;
            }
            if (which == kInterpolation)
                interpolation = *on;
            else
                (which == kFullscreen     ? parsed.settings.fullscreen
                 : which == kInputDelay   ? parsed.settings.input_delay
                 : which == kAsyncShaders ? parsed.settings.async_shaders
                 : which == kDeepSnow     ? parsed.settings.deep_snow
                 : which == kSelectModels ? parsed.settings.select_models
                 : which == kDlss5        ? parsed.settings.dlss5
                                          : parsed.settings.precompile_shaders) = *on;
        }
        // The earlier line is the one left out.
        if (set_on[which] != 0) {
            parsed.warnings.push_back(
                {set_on[which], std::string(id) + ": given again on line " + std::to_string(number)});
        } else {
            ++parsed.given;
        }
        set_on[which] = number;
    }
    if (interpolation && set_on[kFrameRate] == 0) parsed.settings.frame_rate = *interpolation ? 120 : 60;
    std::stable_sort(parsed.warnings.begin(), parsed.warnings.end(),
                     [](const Warning& a, const Warning& b) { return a.line < b.line; });
    return parsed;
}

std::string format(const Settings& settings) {
    std::string text = "# Tekken Tag Tournament 2's display settings, written by the launcher's Settings\n"
                       "# and the game's own Options. The game reads them when it starts.\n";
    text += std::string("fullscreen = ") + (settings.fullscreen ? "yes" : "no") +
            "  # yes or no (F11 switches in the game)\n";
    text += "resolution = " + std::string(name_of(settings.resolution)) + "  # " + std::string(kResolutionValues) +
            " (with an upscaler, auto: half of upscale_to)\n";
    text += "upscaler = " + std::string(name_of(settings.upscaler)) +
            "  # " + std::string(kUpscalerValues) +
            ": draw at the resolution, then make the picture upscale_to's size (AMD FSR on computers only)\n";
    text += "upscale_to = " + std::string(name_of(settings.upscale_to)) + "  # " +
            std::string(kUpscaleTargetValues) + " (auto: the display's size), with an upscaler\n";
    text += "sharpness = " + std::to_string(settings.sharpness) +
            "  # 0 to 100: how much FSR sharpens its picture, in percent (the other upscalers: not)\n";
    text += "frame_rate = " + std::to_string(settings.frame_rate) +
            "  # 60, 120, 180 or 240 pictures a second, or the most of these the display is fast enough for\n";
    text += std::string("interpolation = ") + (settings.frame_rate > 60 ? "yes" : "no") +
            "  # for versions before 0.11.0, which have no frame_rate: yes is 120, no 60\n";
    text += "extra_frames = " + std::string(name_of(settings.extra_frames)) +
            "  # the frames between the game's 60: drawn, or fsr: made by AMD FSR 3 frame generation (computers)\n";
    text += std::string("input_delay = ") + (settings.input_delay ? "yes" : "no") +
            "  # yes: two frames between a button press and the game acting on it, as on the Wii U\n";
    text += std::string("async_shaders = ") + (settings.async_shaders ? "yes" : "no") +
            "  # yes: shaders compile in the background; new things may appear a few frames late\n";
    text += std::string("precompile_shaders = ") + (settings.precompile_shaders ? "yes" : "no") +
            "  # yes: the launcher prepares the shaders seen on this computer before the game starts\n";
    text += "picture = " + std::string(name_of(settings.picture)) +
            "  # fill: the game's picture fills a screen that is not 16:9 (HUD and menus stay 16:9); 16:9: black bars\n";
    text += "fighter_detail = " + std::string(name_of(settings.fighter_detail)) +
            "  # how added fighters are drawn: reduced: lighter models that look the same (phones), standard, or "
            "improved: sharper, with more graphics memory\n";
    text += std::string("deep_snow = ") + (settings.deep_snow ? "yes" : "no") +
            "  # yes: Arctic Dream's deep snow, which the fighters push through; no: the stage's flat snow (phones: no)\n";
    text += std::string("select_models = ") + (settings.select_models ? "yes" : "no") +
            "  # yes: picked fighters stand on the select and VS screens as 3D models, with their taunt; no: their pictures only\n";
    text += std::string("dlss5 = ") + (settings.dlss5 ? "on" : "off") +
            "  # on: Neural Rendering (DLSS 5), on RDNA 4 (AMD Radeon RX 9000 series) once the launcher has got it (computers)\n";
    text += "ray_tracing = " + std::string(name_of(settings.ray_tracing)) +
            "  # off, low or high: the fights lit by rays from each stage's own lamps, where the graphics card or a phone's chip has ray tracing\n";
    return text;
}

fs::path file_path() {
#ifdef _WIN32
    if (const char* data = std::getenv("LOCALAPPDATA"); data && *data)
        return fs::path(data) / "TTT2Ultimate/config" / "display.ini";
#endif
    const char* config = std::getenv("XDG_CONFIG_HOME");
    return (config && *config == '/' ? fs::path(config) : home() / ".config") / "ttt2" / "display.ini";
}

Loaded load(const fs::path& file) {
    Loaded loaded;
    const std::string name = file.string();
    const auto unusable = [&](const std::string& why) {
        loaded.error = why;
        loaded.log.push_back("display: defaults (" + why + ")");
        return loaded;
    };
    host::io::Stat st{};
    if (host::io::stat(file, &st) != 0) {
        const int error = errno;
        if (error == ENOENT || error == ENOTDIR) {
            loaded.log.push_back("display: defaults (no " + name + ")");
            return loaded;
        }
        return unusable("cannot read " + name + ": " + std::strerror(error));
    }
    // Never open a pipe or a device: that could wait forever.
    if (!S_ISREG(st.st_mode)) return unusable(name + " is not a file");
    if (static_cast<uint64_t>(st.st_size) > kMaxFileSize) return unusable(name + " is larger than 64 KiB");
    // (A failed read, EIO from a failing disk or a network home gone, is one: host::io::read_whole.)
    std::string text;
    if (const int error = host::io::read_whole(file, text); error != 0)
        return unusable("cannot read " + name + ": " + std::strerror(error));
    const Parsed parsed = parse(text);
    for (const Warning& warning : parsed.warnings) {
        loaded.log.push_back("display: " + name + ":" + std::to_string(warning.line) + ": " + warning.text +
                             ", line ignored");
    }
    loaded.settings = parsed.settings;
    loaded.log.push_back("display: " + summary(parsed.settings) + " (from " + name + ")");
    return loaded;
}

Active resolve(const Settings& settings, const char* fullscreen, const char* scale, const char* fps,
               const char* input_delay, const char* async_shaders, std::vector<std::string>& log,
               const char* picture, const char* upscaler, const char* upscale_to, const char* extra_frames) {
    Active active{settings.fullscreen, scale_of(settings.resolution), settings.frame_rate,
                  settings.input_delay ? std::nullopt : std::optional<uint32_t>(0), settings.async_shaders,
                  settings.picture == Picture::kFill};
    active.upscaler = settings.upscaler;
    active.extra_frames = settings.extra_frames;
    active.sharpness = static_cast<float>(settings.sharpness) / 100.0f;
    float target = scale_of(settings.upscale_to);
    if (set(picture)) {
        if (const std::optional<Picture> p = picture_named(picture)) {
            active.fill = *p == Picture::kFill;
            log.push_back(std::string("display: TTT2_PICTURE=") + picture);
        } else {
            log.push_back(std::string("display: TTT2_PICTURE=") + picture + " is not fill or 16:9, ignored");
        }
    }
    if (set(fullscreen)) {
        active.fullscreen = std::string_view(fullscreen) == "1";
        log.push_back(std::string("display: TTT2_FULLSCREEN=") + fullscreen + ": " +
                      (active.fullscreen ? "fullscreen" : "windowed"));
    }
    if (set(scale)) {
        if (const std::optional<Resolution> resolution = resolution_of_scale(scale)) {
            active.scale = scale_of(*resolution);
            log.push_back(std::string("display: TTT2_SCALE=") + scale + ": " + std::string(name_of(*resolution)));
        } else {
            log.push_back(std::string("display: TTT2_SCALE=") + scale +
                          " is not 0.5, 0.667, 0.75, 1, 1.5, 2, 3 or 4, ignored");
        }
    }
    if (set(upscaler)) {
        if (const std::optional<Upscaler> u = upscaler_named(upscaler)) {
            active.upscaler = *u;
            log.push_back(std::string("display: TTT2_UPSCALER=") + upscaler);
        } else {
            log.push_back(std::string("display: TTT2_UPSCALER=") + upscaler + " is not " + std::string(kUpscalerValues) +
                          ", ignored");
        }
    }
    if (set(upscale_to)) {
        if (const std::optional<Resolution> t = upscale_target_of(upscale_to)) {
            target = scale_of(*t);
            log.push_back(std::string("display: TTT2_UPSCALE_TO=") + upscale_to + ": " + std::string(name_of(*t)));
        } else {
            log.push_back(std::string("display: TTT2_UPSCALE_TO=") + upscale_to + " is not " +
                          std::string(kUpscaleTargetValues) + ", 1, 1.5, 2, 3 or 4, ignored");
        }
    }
    if (set(extra_frames)) {
        if (const std::optional<ExtraFrames> f = extra_frames_named(extra_frames)) {
            active.extra_frames = *f;
            log.push_back(std::string("display: TTT2_EXTRA_FRAMES=") + extra_frames);
        } else {
            log.push_back(std::string("display: TTT2_EXTRA_FRAMES=") + extra_frames + " is not drawn or fsr, ignored");
        }
    }
#if defined(__ANDROID__)
    if (active.extra_frames != ExtraFrames::kDrawn) {
        log.push_back("display: extra frames by FSR: computers only, drawn");
        active.extra_frames = ExtraFrames::kDrawn;
    }
    // (No FSR on phones: a file from a computer must not halve the picture.)
    if (is_fsr(active.upscaler)) {
        log.push_back("display: upscaler " + std::string(name_of(active.upscaler)) + ": computers only, off");
        active.upscaler = Upscaler::kOff;
    }
#endif
    // Off: what the player sees is what the game draws. On: never drawn
    // larger than shown (FSR then only smooths the edges).
    if (active.upscaler == Upscaler::kOff) {
        active.output_scale = active.scale;
    } else {
        active.output_scale = target;
        if (target > 0 && active.scale > target) active.scale = target;
    }
    if (set(fps)) {
        const std::string_view text = fps;
        unsigned value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error == std::errc{} && end == text.data() + text.size() && value > 0) {
            active.fps = value;
            active.fps_forced = true;
            log.push_back(std::string("display: TTT2_FPS=") + fps);
        } else {
            log.push_back(std::string("display: TTT2_FPS=") + fps + " is not a frame rate, ignored");
        }
    }
    if (set(input_delay)) {
        const std::string_view text = input_delay;
        unsigned value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error == std::errc{} && end == text.data() + text.size() && value <= kMaxInputDelay) {
            active.input_delay = value;
            log.push_back(std::string("display: TTT2_INPUT_DELAY=") + input_delay);
        } else {
            log.push_back(std::string("display: TTT2_INPUT_DELAY=") + input_delay + " is not 0 to " +
                          std::to_string(kMaxInputDelay) + " frames, ignored");
        }
    }
    if (set(async_shaders)) {
        const std::string_view text = async_shaders;
        if (text == "1" || text == "0") {
            active.async_shaders = text == "1";
            log.push_back(std::string("display: TTT2_ASYNC_SHADERS=") + async_shaders + ": shaders compile " +
                          (active.async_shaders ? "in the background" : "as they are needed"));
        } else {
            log.push_back(std::string("display: TTT2_ASYNC_SHADERS=") + async_shaders + " is not 1 or 0, ignored");
        }
    }
    return active;
}

bool replace_file(const fs::path& file, std::string_view text, std::string* error) {
    const auto fail = [&](const std::string& what) {
        if (error) *error = what;
        return false;
    };
    // A link (a setting kept elsewhere, e.g. with the user's dotfiles) stays
    // one: the file it leads to is written, beside itself.
    fs::path target = file;
    for (int links = 0;; ++links) {
        std::error_code ec;
        if (!fs::is_symlink(target, ec)) break;
        const fs::path to = fs::read_symlink(target, ec);
        if (ec) return fail("cannot follow the link " + utf8(file) + ": " + ec.message());
        // A loop: every link in it reads fine, so ec has no reason to give.
        if (links == 40) {
            return fail("cannot follow the link " + utf8(file) + ": " +
                        std::make_error_code(std::errc::too_many_symbolic_link_levels).message());
        }
        target = to.is_absolute() ? to : target.parent_path() / to;
    }
    const fs::path folder = target.parent_path();
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) return fail("cannot make " + utf8(folder) + ": " + ec.message());
#ifdef _WIN32
    // (Windows: a new file beside it, flushed, then moved over it in one step; the folder's permissions apply.)
    const auto said = [](DWORD code) { return std::system_category().message(static_cast<int>(code)); };
    fs::path temporary;
    HANDLE handle = INVALID_HANDLE_VALUE;
    DWORD code = 0;
    for (int n = 0; handle == INVALID_HANDLE_VALUE && n < 100; ++n) {
        temporary = folder / (L"." + target.filename().wstring() + L"." + std::to_wstring(GetCurrentProcessId()) +
                              L"." + std::to_wstring(n));
        handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        code = handle == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if (handle == INVALID_HANDLE_VALUE && code != ERROR_FILE_EXISTS) break;
    }
    if (handle == INVALID_HANDLE_VALUE) return fail("cannot write in " + utf8(folder) + ": " + said(code));
    std::string why;
    for (size_t written = 0; written < text.size() && why.empty();) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(text.size() - written, 1u << 20));
        DWORD n = 0;
        if (!WriteFile(handle, text.data() + written, chunk, &n, nullptr)) why = said(GetLastError());
        else if (n == 0) why = "nothing could be written";
        else written += n;
    }
    if (why.empty() && !FlushFileBuffers(handle)) why = said(GetLastError());
    if (!CloseHandle(handle) && why.empty()) why = said(GetLastError());
    if (why.empty() &&
        !MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        why = said(GetLastError());
    }
    if (!why.empty()) {
        DeleteFileW(temporary.c_str());
        return fail("cannot write " + utf8(target) + ": " + why);
    }
#else
    // A new file gets the mode the umask gives (as any program's), the file
    // replaced keeps its own (its owner can still read and write it).
    struct stat old{};
    const bool replacing = ::stat(target.c_str(), &old) == 0 && S_ISREG(old.st_mode);
    std::string temporary;
    int fd = -1;
    for (int n = 0; fd < 0 && n < 100; ++n) {
        temporary = (folder / ("." + target.filename().string() + "." + std::to_string(::getpid()) + "." +
                               std::to_string(n)))
                        .string();
        fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) return fail("cannot write in " + folder.string() + ": " + std::strerror(errno));
    if (replacing) ::fchmod(fd, (old.st_mode & 07777) | 0600);
    std::string why;
    for (size_t written = 0; written < text.size() && why.empty();) {
        const ssize_t n = ::write(fd, text.data() + written, text.size() - written);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) why = std::strerror(errno);
        else if (n == 0) why = "nothing could be written";
        else written += static_cast<size_t>(n);
    }
    if (why.empty() && ::fsync(fd) != 0) why = std::strerror(errno);
    if (::close(fd) != 0 && why.empty()) why = std::strerror(errno);
    if (why.empty() && ::rename(temporary.c_str(), target.c_str()) != 0) why = std::strerror(errno);
    if (!why.empty()) {
        ::unlink(temporary.c_str());
        return fail("cannot write " + target.string() + ": " + why);
    }
#endif
    return true;
}

Active resolved(const Settings& settings, std::vector<std::string>& log) {
    return resolve(settings, std::getenv("TTT2_FULLSCREEN"), std::getenv("TTT2_SCALE"), std::getenv("TTT2_FPS"),
                   std::getenv("TTT2_INPUT_DELAY"), std::getenv("TTT2_ASYNC_SHADERS"), log, std::getenv("TTT2_PICTURE"),
                   std::getenv("TTT2_UPSCALER"), std::getenv("TTT2_UPSCALE_TO"), std::getenv("TTT2_EXTRA_FRAMES"));
}

Active active() {
    std::lock_guard lock(g_mutex);
    return g_active;
}

void set_active(const Active& active) {
    std::lock_guard lock(g_mutex);
    g_active = active;
}

Settings chosen() {
    std::lock_guard lock(g_mutex);
    return chosen_locked();
}

void request(const Settings& settings) {
    std::lock_guard lock(g_mutex);
    g_chosen = settings;
    g_requested = true;
}

std::optional<Settings> take_request() {
    std::lock_guard lock(g_mutex);
    if (!std::exchange(g_requested, false)) return std::nullopt;
    return chosen_locked();
}

std::optional<Settings> change_file(const fs::path& file, const std::function<void(Settings&)>& edit, std::string* error) {
    const Loaded loaded = load(file);
    if (!loaded.error.empty()) {
        if (error) *error = loaded.error;
        return std::nullopt;
    }
    Settings settings = loaded.settings;
    edit(settings);
    if (settings != loaded.settings && !replace_file(file, format(settings), error)) return std::nullopt;
    return settings;
}

} // namespace cafe::host::display
