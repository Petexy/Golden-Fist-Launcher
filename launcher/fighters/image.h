#pragma once

// Pictures for what the packs share (art.cpp), with the arithmetic of the Python they are ported from: float32 RGBA
// pictures as numpy holds them, Pillow's LANCZOS resampling of 'F' pictures and its Gaussian blur of 'L' ones (the
// same steps, in the same order, in double and float as Pillow's C computes them), PNG reading (the packs' source/
// pictures, which Pillow wrote: 8-bit, not interlaced).

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fighters::image {

// An (h, w, c) float32 picture (numpy's layout: row by row, the channels of a pixel together).
struct Picture {
    int h = 0, w = 0, c = 4;
    std::vector<float> px;
    Picture() = default;
    Picture(int h_, int w_, int c_ = 4) : h(h_), w(w_), c(c_), px(static_cast<size_t>(h_) * w_ * c_, 0.0f) {}
    float* at(int y, int x) { return &px[(static_cast<size_t>(y) * w + x) * c]; }
    const float* at(int y, int x) const { return &px[(static_cast<size_t>(y) * w + x) * c]; }
    bool empty() const { return h == 0 || w == 0; }
    // a[y0:y1, x0:x1] (clamped as numpy slices are)
    Picture crop(int y0, int y1, int x0, int x1) const;
    Picture mirrored() const;      // a[:, ::-1]
};

struct Bytes {                     // an (h, w, 4) uint8 picture
    int h = 0, w = 0;
    std::vector<uint8_t> px;
};

// PNG -> RGBA as Pillow's Image.open(...).convert('RGBA') gives it; none: not a PNG this reads.
std::optional<Bytes> read_png(const std::string& data);
// A PNG of an RGBA picture (for tests and evidence: not the bytes Pillow writes).
std::string write_png(const Bytes& b);

Picture to_float(const Bytes& b);                  // np.asarray(img, np.float32) / 255.0
Bytes to_uint8(const Picture& p);                  // np.clip(a * 255.0 + 0.5, 0, 255).astype(np.uint8)

// One channel (h x w float32) resized with Pillow's Image.resize((w, h), Image.LANCZOS) of an 'F' picture.
std::vector<float> lanczos(const std::vector<float>& plane, int w, int h, int to_w, int to_h);
// art._resize / _resized: an RGBA picture resized premultiplied, straight again after.
Picture resized(const Picture& a, int w, int h);
// Pillow's Image.filter(ImageFilter.GaussianBlur(radius)) of an 'L' picture (8-bit, h x w).
std::vector<uint8_t> gaussian_blur(const std::vector<uint8_t>& plane, int w, int h, float radius);

} // namespace fighters::image
