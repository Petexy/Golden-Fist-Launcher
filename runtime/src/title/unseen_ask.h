// The picture that asks for the shaders of the fighters on the select and VS
// screens (select_models.cpp): they are drawn in it as they will stand there,
// and it is not shown. It has a number: a frame asks with it, the scene's
// draw puts it on its picture (title/unseen.cpp), and the renderer says when
// the shaders of that number are there; until then they stay unseen.
//
// The title leaves draws out while it is behind: one in eight while a fight
// loads on a busy computer, and most likely just after the four were placed.
// A number that no draw took never came back: the four of a VS screen, who
// share one, stayed unseen for the longest wait, mostly longer than the
// screen lasts. So a number counts once a draw has taken it, and before that
// its fighters ask again.
#pragma once

#include <atomic>
#include <cstdint>

namespace cafe::title {

class UnseenAsk {
public:
    // A frame begins, or the screen is over: nobody asks.
    void nobody() { asks_ = 0; }

    // Whether a fighter asks in this frame: it is his time, or no draw took the number he had (`his`, 0: none yet).
    bool wants(uint32_t his, bool his_time) const { return his_time || his > taken_; }

    // He does: the number of this frame's picture, the same for all who ask in it.
    uint32_t ask() {
        if (asks_ == 0) asks_ = ++last_;
        return asks_;
    }

    // The draw: the number for its picture (0: it is one to be shown), and that the picture has it.
    uint32_t asked() const { return asks_; }
    void took(uint32_t number) { taken_ = number; }

private:
    std::atomic<uint32_t> asks_{0}, taken_{0};
    uint32_t last_ = 0;
};

} // namespace cafe::title
