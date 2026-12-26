// The load screen that waits for the stage's traced light (gpu/light_wait.h).
#include "gpu/light_wait.h"
#include <cassert>
#include <cstdint>
using cafe::gpu::LightWait;

int main() {
    const auto* const hall = reinterpret_cast<const cafe::gpu::stage::Hand*>(uintptr_t{16});
    const auto* const arctic = reinterpret_cast<const cafe::gpu::stage::Hand*>(uintptr_t{32});
    const LightWait::Fighters two{1, 2, 0, 0}, others{3, 4, 5, 6};

    { // Nobody makes light (it is off, or the card cannot): no load screen waits.
        LightWait w;
        w.decide(hall, two);
        assert(!w.holds(0) && !w.holds(5000));
    }
    { // Nothing was decided yet.
        LightWait w;
        w.serve();
        assert(!w.holds(0));
    }
    LightWait w;
    w.serve();
    w.decide(hall, two);
    const uint64_t turn = w.asked().turn;
    assert(w.asked().hand == hall && w.asked().fighters == two && turn != 0);
    assert(w.holds(1000));
    w.answer(turn, false);
    assert(w.holds(2000));
    w.answer(turn, true);
    assert(!w.holds(3000));

    // A rematch: nothing new, and no wait.
    const uint64_t said = w.asked().said;
    w.decide(hall, two);
    assert(w.asked().turn == turn && w.asked().said == said + 1 && !w.holds(4000));

    // Its light has to be made again (it failed the first time): the load screen waits for that.
    w.answer(turn, false);
    assert(w.holds(5000));

    // Another stage: an answer about the one before says nothing.
    w.answer(turn, true);
    w.decide(arctic, two);
    assert(w.asked().turn != turn && w.holds(20000));
    w.answer(turn, true);
    assert(w.holds(20001));

    // It never comes: the load screen ends all the same, and does not begin to wait again.
    assert(w.holds(20000 + LightWait::kLongest));
    assert(!w.holds(20001 + LightWait::kLongest) && w.gave_up());
    assert(!w.holds(20002 + LightWait::kLongest));
    // The next load screen has the whole time again.
    w.decide(arctic, two);
    assert(!w.gave_up() && w.holds(90000) && w.holds(90000 + LightWait::kLongest) && !w.holds(90001 + LightWait::kLongest));

    // Other fighters on the same stage are asked for anew.
    const uint64_t before = w.asked().turn;
    w.decide(arctic, others);
    assert(w.asked().turn != before && w.asked().said == said + 4);

    // Its light is there and not all that is made for it: what the fight needs of it can be asked for.
    assert(!w.room());
    w.answer(w.asked().turn, false, false);
    assert(!w.room());
    w.answer(w.asked().turn, false, true);
    assert(w.room() && w.holds(150000));

    // A stage without traced light.
    w.decide(nullptr, others);
    assert(!w.holds(200000));
    return 0;
}
