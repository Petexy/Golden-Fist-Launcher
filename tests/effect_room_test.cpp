// The room a match gives its fighters' effects (title/effect_room.h), on the packs' measured effects.
#include "title/effect_room.h"
#include <cassert>
#include <cstdint>
using namespace cafe::title::effect_room;

int main() {
    constexpr uint64_t MiB = uint64_t{1} << 20;
    // A Tekken 7 fighter (30-50 effect files): the room stays what it was (pools x3, resource pool x2).
    const Effects t7{45, 30, 60, 2 * MiB};
    assert(count(kTitleFiles, t7.files) == 600 && count(kTitleModels, t7.models) == 600);
    assert(count(kTitleTextures, t7.textures) == 1500);
    assert(pool(kTitlePool, t7.copied).size == 40 * MiB && !pool(kTitlePool, t7.copied).capped);

    // Clive (Tekken 8): 193 effect files, 162 models, 148 textures, 6263045 + 4209936 bytes copied a load. A solo
    // mirror is four loads: 772 files and 648 models registered, more than the x3 pools' 600 (the stage was left
    // out), and ~40.1 MiB of the resource pool at its fullest, measured, with the allocator's own on top (x2, 40 MiB:
    // the game stopped).
    const Effects clive{193, 162, 148, 6263045 + 4209936};
    assert(count(kTitleFiles, clive.files) == 200 + 4 * 193);
    assert(count(kTitleModels, clive.models) == 200 + 4 * 162);
    assert(count(kTitleTextures, clive.textures) == 1500); // 500 + 4 x 148 is less than x3
    const Pool clive_pool = pool(kTitlePool, clive.copied);
    assert(clive_pool.size == 60 * MiB && !clive_pool.capped);
    assert(clive_pool.size >= 40 * MiB + 40 * MiB / 4); // the measured fullest with a quarter to spare

    // The heaviest in every respect counts, from whichever pack.
    const Effects other{60, 200, 400, 3 * MiB};
    const Effects both = most(clive, other);
    assert(both.files == 193 && both.models == 200 && both.textures == 400 && both.copied == clive.copied);
    assert(count(kTitleTextures, both.textures) == 500 + 4 * 400);

    // No packs' effects: the least room.
    assert(count(kTitleFiles, 0) == 600 && pool(kTitlePool, 0).size == 40 * MiB);
    // Whole MiB.
    assert(pool(kTitlePool, MiB / 4 + 1).size == 40 * MiB);
    assert(pool(kTitlePool, 6 * MiB + 1).size == 45 * MiB);
    // More than the title's memory allows: the ceiling, said.
    const Pool huge = pool(kTitlePool, 100 * MiB);
    assert(huge.capped && huge.size == kPoolCeiling);
    assert(!pool(kTitlePool, (kPoolCeiling - kTitlePool) / kLoads).capped);
    return 0;
}
