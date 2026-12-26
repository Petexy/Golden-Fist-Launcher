// What the traced light remembers from picture to picture, with the title's pictures alone, with extra frames drawn between
// them, and with generated ones (gpu/picture_time.h).

#include "gpu/picture_time.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using cafe::gpu::Followed;
using cafe::gpu::PictureTime;
using cafe::gpu::StageClock;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}
bool near(double a, double b) { return std::fabs(a - b) < 1e-3; }

// A floor that goes 30 mm a picture, drawn as the renderer does it: the title's picture, the swap that raises the number,
// the picture's extra frames, the next picture. What is kept: how far its light is from where it is drawn, each picture shown.
struct Shown {
    double at, light;
};
std::vector<Shown> play(int pictures, int each, bool draws_extra, bool blended = true) {
    std::vector<Shown> out;
    uint64_t number = 100;
    Followed<3> floor;
    uint64_t seen = 0;
    for (int p = 0; p < pictures; ++p) {
        const double at = 1000 + 30.0 * p;
        const auto draw = [&](bool extra, float blend) {
            const PictureTime time = PictureTime::of(number, extra, blend);
            float light[3];
            floor.at(time, light); // (the light first, then its draw)
            if (p > 1) check(time.within(seen, 1), "seen in the picture before");
            const double here = at - 30.0 * (1 - time.part);
            if (p > 1) out.push_back({here, light[0]});
            if (extra) return;
            check(seen != time.picture, "the title's draw is not refused");
            const float now[3] = {static_cast<float>(at), 0, 0};
            floor.note(time.picture, now);
            seen = time.picture;
        };
        draw(false, 1);
        ++number;
        for (int k = 1; draws_extra && k < each; ++k) draw(true, blended ? static_cast<float>(k) / static_cast<float>(each) : 1);
    }
    return out;
}

int main() {
    // The numbers.
    const PictureTime title = PictureTime::of(7, false, 0.5f), extra = PictureTime::of(8, true, 0.5f);
    check(title.picture == 7 && title.part == 1 && !title.extra, "a title's picture has its number, whatever was blended last");
    check(extra.picture == 7 && extra.part == 0.5f && extra.extra, "an extra frame belongs to the picture before the swap");
    check(near(title.since(6), 1) && near(extra.since(7), -0.5) && near(extra.since(6), 0.5) && near(title.since(7), 0), "since");
    check(extra.within(6, 1) && title.within(6, 1) && !title.within(5, 1), "within");
    check(PictureTime::of(0, true, 0.5f).picture == 0, "before the first swap");

    // Its light goes with it: at 60, with one extra frame, with three, with generated ones (none drawn), with extra frames
    // that show their picture unblended.
    for (const auto& [each, draws, blended] : {std::tuple{1, false, true}, {2, true, true}, {4, true, true}, {2, false, true}, {2, true, false}}) {
        for (const Shown& s : play(12, each, draws, blended)) check(near(s.at, s.light), "a moving floor's light is where the floor is drawn");
    }

    // A jump (a train back at its start): on from there by the old step.
    {
        Followed<3> train;
        const float places[4] = {0, 100, 200, -5000};
        for (uint64_t p = 0; p < 4; ++p) {
            const float now[3] = {places[p], 0, 0};
            train.note(10 + p, now);
        }
        float out[3];
        train.at(PictureTime::of(14, false, 1), out);
        check(near(out[0], -4900), "after a jump");
        train.at(PictureTime::of(20, false, 1), out);
        check(near(out[0], -4800), "two steps at most");
        const float late[3] = {-3000, 0, 0};
        train.note(40, late); // (not drawn for long)
        train.at(PictureTime::of(41, false, 1), out);
        check(near(out[0], -3000), "no step is known after a gap");
        train.note(41, late);
        const float twice[3] = {-2990, 0, 0};
        train.note(41, twice);
        train.at(PictureTime::of(42, false, 1), out);
        check(near(out[0], -2980), "two draws in a picture: the last, from the picture before");
        train.forget();
        check(!train.known(), "forgotten");
    }

    // The clock: extra frames never set it back, nor on.
    {
        StageClock clock;
        double by = 0;
        check(!clock.read(PictureTime::of(1, false, 1), 5.0, by), "on");
        check(!clock.read(PictureTime::of(2, false, 1), 5.0 + 1 / 60.0, by), "on again");
        check(!clock.read(PictureTime::of(3, true, 0.5f), 5.0 + 0.5 / 60, by) && near(clock.shown(), 5.0 + 0.5 / 60) && near(clock.last(), 5.0 + 1 / 60.0), "an extra frame's moment");
        clock.begin();
        check(near(clock.shown(), 5.0 + 1 / 60.0), "the next pass begins at the title's");
        check(clock.read(PictureTime::of(3, false, 1), 1.0, by) && near(by, 4.0 + 1 / 60.0), "a new round");
        check(!clock.read(PictureTime::of(4, true, 0.5f), 3.0, by) && near(clock.shown(), 1.0), "between two rounds: the new one's");
    }
    std::puts("picture_time_test: all passed");
}
