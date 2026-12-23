#pragma once

// Neural rendering's speed guard (nr.h), without the renderer
// (tests/nr_guard_test.cpp): whether the graphics card steadily misses 60
// pictures a second with the network, and what is left out then.
//
// A step is only taken when both are true for five windows of a second and
// a half in a row: the title's frames come late, and the GPU is busy for
// most of a frame. (Late frames alone can be the processor's; a busy GPU
// alone is one that lowered its clock because it has the time.) Another
// program that takes the GPU for a while looks the same but for one thing:
// the network's run, the same work every time, takes longer than it did
// before in this very run of the game. Then it has to last four times as
// long. A window with a halt in it (loading, a network made) counts for
// nothing. Never back up: a look that comes and goes is worse than the
// lesser one. Nothing is kept for the next start.
//
// The order goes by what each step saves of the look's 12 to 13 ms a frame
// (Radeon RX 9060 XT, Mesa, 1440p) against what it takes from the picture:
//   1. the small network for the picture and the stage     1.5 ms
//   2. and for the heads                                    1.7 ms
//   3. no run for the stage                                 1.4 ms, 2.8 in the frames it runs in
//   4. no run for the heads (they matter most: last)        5 ms
//   5. no network
// Without the small network's file 1 and 2 are left out.

#include <algorithm>
#include <cstdint>

namespace cafe::gpu::vk::nr {

enum class Level : uint8_t { kFull, kSmallPicture, kSmallAll, kNoStage, kNoHeads, kOff };

class Guard {
public:
    explicit Guard(bool small_network = true) : small_(small_network) {}
    Level level() const { return level_; }

    // A frame of the title's in which the network ran: how long it took, how
    // long the GPU was busy with it (seconds; not with generated frames, which
    // have a rule of their own), and with the network's run over the picture
    // alone. True: level() is one lower now.
    bool frame(double seconds, double busy, double network) {
        if (level_ == Level::kOff) return false;
        if (seconds > kHalt) {
            seconds_ = busy_ = network_ = 0;
            frames_ = 0;
            return false;
        }
        if (settling_ > 0) {
            --settling_;
            return false;
        }
        seconds_ += seconds, busy_ += busy, network_ += network;
        if (++frames_ < kWindow) return false;
        const bool misses = seconds_ > kLate * kWindow && busy_ > kBusy * kWindow;
        last_seconds_ = seconds_ / kWindow, last_busy_ = busy_ / kWindow;
        const double mean = network_ / kWindow;
        if (best_ == 0 || mean < best_) best_ = mean;
        const bool shared = mean > kShared * best_;
        seconds_ = busy_ = network_ = 0;
        frames_ = 0;
        missed_ = misses ? missed_ + (shared ? 1 : 4) : 0;
        if (missed_ < 4 * kSteadily) return false;
        missed_ = 0;
        best_ = 0; // (another network, perhaps)
        settling_ = kSettle;
        level_ = static_cast<Level>(static_cast<uint8_t>(level_) + 1);
        if (!small_ && level_ < Level::kNoStage) level_ = Level::kNoStage;
        return true;
    }
    // Of the last window, for the log.
    double seconds() const { return last_seconds_; }
    double busy() const { return last_busy_; }

    static constexpr double kFrame = 1.0 / 60;
    static constexpr double kLate = 1.035 * kFrame; // below 58 a second
    static constexpr double kBusy = 0.92 * kFrame;
    static constexpr double kHalt = 0.1;
    static constexpr double kShared = 1.12;
    static constexpr uint32_t kWindow = 90, kSteadily = 5, kSettle = 120;

private:
    bool small_ = true;
    Level level_ = Level::kFull;
    double seconds_ = 0, busy_ = 0, last_seconds_ = 0, last_busy_ = 0, network_ = 0, best_ = 0;
    uint32_t frames_ = 0, missed_ = 0, settling_ = kSettle;
};

} // namespace cafe::gpu::vk::nr
