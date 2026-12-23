#pragma once

// The heads' own run of the network (nr.h), without the renderer: which of
// the fighters' heads get one this frame, the box each has in the picture
// and its cell in the heads' picture, frame after frame. (Apart from the
// renderer so that a test can name each case: tests/nr_heads_test.cpp.)
//
// The network changes a face most, and best, where the face is large in the
// picture it is shown. In a fight a head is a tenth of the picture's height.
// So the heads are put side by side into a picture of their own, enlarged,
// and the network runs on that once more.
//
// Where a head is comes from the title, not from the picture: the sphere its
// hits are tested against (title/fighter_heads.cpp), through the frame's
// camera. Its box is the same part of the world whatever the distance, so
// the head is as large in its cell in every frame. The box follows the head
// once that has gone a little way from its middle: a fighter that stands and
// breathes has a box that holds still. Its corner is on a whole pixel.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace cafe::gpu::vk::nr {

constexpr int kHeads = 4; // the title's fighters: two a side
constexpr float kHeadBoxWide = 600, kHeadBoxHigh = 675; // mm of the world round a man's head

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};

// A head as this frame has it, in the picture's pixels (without the jitter).
struct HeadSeen {
    bool there = false;   // a fighter's, in front of the camera
    float x = 0, y = 0;   // its middle
    float wide = 0, high = 0; // its box's size there
    float shown = -1;     // the share of it that nothing hides, as last counted (some frames old; -1: not yet)
};

struct HeadTrack {
    float weight = 0;     // how much of its run is shown, 0 to 1 (0: no run)
    bool wanted = false;
    float cx = 0, cy = 0; // the box's middle
    Rect box;             // what its run replaces (may reach over the picture's edge)
    Rect view, cell;      // the part of the picture its cell shows (the box and what is round it), the cell
    Rect last_view, last_cell; // the last frame's
    int place = -1;       // which cell
};

class HeadBoxes {
public:
    // The heads' picture: `cells` across, all of `width` x `height`.
    void set_size(uint32_t width, uint32_t height) { width_ = width, height_ = height; }
    const HeadTrack& operator[](int i) const { return tracks_[i]; }
    int cells() const { return cells_; }
    // Whether anything is to be run, and whether the run has no history: a
    // cut, a head that was not in the last frame's picture.
    bool any() const { return any_; }
    bool reset() const { return reset_; }

    void update(const std::array<HeadSeen, kHeads>& seen, float picture_w, float picture_h, bool cut) {
        bool fresh = !any_ || cut;
        int used = 0;
        for (int i = 0; i < kHeads; ++i) {
            HeadTrack& t = tracks_[i];
            const HeadSeen& s = seen[i];
            t.last_view = t.view, t.last_cell = t.cell;
            const bool was = t.weight > 0 && !cut;
            t.wanted = wants(s, t.wanted && was, picture_w, picture_h);
            // (Gone from the picture or the camera: its box stays where it was while it fades.)
            const bool follow = s.there && s.high > 1 && std::isfinite(s.x) && std::isfinite(s.y);
            if (cut) t.weight = t.wanted ? 1.0f : 0.0f;
            else t.weight = std::clamp(t.weight + (t.wanted ? kFade : -kFade), 0.0f, 1.0f);
            if (!follow && !was) t.weight = 0;
            if (t.weight <= 0) {
                t.place = -1;
                continue;
            }
            ++used;
            if (!was) {
                fresh = true;
                t.cx = s.x, t.cy = s.y, t.box.w = s.wide, t.box.h = s.high;
                t.place = -1;
            } else if (follow) {
                follow_size(t.box.w, s.wide);
                follow_size(t.box.h, s.high);
                follow_place(t.cx, s.x, kSlack * t.box.w);
                follow_place(t.cy, s.y, kSlack * t.box.h);
            }
            t.box.x = std::round(t.cx - t.box.w / 2);
            t.box.y = std::round(t.cy - t.box.h / 2);
        }
        any_ = used > 0;
        // One head: the whole picture its cell; two side by side; more: two by two.
        const int need = used <= 1 ? 1 : used == 2 ? 2 : 4;
        fewer_ = need < cells_ && !fresh ? fewer_ + 1 : 0;
        if (need > cells_ || fresh || fewer_ > kFewer) cells_ = need, fewer_ = 0;
        place_cells();
        for (HeadTrack& t : tracks_) {
            if (t.weight <= 0) continue;
            t.cell = cell(t.place);
            // As much of the picture as the cell's shape shows at the box's height; inside the picture.
            const float across = t.box.w * (t.cell.w / t.cell.h) / (kHeadBoxWide / kHeadBoxHigh);
            t.view = {within(t.box.x + (t.box.w - across) / 2, across, picture_w), within(t.box.y, t.box.h, picture_h), across,
                      t.box.h};
        }
        reset_ = fresh;
    }

    // Nothing this frame (no camera, no picture of the kind).
    void none() {
        for (HeadTrack& t : tracks_) t = HeadTrack{};
        any_ = false;
        reset_ = true;
    }

private:
    static constexpr float kFade = 1.0f / 8;  // of its weight a frame: an eighth of a second in and out
    static constexpr float kSlack = 0.05f;    // of the box: how far a head goes from its middle before it follows
    static constexpr float kLarge = 0.60f, kTooLarge = 0.72f; // of the picture's height, the box: the whole picture's run
                                              // shows the network such a head large enough
    static constexpr float kSmall = 0.05f;    // and too far away to matter
    static constexpr float kShown = 0.2f, kHidden = 0.08f;
    static constexpr int kFewer = 20;         // frames with fewer heads before the cells become larger

    static bool wants(const HeadSeen& s, bool now, float w, float h) {
        if (!s.there || !std::isfinite(s.x) || !std::isfinite(s.y) || !(s.high > kSmall * h) || !(s.wide > 0)) return false;
        const float in = now ? 0.0f : 0.1f; // (of the box, inside the picture's edge)
        if (s.x < in * s.wide || s.y < in * s.high || s.x > w - in * s.wide || s.y > h - in * s.high) return false;
        if (s.high > (now ? kTooLarge : kLarge) * h) return false;
        return s.shown < 0 ? now : s.shown > (now ? kHidden : kShown);
    }
    static void follow_size(float& size, float to) {
        if (!(to > 0) || std::fabs(to - size) < 0.03f * size) return;
        size += (to - size) * 0.25f;
        size = std::clamp(size, to / 1.2f, to * 1.2f);
    }
    static void follow_place(float& c, float to, float slack) {
        if (to - c > slack) c = to - slack;
        if (c - to > slack) c = to + slack;
    }
    static float within(float at, float size, float whole) {
        if (size >= whole) return std::round((whole - size) / 2);
        return std::round(std::clamp(at, 0.0f, std::floor(whole - size)));
    }
    Rect cell(int place) const {
        const float w = static_cast<float>(width_), h = static_cast<float>(height_);
        if (cells_ == 1) return {0, 0, w, h};
        if (cells_ == 2) return {place == 0 ? 0 : w / 2, 0, w / 2, h};
        return {place % 2 == 0 ? 0 : w / 2, place / 2 == 0 ? 0 : h / 2, w / 2, h / 2};
    }
    // Each head keeps its cell while the picture has as many of them; else in the order they were.
    void place_cells() {
        std::array<bool, kHeads> taken{};
        for (HeadTrack& t : tracks_) {
            if (t.place >= cells_ || (t.place >= 0 && taken[static_cast<size_t>(t.place)])) t.place = -1;
            if (t.place >= 0) taken[static_cast<size_t>(t.place)] = true;
        }
        for (HeadTrack& t : tracks_) {
            if (t.weight <= 0 || t.place >= 0) continue;
            for (int k = 0; k < cells_; ++k) {
                if (taken[static_cast<size_t>(k)]) continue;
                t.place = k;
                taken[static_cast<size_t>(k)] = true;
                break;
            }
        }
    }

    std::array<HeadTrack, kHeads> tracks_{};
    uint32_t width_ = 1280, height_ = 720;
    int cells_ = 1, fewer_ = 0;
    bool any_ = false, reset_ = true;
};

} // namespace cafe::gpu::vk::nr
