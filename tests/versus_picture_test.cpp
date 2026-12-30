// When the VS screen's picture has the players and when it gives them back
// (title/versus_picture.h): however it ends, the fight has them again.
#include "title/versus_picture.h"

#include <cassert>
#include <cstdint>

using cafe::title::versus_ends;
using cafe::title::versus_stands;

namespace {

// A VS screen as select_models.cpp goes through it: a frame of its movie and
// a draw in turns; its movie starts at frame `starts`, shows the fighters
// 128 frames later and is over at frame `ends`. `after`: the draws between
// it and the fight's first. Returns whether the fight has its players.
struct Seen {
    bool stood = false, has_players = false;
    int late = 0; // draws after the picture's end with the players still away
};
Seen screen(int starts, int ends, int after, uint32_t loaded) {
    Seen seen;
    bool lent = false;
    int runs = 0;
    uint32_t before = ~0u;
    for (int frame = 0; frame < ends; ++frame) {
        const uint32_t there = frame >= starts + 128 ? 15 : 0, now = there | (loaded & there) << 4;
        if (versus_stands(now == before, there, loaded & there)) lent = seen.stood = true, runs = 3;
        before = now;
        if (lent && versus_ends(runs, false)) lent = false;
        assert(lent == (frame > starts + 128 && loaded == 15)); // (not before they stand there, and until it ends)
    }
    for (int draw = 0; draw < after; ++draw) {
        if (lent && versus_ends(runs, false)) lent = false;
        seen.late += lent;
    }
    if (lent && versus_ends(runs, true)) lent = false;
    seen.has_players = !lent;
    return seen;
}

} // namespace

int main() {
    // Nobody there is not "all of them loaded".
    assert(!versus_stands(true, 0, 0));
    assert(!versus_stands(false, 15, 15)); // (all four arts are there for a moment)
    assert(!versus_stands(true, 15, 7));   // (one is late)
    assert(versus_stands(true, 15, 15));
    assert(versus_stands(true, 5, 5)); // (one against one)

    Seen seen = screen(2, 240, 7, 15); // as ever
    assert(seen.stood && seen.has_players && seen.late == 2);
    seen = screen(2, 100, 7, 15); // + pressed before they come
    assert(!seen.stood && seen.has_players && seen.late == 0);
    seen = screen(160, 240, 7, 15); // the movie's pictures late: 2.7 s
    assert(!seen.stood && seen.has_players && seen.late == 0);
    seen = screen(2, 240, 7, 7); // one of the four never loaded
    assert(!seen.stood && seen.has_players && seen.late == 0);
    for (int ends = 1; ends < 260; ++ends)
        for (int after = 0; after < 6; ++after) assert(screen(2, ends, after, 15).has_players); // (the fight's first draw too)
    return 0;
}
