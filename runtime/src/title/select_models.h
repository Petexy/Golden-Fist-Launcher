#pragma once

// The picked fighters as models on the select screen (title/select_models.cpp).

#include "cafe/ppc_ops.h"

#include <cstdint>

namespace cafe::title::select_models {

// Whether the select screen draws its 3D scene now: read by the renderer's
// side as well (the backdrop, the light).
bool scene_on();

// After the title placed the four big arts for this picture (roster.cpp):
// those of the fighters who stand there as models are taken away.
void arts_placed(PPCContext& ctx);

} // namespace cafe::title::select_models
