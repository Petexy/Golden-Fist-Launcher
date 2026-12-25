#pragma once

// Which of the title's pictures is being drawn, and what moment of it.
//
// The renderer counts the title's pictures, and raises its number at the swap.
// The extra frames of a picture are drawn after that swap: by the number alone
// they would belong to the next one. What they show lies before their picture,
// somewhere between it and the one before; and once they are over the title's
// next picture is drawn. So what is remembered from picture to picture (where a
// thing stands, what was drawn, the stage's clock) is noted by the title's
// pictures alone, under their own number, and an extra frame leaves nothing
// behind. (Generated frames are drawn by nobody: nothing counts them.)

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace cafe::gpu {

struct PictureTime {
    uint64_t picture = 0; // the title's: its own number, or that of the picture an extra frame belongs to
    float part = 1;       // how far from the picture before (0) to it (1)
    bool extra = false;

    // `number`: the renderer's; `blend`: the extra frame's, 1 where nothing of it is blended.
    static PictureTime of(uint64_t number, bool extra, float blend) {
        if (!extra) return {number, 1, false};
        return {number != 0 ? number - 1 : 0, std::clamp(blend, 0.0f, 1.0f), true};
    }
    bool within(uint64_t seen, uint64_t pictures) const { return seen + pictures >= picture; }
    // How long after that picture, in pictures; below 0 before it.
    float since(uint64_t seen) const {
        const float whole = seen <= picture ? static_cast<float>(std::min<uint64_t>(picture - seen, 1000)) : -static_cast<float>(std::min<uint64_t>(seen - picture, 1000));
        return whole - (1 - part);
    }
};

// Something that moves, known by the numbers one of the title's draws had for it (its matrix, its place). Its light is
// worked out before that draw comes: a title's picture has it a step on from where the picture before had it, an extra
// frame between the last two. Both are where it is drawn then.
template <int N>
class Followed {
public:
    // A step longer than this in any of its numbers is a jump: it goes on as it went before it.
    static constexpr float kJump = 500;

    // By a title's picture alone. (Twice in one: the last counts.)
    void note(uint64_t picture, const float* now) {
        if (!known_ || picture != picture_) {
            std::copy(now_, now_ + N, before_);
            follows_ = known_ && picture_ + 1 == picture;
        }
        float step[N] = {};
        bool jumps = false;
        for (int i = 0; i < N && follows_; ++i) {
            step[i] = now[i] - before_[i];
            jumps = jumps || !(std::fabs(step[i]) < kJump);
        }
        if (!jumps) std::copy(step, step + N, step_);
        std::copy(now, now + N, now_);
        picture_ = picture;
        known_ = true;
    }
    bool known() const { return known_; }
    uint64_t picture() const { return picture_; }
    const float* last() const { return now_; }
    // Where it is at a moment: at most two steps on, one back.
    void at(const PictureTime& time, float* out) const {
        const float steps = known_ ? std::clamp(time.since(picture_), -1.0f, 2.0f) : 0;
        for (int i = 0; i < N; ++i) out[i] = steps == 0 ? now_[i] : now_[i] + steps * step_[i];
    }
    void forget() { *this = {}; }

private:
    float now_[N] = {}, before_[N] = {}, step_[N] = {};
    uint64_t picture_ = 0;
    bool known_ = false, follows_ = false;
};

// The stage's clock (seconds), as its draws have it.
class StageClock {
public:
    // What a draw of this moment says. True if the title set it back since its last picture; `by`: how far.
    bool read(const PictureTime& time, double now, double& by) {
        if (time.extra) { // (blended between two pictures': of no use where it was set back between them)
            shown_ = now <= last_ && now > last_ - 0.1 ? now : last_;
            return false;
        }
        by = last_ - now;
        shown_ = last_ = now;
        return by > 0;
    }
    // A pass begins: until a draw says more, the title's last.
    void begin() { shown_ = last_; }
    double shown() const { return shown_; } // of the picture being drawn
    double last() const { return last_; }   // of the title's last

private:
    double last_ = 0, shown_ = 0;
};

} // namespace cafe::gpu
