// The on-screen gamepad's pictures (host/touch_pad_look.h): none is cut off
// at its edge, each is shown pixel on pixel, and what is held looks held.

#include "host/touch_pad_look.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using namespace cafe::host::touch_pad;
namespace overlay = cafe::gpu::overlay;

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

struct Box {
    int x0, y0, x1, y1; // in the atlas, pixels
};

Box box(const overlay::Atlas& a, const overlay::Quad& q) {
    const auto at = [](float t, uint32_t size) { return static_cast<int>(std::lround(t * static_cast<float>(size))); };
    return {at(std::min(q.u0, q.u1), a.width), at(std::min(q.v0, q.v1), a.height), at(std::max(q.u0, q.u1), a.width),
            at(std::max(q.v0, q.v1), a.height)};
}

// The most opaque pixel on a picture's border, 0 to 255.
int border(const overlay::Atlas& a, const Box& b) {
    int most = 0;
    for (int y = b.y0; y < b.y1; ++y) {
        for (int x = b.x0; x < b.x1; ++x) {
            if (y != b.y0 && y != b.y1 - 1 && x != b.x0 && x != b.x1 - 1) continue;
            most = std::max<int>(most, a.pixels[(static_cast<size_t>(y) * a.width + static_cast<size_t>(x)) * 4 + 3]);
        }
    }
    return most;
}

// A phone of 3120 x 1440 pixels, 506 dpi, its picture `scale` of that.
void on_a_phone(float scale) {
    constexpr float kMm = 506.0f / 25.4f;
    const Rect screen{0, 0, 3120, 1440};
    const Look look(kMm, scale);
    const overlay::Atlas& a = *look.atlas();
    check(a.width <= 4096 && a.height <= 4096 && a.pixels.size() == size_t{a.width} * a.height * 4,
          "a picture any GPU takes");

    const Layout l = layout(screen, kMm, {240, 113, 2768, 1207});
    Pad idle;
    idle.set_layout(l);
    const std::vector<overlay::Quad> resting = look.quads(idle, screen);
    // Every control held alone, and the d-pad's eight directions.
    std::vector<std::vector<overlay::Quad>> all{resting};
    for (int i = 0; i < kControls; ++i) {
        const Control& c = l.controls[static_cast<size_t>(i)];
        for (int direction = 0; direction < (i == kDpad ? 8 : 1); ++direction) {
            const float angle = static_cast<float>(direction) * 0.7853982f, r = i == kDpad ? 10 * kMm : 0;
            Pad pad;
            pad.set_layout(l);
            check(pad.down(1, c.x + r * std::cos(angle), c.y + r * std::sin(angle)), "the control takes the finger");
            all.push_back(look.quads(pad, screen));
            const auto& held = all.back();
            const auto same = [](const overlay::Quad& p, const overlay::Quad& q) { return p.u0 == q.u0 && p.v0 == q.v0; };
            check(held.size() != resting.size() || !std::equal(held.begin(), held.end(), resting.begin(), same),
                  "held: other pictures");
        }
    }
    int most = 0;
    bool whole = true;
    for (const auto& quads : all) {
        for (const overlay::Quad& q : quads) {
            const Box b = box(a, q);
            most = std::max(most, border(a, b));
            // As many pixels on the shown picture as it has, from a whole one on.
            const float sx = 3120 * scale / overlay::kWidth, sy = 1440 * scale / overlay::kHeight;
            const float x = q.x0 * sx, y = q.y0 * sy;
            whole = whole && std::fabs(x - std::round(x)) < 0.02f && std::fabs(y - std::round(y)) < 0.02f &&
                    std::fabs((q.x1 - q.x0) * sx - static_cast<float>(b.x1 - b.x0)) < 0.02f &&
                    std::fabs((q.y1 - q.y0) * sy - static_cast<float>(b.y1 - b.y0)) < 0.02f;
        }
    }
    check(most <= 2, "no picture is cut off at its edge");
    check(whole, "each pixel of a picture is one of the shown picture's");
}

} // namespace

int main() {
    on_a_phone(1.0f);  // upscaled to the screen's size
    on_a_phone(0.5f);  // 1560 x 720
    on_a_phone(0.25f); // 780 x 360
    if (g_failures != 0) return 1;
    std::puts("touch_pad_look_test: all passed");
    return 0;
}
