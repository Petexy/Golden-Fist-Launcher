// The heads' own run of the network: which heads, their boxes and cells (gpu/vulkan/nr_heads.h).
#include "gpu/vulkan/nr_heads.h"
#include <cassert>
using namespace cafe::gpu::vk::nr;

int main() {
    using Seen = std::array<HeadSeen, kHeads>;
    const auto head = [](float x, float y, float shown = 1) { return HeadSeen{true, x, y, 178, 200, shown}; };
    HeadBoxes b;
    b.set_size(1280, 720);
    Seen s{};
    b.update(s, 1280, 720, false);
    assert(!b.any());

    // Two fighters: faded in over eight frames, no history in the first alone, side by side.
    s[0] = head(400, 250), s[2] = head(900, 260);
    b.update(s, 1280, 720, false);
    assert(b.any() && b.reset() && b.cells() == 2 && b[0].weight < 0.2f && b[1].weight == 0);
    for (int i = 0; i < 7; ++i) b.update(s, 1280, 720, false), assert(!b.reset());
    assert(b[0].weight == 1 && b[2].weight == 1 && b[0].cell.x == 0 && b[2].cell.x == 640 && b[2].cell.h == 720);
    assert(b[0].box.x == std::round(b[0].box.x) && std::fabs(b[0].view.w - b[0].box.w) < 0.6f);

    // Breathing: the box holds still. A step: it follows, no further than the slack behind.
    const Rect still = b[0].box;
    s[0] = head(405, 246);
    b.update(s, 1280, 720, false);
    assert(b[0].box.x == still.x && b[0].box.y == still.y && b[0].last_view.x == b[0].view.x);
    s[0] = head(440, 250);
    b.update(s, 1280, 720, false);
    assert(b[0].box.x > still.x && std::fabs(b[0].cx - 440) <= 0.051f * b[0].box.w && !b.reset());

    // A third (a Tag Assault): two by two, the two there keep their history's places in last_cell; back after a while.
    s[1] = head(640, 200);
    b.update(s, 1280, 720, false);
    assert(b.cells() == 4 && b.reset() && b[2].last_cell.w == 640 && b[2].cell.h == 360 && b[1].place != b[0].place);
    s[1].there = false;
    for (int i = 0; i < 12; ++i) b.update(s, 1280, 720, false);
    assert(b[1].weight == 0 && b.cells() == 4 && !b.reset());
    for (int i = 0; i < 30; ++i) b.update(s, 1280, 720, false);
    assert(b.cells() == 2 && !b.reset());

    // Hidden, or as large as the network needs: faded out; both gone: no run.
    s[0].shown = 0.05f;
    s[2].high = 600, s[2].wide = 530;
    for (int i = 0; i < 9; ++i) b.update(s, 1280, 720, false);
    assert(!b.any());

    // A cut: there at once, no fade.
    s[0] = head(100, 100);
    b.update(s, 1280, 720, true);
    assert(b[0].weight == 1 && b.reset() && b.cells() == 1 && b[0].view.x >= 0);

    // Out of the picture; a place that is no number.
    s[0].x = -50;
    for (int i = 0; i < 9; ++i) b.update(s, 1280, 720, false);
    assert(!b.any());
    s[0].x = NAN;
    b.update(s, 1280, 720, true);
    assert(!b.any());
    // Not counted yet: not before it is.
    s[0] = head(300, 300, -1);
    b.update(s, 1280, 720, false);
    assert(!b.any());
    return 0;
}
