// When the fighters stand on the VS screen and when its picture is over
// (select_models.cpp; docs/ARCHITECTURE.md, "Fighters as models on the select
// screen"). Meanwhile the players are lent to it and the fight's counters are
// not drawn: lent and never given back, a whole fight had no life bars.
#pragma once

#include <cstdint>

namespace cafe::title {

// All who are shown (`there`, a bit for each slot) are `loaded`, and it is
// `steady`: as in the frame before. Nobody is there until about frame 130, and
// then there is nothing to lend the players for.
constexpr bool versus_stands(bool steady, uint32_t there, uint32_t loaded) { return steady && there != 0 && loaded == there; }

// A draw while the players are lent: whether the picture is over. `runs` is
// what its frames set, the draws until the next one; the fight's first draw
// (`fight`) ends it whatever is left.
constexpr bool versus_ends(int& runs, bool fight) { return fight || --runs < 0; }

} // namespace cafe::title
