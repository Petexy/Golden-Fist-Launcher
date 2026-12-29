#pragma once

// How the on-screen gamepad (host/touch_pad.h) looks: its pictures, drawn in
// code (shapes and stroked labels: no game art, no font) at the size they
// have on the screen, so that they are sharp on any, and the overlay's quads
// for the pad as its fingers hold it.

#include "gpu/overlay.h"
#include "host/touch_pad.h"

#include <array>
#include <memory>
#include <vector>

namespace cafe::host::touch_pad {

class Look {
public:
    // `px_per_mm`: the layout's window pixels a millimetre; `scale`: the
    // shown picture's pixels a window pixel (below 1 where the game's
    // picture is smaller than the screen and stretched to it). The pictures
    // are drawn here.
    Look(float px_per_mm, float scale);

    std::shared_ptr<const gpu::overlay::Atlas> atlas() const { return atlas_; }

    // The quads of the pad (gpu::overlay::show_pad's: the whole picture as
    // 1280 x 720), the picture shown at `picture` (window pixels).
    std::vector<gpu::overlay::Quad> quads(const Pad& pad, Rect picture) const;

private:
    struct Placed {
        int x = 0, y = 0, w = 0, h = 0; // in the atlas, pixels
        // The part of a control's whole picture it is, where a control has
        // several laid over each other (the d-pad): they meet pixel on pixel.
        int left = 0, top = 0, whole_w = 0, whole_h = 0;
    };
    static constexpr int kMostCells = 64;

    float density_ = 1; // the atlas's pixels a millimetre
    float scale_ = 1;   // the atlas's pixels a window pixel
    std::array<Placed, kMostCells> at_{};
    std::shared_ptr<const gpu::overlay::Atlas> atlas_;
};

} // namespace cafe::host::touch_pad
