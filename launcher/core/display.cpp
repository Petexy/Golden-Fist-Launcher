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

std::string refresh_note(const std::vector<Monitor>& monitors) {
    int most = 0;
    for (const Monitor& m : monitors) {
        if (m.refresh <= 0 || m.refresh >= display::kInterpolationHz * 1000) return {};
        most = std::max(most, m.refresh);
    }
    if (monitors.empty()) return {};
    using i18n::tr;
    const std::string rate = hertz_text(most);
    const i18n::Args args = {{"rate", i18n::decimal(rate)}};
    if (monitors.size() == 1)
        return tr("display.refresh_one", "This display refreshes at {rate} Hz: the game stays at 60 fps there.", args);
    const bool same = std::all_of(monitors.begin(), monitors.end(),
                                  [&](const Monitor& m) { return hertz_text(m.refresh) == rate; });
    return same ? tr("display.refresh_all", "These displays refresh at {rate} Hz: the game stays at 60 fps.", args)
                : tr("display.refresh_most", "These displays refresh at up to {rate} Hz: the game stays at 60 fps.",
                     args);
}

std::string hertz_text(int millihertz) {
    const long whole = std::lround(millihertz / 1000.0);
    if (whole < display::kInterpolationHz || millihertz >= display::kInterpolationHz * 1000) {
        return std::to_string(whole);
    }
    // (Cut, not rounded: 99.999 Hz reads 99.99, never 100.)
    const int hundredths = millihertz / 10;
    std::string text = std::to_string(hundredths / 100) + "." + std::to_string(hundredths / 10 % 10) +
                       std::to_string(hundredths % 10);
    while (text.back() == '0') text.pop_back();
    if (text.back() == '.') text.pop_back();
    return text;
}

std::string upscaler_label(display::Upscaler upscaler) {
    switch (upscaler) {
    case display::Upscaler::kOff: return i18n::tr("settings.off", "Off");
    case display::Upscaler::kFsr3: return "FSR 3"; // (AMD's names: the same in every language)
    case display::Upscaler::kFsr4: return "FSR 4";
    }
    return {};
}

std::vector<display::Upscaler> upscaler_choices(bool fsr4, display::Upscaler current) {
    std::vector<display::Upscaler> choices = {display::Upscaler::kOff, display::Upscaler::kFsr3};
    if (fsr4 || current == display::Upscaler::kFsr4) choices.push_back(display::Upscaler::kFsr4);
    return choices;
}

std::vector<display::Resolution> upscale_target_choices(display::Resolution resolution, display::Resolution current) {
    const float least = display::scale_of(resolution);
    std::vector<display::Resolution> choices;
    for (const display::Resolution target : display::kUpscaleTargets) {
        const float scale = display::scale_of(target);
        if (scale <= 0 || scale >= least || target == current) choices.push_back(target);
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
    settings.interpolation = tier == GpuTier::kHigh;
    settings.fighter_detail = display::FighterDetail::kReduced;
    settings.deep_snow = tier == GpuTier::kHigh;
    return settings;
}

std::optional<GpuTier> graphics_of(const display::Settings& settings) {
    for (const GpuTier tier : {GpuTier::kLow, GpuTier::kMedium, GpuTier::kHigh}) {
        display::Settings preset = with_graphics(settings, tier);
        // (A preset sets these; either chosen after it stays the preset. The
        // upscaler and its target are no part of one: computers only.)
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
