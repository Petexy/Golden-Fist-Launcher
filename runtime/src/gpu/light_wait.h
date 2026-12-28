#pragma once

// What the title's load screens and the traced light (gpu/vulkan/ray_light.cpp)
// tell each other. The title: which stage the next fight has, as soon as it is
// decided (title/stage_light.cpp), some seconds before it reads the stage's
// first file; the renderer begins the stage's light then. And its load screen
// asks each frame whether it is to stay: until all of the light is there, so
// that nothing of it is left to be made while intros or a fight run.
//
// It stays a limited time, whatever goes wrong with the light. Without one
// (put off, a card that cannot, a stage without) nobody serves, and every
// answer is no. The game's Options put it on and off while the game runs.

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>

namespace cafe::gpu {

namespace stage {
struct Hand;
}

class LightWait {
public:
    using Fighters = std::array<uint32_t, 4>; // by the title's records, from 1; 0: none
    struct Asked {
        const stage::Hand* hand = nullptr; // none: a stage without traced light
        Fighters fighters{};
        uint64_t turn = 0; // another number: another stage or other fighters
        uint64_t said = 0; // so many times a stage was decided, the same one again too
    };
    // How long a load screen stays, in ms from its first question on; and on a slow graphics chip, which takes longer.
    static constexpr double kLongest = 10000, kLongestSlow = 30000;

    // The renderer, on any thread: somebody makes stages' light, or nobody does any more. What was asked for is
    // forgotten then: no load screen waits for it, and the stage said next is another one, be it the same again.
    void serve(bool on = true, double longest = kLongest) {
        std::lock_guard lock(mutex_);
        served_ = on;
        longest_ = longest;
        if (on) return;
        asked_ = {nullptr, {}, asked_.turn + 1, asked_.said};
        ready_ = room_ = gave_up_ = false;
        held_since_ = -1;
        held_for_ = 0;
    }

    bool served() {
        std::lock_guard lock(mutex_);
        return served_;
    }

    // The title: the next fight's stage is decided. (Said again for the same one: nothing new, a rematch. Said while
    // nobody serves: to nobody.)
    void decide(const stage::Hand* hand, const Fighters& fighters) {
        std::lock_guard lock(mutex_);
        if (!served_) return;
        held_since_ = -1;
        held_for_ = 0;
        gave_up_ = false;
        ++asked_.said;
        if (asked_.turn != 0 && asked_.hand == hand && asked_.fighters == fighters) return;
        asked_ = {hand, fighters, asked_.turn + 1, asked_.said};
    }

    // The title: the load screen would end now if all is there. True: it is to stay a frame longer.
    bool holds(double now_ms) {
        std::lock_guard lock(mutex_);
        if (!served_ || asked_.hand == nullptr || gave_up_ || (ready_ && ready_turn_ == asked_.turn)) return false;
        if (held_since_ < 0) held_since_ = now_ms;
        held_for_ = now_ms - held_since_;
        gave_up_ = held_for_ > longest_;
        return !gave_up_;
    }

    Asked asked() {
        std::lock_guard lock(mutex_);
        return asked_;
    }

    // The renderer, each frame: whether all that was asked for in that turn is there, or never comes.
    // `room`: the stage's light itself is, whatever is left to be made for it.
    void answer(uint64_t turn, bool ready, bool room = true) {
        std::lock_guard lock(mutex_);
        ready_turn_ = turn;
        ready_ = ready;
        room_ = room;
    }

    // The title's unseen drawing (title/unseen.cpp): may it ask for what the fight needs in the stage's light?
    bool room() {
        std::lock_guard lock(mutex_);
        return !served_ || (ready_turn_ == asked_.turn && room_);
    }
    // .. and the renderer, each frame: whether some of what was asked for that way is still in the making.
    void making(bool some) { making_ = some; }
    bool making() const { return making_; }

    double longest() {
        std::lock_guard lock(mutex_);
        return longest_;
    }
    // How long the load screen has asked, and whether it goes on without the light (for the log).
    double held_for() {
        std::lock_guard lock(mutex_);
        return held_for_;
    }
    bool gave_up() {
        std::lock_guard lock(mutex_);
        return gave_up_;
    }

private:
    std::mutex mutex_;
    Asked asked_;
    bool served_ = false, ready_ = false, room_ = false, gave_up_ = false;
    std::atomic<bool> making_{false};
    uint64_t ready_turn_ = 0;
    double held_since_ = -1, held_for_ = 0, longest_ = kLongest;
};

inline LightWait& light_wait() {
    static LightWait wait;
    return wait;
}

} // namespace cafe::gpu
