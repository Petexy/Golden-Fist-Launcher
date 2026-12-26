#pragma once

// A stage's scene for the traced light, from the game's folder or archive as
// it is given to the runtime. Takes about a second: on a thread of its own.

#include "gpu/stage_scene.h"

#include <optional>
#include <string>

namespace cafe::gpu::stage {

struct Loaded {
    RoomScene scene;
    std::optional<RoomScene> broken; // of hand.broken
    std::string why_broken;          // none though there is such a state
    std::optional<fireworks::Show> fireworks;
};
// None (and `why`) if a file is missing, damaged or of another version of the
// game.
std::optional<Loaded> load(const Hand& hand, std::string& why);

} // namespace cafe::gpu::stage
