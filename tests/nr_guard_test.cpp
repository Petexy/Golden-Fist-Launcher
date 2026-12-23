// Neural rendering's speed guard (gpu/vulkan/nr_guard.h): steps down only
// where the frames are late and the GPU is the reason, steadily, never up.

#include "gpu/vulkan/nr_guard.h"

#include <cassert>
#include <cstdio>

using cafe::gpu::vk::nr::Guard;
using cafe::gpu::vk::nr::Level;

namespace {

// Frames until the next step (at most `most`; 0: none).
int run(Guard& g, double ms, double busy_ms, int most = 5000, double network_ms = 4) {
    for (int i = 1; i <= most; ++i) {
        if (g.frame(ms / 1000, busy_ms / 1000, network_ms / 1000)) return i;
    }
    return 0;
}

} // namespace

int main() {
    {
        Guard g; // the look on an RX 9060 XT under Linux; with the clock lowered; the processor late
        assert(run(g, 16.7, 12.5) == 0 && run(g, 16.7, 16.2) == 0 && run(g, 22, 9) == 0);
        assert(g.level() == Level::kFull);
    }
    {
        Guard g; // steadily too slow: a step after settling and five windows, then the next
        const int first = run(g, 18.5, 17.5);
        assert(first == static_cast<int>(Guard::kSettle + Guard::kSteadily * Guard::kWindow) && g.level() == Level::kSmallPicture);
        assert(run(g, 16.7, 15) == 0); // (that did it)
        assert(run(g, 18, 17) != 0 && g.level() == Level::kSmallAll);
        assert(run(g, 18, 17) != 0 && g.level() == Level::kNoStage);
        assert(run(g, 18, 17) != 0 && g.level() == Level::kNoHeads);
        assert(run(g, 18, 17) != 0 && g.level() == Level::kOff);
        assert(run(g, 18, 17) == 0);
    }
    {
        Guard g(false); // no small network
        assert(run(g, 18, 17) != 0 && g.level() == Level::kNoStage);
    }
    {
        Guard g; // four bad windows, a good one, over and over; and halts, which count for nothing
        run(g, 16.7, 12, Guard::kSettle);
        for (int i = 0; i < 20; ++i) {
            assert(run(g, 19, 18, 4 * Guard::kWindow) == 0);
            assert(run(g, 16.7, 12, Guard::kWindow) == 0);
            assert(run(g, 300, 200, 50) == 0);
        }
        assert(g.level() == Level::kFull);
    }
    {
        Guard g; // another program on the GPU: the network's run takes longer than it did; only for long
        run(g, 16.7, 12, Guard::kSettle + Guard::kWindow, 3.5);
        assert(run(g, 19.7, 16.2, 19 * Guard::kWindow, 4.3) == 0 && g.level() == Level::kFull);
        assert(run(g, 19.7, 16.2, Guard::kWindow, 4.3) != 0 && g.level() == Level::kSmallPicture);
    }
    {
        Guard g; // a halt in every window
        for (int i = 0; i < 100; ++i) assert(run(g, 19, 18, Guard::kWindow - 1) == 0 && run(g, 900, 20, 1) == 0);
    }
    std::printf("nr_guard_test: all passed\n");
}
