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

    { // A slow graphics chip has longer.
        LightWait slow;
        slow.serve(true, LightWait::kLongestSlow);
        slow.decide(hall, two);
        assert(slow.longest() > LightWait::kLongest && slow.holds(1000) && slow.holds(1001 + LightWait::kLongest));
        assert(slow.holds(1000 + LightWait::kLongestSlow) && !slow.holds(1001 + LightWait::kLongestSlow) && slow.gave_up());
    }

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

    // The light is put off while a load screen waits for it: it ends, and nobody finds a stage asked for any more.
    w.decide(hall, two);
    assert(w.holds(210000));
    const LightWait::Asked last = w.asked();
    w.serve(false);
    assert(!w.served() && !w.holds(210001) && !w.gave_up() && w.held_for() == 0);
    assert(w.asked().hand == nullptr && w.asked().turn != last.turn && w.asked().said == last.said);
    assert(w.room()); // (nothing is waited for)
    // The matches meanwhile are said to nobody.
    const uint64_t off = w.asked().turn;
    w.decide(arctic, others);
    assert(!w.holds(220000) && w.asked().hand == nullptr && w.asked().turn == off && w.asked().said == last.said);
    // On again: nothing is waited for before a stage is decided, whatever was answered for the last one..
    w.answer(off, true);
    w.serve();
    assert(w.served() && !w.holds(230000));
    // .. and the same stage as before is asked for anew.
    w.decide(hall, two);
    assert(w.asked().hand == hall && w.asked().fighters == two && w.asked().turn != last.turn && w.asked().turn != off);
    assert(w.asked().said == last.said + 1);
    assert(!w.room() && w.holds(240000) && w.holds(240000 + LightWait::kLongest));
    w.answer(w.asked().turn, true);
    assert(!w.holds(240001) && w.room());

    { // Put off before anything was decided.
        LightWait none;
        none.serve();
        none.serve(false);
        none.serve();
        none.decide(hall, two);
        assert(none.asked().hand == hall && none.asked().said == 1 && none.holds(0));
    }
    return 0;
}
