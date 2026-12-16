#include "host/touch_pad.h"

#include <algorithm>
#include <cmath>

namespace cafe::host::touch_pad {
namespace {

constexpr float kHeldGrowth = 1.15f;  // a held control's touch area
constexpr float kSectorMargin = 6.0f; // degrees a d-pad direction is kept past its sector's edge
constexpr float kNeutralKept = 0.8f;  // a direction is let go inside this part of the neutral circle

// How deep x, y is in a control's touch area: 0 at its middle (a pill's
// own shape), 1 at its edge, above 1 outside it.
float depth(const Control& c, float x, float y, float growth) {
    const float reach = c.reach * growth;
    if (reach <= 0.0f) return 2.0f;
    if (c.round) return std::hypot(x - c.x, y - c.y) / reach;
    const float dx = std::max(std::fabs(x - c.x) - c.w / 2, 0.0f), dy = std::max(std::fabs(y - c.y) - c.h / 2, 0.0f);
    return std::hypot(dx, dy) / reach;
}

} // namespace

Layout layout(Rect area, float px_per_mm, Rect safe) {
    Layout l;
    l.area = area;
    l.mm = px_per_mm > 0.0f ? px_per_mm : 1.0f;
    const float m = l.mm;
    if (safe.w <= 0.0f || safe.h <= 0.0f) safe = area;
    // The clusters move in from a cut-out (a punch hole, a rounded corner)
    // that comes within kClear of what they draw.
    const float left_edge = std::min(mm::kDpadX - mm::kDpad / 2, mm::kShoulderX - mm::kShoulderW / 2) * m;
    const float right_edge =
        std::min(mm::kFaceX - mm::kFaceSpread - mm::kButton / 2, mm::kShoulderX - mm::kShoulderW / 2) * m;
    const float bottom_edge = (mm::kPillY - mm::kPillH / 2) * m;
    const float clear = mm::kClear * m;
    const float shift_right = std::max(0.0f, (safe.x - area.x) + clear - left_edge);
    const float shift_left = std::max(0.0f, (area.x + area.w) - (safe.x + safe.w) + clear - right_edge);
    const float shift_up = std::max(0.0f, (area.y + area.h) - (safe.y + safe.h) + clear - bottom_edge);
    const float left = area.x + shift_right, right = area.x + area.w - shift_left, bottom = area.y + area.h - shift_up;

    const auto circle = [&](float x, float y, float diameter, float reach, uint32_t buttons, bool zone = false) {
        Control c;
        c.round = true;
        c.x = x, c.y = y, c.w = c.h = diameter * m, c.reach = reach * m;
        c.buttons = buttons, c.zone = zone;
        return c;
    };
    const auto pill = [&](float x, float y, float w, float h, uint32_t buttons) {
        Control c;
        c.round = false;
        c.x = x, c.y = y, c.w = w * m, c.h = h * m, c.reach = mm::kPillReach * m;
        c.buttons = buttons;
        return c;
    };
    auto& c = l.controls;
    c[kDpad] = circle(left + mm::kDpadX * m, bottom - mm::kDpadY * m, mm::kDpad, mm::kDpadReach, 0);
    const float fx = right - mm::kFaceX * m, fy = bottom - mm::kFaceY * m, s = mm::kFaceSpread * m;
    c[kOne] = circle(fx - s, fy, mm::kButton, mm::kButtonReach, bits::kY);
    c[kTwo] = circle(fx, fy - s, mm::kButton, mm::kButtonReach, bits::kX);
    c[kThree] = circle(fx, fy + s, mm::kButton, mm::kButtonReach, bits::kB);
    c[kFour] = circle(fx + s, fy, mm::kButton, mm::kButtonReach, bits::kA);
    // (Positions in pixels, sizes in millimetres.)
    const auto between = [&](Id a, Id b, uint32_t buttons) {
        return circle((c[a].x + c[b].x) / 2, (c[a].y + c[b].y) / 2, mm::kZone, mm::kZone / 2, buttons, true);
    };
    c[kOneTwo] = between(kOne, kTwo, bits::kY | bits::kX);
    c[kTwoFour] = between(kTwo, kFour, bits::kX | bits::kA);
    c[kThreeFour] = between(kThree, kFour, bits::kB | bits::kA);
    c[kOneThree] = between(kOne, kThree, bits::kY | bits::kB);
    c[kL] = pill(left + mm::kShoulderX * m, bottom - mm::kShoulderY * m, mm::kShoulderW, mm::kShoulderH, bits::kL);
    c[kR] = pill(right - mm::kShoulderX * m, bottom - mm::kShoulderY * m, mm::kShoulderW, mm::kShoulderH, bits::kR);
    c[kTwoTag] = between(kTwo, kR, bits::kX | bits::kR);
    const float middle = area.x + area.w / 2;
    c[kMinus] = pill(middle - mm::kPillGap / 2 * m, bottom - mm::kPillY * m, mm::kPillW, mm::kPillH, bits::kMinus);
    c[kPlus] = pill(middle + mm::kPillGap / 2 * m, bottom - mm::kPillY * m, mm::kPillW, mm::kPillH, bits::kPlus);
    l.neutral = mm::kNeutral * m;
    return l;
}

Layout for_paint(Layout l) {
    l.controls[kDpad].enabled = false;
    l.controls[kL].y = l.controls[kMinus].y;
    return l;
}

int hit(const Layout& layout, float x, float y, int held) {
    // The smallest (not a zone, not held, depth) wins.
    int best = -1;
    float best_key[3] = {};
    for (int i = 0; i < kControls; ++i) {
        const Control& c = layout.controls[static_cast<size_t>(i)];
        if (!c.enabled) continue;
        const float d = depth(c, x, y, i == held ? kHeldGrowth : 1.0f);
        if (d > 1.0f) continue;
        const float key[3] = {c.zone ? 0.0f : 1.0f, i == held ? 0.0f : 1.0f, d};
        if (best == -1 || std::lexicographical_compare(key, key + 3, best_key, best_key + 3)) {
            best = i;
            std::copy(key, key + 3, best_key);
        }
    }
    return best;
}

uint32_t dpad_direction(const Layout& layout, float x, float y, uint32_t current) {
    const Control& c = layout.controls[kDpad];
    const float dx = x - c.x, dy = c.y - y; // up positive
    const float distance = std::hypot(dx, dy);
    if (distance < layout.neutral * (current ? kNeutralKept : 1.0f)) return 0;
    constexpr uint32_t kSectors[8] = {
        bits::kRight, bits::kRight | bits::kUp,  bits::kUp,   bits::kUp | bits::kLeft,
        bits::kLeft,  bits::kLeft | bits::kDown, bits::kDown, bits::kDown | bits::kRight,
    };
    float angle = std::atan2(dy, dx) * 57.29578f; // degrees, -180..180
    if (angle < 0.0f) angle += 360.0f;
    for (int s = 0; s < 8; ++s) {
        if (kSectors[s] != current) continue;
        float off = std::fabs(angle - 45.0f * static_cast<float>(s));
        off = std::min(off, 360.0f - off);
        if (off <= 22.5f + kSectorMargin) return current;
    }
    return kSectors[static_cast<int>(std::lround(angle / 45.0f)) % 8];
}

Pad::Finger* Pad::find(uint64_t id) {
    const auto it = std::find_if(fingers_.begin(), fingers_.end(), [&](const Finger& f) { return f.id == id; });
    return it == fingers_.end() ? nullptr : &*it;
}

void Pad::press(Finger& f, uint32_t buttons) {
    pressed_ |= buttons & ~f.buttons;
    f.buttons = buttons;
}

bool Pad::down(uint64_t id, float x, float y) {
    if (find(id)) up(id); // (a lost up)
    Finger f;
    f.id = id, f.x = x, f.y = y;
    f.control = hit(layout_, x, y);
    if (f.control == kDpad) {
        press(f, dpad_direction(layout_, x, y, 0));
    } else if (f.control >= 0) {
        press(f, layout_.controls[static_cast<size_t>(f.control)].buttons);
    } else {
        // The touch screen's while it lasts, if no other finger is.
        f.screen = std::none_of(fingers_.begin(), fingers_.end(), [](const Finger& g) { return g.screen; });
    }
    fingers_.push_back(f);
    return f.control >= 0;
}

void Pad::move(uint64_t id, float x, float y) {
    Finger* f = find(id);
    if (f == nullptr) return;
    f->x = x, f->y = y;
    if (f->screen) return;
    if (f->control == kDpad) {
        press(*f, dpad_direction(layout_, x, y, f->buttons));
        return;
    }
    // A button's finger: onto another (not the d-pad), or off them all.
    const int now = hit(layout_, x, y, f->control);
    if (now == kDpad) {
        f->control = -1;
        press(*f, 0);
    } else if (now != f->control) {
        f->control = now;
        press(*f, now >= 0 ? layout_.controls[static_cast<size_t>(now)].buttons : 0);
    }
}

void Pad::up(uint64_t id) {
    std::erase_if(fingers_, [&](const Finger& f) { return f.id == id; });
}

void Pad::clear() { fingers_.clear(); }

uint32_t Pad::held() const {
    uint32_t b = 0;
    for (const Finger& f : fingers_) b |= f.buttons;
    return b;
}

uint32_t Pad::take_presses() {
    const uint32_t p = pressed_;
    pressed_ = 0;
    return p;
}

uint32_t Pad::dpad() const {
    uint32_t b = 0;
    for (const Finger& f : fingers_) {
        if (f.control == kDpad) b |= f.buttons;
    }
    return b;
}

bool Pad::lit(Id id) const {
    if (id == kDpad) return dpad() != 0;
    const uint32_t mine = layout_.controls[id].buttons;
    for (const Finger& f : fingers_) {
        if (f.control == id) return true;
        // A single button is lit by a pair's or 2+Tag's finger too.
        if (!layout_.controls[id].zone && f.control != kDpad && f.control >= 0 && (f.buttons & mine) == mine)
            return true;
    }
    return false;
}

std::optional<Pad::Point> Pad::screen_finger() const {
    for (const Finger& f : fingers_) {
        if (f.screen) return Point{f.x, f.y};
    }
    return std::nullopt;
}

} // namespace cafe::host::touch_pad
