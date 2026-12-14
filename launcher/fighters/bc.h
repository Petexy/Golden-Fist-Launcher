#pragma once

// Block-compressed textures (Direct3D's BC1-BC3) as tools/characters/ttt2char/bc.py decodes and encodes them; the
// BC3 encoder with the arithmetic numpy does on this kind of x86-64 (float32 einsum sums with fused multiply-adds,
// the float64 ones of three products as (p0 + p2) + p1), so that its blocks come out as the Python's.

#include "image.h"

#include <string>

namespace fighters::bc {

// The first w x h texels of BC1 (fmt 0), BC2 (1) or BC3 (2) blocks as RGBA (std::runtime_error: too short).
image::Bytes decode(int fmt, const std::string& data, int w, int h);
// bc.encode(img, 2, distinct=True): BC3 blocks of an RGBA picture.
std::string encode_bc3(const image::Bytes& img);

} // namespace fighters::bc
