#include "title/lettering.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace cafe::title::lettering {

namespace {

// ------------------------------------------------------------------ planes

// One channel, or premultiplied RGBA (0 to 1), in rows.
struct Plane {
    uint32_t w = 0, h = 0, channels = 1;
    std::vector<float> v;
    Plane() = default;
    Plane(uint32_t width, uint32_t height, uint32_t n = 1)
        : w(width), h(height), channels(n), v(size_t{width} * height * n, 0.0f) {}
    float* at(uint32_t x, uint32_t y) { return &v[(size_t{y} * w + x) * channels]; }
    const float* at(uint32_t x, uint32_t y) const { return &v[(size_t{y} * w + x) * channels]; }
};

std::vector<uint8_t> as_mask(const Plane& p, float above) {
    std::vector<uint8_t> m(size_t{p.w} * p.h);
    for (size_t i = 0; i < m.size(); ++i) m[i] = p.v[i * p.channels] > above;
    return m;
}

Plane as_plane(const std::vector<uint8_t>& m, uint32_t w, uint32_t h) {
    Plane p(w, h);
    for (size_t i = 0; i < m.size(); ++i) p.v[i] = m[i] ? 1.0f : 0.0f;
    return p;
}

// How an axis is resampled: enlarged linearly or by Keys' cubic (a = -0.5),
// made smaller by the area each new pixel covers (kLinear) or by the cubic
// widened to the new pixel's size (kCubic).
enum class Filter { kLinear, kCubic, kArea };

struct Tap {
    uint32_t at;
    float weight;
};

double cubic(double x) {
    x = std::abs(x);
    constexpr double a = -0.5;
    if (x < 1) return ((a + 2) * x - (a + 3)) * x * x + 1;
    if (x < 2) return (((x - 5) * x + 8) * x - 4) * a;
    return 0;
}

std::vector<std::vector<Tap>> taps(uint32_t from, uint32_t to, Filter filter) {
    std::vector<std::vector<Tap>> out(to);
    const double scale = static_cast<double>(from) / to;
    for (uint32_t o = 0; o < to; ++o) {
        std::vector<Tap>& t = out[o];
        if (filter == Filter::kArea || (filter == Filter::kLinear && scale > 1)) {
            const double a = o * scale, b = (o + 1) * scale;
            for (auto i = static_cast<int64_t>(std::floor(a)); i < b && i < from; ++i) {
                const double w = std::min<double>(i + 1, b) - std::max<double>(i, a);
                if (w > 0) t.push_back({static_cast<uint32_t>(i), static_cast<float>(w)});
            }
        } else {
            const double centre = (o + 0.5) * scale, widen = std::max(1.0, scale);
            const double support = (filter == Filter::kCubic ? 2.0 : 1.0) * widen;
            for (auto i = static_cast<int64_t>(std::floor(centre - support)); i <= centre + support; ++i) {
                if (i < 0 || i >= from) continue;
                const double x = (i + 0.5 - centre) / widen;
                const double w = filter == Filter::kCubic ? cubic(x) : std::max(0.0, 1 - std::abs(x));
                if (w != 0) t.push_back({static_cast<uint32_t>(i), static_cast<float>(w)});
            }
        }
        double sum = 0;
        for (const Tap& tap : t) sum += tap.weight;
        if (sum != 0) {
            for (Tap& tap : t) tap.weight = static_cast<float>(tap.weight / sum);
        }
    }
    return out;
}

Plane resampled(const Plane& in, uint32_t w, uint32_t h, Filter filter) {
    const uint32_t n = in.channels;
    if (in.w == 0 || in.h == 0) return Plane(w, h, n);
    const auto across = taps(in.w, w, filter), down = taps(in.h, h, filter);
    Plane mid(w, in.h, n), out(w, h, n);
    for (uint32_t y = 0; y < in.h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            float* o = mid.at(x, y);
            for (const Tap& t : across[x]) {
                const float* i = in.at(t.at, y);
                for (uint32_t c = 0; c < n; ++c) o[c] += t.weight * i[c];
            }
        }
    }
    for (uint32_t y = 0; y < h; ++y) {
        for (const Tap& t : down[y]) {
            for (uint32_t x = 0; x < w; ++x) {
                float* o = out.at(x, y);
                const float* i = mid.at(x, t.at);
                for (uint32_t c = 0; c < n; ++c) o[c] += t.weight * i[c];
            }
        }
    }
    return out;
}

// Gaussian blur (radius 4 sigma, edges mirrored).
Plane blurred(const Plane& in, double sigma) {
    const int r = static_cast<int>(4 * sigma + 0.5);
    std::vector<float> k(2 * r + 1);
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[i + r] = static_cast<float>(std::exp(-0.5 * i * i / (sigma * sigma)));
    for (float& v : k) v = static_cast<float>(v / sum);
    const auto mirror = [](int i, int n) {
        while (i < 0 || i >= n) i = i < 0 ? -i - 1 : 2 * n - i - 1;
        return i;
    };
    Plane mid(in.w, in.h), out(in.w, in.h);
    const int w = static_cast<int>(in.w), h = static_cast<int>(in.h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float s = 0;
            for (int i = -r; i <= r; ++i) s += k[i + r] * *in.at(mirror(x + i, w), y);
            *mid.at(x, y) = s;
        }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float s = 0;
            for (int i = -r; i <= r; ++i) s += k[i + r] * *mid.at(x, mirror(y + i, h));
            *out.at(x, y) = s;
        }
    }
    return out;
}

// ------------------------------------------------------------------ masks

// Eroded or dilated by the cross (a pixel and its four neighbours); outside
// the picture counts as unset.
std::vector<uint8_t> eroded(const std::vector<uint8_t>& m, uint32_t w, uint32_t h) {
    std::vector<uint8_t> out(m.size());
    for (uint32_t y = 1; y + 1 < h; ++y) {
        for (uint32_t x = 1; x + 1 < w; ++x) {
            const size_t i = size_t{y} * w + x;
            out[i] = m[i] && m[i - 1] && m[i + 1] && m[i - w] && m[i + w];
        }
    }
    return out;
}

std::vector<uint8_t> dilated(const std::vector<uint8_t>& m, uint32_t w, uint32_t h) {
    std::vector<uint8_t> out(m.size());
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const size_t i = size_t{y} * w + x;
            out[i] = m[i] || (x > 0 && m[i - 1]) || (x + 1 < w && m[i + 1]) || (y > 0 && m[i - w]) ||
                     (y + 1 < h && m[i + w]);
        }
    }
    return out;
}

struct Part {
    size_t size = 0;
    double sum_x = 0;
};

// Connected parts of the mask (eight neighbours, or four): each set
// pixel's part in `label`, from 1.
std::vector<Part> parts(const std::vector<uint8_t>& m, uint32_t w, uint32_t h, std::vector<uint32_t>& label,
                        bool diagonal) {
    label.assign(m.size(), 0);
    std::vector<Part> out;
    std::vector<size_t> stack;
    for (size_t start = 0; start < m.size(); ++start) {
        if (!m[start] || label[start]) continue;
        out.push_back({});
        const auto id = static_cast<uint32_t>(out.size());
        label[start] = id;
        stack.push_back(start);
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            const auto x = static_cast<int64_t>(i % w), y = static_cast<int64_t>(i / w);
            ++out.back().size;
            out.back().sum_x += static_cast<double>(x);
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if ((dx == 0 && dy == 0) || (!diagonal && dx != 0 && dy != 0)) continue;
                    const int64_t nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    const size_t j = static_cast<size_t>(ny) * w + static_cast<size_t>(nx);
                    if (m[j] && !label[j]) {
                        label[j] = id;
                        stack.push_back(j);
                    }
                }
            }
        }
    }
    return out;
}

std::vector<uint8_t> inverted(const std::vector<uint8_t>& m) {
    std::vector<uint8_t> out(m.size());
    for (size_t i = 0; i < m.size(); ++i) out[i] = !m[i];
    return out;
}

// The middle of the values (of an even count, the lower whole number of the
// two middle ones' mean).
int median(std::vector<int> v) {
    std::sort(v.begin(), v.end());
    const size_t n = v.size();
    if (n == 0) return 0;
    return n % 2 ? v[n / 2] : static_cast<int>(std::floor((v[n / 2 - 1] + v[n / 2]) / 2.0));
}

float median(std::vector<float>& v) {
    const size_t n = v.size();
    std::nth_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(n / 2), v.end());
    const float upper = v[n / 2];
    if (n % 2) return upper;
    return (upper + *std::max_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(n / 2))) / 2;
}

// The value `p` percent along the sorted values, interpolated, whole.
int percentile(std::vector<int> v, double p) {
    std::sort(v.begin(), v.end());
    if (v.empty()) return 0;
    const double at = p / 100 * static_cast<double>(v.size() - 1);
    const auto lo = static_cast<size_t>(at);
    const double frac = at - static_cast<double>(lo);
    const double value = lo + 1 < v.size() ? v[lo] + frac * (v[lo + 1] - v[lo]) : v[lo];
    return static_cast<int>(value);
}

// ------------------------------------------------------------------ glyphs

Glyph blank_glyph(uint32_t w, uint32_t h) {
    Glyph g;
    g.width = w;
    g.height = h;
    g.rgba.assign(size_t{w} * h * 4, 0.0f);
    g.face.assign(size_t{w} * h, 0);
    return g;
}

Plane rgba_plane(const Glyph& g) {
    Plane p;
    p.w = g.width;
    p.h = g.height;
    p.channels = 4;
    p.v = g.rgba;
    return p;
}

Glyph scaled(const Glyph& g, double f) {
    const auto w = static_cast<uint32_t>(std::max<long>(1, std::lround(g.width * f)));
    const auto h = static_cast<uint32_t>(std::max<long>(1, std::lround(g.height * f)));
    Glyph out;
    out.width = w;
    out.height = h;
    out.rgba = resampled(rgba_plane(g), w, h, Filter::kLinear).v;
    out.face = as_mask(resampled(as_plane(g.face, g.width, g.height), w, h, Filter::kLinear), 0.5f);
    out.top = static_cast<int>(std::lround(g.top * f));
    out.bottom = static_cast<int>(std::lround(g.bottom * f));
    return out;
}

// The brightness of a premultiplied pixel's colour.
float brightness(const float* p) { return p[3] > 0 ? std::max({p[0], p[1], p[2]}) / p[3] : 0.0f; }

// `src` onto `dst` at (x, y): where it has something brighter than what is
// there, or where nothing is.
void paste(Glyph& dst, const Glyph& src, int x, int y) {
    for (uint32_t sy = 0; sy < src.height; ++sy) {
        const int64_t dy = y + static_cast<int64_t>(sy);
        if (dy < 0 || dy >= dst.height) continue;
        for (uint32_t sx = 0; sx < src.width; ++sx) {
            const int64_t dx = x + static_cast<int64_t>(sx);
            if (dx < 0 || dx >= dst.width) continue;
            const size_t si = size_t{sy} * src.width + sx, di = static_cast<size_t>(dy) * dst.width + dx;
            const float* s = &src.rgba[si * 4];
            float* d = &dst.rgba[di * 4];
            if (s[3] > 0 && (d[3] == 0 || brightness(s) >= brightness(d))) std::copy(s, s + 4, d);
            dst.face[di] |= src.face[si];
        }
    }
}

// `b` after `a`, over `overlap` of its width (W from two V).
Glyph joined(const Glyph& a, const Glyph& b, double overlap) {
    const int dx = static_cast<int>(std::lround(a.width - overlap * b.width));
    Glyph g = blank_glyph(static_cast<uint32_t>(dx) + b.width, std::max(a.height, b.height));
    paste(g, a, 0, 0);
    paste(g, b, dx, 0);
    g.top = a.top;
    g.bottom = a.bottom;
    return g;
}

bool is_space(char32_t c) { return c == U' ' || c == U'\n' || c == U'\r' || c == U'\t' || c == 0x3000; }
bool is_markup(char32_t c) { return c < 0x20 || (c >= 0xE000 && c <= 0xF8FF) || c >= 0xFFF0; }

// ------------------------------------------------------------------ words

// `word` set from the letters (capitals `cap` high): letters `gap` apart
// where they come closest, words `space`; its capitals' top and bottom rows
// (the letters' most common height).
std::optional<Glyph> composed(const Letters& letters, std::u32string_view word, double cap, double gap, double space,
                              double dot_stretch) {
    struct Item {
        Glyph g;
        bool starts_word;
    };
    std::vector<Item> items;
    bool after_space = false;
    for (const char32_t c : word) {
        if (is_space(c)) {
            after_space = !items.empty();
            continue;
        }
        auto g = letters.find(c, cap, dot_stretch);
        if (!g) return std::nullopt;
        items.push_back({std::move(*g), after_space});
        after_space = false;
    }
    if (items.empty()) return std::nullopt;
    int above = 0, below = 0;
    double width = 20;
    std::vector<int> caps;
    for (const Item& it : items) {
        above = std::max(above, it.g.top);
        below = std::max(below, static_cast<int>(it.g.height) - it.g.top);
        width += it.g.width + std::ceil(gap) + 2 + (it.starts_word ? std::ceil(space) + 2 : 0);
        caps.push_back(it.g.cap());
    }
    Glyph out = blank_glyph(static_cast<uint32_t>(width), static_cast<uint32_t>(above + below));
    std::vector<int> right(out.height, -1); // per row: the rightmost face so far
    bool first = true;
    for (const Item& it : items) {
        const Glyph& g = it.g;
        const int oy = above - g.top;
        int x = 0;
        if (!first) {
            const double need = it.starts_word ? space : gap;
            for (uint32_t y = 0; y < g.height; ++y) {
                int left = -1;
                for (uint32_t c = 0; c < g.width && left < 0; ++c) {
                    if (g.face[size_t{y} * g.width + c]) left = static_cast<int>(c);
                }
                if (left >= 0 && right[oy + y] >= 0) {
                    x = std::max(x, static_cast<int>(std::ceil(right[oy + y] + 1 + need - left)));
                }
            }
        }
        first = false;
        paste(out, g, x, oy);
        for (uint32_t y = 0; y < g.height; ++y) {
            for (int c = static_cast<int>(g.width) - 1; c >= 0; --c) {
                if (g.face[size_t{y} * g.width + c]) {
                    right[oy + y] = std::max(right[oy + y], x + c);
                    break;
                }
            }
        }
    }
    const int last = *std::max_element(right.begin(), right.end());
    if (last < 0) return std::nullopt;
    Glyph cut = blank_glyph(static_cast<uint32_t>(last + 1), out.height);
    paste(cut, out, 0, 0);
    cut.top = above;
    cut.bottom = above + median(caps);
    return cut;
}

// Alpha and colour (not premultiplied) of the outside of the faces by
// distance from them, in half pixels.
struct Ring {
    float alpha = 0;
    std::array<float, 3> colour{};
};
constexpr int kRings = 40;

std::vector<Ring> rings(const Rgba& picture, const std::vector<uint8_t>& face) {
    const std::vector<float> d = distance(face, picture.width, picture.height);
    std::vector<double> alpha(kRings), weight(kRings), count(kRings);
    std::vector<std::array<double, 3>> colour(kRings);
    for (size_t i = 0; i < face.size(); ++i) {
        if (face[i]) continue;
        const long b = std::lround(d[i] * 2);
        if (b < 0 || b >= kRings) continue;
        const uint8_t* p = &picture.pixels[i * 4];
        const double a = p[3] / 255.0;
        alpha[b] += a;
        count[b] += 1;
        for (int c = 0; c < 3; ++c) colour[b][c] += a * p[c] / 255.0;
        weight[b] += a;
    }
    std::vector<Ring> out(kRings);
    for (int b = 0; b < kRings; ++b) {
        if (count[b] == 0) {
            if (b > 0) out[b] = out[b - 1];
            continue;
        }
        out[b].alpha = static_cast<float>(alpha[b] / count[b]);
        for (int c = 0; c < 3; ++c) out[b].colour[c] = static_cast<float>(colour[b][c] / std::max(weight[b], 1e-6));
    }
    return out;
}

// How far the glow reaches, whole pixels and one more.
int reach_of(const std::vector<Ring>& rings) {
    double reach = 4;
    for (int b = kRings - 1; b >= 0; --b) {
        if (rings[b].alpha > 0.03f) {
            reach = b * 0.5;
            break;
        }
    }
    return static_cast<int>(std::ceil(reach)) + 1;
}

Rgba to_rgba(const Plane& premultiplied) {
    Rgba out = blank(premultiplied.w, premultiplied.h);
    for (size_t i = 0; i < size_t{out.width} * out.height; ++i) {
        const float* p = &premultiplied.v[i * 4];
        uint8_t* o = &out.pixels[i * 4];
        const float a = std::clamp(p[3], 0.0f, 1.0f);
        o[3] = static_cast<uint8_t>(std::lround(a * 255));
        for (int c = 0; c < 3; ++c) {
            o[c] = a > 0 ? static_cast<uint8_t>(std::lround(std::clamp(p[c] / a, 0.0f, 1.0f) * 255)) : 0;
        }
    }
    return out;
}

// Where a new word of `width` pixels starts in a picture `picture_width`
// wide whose letters spanned `x0` to `x1`, `margin` from its edges.
int placed(Align align, double width, int x0, int x1, int picture_width, int margin, double centre_offset = 0) {
    long x = 0;
    switch (align) {
    case Align::kCentre: x = std::lround((x0 + x1) / 2.0 - width / 2 + centre_offset); break;
    case Align::kLeft: x = x0; break;
    case Align::kRight: x = std::lround(x1 + 1 - width); break;
    }
    const auto w = static_cast<long>(std::lround(width));
    if (w <= picture_width - 2 * margin)
        return static_cast<int>(std::max<long>(margin, std::min<long>(picture_width - margin - w, x)));
    return static_cast<int>(std::floor((picture_width - w) / 2.0));
}

// ------------------------------------------------------------------ colours

constexpr int kDepths = 8; // depths inside a letter, half pixels; the last: deeper

struct Colours {
    uint32_t height = 0;
    std::vector<std::array<float, 3>> inside; // by row, then depth
    std::vector<Ring> outside;
    int top = 0, bottom = 0; // the rows with faces
};

int depth_of(float inside_distance) {
    return std::clamp(static_cast<int>(inside_distance * 2) - 1, 0, kDepths - 1);
}

Colours colours_of(const Rgba& picture, const std::vector<uint8_t>& face) {
    const uint32_t w = picture.width, h = picture.height;
    const std::vector<float> din = distance(inverted(face), w, h);
    Colours out;
    out.height = h;
    out.inside.assign(size_t{h} * kDepths, {});
    std::vector<uint8_t> have(size_t{h} * kDepths);
    std::vector<std::array<std::vector<float>, 3>> samples(kDepths);
    for (uint32_t y = 0; y < h; ++y) {
        for (auto& s : samples) {
            for (auto& c : s) c.clear();
        }
        for (uint32_t x = 0; x < w; ++x) {
            const size_t i = size_t{y} * w + x;
            if (!face[i]) continue;
            const int b = depth_of(din[i]);
            for (int c = 0; c < 3; ++c) samples[b][c].push_back(picture.pixels[i * 4 + c] / 255.0f);
        }
        for (int b = 0; b < kDepths; ++b) {
            if (samples[b][0].empty()) continue;
            for (int c = 0; c < 3; ++c) out.inside[size_t{y} * kDepths + b][c] = median(samples[b][c]);
            have[size_t{y} * kDepths + b] = 1;
        }
    }
    // a depth a row lacks: the row's nearest; a row without faces: the nearest row's
    std::vector<int> rows;
    for (uint32_t y = 0; y < h; ++y) {
        std::vector<int> depths;
        for (int b = 0; b < kDepths; ++b) {
            if (have[size_t{y} * kDepths + b]) depths.push_back(b);
        }
        if (depths.empty()) continue;
        rows.push_back(static_cast<int>(y));
        for (int b = 0; b < kDepths; ++b) {
            if (have[size_t{y} * kDepths + b]) continue;
            // a row near that has it (an edge row has only shallow depths; ours may have deeper there)
            int near = -1;
            for (int dy = 1; dy <= 3 && near < 0; ++dy) {
                for (const int r : {static_cast<int>(y) - dy, static_cast<int>(y) + dy}) {
                    if (near < 0 && r >= 0 && r < static_cast<int>(h) && have[size_t(r) * kDepths + b]) near = r;
                }
            }
            if (near >= 0) {
                out.inside[size_t{y} * kDepths + b] = out.inside[size_t(near) * kDepths + b];
                continue;
            }
            int best = depths[0];
            for (const int d : depths) {
                if (std::abs(d - b) < std::abs(best - b)) best = d;
            }
            out.inside[size_t{y} * kDepths + b] = out.inside[size_t{y} * kDepths + best];
        }
    }
    if (!rows.empty()) {
        for (uint32_t y = 0; y < h; ++y) {
            if (std::binary_search(rows.begin(), rows.end(), static_cast<int>(y))) continue;
            int best = rows[0];
            for (const int r : rows) {
                if (std::abs(r - static_cast<int>(y)) < std::abs(best - static_cast<int>(y))) best = r;
            }
            std::copy_n(&out.inside[size_t(best) * kDepths], kDepths, &out.inside[size_t{y} * kDepths]);
        }
        out.top = rows.front();
        out.bottom = rows.back();
    }
    out.outside = rings(picture, face);
    return out;
}

// The picture of a coverage map (0 to 1) in the colours: each pixel the
// colours of row `row_of` at its depth.
Rgba painted(const Colours& colours, const Plane& coverage, const std::vector<int>& row_of) {
    const uint32_t w = coverage.w, h = coverage.h;
    const std::vector<uint8_t> face = as_mask(coverage, 0.5f);
    const std::vector<float> din = distance(inverted(face), w, h), dout = distance(face, w, h);
    Plane out(w, h, 4);
    for (size_t i = 0; i < face.size(); ++i) {
        const int row = std::clamp(row_of[i], 0, static_cast<int>(colours.height) - 1);
        const auto& fc = colours.inside[size_t(row) * kDepths + depth_of(din[i])];
        const long ob = std::clamp<long>(std::lround(dout[i] * 2), 0, kRings - 1);
        const Ring& ring = colours.outside[ob];
        const float fa = face[i] ? 1.0f : std::clamp(coverage.v[i], 0.0f, 1.0f);
        float* o = &out.v[i * 4];
        for (int c = 0; c < 3; ++c) o[c] = fc[c] * fa + ring.colour[c] * ring.alpha * (1 - fa);
        o[3] = fa + ring.alpha * (1 - fa);
    }
    return to_rgba(out);
}

std::vector<uint8_t> opaque(const Rgba& picture) {
    std::vector<uint8_t> m(size_t{picture.width} * picture.height);
    for (size_t i = 0; i < m.size(); ++i) m[i] = picture.pixels[i * 4 + 3] >= 250;
    return m;
}

// The bands of rows with faces.
std::vector<std::pair<int, int>> line_rows(const std::vector<uint8_t>& face, uint32_t w, uint32_t h) {
    std::vector<std::pair<int, int>> out;
    int start = -1;
    for (uint32_t y = 0; y <= h; ++y) {
        const bool any = y < h && std::any_of(face.begin() + static_cast<ptrdiff_t>(size_t{y} * w),
                                              face.begin() + static_cast<ptrdiff_t>(size_t{y + 1} * w),
                                              [](uint8_t v) { return v != 0; });
        if (any && start < 0) start = static_cast<int>(y);
        if (!any && start >= 0) {
            out.emplace_back(start, static_cast<int>(y) - 1);
            start = -1;
        }
    }
    return out;
}

} // namespace

// ------------------------------------------------------------------ layouts

std::optional<std::map<uint32_t, ShapePicture>> shape_pictures(const std::vector<uint8_t>& lmb) {
    if (lmb.size() < 0x48 || std::memcmp(lmb.data(), "LMB", 4) != 0) return std::nullopt;
    const auto be32 = [&](size_t at) {
        return uint32_t{lmb[at]} << 24 | uint32_t{lmb[at + 1]} << 16 | uint32_t{lmb[at + 2]} << 8 | lmb[at + 3];
    };
    const auto bef = [&](size_t at) {
        const uint32_t u = be32(at);
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    };
    std::map<uint32_t, std::pair<float, float>> atlases;
    std::map<uint32_t, ShapePicture> out;
    std::optional<uint32_t> shape; // the shape whose first graphic comes next
    for (size_t at = 0x40; at + 8 <= lmb.size();) {
        const uint32_t type = be32(at), size = be32(at + 4) * 4;
        const size_t payload = at + 8;
        if (payload + size > lmb.size()) return std::nullopt;
        if (type == 0xFF00) return out;
        if (type == 0xF007 && size >= 4) {
            const uint32_t n = be32(payload);
            if (4 + size_t{n} * 16 > size) return std::nullopt;
            for (uint32_t i = 0; i < n; ++i) {
                const size_t r = payload + 4 + size_t{i} * 16;
                atlases[be32(r)] = {bef(r + 8), bef(r + 12)};
            }
        } else if (type == 0xF022 && size >= 20) {
            shape = be32(payload);
        } else if (type == 0xF024 && shape && size >= 12) {
            const uint32_t atlas = be32(payload), vertices = be32(payload + 4) & 0xFFFF;
            const auto found = atlases.find(atlas);
            if (found == atlases.end() || vertices == 0 || 12 + size_t{vertices} * 16 > size) return std::nullopt;
            float u0 = 1e9f, v0 = 1e9f, u1 = -1e9f, v1 = -1e9f;
            for (uint32_t i = 0; i < vertices; ++i) {
                const size_t v = payload + 12 + size_t{i} * 16;
                u0 = std::min(u0, bef(v + 8));
                u1 = std::max(u1, bef(v + 8));
                v0 = std::min(v0, bef(v + 12));
                v1 = std::max(v1, bef(v + 12));
            }
            const auto [aw, ah] = found->second;
            ShapePicture p;
            p.atlas = atlas;
            p.atlas_width = static_cast<uint32_t>(std::lround(aw));
            p.atlas_height = static_cast<uint32_t>(std::lround(ah));
            const long x0 = std::lround(u0 * aw), y0 = std::lround(v0 * ah), x1 = std::lround(u1 * aw),
                       y1 = std::lround(v1 * ah);
            if (x0 < 0 || y0 < 0 || x1 <= x0 || y1 <= y0 || x1 > aw + 0.5 || y1 > ah + 0.5) return std::nullopt;
            p.rect = {static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(x1 - x0),
                      static_cast<uint32_t>(y1 - y0)};
            out[*shape] = p;
            shape.reset();
        }
        at = payload + size;
    }
    return std::nullopt;
}

// ------------------------------------------------------------------ letters

std::vector<uint8_t> chrome_faces(const Rgba& picture) {
    std::vector<uint8_t> m(size_t{picture.width} * picture.height);
    for (size_t i = 0; i < m.size(); ++i) {
        const uint8_t* p = &picture.pixels[i * 4];
        m[i] = std::max({p[0], p[1], p[2]}) > 24 && p[3] > 128;
    }
    return m;
}

std::optional<std::vector<uint16_t>> letters_of(const Rgba& picture, size_t count) {
    const uint32_t w = picture.width, h = picture.height;
    if (count == 0 || count > 0xFFFF) return std::nullopt;
    const std::vector<uint8_t> face = chrome_faces(picture);
    std::vector<uint8_t> core = face;
    // The faces touch, the cores (eroded deep enough) do not.
    for (int k = 1; k <= 3; ++k) {
        core = eroded(core, w, h);
        std::vector<uint32_t> label;
        const std::vector<Part> found = parts(core, w, h, label, true);
        std::vector<uint32_t> kept;
        for (uint32_t i = 0; i < found.size(); ++i) {
            if (found[i].size >= 20) kept.push_back(i);
        }
        if (kept.size() != count) continue;
        std::stable_sort(kept.begin(), kept.end(), [&](uint32_t a, uint32_t b) {
            return found[a].sum_x / found[a].size < found[b].sum_x / found[b].size;
        });
        // each face pixel: the letter of the nearest core
        std::vector<std::vector<float>> near;
        for (const uint32_t part : kept) {
            std::vector<uint8_t> set(label.size());
            for (size_t i = 0; i < label.size(); ++i) set[i] = label[i] == part + 1;
            near.push_back(distance(set, w, h));
        }
        std::vector<uint16_t> out(face.size());
        for (size_t i = 0; i < face.size(); ++i) {
            if (!face[i]) continue;
            size_t best = 0;
            for (size_t r = 1; r < near.size(); ++r) {
                if (near[r][i] < near[best][i]) best = r;
            }
            out[i] = static_cast<uint16_t>(best + 1);
        }
        return out;
    }
    return std::nullopt;
}

bool Letters::add(const Rgba& picture, std::u32string_view text) {
    std::u32string chars;
    for (const char32_t c : text) {
        if (is_markup(c)) return false;
        if (!is_space(c)) chars += c;
    }
    const auto label = letters_of(picture, chars.size());
    if (!label) return false;
    const uint32_t w = picture.width, h = picture.height;
    std::vector<int> tops, bottoms;
    for (size_t i = 0; i < chars.size(); ++i) {
        int top = -1, bottom = -1;
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                if ((*label)[size_t{y} * w + x] != i + 1) continue;
                if (top < 0) top = static_cast<int>(y);
                bottom = static_cast<int>(y);
                break;
            }
        }
        tops.push_back(top);
        bottoms.push_back(bottom);
    }
    const int top = median(tops), bottom = median(bottoms);
    for (size_t i = 0; i < chars.size(); ++i) {
        std::vector<uint8_t> mine(label->size());
        for (size_t p = 0; p < mine.size(); ++p) mine[p] = (*label)[p] == i + 1;
        // its face and the edge pixel around it that is no other letter's
        std::vector<uint8_t> cut = dilated(mine, w, h);
        uint32_t x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (size_t p = 0; p < cut.size(); ++p) {
            cut[p] = cut[p] && picture.pixels[p * 4 + 3] > 128 && ((*label)[p] == 0 || mine[p]);
            if (!cut[p]) continue;
            const auto x = static_cast<uint32_t>(p % w), y = static_cast<uint32_t>(p / w);
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
        }
        if (x0 > x1) return false;
        Glyph g = blank_glyph(x1 - x0 + 1, y1 - y0 + 1);
        for (uint32_t y = y0; y <= y1; ++y) {
            for (uint32_t x = x0; x <= x1; ++x) {
                const size_t p = size_t{y} * w + x, o = size_t{y - y0} * g.width + (x - x0);
                g.face[o] = mine[p];
                if (!cut[p]) continue;
                const uint8_t* s = &picture.pixels[p * 4];
                const float a = s[3] / 255.0f;
                for (int c = 0; c < 3; ++c) g.rgba[o * 4 + c] = s[c] / 255.0f * a;
                g.rgba[o * 4 + 3] = a;
            }
        }
        g.top = top - static_cast<int>(y0);
        g.bottom = bottom - static_cast<int>(y0);
        glyphs_.emplace(chars[i], std::move(g));
    }
    return true;
}

bool Letters::has(char32_t c) const { return glyphs_.count(c) != 0; }

std::optional<Glyph> Letters::nearest(char32_t c, double cap) const {
    const auto [begin, end] = glyphs_.equal_range(c);
    const Glyph* best = nullptr;
    for (auto it = begin; it != end; ++it) {
        if (!best || std::abs(it->second.cap() - cap) < std::abs(best->cap() - cap)) best = &it->second;
    }
    if (!best) return std::nullopt;
    const double f = cap / std::max(1, best->cap());
    return std::abs(f - 1) < 0.02 ? *best : scaled(*best, f);
}

std::optional<Glyph> Letters::find(char32_t c, double cap, double dot_stretch) const {
    if (has(c)) return nearest(c, cap);
    if (c == U'W') {
        const auto v = nearest(U'V', cap);
        if (!v) return std::nullopt;
        return joined(*v, *v, 0.55);
    }
    if (c != U'Ż') return std::nullopt;
    // Z with the left dot of a Ü over its top bar
    const auto z = nearest(U'Z', cap), u = nearest(U'Ü', cap);
    if (!z || !u || u->top < 2) return std::nullopt;
    std::vector<uint8_t> dots(u->face.size());
    for (size_t i = 0; i < size_t(u->top - 1) * u->width && i < dots.size(); ++i) dots[i] = u->face[i];
    std::vector<uint32_t> label;
    const std::vector<Part> found = parts(dots, u->width, u->height, label, false);
    if (found.empty()) return std::nullopt;
    uint32_t left = 0;
    for (uint32_t i = 1; i < found.size(); ++i) {
        if (found[i].sum_x / found[i].size < found[left].sum_x / found[left].size) left = i;
    }
    uint32_t x0 = u->width, y0 = u->height, x1 = 0, y1 = 0;
    for (size_t i = 0; i < label.size(); ++i) {
        if (label[i] != left + 1) continue;
        const auto x = static_cast<uint32_t>(i % u->width), y = static_cast<uint32_t>(i / u->width);
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
    }
    Glyph dot = blank_glyph(x1 - x0 + 1, y1 - y0 + 1);
    for (uint32_t y = 0; y < dot.height; ++y) {
        for (uint32_t x = 0; x < dot.width; ++x) {
            dot.face[size_t{y} * dot.width + x] = label[size_t{y + y0} * u->width + x + x0] == left + 1;
        }
    }
    const std::vector<uint8_t> around = dilated(dot.face, dot.width, dot.height);
    for (uint32_t y = 0; y < dot.height; ++y) {
        for (uint32_t x = 0; x < dot.width; ++x) {
            if (!around[size_t{y} * dot.width + x]) continue;
            std::copy_n(&u->rgba[(size_t{y + y0} * u->width + x + x0) * 4], 4, &dot.rgba[(size_t{y} * dot.width + x) * 4]);
        }
    }
    if (dot_stretch != 1.0) { // the dot keeps its width when the word is condensed
        const auto w = static_cast<uint32_t>(std::max<long>(1, std::lround(dot.width * dot_stretch)));
        Glyph wide;
        wide.width = w;
        wide.height = dot.height;
        wide.rgba = resampled(rgba_plane(dot), w, dot.height, Filter::kLinear).v;
        wide.face = as_mask(resampled(as_plane(dot.face, dot.width, dot.height), w, dot.height, Filter::kLinear), 0.5f);
        dot = std::move(wide);
    }
    const int gap = u->top - 1 - static_cast<int>(y1); // rows between the dot and the capitals' top
    const int oy = static_cast<int>(dot.height) + gap;
    Glyph g = blank_glyph(z->width, z->height + static_cast<uint32_t>(oy));
    paste(g, *z, 0, oy);
    int c0 = -1, c1 = -1;
    for (int y = z->top; y < z->top + 3 && y < static_cast<int>(z->height); ++y) {
        for (uint32_t x = 0; x < z->width; ++x) {
            if (y < 0 || !z->face[size_t(y) * z->width + x]) continue;
            if (c0 < 0 || static_cast<int>(x) < c0) c0 = static_cast<int>(x);
            c1 = std::max(c1, static_cast<int>(x));
        }
    }
    const double centre = c0 < 0 ? z->width / 2.0 : (c0 + c1) / 2.0;
    int x = static_cast<int>(std::lround(centre - dot.width / 2.0 + 2));
    x = std::max(0, std::min(static_cast<int>(g.width) - static_cast<int>(dot.width), x));
    for (uint32_t y = 0; y < dot.height; ++y) {
        for (uint32_t dx = 0; dx < dot.width; ++dx) {
            const size_t s = size_t{y} * dot.width + dx, d = size_t{y} * g.width + static_cast<uint32_t>(x) + dx;
            if (static_cast<uint32_t>(x) + dx >= g.width) continue;
            if (dot.face[s] || dot.rgba[s * 4 + 3] > 0) std::copy_n(&dot.rgba[s * 4], 4, &g.rgba[d * 4]);
            g.face[d] |= dot.face[s];
        }
    }
    g.top = z->top + oy;
    g.bottom = z->bottom + oy;
    return g;
}

// ------------------------------------------------------------------ words

std::optional<Rgba> chrome_word(const Rgba& english, std::u32string_view word, const Letters& letters, Align align,
                                Fit* fit, double min_condense) {
    const uint32_t W = english.width, H = english.height;
    const std::vector<uint8_t> face = chrome_faces(english);
    std::vector<int> ys;
    int tx0 = static_cast<int>(W), tx1 = -1;
    for (size_t i = 0; i < face.size(); ++i) {
        if (!face[i]) continue;
        ys.push_back(static_cast<int>(i / W));
        tx0 = std::min(tx0, static_cast<int>(i % W));
        tx1 = std::max(tx1, static_cast<int>(i % W));
    }
    if (ys.empty()) return std::nullopt;
    const int ttop = percentile(ys, 1), tbot = percentile(ys, 99);
    const double cap = tbot - ttop;
    if (cap < 4) return std::nullopt;
    const std::vector<Ring> outside = rings(english, face);
    // letters as far apart as the original's, words too; the edge and shadow reach 7 pixels
    const double gap = 2 * cap / 22, space = 18 * cap / 22;
    constexpr int kReach = 7;
    const double room = static_cast<double>(W) - 2 * kReach;
    double condense = 1, s = 1;
    std::optional<Glyph> set;
    for (int round = 0; round < 4; ++round) {
        set = composed(letters, word, cap, gap / condense, space, 1 / condense);
        if (!set) return std::nullopt;
        s = (tbot - ttop) / static_cast<double>(std::max(1, set->cap()));
        // a letter above the capitals (Ż's dot) that would not fit: all smaller
        if (set->top * s > ttop - 2) s = std::min(s, (tbot - 2) / static_cast<double>(std::max(1, set->bottom)));
        double c = std::min(1.0, room / (set->width * s));
        if (c < min_condense) {
            s *= c / min_condense;
            c = min_condense;
        }
        if (std::abs(c - condense) < 0.005) {
            condense = c;
            break;
        }
        condense = round == 3 ? std::min(condense, c) : c;
    }
    const auto w = static_cast<uint32_t>(std::max<long>(1, std::lround(set->width * s * condense)));
    const auto h = static_cast<uint32_t>(std::max<long>(1, std::lround(set->height * s)));
    const Plane pm = resampled(rgba_plane(*set), w, h, Filter::kLinear);
    const std::vector<uint8_t> m =
        as_mask(resampled(as_plane(set->face, set->width, set->height), w, h, Filter::kLinear), 0.5f);
    const int oy = static_cast<int>(std::lround(tbot - set->bottom * s));
    const int ox = placed(align, w, tx0, tx1, static_cast<int>(W), kReach);
    Plane faces(W, H, 4);
    std::vector<uint8_t> mask(size_t{W} * H);
    for (uint32_t y = 0; y < h; ++y) {
        const int64_t ty = oy + static_cast<int64_t>(y);
        if (ty < 0 || ty >= H) continue;
        for (uint32_t x = 0; x < w; ++x) {
            const int64_t tx = ox + static_cast<int64_t>(x);
            if (tx < 0 || tx >= W) continue;
            const size_t t = static_cast<size_t>(ty) * W + static_cast<size_t>(tx);
            mask[t] = m[size_t{y} * w + x];
            std::copy_n(pm.at(x, y), 4, &faces.v[t * 4]);
        }
    }
    // the edge and shadow: by distance from the faces, as the original's; the faces over them
    const std::vector<float> d = distance(mask, W, H);
    Plane out(W, H, 4);
    for (size_t i = 0; i < mask.size(); ++i) {
        const Ring& ring = outside[std::clamp<long>(std::lround(d[i] * 2), 0, kRings - 1)];
        const float a = mask[i] ? 1.0f : ring.alpha;
        const float* f = &faces.v[i * 4];
        float* o = &out.v[i * 4];
        const float under = 1 - std::clamp(f[3], 0.0f, 1.0f);
        for (int c = 0; c < 3; ++c) o[c] = f[c] + ring.colour[c] * a * under;
        o[3] = f[3] + a * under;
    }
    if (fit) *fit = {s, condense};
    return to_rgba(out);
}

std::optional<Rgba> coloured_word(const Rgba& english, std::u32string_view word, const Letters& letters, Fit* fit,
                                  double min_condense) {
    const uint32_t W = english.width, H = english.height;
    const std::vector<uint8_t> face = opaque(english);
    int tx0 = static_cast<int>(W), tx1 = -1;
    for (size_t i = 0; i < face.size(); ++i) {
        if (!face[i]) continue;
        tx0 = std::min(tx0, static_cast<int>(i % W));
        tx1 = std::max(tx1, static_cast<int>(i % W));
    }
    if (tx1 < 0) return std::nullopt;
    const Colours colours = colours_of(english, face);
    const int ttop = colours.top, tbot = colours.bottom, reach = reach_of(colours.outside);
    // the chrome letters' shapes at their own size (capitals 22 high), then enlarged
    constexpr double kCap = 22, kGap = 3.5, kSpace = 18;
    const double room = static_cast<double>(W) - 2 * reach;
    double condense = 1, s = 1;
    std::optional<Glyph> set;
    for (int round = 0; round < 4; ++round) {
        set = composed(letters, word, kCap, kGap / condense, kSpace, 1);
        if (!set) return std::nullopt;
        s = (tbot - ttop) / static_cast<double>(std::max(1, set->cap()));
        double c = std::min(1.0, room / (set->width * s));
        if (c < min_condense) {
            s *= c / min_condense;
            c = min_condense;
        }
        if (std::abs(c - condense) < 0.005) {
            condense = c;
            break;
        }
        condense = c;
    }
    const auto w = static_cast<uint32_t>(std::max<long>(1, std::lround(set->width * s * condense)));
    const auto h = static_cast<uint32_t>(std::max<long>(1, std::lround(set->height * s)));
    // smooth edges: the faces blurred, enlarged, made crisp again
    const Plane up = resampled(blurred(as_plane(set->face, set->width, set->height), 0.6), w, h, Filter::kCubic);
    const int oy = static_cast<int>(std::lround(tbot - set->bottom * s));
    const int ox = placed(Align::kCentre, w, tx0, tx1, static_cast<int>(W), reach);
    Plane coverage(W, H);
    for (uint32_t y = 0; y < h; ++y) {
        const int64_t ty = oy + static_cast<int64_t>(y);
        if (ty < 0 || ty >= H) continue;
        for (uint32_t x = 0; x < w; ++x) {
            const int64_t tx = ox + static_cast<int64_t>(x);
            if (tx < 0 || tx >= W) continue;
            *coverage.at(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty)) =
                std::clamp((*up.at(x, y) - 0.5f) * 2.2f + 0.5f, 0.0f, 1.0f);
        }
    }
    // the original's rows of colour over ours: our capitals' top to bottom onto its
    const double our_top = oy + set->top * s, our_bottom = oy + set->bottom * s;
    std::vector<int> row_of(size_t{W} * H);
    for (uint32_t y = 0; y < H; ++y) {
        const auto row = static_cast<int>(
            std::lround(ttop + (y - our_top) * (tbot - ttop) / std::max(1e-6, our_bottom - our_top)));
        std::fill_n(row_of.begin() + static_cast<ptrdiff_t>(size_t{y} * W), W, row);
    }
    if (fit) *fit = {s * set->cap() / std::max(1, tbot - ttop), condense};
    return painted(colours, coverage, row_of);
}

namespace {

// A line of the font at its size: coverage (its glyphs' white), the row of
// its capitals' top and of its baseline.
struct Line {
    Plane coverage;
    int cap_top = 0, baseline = 0;
};

std::optional<Line> font_line(std::u32string_view text, const LineFont& font, int pad_left) {
    const auto h_glyph = font.metrics.glyphs.find(u'H');
    if (h_glyph == font.metrics.glyphs.end()) return std::nullopt;
    struct Item {
        double x, y;
        font::Glyph box;
    };
    std::vector<Item> items;
    double pen = 0;
    for (const char32_t c : text) {
        if (is_space(c)) {
            pen += font.metrics.size * 0.28;
            continue;
        }
        const auto g = c > 0xFFFF ? font.metrics.glyphs.end() : font.metrics.glyphs.find(static_cast<uint16_t>(c));
        if (g == font.metrics.glyphs.end()) return std::nullopt;
        items.push_back({pen + g->second.placement.left, -g->second.placement.top, g->second.box});
        pen += g->second.placement.advance - font.closer;
    }
    if (items.empty()) return std::nullopt;
    const double cap_top = -h_glyph->second.placement.top;
    double top = cap_top, bottom = -1e9, x0 = 0, x1 = pen;
    for (const Item& it : items) {
        top = std::min(top, it.y);
        bottom = std::max(bottom, it.y + it.box.height);
        x0 = std::min(x0, it.x);
        x1 = std::max(x1, it.x + it.box.width);
    }
    top -= 2;
    bottom += 2;
    x0 -= 2 + pad_left;
    Line line;
    line.coverage = Plane(static_cast<uint32_t>(std::ceil(x1 - x0 + 4)), static_cast<uint32_t>(std::ceil(bottom - top)));
    for (const Item& it : items) {
        const long gx = std::lround(it.x - x0), gy = std::lround(it.y - top);
        for (uint32_t y = 0; y < it.box.height; ++y) {
            for (uint32_t x = 0; x < it.box.width; ++x) {
                const long cx = gx + x, cy = gy + y;
                if (cx < 0 || cy < 0 || cx >= line.coverage.w || cy >= line.coverage.h) continue;
                if (it.box.x + x >= font.texture.width || it.box.y + y >= font.texture.height) continue;
                const uint8_t* p = font.texture.at(it.box.x + x, it.box.y + y);
                const float white = (p[0] + p[1] + p[2]) / (3 * 255.0f) * p[3] / 255.0f;
                float& v = *line.coverage.at(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy));
                v = std::max(v, white);
            }
        }
    }
    line.cap_top = static_cast<int>(std::lround(cap_top - top));
    line.baseline = static_cast<int>(std::lround(-top));
    return line;
}

} // namespace

std::optional<Rgba> coloured_lines(const Rgba& english, const std::vector<std::u32string>& lines, const LineFont& font,
                                   Align align, Fit* fit, double min_condense) {
    const uint32_t W = english.width, H = english.height;
    const std::vector<uint8_t> face = opaque(english);
    const auto bands = line_rows(face, W, H);
    if (bands.empty() || lines.empty() || lines.size() > bands.size()) return std::nullopt;
    int left = static_cast<int>(W), right = -1;
    for (size_t i = 0; i < face.size(); ++i) {
        if (!face[i]) continue;
        left = std::min(left, static_cast<int>(i % W));
        right = std::max(right, static_cast<int>(i % W));
    }
    const Colours colours = colours_of(english, face);
    const int reach = reach_of(colours.outside);
    // Each line at four times the font's size: upright, heavier, its ink's columns.
    constexpr int k = 4;
    struct Drawn {
        Plane big;
        int x0 = 0, x1 = 0; // its ink's columns, big
        Line line;
        double s = 1;
        int t0 = 0, t1 = 0;
    };
    std::vector<Drawn> drawn;
    for (size_t i = 0; i < lines.size(); ++i) {
        const int pad = static_cast<int>(std::ceil(font.slant * 64)) + 2;
        auto line = font_line(lines[i], font, pad);
        if (!line) return std::nullopt;
        Drawn d;
        d.t0 = bands[std::min(i, bands.size() - 1)].first;
        d.t1 = bands[std::min(i, bands.size() - 1)].second;
        d.s = (d.t1 - d.t0) / static_cast<double>(std::max(1, line->baseline - line->cap_top));
        const Plane hi = resampled(line->coverage, line->coverage.w * k, line->coverage.h * k, Filter::kCubic);
        std::vector<uint8_t> ink(hi.v.size());
        for (uint32_t y = 0; y < hi.h; ++y) {
            const auto shift = static_cast<long>(std::lround(font.slant * (line->baseline * k - static_cast<double>(y))));
            for (uint32_t x = 0; x < hi.w; ++x) {
                const long from = static_cast<long>(x) + shift;
                ink[size_t{y} * hi.w + x] = from >= 0 && from < hi.w && *hi.at(static_cast<uint32_t>(from), y) > 0.5f;
            }
        }
        // wider: each row's ink stretched both ways
        const auto across = static_cast<long>(std::lround(font.wider * k));
        if (across > 0) {
            std::vector<uint8_t> wide(ink.size());
            for (uint32_t y = 0; y < hi.h; ++y) {
                const uint8_t* row = &ink[size_t{y} * hi.w];
                uint8_t* out = &wide[size_t{y} * hi.w];
                long last = -1000000; // the last ink column so far
                for (long x = 0; x < static_cast<long>(hi.w); ++x) {
                    if (row[x]) last = x;
                    if (x - last <= across) out[x] = 1;
                }
                last = 1000000;
                for (long x = static_cast<long>(hi.w) - 1; x >= 0; --x) {
                    if (row[x]) last = x;
                    if (last - x <= across) out[x] = 1;
                }
            }
            ink = std::move(wide);
        }
        const std::vector<float> dist = distance(ink, hi.w, hi.h);
        d.big = Plane(hi.w, hi.h);
        d.x0 = static_cast<int>(hi.w);
        d.x1 = -1;
        for (size_t p = 0; p < dist.size(); ++p) {
            if (dist[p] > font.heavier * k) continue;
            d.big.v[p] = 1;
            d.x0 = std::min(d.x0, static_cast<int>(p % hi.w));
            d.x1 = std::max(d.x1, static_cast<int>(p % hi.w));
        }
        if (d.x1 < 0) return std::nullopt;
        d.line = std::move(*line);
        drawn.push_back(std::move(d));
    }
    // one width for all lines: the widest fits
    double widest = 0;
    for (const Drawn& d : drawn) widest = std::max(widest, (d.x1 - d.x0 + 1) / static_cast<double>(k) * d.s);
    const double room = static_cast<double>(W) - 2 * reach;
    double condense = std::min(1.0, room / widest), shrink = 1;
    if (condense < min_condense) {
        shrink = condense / min_condense;
        condense = min_condense;
    }
    Plane coverage(W, H);
    std::vector<int> row_of(size_t{W} * H);
    for (size_t li = 0; li < drawn.size(); ++li) {
        const Drawn& d = drawn[li];
        const double s = d.s * shrink;
        // the ink's columns and one of the font's pixels on each side
        const int c0 = std::max(0, d.x0 - k), c1 = std::min(static_cast<int>(d.big.w) - 1, d.x1 + k);
        Plane cut(static_cast<uint32_t>(c1 - c0 + 1), d.big.h);
        for (uint32_t y = 0; y < d.big.h; ++y) {
            std::copy_n(d.big.at(static_cast<uint32_t>(c0), y), cut.w, cut.at(0, y));
        }
        const auto w = static_cast<uint32_t>(std::max<long>(1, std::lround(cut.w / static_cast<double>(k) * s * condense)));
        const auto h = static_cast<uint32_t>(std::max<long>(1, std::lround(cut.h / static_cast<double>(k) * s)));
        const Plane small = resampled(cut, w, h, Filter::kArea);
        const double margin = (d.x0 - c0) / static_cast<double>(k) * s * condense;
        const double ink = (d.x1 - d.x0 + 1) / static_cast<double>(k) * s * condense;
        long ox = 0;
        switch (align) {
        case Align::kCentre: ox = std::lround((left + right + 1) / 2.0 - ink / 2 - margin); break;
        case Align::kLeft: ox = std::lround(left - margin); break;
        case Align::kRight: ox = std::lround(right + 1 - ink - margin); break;
        }
        ox = std::max<long>(reach - 2 - static_cast<long>(std::lround(margin)),
                            std::min<long>(static_cast<long>(W) - reach + 2 - static_cast<long>(w), ox));
        const long oy = std::lround(d.t1 - d.line.baseline * s);
        for (uint32_t y = 0; y < h; ++y) {
            const long ty = oy + static_cast<long>(y);
            if (ty < 0 || ty >= H) continue;
            for (uint32_t x = 0; x < w; ++x) {
                const long tx = ox + static_cast<long>(x);
                if (tx < 0 || tx >= W) continue;
                float& v = *coverage.at(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty));
                v = std::max(v, std::clamp(*small.at(x, y), 0.0f, 1.0f));
            }
        }
        // its colours: the original line's rows over ours, on the rows nearer it than another line
        const double our_top = oy + d.line.cap_top * s, our_bottom = oy + d.line.baseline * s;
        const int lo = li == 0 ? 0 : static_cast<int>(std::ceil((bands[li - 1].second + bands[li].first) / 2.0));
        const int hi = li + 1 == drawn.size() ? static_cast<int>(H)
                                               : static_cast<int>(std::ceil((bands[li].second + bands[li + 1].first) / 2.0));
        for (int y = lo; y < hi; ++y) {
            const auto row = static_cast<int>(
                std::lround(d.t0 + (y - our_top) * (d.t1 - d.t0) / std::max(1e-6, our_bottom - our_top)));
            std::fill_n(row_of.begin() + static_cast<ptrdiff_t>(size_t(y) * W), W, std::clamp(row, d.t0, d.t1));
        }
    }
    if (fit) *fit = {shrink, condense};
    return painted(colours, coverage, row_of);
}

std::vector<std::u32string> two_lines(std::u32string_view words) {
    std::vector<std::u32string> list;
    std::u32string word;
    for (const char32_t c : words) {
        if (is_space(c)) {
            if (!word.empty()) list.push_back(std::move(word));
            word.clear();
        } else {
            word += c;
        }
    }
    if (!word.empty()) list.push_back(std::move(word));
    if (list.size() < 2) return list;
    const auto join = [&](size_t from, size_t to) {
        std::u32string line;
        for (size_t i = from; i < to; ++i) line += (i > from ? U" " : U"") + list[i];
        return line;
    };
    size_t best = 0;
    size_t best_longest = 0;
    for (size_t split = 1; split < list.size(); ++split) {
        if (list[split - 1].size() == 1) continue; // a line does not end in a word of one letter
        const size_t longest = std::max(join(0, split).size(), join(split, list.size()).size());
        if (best == 0 || longest < best_longest) {
            best = split;
            best_longest = longest;
        }
    }
    if (best == 0) return {join(0, list.size())};
    return {join(0, best), join(best, list.size())};
}

// ------------------------------------------------------------------ texts

std::u32string utf32(std::string_view utf8) {
    std::u32string out;
    for (size_t i = 0; i < utf8.size();) {
        const auto b = static_cast<uint8_t>(utf8[i]);
        const int n = b < 0x80 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
        char32_t c = n == 1 ? b : b & (0x3F >> (n - 1));
        for (int k = 1; k < n && i + k < utf8.size(); ++k) c = c << 6 | (static_cast<uint8_t>(utf8[i + k]) & 0x3F);
        out += c;
        i += n;
    }
    return out;
}

namespace {

// Latin-1 and Latin Extended-A small letters <-> capitals.
char32_t to_upper(char32_t c) {
    if ((c >= U'a' && c <= U'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 0x20;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c & ~char32_t{1};
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return c % 2 == 0 ? c - 1 : c;
    return c;
}

char32_t to_lower(char32_t c) {
    if ((c >= U'A' && c <= U'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 0x20;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return c % 2 == 1 ? c + 1 : c;
    return c;
}

} // namespace

std::u32string upper(std::u32string_view text) {
    std::u32string out(text);
    for (char32_t& c : out) c = to_upper(c);
    return out;
}

std::u32string capitalised(std::u32string_view text) {
    std::u32string out(text);
    bool first = true;
    for (char32_t& c : out) {
        const char32_t up = to_upper(c), low = to_lower(c);
        const bool letter = up != low;
        c = first && letter ? up : low;
        if (letter) first = false;
    }
    return out;
}

size_t letter_count(std::u32string_view text) {
    return static_cast<size_t>(
        std::count_if(text.begin(), text.end(), [](char32_t c) { return !is_space(c) && !is_markup(c); }));
}

} // namespace cafe::title::lettering
