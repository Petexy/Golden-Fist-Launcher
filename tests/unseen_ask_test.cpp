// The picture that asks for the select and VS screens' fighters' shaders
// (title/unseen_ask.h): whichever draws the title leaves out, it is drawn.
#include "title/unseen_ask.h"

#include <cassert>
#include <cstdint>

using cafe::title::UnseenAsk;

namespace {

constexpr int kTime = 2, kHidden = 20, kLongest = 300; // (as in select_models.cpp)

struct Fighter {
    int frames = 0, waited = 0;
    uint32_t his = 0;
    bool drawn_so = false; // in his last picture: as he will stand there
};

// The frames until all four of a VS screen are to be seen; the title draws
// after a frame when `draws` says so, and the shaders of a picture's number
// are there `takes` frames after it.
template <typename Draws> int seen_after(Draws draws, int takes) {
    UnseenAsk ask;
    Fighter four[4];
    uint32_t ready = 0, on_the_way = 0;
    int left = 0;
    for (int frame = 0; frame < 1000; ++frame) {
        ask.nobody();
        bool seen = true;
        for (Fighter& f : four) {
            f.drawn_so = f.frames < kHidden && ask.wants(f.his, f.frames == kTime);
            if (f.drawn_so) f.his = ask.ask();
            if (f.frames == kHidden - 1 && ready < f.his && f.waited < kLongest) ++f.waited;
            else ++f.frames;
            seen = seen && f.frames > kHidden;
        }
        if (seen) {
            assert(ask.asked() == 0); // (a picture with them in it is shown)
            return frame;
        }
        if (draws(frame) && ask.asked() != 0) {
            for (const Fighter& f : four) assert(f.drawn_so);
            on_the_way = ask.asked(), left = takes;
            ask.took(on_the_way);
        }
        if (on_the_way != 0 && left-- <= 0) ready = on_the_way;
    }
    return 1000;
}

} // namespace

int main() {
    assert(seen_after([](int) { return true; }, 0) == kHidden);
    assert(seen_after([](int frame) { return frame != kTime; }, 0) == kHidden); // (that one picture left out: was 320)
    assert(seen_after([](int frame) { return frame > 12; }, 0) == kHidden);     // (ten in a row)
    assert(seen_after([](int frame) { return frame > 30; }, 0) < 35);           // (longer than he is hidden)
    assert(seen_after([](int frame) { return frame % 7 == 0; }, 25) < 40);
    assert(seen_after([](int) { return false; }, 0) == kHidden + kLongest); // (never drawn: he does not wait for ever)

    // Fighters picked one after the other ask at different times, and a number is a picture's, whoever asks.
    UnseenAsk ask;
    const uint32_t first = ask.ask();
    assert(ask.ask() == first && ask.asked() == first);
    ask.nobody(); // (no draw)
    assert(ask.asked() == 0 && ask.wants(first, false) && !ask.wants(0, false));
    const uint32_t second = ask.ask();
    assert(second > first);
    ask.took(second);
    ask.nobody();
    assert(!ask.wants(second, false) && ask.wants(second, true));
    // The screen is over: the fight's pictures are shown.
    ask.ask();
    ask.nobody();
    assert(ask.asked() == 0);
}
