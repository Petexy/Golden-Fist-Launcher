#pragma once

// How the on-screen gamepad (host/touch_pad.h) looks: its picture, drawn in
// code when it is first shown (shapes and stroked labels: no game art, no
// font), and the overlay's quads for the pad as its fingers hold it.
//
// Made to read over bright stages and dark ones alike: each control is a
// see-through dark disc or pill (about 30 %) with a light outline and a
// thin dark edge outside it, labels white with a dark halo; held, it is
// cyan, as PAINT's cursor is.

#include "gpu/overlay.h"
#include "host/touch_pad.h"

#include <memory>
#include <vector>

namespace cafe::host::touch_pad {

std::shared_ptr<const gpu::overlay::Atlas> atlas();

// The quads of the pad (gpu::overlay::show_pad's: the whole picture as
// 1280 x 720), the picture shown at `picture` (window pixels).
std::vector<gpu::overlay::Quad> quads(const Pad& pad, Rect picture);

} // namespace cafe::host::touch_pad
