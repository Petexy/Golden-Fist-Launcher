// The game's display settings (see display.h).

#include "display.h"
#include "utf8_path.h"

#include "files.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>

namespace launcher {
namespace {

std::string size_text(float scale) {
    return std::to_string(std::lround(1280 * scale)) + " × " + std::to_string(std::lround(720 * scale));
}

} // namespace

bool save_display(const fs::path& file, const display::Settings& settings, std::string* error) {
    return replace_file(file, display::format(settings), error);
}

std::string resolution_label(display::Resolution resolution) {
    if (display::scale_of(resolution) <= 0) return i18n::tr("settings.automatic", "Automatic");
    // (The file's name, "854x480": 1280 x 720 times 2/3 is no whole number of pixels across.)
    const std::string name(display::name_of(resolution));
    const size_t x = name.find('x');
    return name.substr(0, x) + " × " + name.substr(x + 1);
}

std::string automatic_size(uint32_t display_height) { return size_text(display::auto_scale(display_height)); }

std::string automatic_note(const std::vector<Monitor>& monitors) {
    using i18n::tr;
#if defined(__ANDROID__)
    // (A phone: the screen's size at most.)
    if (monitors.empty() || !monitors[0].height)
        return tr("display.auto_phone", "Automatic: the screen's size, up to 1920 × 1080.");
    return tr("display.auto_phone_size", "Automatic: the screen's size, up to 1920 × 1080 ({size} on this phone).",
              {{"size", automatic_size(monitors[0].height)}});
#endif
    if (monitors.size() > 1) return tr("display.auto_main", "Automatic: enough to cover the main display.");
    if (monitors.empty() || !monitors[0].height) return tr("display.auto", "Automatic: enough to cover the display.");
    return tr("display.auto_size", "Automatic: enough to cover the display ({size} on this one).",
              {{"size", automatic_size(monitors[0].height)}});
}

std::string refresh_note(const std::vector<Monitor>& monitors, uint32_t frame_rate) {
    int most = 0;
    for (const Monitor& m : monitors) {
        if (m.refresh <= 0) return {};
        most = std::max(most, m.refresh);
    }
    if (monitors.empty()) return {};
    const uint32_t wanted = std::max(frame_rate, 120u);
    const uint32_t shown = display::fitted_rate(wanted, static_cast<float>(most) / 1000);
    // (60 chosen on a display fast enough for more: nothing to say.)
    if (frame_rate <= 60 && shown > 60) return {};
    using i18n::tr;
    const std::string rate = hertz_text(most);
    const bool one = monitors.size() == 1;
    if (shown < wanted) {
        const i18n::Args args = {{"rate", i18n::decimal(rate)}, {"fps", std::to_string(shown)}};
        if (one)
            return tr("display.refresh_one", "This display refreshes at {rate} Hz: the game stays at {fps} fps there.",
                      args);
        if (shown > 60)
            return tr("display.refresh_at_most",
                      "These displays refresh at up to {rate} Hz: the game shows {fps} fps at most.", args);
        const bool same = std::all_of(monitors.begin(), monitors.end(),
                                      [&](const Monitor& m) { return hertz_text(m.refresh) == rate; });
        const i18n::Args only = {{"rate", i18n::decimal(rate)}};
        return same ? tr("display.refresh_all", "These displays refresh at {rate} Hz: the game stays at 60 fps.", only)
                    : tr("display.refresh_most", "These displays refresh at up to {rate} Hz: the game stays at 60 fps.",
                         only);
    }
    // (Fast enough by the game's rule, but slower than its pictures: 165 Hz with 180. A hundredth is a display's own
    // 119.88 or 239.76.)
    if (most >= static_cast<double>(shown) * 990) return {};
    const i18n::Args args = {{"rate", i18n::decimal(rate)}, {"fps", std::to_string(shown)}};
    return one ? tr("display.refresh_short",
                    "This display refreshes at {rate} Hz: it shows at most {rate} of the {fps} pictures a second.", args)
               : tr("display.refresh_short_most",
                    "These displays refresh at up to {rate} Hz: they show at most {rate} of the {fps} pictures a second.",
                    args);
}

std::string hertz_text(int millihertz) {
    const long whole = std::lround(millihertz / 1000.0);
    bool sure = true; // (the whole number says the same of every frame rate)
    for (const uint32_t rate : {120u, 180u, 240u}) {
        const float least = display::least_refresh(rate);
        if (static_cast<float>(whole) >= least && static_cast<float>(millihertz) < least * 1000) sure = false;
    }
    if (sure) return std::to_string(whole);
    // (Cut, not rounded: 99.999 Hz reads 99.99, never 100.)
    const int hundredths = millihertz / 10;
    std::string text = std::to_string(hundredths / 100) + "." + std::to_string(hundredths / 10 % 10) +
                       std::to_string(hundredths % 10);
    while (text.back() == '0') text.pop_back();
    if (text.back() == '.') text.pop_back();
    return text;
}

std::string frame_rate_label(uint32_t frame_rate) {
    return i18n::tr("settings.fps_value", "{fps} fps", {{"fps", std::to_string(frame_rate)}});
}

std::string extra_frames_label(display::ExtraFrames frames) {
    return frames == display::ExtraFrames::kFsr ? i18n::tr("settings.extra_frames_fsr", "Generated")
                                                : i18n::tr("settings.extra_frames_drawn", "Drawn");
}

std::vector<uint32_t> sharpness_choices(uint32_t current) {
    std::vector<uint32_t> choices = {0, 25, 50, 75, 100};
    if (const auto at = std::lower_bound(choices.begin(), choices.end(), current); at == choices.end() || *at != current)
        choices.insert(at, current);
    return choices;
}

std::string sharpness_label(uint32_t percent) {
    if (percent == 0) return i18n::tr("settings.off", "Off");
    return std::to_string(percent) + " %"; // (as Text size's)
}

std::string upscaler_label(display::Upscaler upscaler) {
    switch (upscaler) {
    case display::Upscaler::kOff: return i18n::tr("settings.off", "Off");
    case display::Upscaler::kFsr3: return "FSR 3"; // (AMD's names: the same in every language)
    case display::Upscaler::kFsr4: return "FSR 4";
    case display::Upscaler::kBilinear: return i18n::tr("settings.upscaler_bilinear", "Bilinear");
    case display::Upscaler::kGsr1: return "Snapdragon GSR 1"; // (Qualcomm's name)
    }
    return {};
}

std::vector<display::Upscaler> upscaler_choices(UpscalersOffered offered, display::Upscaler current) {
    using display::Upscaler;
    const std::pair<Upscaler, bool> all[] = {{Upscaler::kOff, true},
                                             {Upscaler::kBilinear, false},
                                             {Upscaler::kGsr1, offered.gsr1},
                                             {Upscaler::kFsr3, offered.fsr3},
                                             {Upscaler::kFsr4, offered.fsr4}};
    std::vector<Upscaler> choices;
    for (const auto& [upscaler, here] : all)
        if (here || upscaler == current) choices.push_back(upscaler);
    return choices;
}

std::vector<display::Resolution> upscale_target_choices(display::Resolution resolution, display::Resolution current) {
    const float least = display::scale_of(resolution);
    std::vector<display::Resolution> choices;
    for (const display::Resolution target : display::kUpscaleTargets) {
        const float scale = display::scale_of(target);
        // (A phone: none larger than its Resolution has.)
        const bool here = std::find(std::begin(display::kResolutions), std::end(display::kResolutions), target) !=
                          std::end(display::kResolutions);
        if ((here && (scale <= 0 || scale >= least)) || target == current) choices.push_back(target);
    }
    return choices;
}

display::Resolution target_for(display::Resolution resolution, display::Resolution target) {
    const float least = display::scale_of(resolution), scale = display::scale_of(target);
    if (least <= 0 || scale <= 0 || scale >= least) return target;
    for (const display::Resolution t : display::kUpscaleTargets)
        if (display::scale_of(t) >= least) return t;
    return target;
}

std::string upscaled_automatic_note(const display::Settings& settings, const std::vector<Monitor>& monitors) {
    using i18n::tr;
    display::Active active;
    active.upscaler = settings.upscaler;
    active.output_scale = display::scale_of(settings.upscale_to);
    // (The size only where it is sure: a target chosen, or the one display's height.)
    const bool known = active.output_scale > 0 || (monitors.size() == 1 && monitors[0].height);
    if (!known) return tr("display.auto_upscaled", "With upscaling, Automatic draws at half of Upscale to's size.");
    const display::Scales scales = display::scales(active, monitors.size() == 1 ? monitors[0].height : 0);
    return tr("display.auto_upscaled_size", "With upscaling, Automatic draws at half of Upscale to's size ({size} here).",
              {{"size", size_text(scales.render)}});
}

std::string upscale_target_note(const std::vector<Monitor>& monitors) {
    using i18n::tr;
    if (monitors.size() > 1) return tr("display.target_main", "Automatic goes by the main display.");
    if (monitors.empty() || !monitors[0].height) return {};
    display::Active active;
    active.upscaler = display::Upscaler::kFsr3;
    return tr("display.target_size", "Automatic on this display: {size}.",
              {{"size", size_text(display::scales(active, monitors[0].height).output)}});
}

GpuTier gpu_tier(std::string_view report) {
    const size_t line = report.find("Device: ");
    if (line == std::string_view::npos) return GpuTier::kMedium;
    std::string_view device = report.substr(line + 8);
    device = device.substr(0, device.find('\n'));
    // Adreno: the first number after its name.
    if (const size_t at = device.find("Adreno"); at != std::string_view::npos) {
        int number = 0, digits = 0;
        for (size_t i = at + 6; i < device.size() && digits < 3; ++i) {
            const char c = device[i];
            if (c >= '0' && c <= '9') {
                number = number * 10 + (c - '0');
                ++digits;
            } else if (digits > 0) {
                break;
            }
        }
        if (digits != 3) return GpuTier::kMedium;
        // 618 (Snapdragon 732G): 22 ms at 1280 x 720. 630 (845) and 640 (855) on draw about one and a half to two
        // times as fast; 7xx below 725 are mid-range chips of the 640's class; 725, 730 (8 Gen 1) and up are
        // flagships.
        if (number < 630) return GpuTier::kLow;
        if (number >= 700 && number < 710) return GpuTier::kLow;
        if (number < 725) return GpuTier::kMedium;
        return GpuTier::kHigh;
    }
    // Mali: the G5x and older are slow; others are not known here.
    if (device.find("Mali-G5") != std::string_view::npos || device.find("Mali-T") != std::string_view::npos)
        return GpuTier::kLow;
    return GpuTier::kMedium;
}

#if defined(__ANDROID__)
display::Settings with_graphics(display::Settings settings, GpuTier tier) {
    settings.resolution = tier == GpuTier::kLow      ? display::Resolution::k540
                          : tier == GpuTier::kMedium ? display::Resolution::k720
                                                     : display::Resolution::kAuto;
    settings.frame_rate = tier == GpuTier::kHigh ? 120 : 60;
    settings.fighter_detail = display::FighterDetail::kReduced;
    settings.deep_snow = tier == GpuTier::kHigh;
    return settings;
}

std::optional<GpuTier> graphics_of(const display::Settings& settings) {
    for (const GpuTier tier : {GpuTier::kLow, GpuTier::kMedium, GpuTier::kHigh}) {
        display::Settings preset = with_graphics(settings, tier);
        // (A preset sets these; either chosen after it stays the preset. The
        // upscaler and its target are no part of one.)
        preset.fighter_detail = settings.fighter_detail;
        preset.deep_snow = settings.deep_snow;
        preset.upscaler = settings.upscaler;
        preset.upscale_to = settings.upscale_to;
        if (preset == settings) return tier;
    }
    return std::nullopt;
}
#endif

std::string unreadable_reason(const std::string& error, const fs::path& file) {
    const std::string name = path_utf8(file), unread = "cannot read " + name + ": ";
    if (error.starts_with(unread)) return error.substr(unread.size());
    if (error.starts_with(name + " ")) return "it" + error.substr(name.size());
    return error;
}

} // namespace launcher
