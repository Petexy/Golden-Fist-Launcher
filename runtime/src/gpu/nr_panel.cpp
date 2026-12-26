// Neural rendering's test panel (nr_panel.h).

#include "gpu/nr_panel.h"

#include "gpu/overlay.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace cafe::gpu::nr_panel {
namespace {

using Clock = std::chrono::steady_clock;

struct RowInfo {
    const char* name;
    const char* setting; // its switch in a test script
    float highest;       // a slider's, from 0; else 0
};
constexpr RowInfo kInfo[kRows] = {
    {"Ray tracing", "RAYS", 0},
    {"DLSS 5", "NR", 0},
    {"Split view", "SPLIT", 0},
    {"Heads run", "HEADS", 0},
    {"Natural stage", "STAGE", 0},
    {"Stage strength", "STRENGTH", 2},
    {"Stage run every", "EVERY", 0},
    {"Body darkening", "BODY", 1},
    {"Fighters' look", "LOOK", 0},
    {"Intensity", "INTENSITY", 2},
    {"Tone", "TONE", 2},
    {"Structure", "STRUCTURE", 2},
    {"FSR sharpness", "SHARP", 1},
    {"Reset to defaults", "", 0},
};
constexpr float kStep = 0.05f;

constexpr const char* kFont =
#include "gpu/nr_panel_font.inc"
    ;
constexpr uint32_t kGlyphW = 12, kGlyphH = 26, kGlyphs = 95, kAcross = 16;
constexpr float kW = kGlyphW / 2.0f, kH = kGlyphH / 2.0f; // in the overlay's 1280 x 720: pixel for pixel at 1440 rows

std::mutex g_mutex;
bool g_network = false, g_rays = false; // which rows there are
bool g_open = false, g_sharpens = true;
Values g_values = kDefaults;
int g_row = kOn;
float g_stage_before = 1; // the stage's run, before the daylight look put it off
std::optional<Key> g_held;
Clock::time_point g_next{};
// The figures: gathered over half a second.
double g_seconds = 0, g_gpu = 0;
uint32_t g_frames = 0;
double g_fps = 0, g_gpu_ms = 0;
bool g_dirty = false;

std::shared_ptr<const overlay::Atlas> font() {
    auto a = std::make_shared<overlay::Atlas>();
    a->width = kAcross * kGlyphW;
    a->height = (kGlyphs / kAcross + 1) * kGlyphH;
    a->pixels.assign(size_t{a->width} * a->height * 4, 255);
    for (size_t i = 3; i < a->pixels.size(); i += 4) a->pixels[i] = 0;
    const char* at = kFont;
    for (uint32_t g = 0; g <= kGlyphs; ++g) {
        for (uint32_t y = 0; y < kGlyphH; ++y) {
            for (uint32_t x = 0; x < kGlyphW; ++x) {
                int v = 15; // (after the letters: a solid one, for the plain rectangles)
                if (g < kGlyphs) {
                    const char c = *at++;
                    v = c <= '9' ? c - '0' : c - 'a' + 10;
                }
                const size_t px = size_t{g / kAcross * kGlyphH + y} * a->width + g % kAcross * kGlyphW + x;
                a->pixels[px * 4 + 3] = static_cast<uint8_t>(v * 17);
            }
        }
    }
    return a;
}

struct Page {
    std::vector<overlay::Quad> quads;
    static void place(overlay::Quad& q, uint32_t glyph, float inset) {
        const float w = kAcross * kGlyphW, h = (kGlyphs / kAcross + 1) * kGlyphH;
        const float x = static_cast<float>(glyph % kAcross * kGlyphW), y = static_cast<float>(glyph / kAcross * kGlyphH);
        q.u0 = (x + inset) / w, q.v0 = (y + inset) / h, q.u1 = (x + kGlyphW - inset) / w, q.v1 = (y + kGlyphH - inset) / h;
    }
    void box(float x0, float y0, float x1, float y1, uint32_t colour) {
        overlay::Quad q{x0, y0, x1, y1, 0, 0, 0, 0, colour, colour};
        place(q, kGlyphs, 4);
        quads.push_back(q);
    }
    void text(float x, float y, const std::string& line, uint32_t colour) {
        for (const char c : line) {
            if (c > ' ' && c < 127) {
                overlay::Quad q{x, y, x + kW, y + kH, 0, 0, 0, 0, colour, colour};
                place(q, static_cast<uint32_t>(c - ' '), 0);
                quads.push_back(q);
            }
            x += kW;
        }
    }
};

std::string number(float v) {
    char s[24];
    std::snprintf(s, sizeof s, "%.2f", static_cast<double>(v));
    return s;
}

std::string shown(const Values& v, Row row) {
    const float x = v[row];
    if (slider(row)) return number(x);
    if (row == kLook) return x == 0 ? "Dramatic" : x == 2 ? "Daylight" : "style 1";
    if (row == kStageEvery) return x == 1 ? "frame" : std::to_string(static_cast<int>(x)) + " frames";
    return x != 0 ? "on" : "off";
}

bool has(int row) { return row == kRays ? g_rays : g_network; } // (the reset: of the network's many)

bool same(float a, float b) { return std::fabs(a - b) < 0.001f; }

// (The lock held.)
void draw() {
    g_dirty = false;
    if (!g_open) {
        overlay::show_panel({});
        return;
    }
    static const bool atlas_set = [] {
        overlay::set_panel_atlas(font());
        return true;
    }();
    (void)atlas_set;
    constexpr uint32_t kText = 0xE8E8E8FF, kDim = 0x9A9A9AFF, kPicked = 0xFFD75EFF, kChanged = 0x7FD7FFFF;
    constexpr float kPad = 4, kWidth = 36 * kW + 2 * kPad;
    int rows = 0;
    for (int i = 0; i < kRows; ++i) rows += has(i);
    const float kHeight = static_cast<float>(rows + 2) * kH + 2 * kPad;
    // (In the corner, left of Practice's own panels.)
    constexpr float kLeft = 4;
    const float kTop = overlay::kHeight - 8 - kHeight;
    constexpr float kValueAt = kLeft + kPad + 18 * kW, kBar = 11 * kW;
    Page p;
    p.box(kLeft, kTop, kLeft + kWidth, kTop + kHeight, 0x000000B8);
    float y = kTop + kPad;
    char line[96];
    if (g_fps > 0) std::snprintf(line, sizeof line, "%.1f fps  GPU %.1f ms a frame", g_fps, g_gpu_ms);
    else std::snprintf(line, sizeof line, "...");
    p.text(kLeft + kPad, y, line, kDim);
    for (int i = 0; i < kRows; ++i) {
        if (!has(i)) continue;
        y += kH;
        const Row row = static_cast<Row>(i);
        const bool picked = i == g_row, off = row == kSharpness && !g_sharpens;
        const uint32_t colour = picked ? kPicked : off ? kDim : kText;
        if (picked) p.box(kLeft, y, kLeft + kWidth, y + kH, 0xFFFFFF24);
        p.text(kLeft + kPad, y, std::string(picked ? "> " : "  ") + kInfo[i].name, colour);
        if (row == kReset) continue;
        const float x = g_values[row];
        if (off) {
            p.text(kValueAt, y, "no upscaler", kDim);
            continue;
        }
        float value_at = kValueAt;
        if (slider(row)) {
            p.box(kValueAt, y + 4, kValueAt + kBar, y + kH - 4, 0xFFFFFF38);
            p.box(kValueAt, y + 4, kValueAt + kBar * std::clamp(x / kInfo[i].highest, 0.0f, 1.0f), y + kH - 4, colour);
            value_at += kBar + kW;
        }
        const bool changed = !same(x, kDefaults[row]);
        p.text(value_at, y, shown(g_values, row) + (changed ? " *" : ""), picked ? kPicked : changed ? kChanged : kText);
    }
    p.text(kLeft + kPad, y + kH, g_rays ? "F10 close, F9 ray tracing on / off" : "F10 close, arrows change, * changed", kDim);
    overlay::show_panel(std::move(p.quads));
}

void step(Key key) {
    if (key == Key::kUp || key == Key::kDown) {
        do g_row = (g_row + (key == Key::kDown ? 1 : kRows - 1)) % kRows;
        while (!has(g_row));
    } else if (g_row == kReset) {
        g_values = kDefaults;
        g_stage_before = kDefaults[kStage];
    } else if (g_row != kSharpness || g_sharpens) {
        const float look = g_values[kLook];
        change(g_values, static_cast<Row>(g_row), key == Key::kRight);
        // The daylight look lights the stage already: its own run off with it, as with that look alone, and back.
        if (g_row == kLook && look != 2 && g_values[kLook] == 2) {
            g_stage_before = g_values[kStage];
            g_values[kStage] = 0;
        } else if (g_row == kLook && look == 2 && g_values[kStage] == 0) {
            g_values[kStage] = g_stage_before;
        }
    }
    draw();
}

// Closing: what is set, in a test script's words.
void tell() {
    const char* given = std::getenv("TTT2_NR_PANEL_GIVEN"); // (its other switches, as they were given)
    const std::string line = (given != nullptr && *given != '\0' ? std::string(given) + " " : std::string()) +
                             settings_of(g_values);
    std::fprintf(stderr, "ttt2: nr: the panel's settings: %s\n", line.c_str());
    if (const char* path = std::getenv("TTT2_NR_PANEL_FILE"); path != nullptr && *path != '\0') {
        if (std::FILE* f = std::fopen(path, "w")) {
            std::fprintf(f, "%s\n", line.c_str());
            std::fclose(f);
        }
    }
}

} // namespace

bool slider(Row row) { return kInfo[row].highest > 0; }

void change(Values& values, Row row, bool right) {
    float& v = values[row];
    if (slider(row)) { // (from a value between two steps to the next one)
        const float at = v / kStep;
        const float to = right ? std::floor(at + 0.01f) + 1 : std::ceil(at - 0.01f) - 1;
        v = std::clamp(to * kStep, 0.0f, kInfo[row].highest);
    } else if (row == kLook) {
        v = v == 2 ? 0.0f : 2.0f;
    } else if (row == kStageEvery) {
        v = v == 1 ? 2.0f : 1.0f;
    } else {
        v = v != 0 ? 0.0f : 1.0f;
    }
}

std::string settings_of(const Values& values) {
    std::string s;
    for (int i = 0; i < kReset; ++i) {
        const Row row = static_cast<Row>(i);
        // (With the daylight look the stage's run is left out, unless it is asked for.)
        const float otherwise = row == kStage && values[kLook] == 2 ? 0.0f : kDefaults[row];
        const float v = values[row];
        if (same(v, otherwise)) continue;
        s += std::string(kInfo[i].setting) + "=";
        if (slider(row)) s += number(v);
        else if (row == kLook) s += v == 2 ? "daylight" : "dramatic";
        else s += std::to_string(static_cast<int>(v));
        s += " ";
    }
    return s;
}

void start(const Values& now, bool sharpens) {
    std::lock_guard lock(g_mutex);
    const float rays = g_values[kRays];
    g_values = now;
    g_values[kRays] = rays;
    g_sharpens = sharpens;
    g_network = true;
    if (!has(g_row)) g_row = kOn;
}

void start_rays() {
    std::lock_guard lock(g_mutex);
    g_rays = true;
    g_row = kRays;
}

Values values() {
    std::lock_guard lock(g_mutex);
    return g_values;
}

void frame(double seconds, double gpu_seconds) {
    std::lock_guard lock(g_mutex);
    if (!g_open) return;
    g_seconds += seconds;
    g_gpu += gpu_seconds;
    ++g_frames;
    if (g_seconds < 0.5) return;
    g_fps = g_frames / g_seconds;
    g_gpu_ms = g_gpu * 1000 / g_frames;
    g_seconds = g_gpu = 0;
    g_frames = 0;
    g_dirty = true;
}

bool ready() {
    std::lock_guard lock(g_mutex);
    return g_network || g_rays;
}

bool open() {
    std::lock_guard lock(g_mutex);
    return g_open;
}

void toggle() {
    std::lock_guard lock(g_mutex);
    if (!g_network && !g_rays) return;
    g_open = !g_open;
    g_held.reset();
    g_seconds = g_gpu = g_fps = 0;
    g_frames = 0;
    draw();
    if (!g_open) tell();
}

bool has_rays() {
    std::lock_guard lock(g_mutex);
    return g_rays;
}

void flip_rays() {
    std::lock_guard lock(g_mutex);
    if (!g_rays) return;
    change(g_values, kRays, true);
    if (g_open) draw();
}

void press(Key key) {
    std::lock_guard lock(g_mutex);
    if (!g_open) return;
    step(key);
    g_held = key;
    g_next = Clock::now() + std::chrono::milliseconds(350);
}

void release(Key key) {
    std::lock_guard lock(g_mutex);
    if (g_held == key) g_held.reset();
}

void release_all() {
    std::lock_guard lock(g_mutex);
    g_held.reset();
}

void tick() {
    std::lock_guard lock(g_mutex);
    if (!g_open) return;
    if (g_held && Clock::now() >= g_next) {
        const bool pick = *g_held == Key::kUp || *g_held == Key::kDown;
        g_next = Clock::now() + std::chrono::milliseconds(pick ? 150 : 60);
        if (pick || (g_row != kReset && slider(static_cast<Row>(g_row)))) step(*g_held); // (a switch flips once a press)
    }
    if (g_dirty) draw();
}

void close() {
    if (open()) toggle();
}

} // namespace cafe::gpu::nr_panel
