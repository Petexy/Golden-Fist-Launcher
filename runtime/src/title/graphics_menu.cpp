// The port's settings in OPTIONS (see graphics_menu.h).

#include "title/graphics_menu.h"

#include "gpu/graphics_can.h"
#include "host/display_settings.h"
#include "host/get_fsr4.h"
#include "host/window.h"
#include "title/fighter_detail.h"
#include "title/graphics_rows.h"
#include "title/menudata.h"
#include "title/roster.h"

#include "cafe/ppc_ops.h"
#include "cafe/runtime.h"
#include "cafe/sysmem.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

PPC_FUNC(sub_085A9978); // MenuEntitySetText (r3 the text, r4 the entity's name)
PPC_FUNC(sub_085AB014); // MenuMenuItemTextSetColorEx (r3 to r6 colours, r7 the row's name)
PPC_FUNC(sub_085AB6D4); // MenuSelectValueGetCursor (r3 the value's name) -> r3
PPC_FUNC(sub_085AB7FC); // MenuSelectValueSetCursor (r3 the cursor, r4 the value's name)
PPC_FUNC(sub_085ABB9C); // MenuSelectValueSetColorEx (r3 its default's colour, r4 the others', r5 the value's name)
PPC_FUNC(sub_085AC474); // MenuSoundKeyOn (r3 the sound)

namespace {

using namespace cafe;
using namespace cafe::title;
using graphics::Row;
using host::display::Settings;
using menudata::SettingsScreen;

constexpr uint32_t kCursorSound = 8680; // SoundIdMenuCursor
constexpr double kSettled = 0.35;       // seconds a value stands before it is used: the player may be on the way to another
constexpr double kWindowTakes = 2;      // ... and a window to go fullscreen or back

double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// Calls guest function `f`; -> r3. The caller's registers are kept.
uint32_t call(PPCContext& ctx, uint8_t* base, void (*f)(PPCContext&, uint8_t*), std::initializer_list<uint32_t> args) {
    const PPCContext saved = ctx;
    uint32_t r = 3;
    for (const uint32_t a : args) ctx.r[r++] = a;
    f(ctx, base);
    const uint32_t result = ctx.r[3];
    ctx = saved;
    return result;
}

// A text in guest memory, kept: there are as many as the rows have names, lines and reasons.
uint32_t guest_text(const std::string& text) {
    static std::map<std::string, uint32_t> kept;
    auto [it, added] = kept.try_emplace(text, 0);
    if (added) {
        it->second = system_alloc(static_cast<uint32_t>(text.size()) + 1);
        std::memcpy(guest_pointer(it->second), text.c_str(), text.size() + 1);
    }
    return it->second;
}

// The rows' lists of values, as the menus' file got them.
const graphics::Choices& choices() {
    static const graphics::Choices c(host::display::chosen());
    return c;
}

graphics::Facts facts() {
    graphics::Facts f;
    f.hz = host::window_refresh_rate();
    const gpu::RaysCan rays = gpu::rays_can();
    f.rays_lack = rays.lacks;
    f.rays_now = rays.now;
    const gpu::NeuralCan neural = gpu::neural_can();
    using Neural = graphics::Facts::Neural;
    const std::string_view reason = neural.card.reason;
    f.neural = neural.card.ok        ? (neural.files ? Neural::kCan : Neural::kNoFiles)
               : reason == "driver"  ? Neural::kDriver
               : reason == "feature" ? Neural::kLacks
                                     : Neural::kCard;
    f.neural_need = neural.card.need.empty() ? neural.card.text : neural.card.need;
    f.neural_runs = neural.runs;
    f.neural_later = !neural.stopped;
    f.fsr4 = gpu::fsr4_can();
    f.getting = host::get_fsr4::state();
    using Gets = graphics::Facts::Gets;
#ifdef _WIN32
    f.gets_fsr4 = Gets::kLauncherUpdate; // (Set Up Game and Update have it among their files)
#else
    f.gets_fsr4 = f.fsr4 == gpu::Fsr4::kMissing && !host::get_fsr4::launcher().empty() ? Gets::kHere : Gets::kLauncher;
#endif
    f.generated_lacks = gpu::generated_lacks();
    f.improved_now = fighter_detail::improved();
    constexpr std::pair<Row, const char*> kVariables[] = {
        {Row::kResolution, "TTT2_SCALE"},          {Row::kPicture, "TTT2_PICTURE"},
        {Row::kUpscaler, "TTT2_UPSCALER"},         {Row::kUpscaleTo, "TTT2_UPSCALE_TO"},
        {Row::kSharpness, "TTT2_UPSCALE_SHARPNESS"}, {Row::kFrameRate, "TTT2_FPS"},
        {Row::kExtraFrames, "TTT2_EXTRA_FRAMES"},  {Row::kRayTracing, "TTT2_RT_LIGHT"},
        {Row::kNeuralRendering, "TTT2_DLSS5"},     {Row::kFighterDetail, "TTT2_FIGHTER_DETAIL"},
        {Row::kDeepSnow, "TTT2_DEEP_SNOW"},        {Row::kSelectModels, "TTT2_SELECT_MODELS"}};
    for (const auto& [row, variable] : kVariables) {
        if (const char* v = std::getenv(variable); v != nullptr && *v != 0) f.variables.emplace_back(row, variable);
    }
    std::vector<std::string> log;
    const host::display::Active counts = host::display::resolved(host::display::chosen(), log);
    for (const auto& [row, variable] : f.variables) {
        if (row == Row::kUpscaler) f.upscaler = counts.upscaler;
        if (row == Row::kFrameRate) f.frame_rate = counts.fps;
    }
    return f;
}

// One of the two screens while the player is in it.
class Screen {
public:
    explicit Screen(SettingsScreen screen) {
        for (const Row row : graphics::rows(screen)) {
            const size_t i = rows_.size();
            rows_.push_back({row, guest_text(menudata::setting_label(screen, i)), guest_text(menudata::setting_value(screen, i)),
                             guest_text(menudata::setting_description(screen, i)), graphics::values(row, choices()).size(), {}});
        }
    }

    void open(PPCContext& ctx, uint8_t* base) {
        settings_ = host::display::chosen();
        settings_.fullscreen = full_ = host::fullscreen();
        facts_ = facts();
        changed_.clear();
        for (Line& line : rows_) line.shown.reset();
        show(ctx, base);
    }

    void tick(PPCContext& ctx, uint8_t* base) {
        for (Line& line : rows_) {
            const size_t cursor = call(ctx, base, sub_085AB6D4, {line.value});
            if (cursor == line.cursor || cursor >= line.values) continue;
            const size_t next = line.shown && line.shown->locked ? line.cursor : step(line, cursor);
            if (next != cursor) call(ctx, base, sub_085AB7FC, {static_cast<uint32_t>(next), line.value});
            if (next == line.cursor) continue;
            call(ctx, base, sub_085AC474, {kCursorSound});
            choose(line.row, next);
        }
        const double now = seconds();
        // F11 and the window's own buttons.
        if (const bool full = host::fullscreen(); full != full_) {
            full_ = full;
            window_due_ = 0;
            if (!waits(Row::kFullscreen)) settings_.fullscreen = full;
        } else if (window_due_ != 0 && now > window_due_) { // (it did not go)
            window_due_ = 0;
            settings_.fullscreen = full;
        }
        if (!changed_.empty() && now - changed_at_ >= kSettled) use();
        // (What the renderer says of a change comes with its next frames.)
        if (now - looked_at_ > 0.5) {
            looked_at_ = now;
            facts_ = facts();
            expect_fsr4();
        }
        show(ctx, base);
    }

    void close() {
        if (!changed_.empty()) use();
    }

    void standard(PPCContext& ctx, uint8_t* base) {
        const Settings standard;
        for (const Line& line : rows_) choose(line.row, graphics::value_of(line.row, choices(), standard));
        use();
        show(ctx, base);
    }

private:
    struct Line {
        Row row;
        uint32_t label, value, description; // the entities' names
        size_t values;
        size_t cursor = 0;
        std::optional<graphics::State> shown; // as the title shows it; nullopt: not known
    };

    // From the value shown to `cursor`, where the player's key has moved it, or on to the next that can be chosen.
    size_t step(const Line& line, size_t cursor) const {
        const bool right = cursor == (line.cursor + 1) % line.values;
        for (size_t i = 0; i < line.values; ++i) {
            if (cursor == line.cursor || graphics::offered(line.row, choices(), cursor, settings_)) return cursor;
            const size_t next = right ? cursor + 1 : cursor + line.values - 1;
            if (right ? next == line.values : cursor == 0) return line.cursor; // (none that way)
            cursor = next % line.values;
        }
        return line.cursor;
    }

    using Changes = std::vector<std::pair<Row, size_t>>;
    static void set(Changes& changes, Row row, size_t value) {
        std::erase_if(changes, [&](const auto& c) { return c.first == row; });
        changes.emplace_back(row, value);
    }
    static bool has(const Changes& changes, Row row) {
        return std::any_of(changes.begin(), changes.end(), [&](const auto& c) { return c.first == row; });
    }

    void choose(Row row, size_t value) {
        if (row == Row::kResolution) {
            // A larger one takes the upscaler's size along (target_for), which has its row on the other screen: the
            // player's own comes back with a smaller one, for whom only looks at what a large one is like.
            if (raised_ && settings_.upscale_to == raised_->second) settings_.upscale_to = raised_->first;
            const auto own = settings_.upscale_to;
            graphics::choose(row, choices(), value, settings_);
            raised_.reset();
            if (settings_.upscale_to != own) raised_.emplace(own, settings_.upscale_to);
            set(changed_, row, value);
            set(changed_, Row::kUpscaleTo, graphics::value_of(Row::kUpscaleTo, choices(), settings_));
        } else {
            graphics::choose(row, choices(), value, settings_);
            set(changed_, row, value);
        }
        changed_at_ = seconds();
        expect_fsr4();
    }

    // FSR 4 is chosen and use() will have it got: said at once.
    void expect_fsr4() {
        if (!waits(Row::kUpscaler) || facts_.gets_fsr4 != graphics::Facts::Gets::kHere || facts_.getting.runs()) return;
        facts_.getting = {};
        facts_.getting.step = host::get_fsr4::State::Step::kDownload;
    }

    bool waits(Row row) const { return has(changed_, row); }

    // What the player has changed: into use, and into display.ini. Each keeps its other settings: what the launcher
    // has saved meanwhile counts from the next start, as it says.
    void use() {
        const Changes changed = std::exchange(changed_, {});
        const auto edit = [](Settings& s, const Changes& changes) {
            for (const auto& [row, value] : changes) graphics::choose(row, choices(), value, s);
        };
        const Settings before = host::display::chosen();
        Settings now = before;
        edit(now, changed);
        for (const auto& [row, value] : changed) set(unsaved_, row, value); // (with what could not be saved before)
        std::string error;
        if (host::display::change_file(host::display::file_path(), [&](Settings& s) { edit(s, unsaved_); }, &error)) unsaved_.clear();
        else std::fprintf(stderr, "ttt2: warning: display.ini cannot be saved: %s\n", error.c_str());
        // FSR 4 chosen without its files: the launcher gets them, while FSR 3 runs. (Another chosen: not any more.)
        if (has(changed, Row::kUpscaler)) {
            if (now.upscaler == host::display::Upscaler::kFsr4 && gpu::fsr4_can() == gpu::Fsr4::kMissing && !host::get_fsr4::launcher().empty())
                host::get_fsr4::start();
            else host::get_fsr4::stop();
        }
        for (const auto& [row, value] : changed) {
            if (row == Row::kNeuralRendering && value != 0) gpu::neural_again();
            if (row == Row::kFullscreen && now.fullscreen != host::fullscreen()) {
                host::request_fullscreen(now.fullscreen);
                window_due_ = seconds() + kWindowTakes;
            }
        }
        if (now != before) host::display::request(now);
        fighter_detail_settings();
        const bool full = window_due_ != 0 ? now.fullscreen : host::fullscreen();
        settings_ = now;
        settings_.fullscreen = full;
        looked_at_ = 0; // (what the rows say may be another thing now: facts())
    }

    // The title's rows as they should look.
    void show(PPCContext& ctx, uint8_t* base) {
        // The title's colours: a row's name, blinking to red while it is chosen, and grey where it cannot be; a
        // value's, the default one green. A locked row can be chosen, to read why it is, but its name and value are grey.
        constexpr uint32_t kWhite = 0xFFFFFFFF, kRed = 0xFFFF0000, kGrey = 0xFF808080, kGreen = 0xFF00FF00, kYellow = 0xFFFFFF00;
        for (Line& line : rows_) {
            const size_t cursor = graphics::value_of(line.row, choices(), settings_);
            if (!line.shown || cursor != line.cursor) {
                line.cursor = cursor;
                call(ctx, base, sub_085AB7FC, {static_cast<uint32_t>(cursor), line.value});
            }
            graphics::State state = graphics::state(line.row, settings_, facts_);
            if (has(unsaved_, line.row) && !waits(line.row)) state.line = graphics::not_saved();
            if (line.shown == state) continue;
            if (!line.shown || line.shown->line != state.line)
                call(ctx, base, sub_085A9978, {guest_text(state.line), line.description});
            if (!line.shown || line.shown->locked != state.locked) {
                const uint32_t name = state.locked ? kGrey : kWhite;
                call(ctx, base, sub_085AB014, {name, name, kRed, kGrey, line.label});
                call(ctx, base, sub_085ABB9C, {state.locked ? kGrey : kGreen, state.locked ? kGrey : kYellow, line.value});
            }
            line.shown = std::move(state);
        }
    }

    std::vector<Line> rows_;
    Settings settings_; // as the screen shows them
    graphics::Facts facts_;
    bool full_ = false;       // the window, as last seen
    double window_due_ = 0;   // it was told to change: when it should have (0: not waited for)
    double looked_at_ = 0;
    Changes changed_; // not used yet, in the order they were changed
    double changed_at_ = 0;
    Changes unsaved_; // in use, and not in display.ini: it cannot be written
    std::optional<std::pair<host::display::Resolution, host::display::Resolution>> raised_; // Upscale to, by a larger Resolution: from, to
};

Screen& screen(SettingsScreen which) {
    static Screen graphics(SettingsScreen::kGraphics), display(SettingsScreen::kDisplay);
    return which == SettingsScreen::kGraphics ? graphics : display;
}

} // namespace

namespace cafe::title {

std::optional<std::vector<uint8_t>> with_graphics_menu(const std::vector<uint8_t>& file) {
    auto changed = menudata::add_graphics_menu(file, graphics::menu(choices()));
    // (With added fighters the menus' file is changed in two places: roster.cpp, solo_ghost.cpp.)
    if (!changed && !menudata::has_graphics_menu(file)) std::fprintf(stderr, "ttt2: warning: the menus are not as expected; no GRAPHICS in OPTIONS\n");
    return changed;
}

} // namespace cafe::title

// MenuDebugPrint (r3 the text), which does nothing in the title: what the screens' scripts tell the port.
PPC_FUNC(sub_085ABCE0_orig);
PPC_FUNC(sub_085ABCE0) {
    const std::string_view prefix = menudata::kSettingsReport;
    const char* text = ctx.r[3] != 0 ? reinterpret_cast<const char*>(base + ctx.r[3]) : "";
    char what[16] = {};
    int which = 0;
    if (std::strncmp(text, prefix.data(), prefix.size()) == 0 &&
        std::sscanf(text + prefix.size(), "%15s %d", what, &which) == 2 && (which == 0 || which == 1)) {
        Screen& s = screen(static_cast<SettingsScreen>(which));
        const std::string_view event = what;
        if (event == "open") s.open(ctx, base);
        else if (event == "tick") s.tick(ctx, base);
        else if (event == "close") s.close();
        else if (event == "default") s.standard(ctx, base);
    }
    sub_085ABCE0_orig(ctx, base);
}
