#pragma once

// One place that two stages have: Fallen Garden, and Heavenly Garden once the
// last opponent of Arcade is Unknown. Its numbers stand in fallen.cpp.

#include "gpu/stage_scene.h"

namespace cafe::gpu::stage {

// `more`: by how much the numbers of the lotuses' models are higher there (the last pack's, from its 19th on).
Hand dead_garden(uint32_t first_entry, uint32_t more);

} // namespace cafe::gpu::stage
