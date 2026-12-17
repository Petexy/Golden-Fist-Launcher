#pragma once
// The room a match gives its fighters' effects (title/roster.cpp, "effect room"). The title sizes it once, at
// start-up, for its own fighters, before anyone is picked:
// * the effect library's pools of registered resources: 200 effect files, 200 models, 500 textures, for the common
//   effects, the stage's, the mode's and the fighters'. Registering past a pool's end fails silently, and the stage
//   registers last: a match whose fighters fill a pool has no stage (a blue void, the fighters lit wrong);
// * the resource manager's pool (20 MiB), which holds a copy of every effect file and effect model a match loads
//   ("alo copy") and much else: when it is full the allocator stops the game on purpose (it writes to address 0).
// A match loads four fighters' effects: a tag match's four, a solo match's two each twice (its partner slot loads
// the fighter again), so two of the same fighter are four loads of its effects. An added fighter's effects are its
// pack's alo/ folder (eff_*.alo, model/, texture/), loaded whole. The room is the title's own plus four loads of the
// heaviest installed pack's in every respect, at least what it was before packs were measured (pools x3, pool x2).
#include <algorithm>
#include <cstdint>

namespace cafe::title::effect_room {

// What a fighter's pack brings to a match with each load of it.
struct Effects {
    uint32_t files = 0;    // alo/*.alo: the library's effect files
    uint32_t models = 0;   // alo/model/*: its models
    uint32_t textures = 0; // alo/texture/*: its textures
    uint64_t copied = 0;   // the bytes of those files and models: copied into the resource pool
};

// The most of each, over packs.
inline Effects most(const Effects& a, const Effects& b) {
    return {std::max(a.files, b.files), std::max(a.models, b.models), std::max(a.textures, b.textures),
            std::max(a.copied, b.copied)};
}

constexpr uint32_t kTitleFiles = 200, kTitleModels = 200, kTitleTextures = 500; // the pools as the title makes them
constexpr uint32_t kTitlePool = 0x1400000;        // the resource pool as the title makes it (20 MiB)
constexpr uint32_t kLoads = 4;                    // fighter loads in a match
constexpr uint32_t kLeastCounts = 3;              // the pools' least room with added fighters: x3 the title's
constexpr uint32_t kLeastPool = 2;                // the resource pool's: x2 the title's
constexpr uint64_t kPoolCeiling = uint64_t{160} << 20; // what the resource pool may take of the title's memory
constexpr uint64_t kMiB = uint64_t{1} << 20;

// A pool of the effect library, `title` entries as the title makes it, for packs whose heaviest load is `per_load`.
inline uint32_t count(uint32_t title, uint32_t per_load) {
    const uint64_t need = uint64_t{title} + uint64_t{kLoads} * per_load;
    return static_cast<uint32_t>(std::min<uint64_t>(std::max<uint64_t>(need, uint64_t{kLeastCounts} * title), 1u << 24));
}

// The resource pool, `title` bytes as the title makes it, for packs whose heaviest load copies `copied` bytes in:
// whole MiB; `capped` when that is more than kPoolCeiling (it is then kPoolCeiling).
struct Pool {
    uint32_t size = 0;
    bool capped = false;
};
inline Pool pool(uint32_t title, uint64_t copied) {
    uint64_t need = uint64_t{title} + uint64_t{kLoads} * copied;
    need = (need + kMiB - 1) / kMiB * kMiB;
    need = std::max<uint64_t>(need, uint64_t{kLeastPool} * title);
    if (need > kPoolCeiling) return {static_cast<uint32_t>(kPoolCeiling), true};
    return {static_cast<uint32_t>(need), false};
}

} // namespace cafe::title::effect_room
