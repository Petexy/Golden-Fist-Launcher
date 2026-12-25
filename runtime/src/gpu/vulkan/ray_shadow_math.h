#pragma once

// The parts of the ray traced shadows (ray_shadows.cpp) that need no GPU.

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace cafe::gpu::vk::ray {

// ------------------------------------------------------------- triangles

// The triangles of a list, strip or fan of 32-bit indices (0xFFFFFFFF starts
// a strip or fan again where `restart`), as Vulkan makes them: every second
// one of a strip turned round, so that all keep the strip's winding. Those
// with two corners alike, which cover nothing, left out.
enum class Topology { kList, kStrip, kFan };
inline std::vector<uint32_t> triangles(const std::vector<uint32_t>& in, Topology topology, bool restart) {
    std::vector<uint32_t> out;
    out.reserve(topology == Topology::kList ? in.size() : in.size() * 3);
    const auto add = [&](uint32_t a, uint32_t b, uint32_t c) {
        if (a != b && b != c && a != c) out.insert(out.end(), {a, b, c});
    };
    if (topology == Topology::kList) {
        for (size_t i = 0; i + 2 < in.size(); i += 3) add(in[i], in[i + 1], in[i + 2]);
        return out;
    }
    for (size_t start = 0; start < in.size();) {
        size_t end = start;
        while (end < in.size() && !(restart && in[end] == 0xFFFFFFFFu)) ++end;
        for (size_t i = start; i + 2 < end; ++i) {
            if (topology == Topology::kFan) add(in[i + 1], in[i + 2], in[start]);
            else if ((i - start) % 2 == 0) add(in[i], in[i + 1], in[i + 2]);
            else add(in[i + 1], in[i], in[i + 2]);
        }
        start = end + 1;
    }
    return out;
}

// A hash of contents, eight bytes a step (the vertices of every stage caster, every frame).
inline uint64_t hash(const void* data, size_t size, uint64_t h = 0x9E3779B97F4A7C15ull) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t lane[4] = {h, h ^ 0xBF58476D1CE4E5B9ull, h ^ 0x94D049BB133111EBull, ~h};
    const auto step = [](uint64_t& x, uint64_t v) {
        x = (x ^ v) * 0x9FB21C651E98DF25ull;
        x ^= x >> 32;
    };
    size_t i = 0;
    for (; i + 32 <= size; i += 32) {
        uint64_t v[4];
        std::memcpy(v, p + i, 32);
        for (int k = 0; k < 4; ++k) step(lane[k], v[k]);
    }
    for (; i < size; i += 8) {
        uint64_t v = 0;
        std::memcpy(&v, p + i, size - i < 8 ? size - i : 8);
        step(lane[0], v + 1);
    }
    uint64_t x = size;
    for (const uint64_t l : lane) step(x, l);
    return x;
}

inline float half(uint16_t h) {
    const int exponent = (h >> 10) & 31, fraction = h & 1023;
    const float v = exponent == 0 ? std::ldexp(static_cast<float>(fraction), -24)
                                  : std::ldexp(static_cast<float>(fraction + 1024), exponent - 25);
    return h & 0x8000 ? -v : v; // (infinity and NaN: large)
}

// Where a texture's alpha lets the light through: the least and the most of
// it in each block of 8 x 8 texels, and over the ones a filtered read at
// their edge takes in.
struct AlphaBlocks {
    uint32_t width = 0, height = 0, across = 0, down = 0;
    std::vector<uint8_t> least, most;

    // `alpha`: rows `row` bytes apart.
    static AlphaBlocks of(const uint8_t* alpha, uint32_t width, uint32_t height, uint32_t row) {
        AlphaBlocks b;
        b.width = width;
        b.height = height;
        b.across = (width + 7) / 8;
        b.down = (height + 7) / 8;
        b.least.assign(size_t{b.across} * b.down, 255);
        b.most.assign(size_t{b.across} * b.down, 0);
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                const uint8_t a = alpha[size_t{y} * row + x];
                uint8_t& lo = b.least[size_t{y / 8} * b.across + x / 8];
                uint8_t& hi = b.most[size_t{y / 8} * b.across + x / 8];
                lo = std::min(lo, a);
                hi = std::max(hi, a);
            }
        }
        return b;
    }

    // What a triangle with these corners (in the texture's 0 to 1, u and v in
    // turn) can meet: 1 only alpha of `limit` and more, -1 only less, 0 both.
    // From the box round it, so 0 for some that are 1 or -1. `wrap`: as
    // latte::RayCaster's, by axis.
    int triangle(const float uv[6], uint32_t wrap_u, uint32_t wrap_v, float limit) const {
        uint32_t from[2], count[2];
        const uint32_t sizes[2] = {width, height}, wraps[2] = {wrap_u, wrap_v};
        for (int axis = 0; axis < 2; ++axis) {
            const float n = static_cast<float>(sizes[axis]);
            const float lo = std::min({uv[axis], uv[2 + axis], uv[4 + axis]}) * n, hi = std::max({uv[axis], uv[2 + axis], uv[4 + axis]}) * n;
            if (!(std::abs(lo) < 1e6f && std::abs(hi) < 1e6f)) return 0;
            int64_t a = static_cast<int64_t>(std::floor(lo - 0.51f)), b = static_cast<int64_t>(std::floor(hi + 0.51f));
            const int64_t size = sizes[axis];
            if (wraps[axis] == 2) {
                a = std::clamp<int64_t>(a, 0, size - 1);
                b = std::clamp<int64_t>(b, 0, size - 1);
            } else if (b - a >= size || wraps[axis] == 1) { // (a mirrored one: all of it)
                a = 0;
                b = size - 1;
            } else {
                const int64_t turns = a >= 0 ? a / size : -((-a + size - 1) / size);
                a -= turns * size;
                b -= turns * size; // (may pass the end once)
            }
            const uint32_t blocks = (sizes[axis] + 7) / 8;
            from[axis] = static_cast<uint32_t>(a / 8);
            const uint32_t last = b < size ? static_cast<uint32_t>(b / 8) : blocks + static_cast<uint32_t>((b - size) / 8);
            count[axis] = std::min(last - from[axis] + 1, blocks);
        }
        bool some = false, none = false;
        for (uint32_t y = 0; y < count[1]; ++y) {
            for (uint32_t x = 0; x < count[0]; ++x) {
                const size_t at = size_t{(from[1] + y) % down} * across + (from[0] + x) % across;
                some = some || static_cast<float>(most[at]) >= limit * 255.0f;
                none = none || static_cast<float>(least[at]) < limit * 255.0f;
                if (some && none) return 0;
            }
        }
        return none ? -1 : 1;
    }
};

// --------------------------------------------------------------- the map

// Row vectors as the title has them: a point's place in the map's clip
// space is (p, 1) x M, m[4 * row + column].
using Matrix = std::array<float, 16>;

// The map turned round: from its coordinates to the world, the way the light
// goes, and the depth per world unit along it. The map is a perspective one
// turned with the camera, but its light is a direction: x, y and w stay the
// same along it. ok false for a matrix that is not such a map.
struct Map {
    bool ok = false;
    float back[3][4] = {}; // clip x back[0] + clip y back[1] + back[2]: a point (homogeneous) of the front plane, z = 0, w = 1
    float light[3] = {};
    float depth_step = 0;  // clip z per world unit along the light
};

inline bool inverse(const Matrix& m, double out[16]) {
    double a[4][8];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) a[r][c] = m[4 * r + c], a[r][4 + c] = r == c;
    }
    for (int c = 0; c < 4; ++c) {
        int best = c;
        for (int r = c + 1; r < 4; ++r) {
            if (std::abs(a[r][c]) > std::abs(a[best][c])) best = r;
        }
        if (!(std::abs(a[best][c]) > 1e-12)) return false;
        for (int k = 0; k < 8; ++k) std::swap(a[c][k], a[best][k]);
        const double d = a[c][c];
        for (double& v : a[c]) v /= d;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
        }
    }
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) out[4 * r + c] = a[r][4 + c];
    }
    return true;
}

inline Map map_of(const Matrix& m) {
    Map map;
    double back[16];
    for (const float v : m) {
        if (!std::isfinite(v)) return map;
    }
    if (!inverse(m, back)) return map;
    for (int c = 0; c < 4; ++c) {
        map.back[0][c] = static_cast<float>(back[c]);
        map.back[1][c] = static_cast<float>(back[4 + c]);
        map.back[2][c] = static_cast<float>(back[12 + c]);
    }
    // Clip z alone, taken back: the direction along which only the depth changes.
    double l[4] = {back[8], back[9], back[10], back[11]};
    const double length = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
    // (A light with a place would have a w there.)
    if (!(length > 0) || std::abs(l[3]) > 1e-6 * length) return map;
    for (int i = 0; i < 3; ++i) map.light[i] = static_cast<float>(l[i] / length);
    map.depth_step = static_cast<float>(1.0 / length);
    map.ok = true;
    return map;
}

// Whether a triangle that a ray along the light meets from its front (Vulkan
// without VK_GEOMETRY_INSTANCE_TRIANGLE_FLIP_FACING: (b - a) x (c - a) points
// back at where the ray starts) is the front of
// it in the map's picture, for a mesh placed by `world`: `up` the viewport
// has y going up (its height negative), `counter_clockwise` its front face.
// Facing is taken before the placing, so a mirroring one turns it.
inline bool ray_front_is_front(const Matrix& m, const Matrix& world, bool up, bool counter_clockwise) {
    const Map map = map_of(m);
    // a x b = against the light: met from the front.
    const double l[3] = {map.light[0], map.light[1], map.light[2]};
    const double other[3] = {std::abs(l[0]) < 0.5 ? 1.0 : 0.0, std::abs(l[0]) < 0.5 ? 0.0 : 1.0, 0.0};
    const auto cross = [](const double* p, const double* q, double* r) {
        r[0] = p[1] * q[2] - p[2] * q[1];
        r[1] = p[2] * q[0] - p[0] * q[2];
        r[2] = p[0] * q[1] - p[1] * q[0];
    };
    double a[3], b[3];
    cross(other, l, a);
    cross(a, l, b);
    const double w0 = map.back[2][3];
    const double from[3] = {map.back[2][0] / w0, map.back[2][1] / w0, map.back[2][2] / w0};
    double x[3], y[3];
    for (int i = 0; i < 3; ++i) {
        double c[4] = {};
        for (int k = 0; k < 4; ++k) {
            for (int j = 0; j < 3; ++j) c[k] += (from[j] + (i == 1 ? a[j] : i == 2 ? b[j] : 0.0)) * m[4 * j + k];
            c[k] += m[12 + k];
        }
        x[i] = c[0] / c[3];
        y[i] = (up ? -1.0 : 1.0) * c[1] / c[3];
    }
    double area = 0;
    for (int i = 0; i < 3; ++i) area -= 0.5 * (x[i] * y[(i + 1) % 3] - x[(i + 1) % 3] * y[i]);
    const float* v = world.data();
    const double turned = double(v[0]) * (double(v[5]) * v[10] - double(v[6]) * v[9]) -
                          double(v[1]) * (double(v[4]) * v[10] - double(v[6]) * v[8]) +
                          double(v[2]) * (double(v[4]) * v[9] - double(v[5]) * v[8]);
    return ((area > 0) == counter_clockwise) != (turned < 0);
}

// ---------------------------------------------------------------- memory

// Whether what was built is this pass's. A pass is a frame's picture or an
// extra frame's; what a former one built names memory of the title's that may
// be gone (a fight's, given back in the menus after it), however good the
// structures themselves still are.
struct ThisPass {
    uint64_t pass = 1, built = 0;
    void next() { ++pass; }
    void done() { built = pass; }
    void forget() { built = 0; }
    bool there() const { return built == pass; }
};

// Pieces of blocks of one size, the first place that fits.
class Pieces {
public:
    struct Piece {
        uint32_t block = UINT32_MAX;
        uint64_t offset = 0, size = 0;
        bool valid() const { return block != UINT32_MAX; }
    };
    explicit Pieces(uint64_t alignment = 256) : alignment_(alignment) {}
    // A place in a block there is, or an invalid piece (then add_block).
    Piece take(uint64_t size) {
        size = (std::max<uint64_t>(size, 1) + alignment_ - 1) / alignment_ * alignment_;
        for (uint32_t b = 0; b < free_.size(); ++b) {
            for (auto it = free_[b].begin(); it != free_[b].end(); ++it) {
                if (it->second < size) continue;
                const uint64_t at = it->first, left = it->second - size;
                free_[b].erase(it);
                if (left != 0) free_[b][at + size] = left;
                used_ += size;
                return {b, at, size};
            }
        }
        return {};
    }
    uint32_t add_block(uint64_t size) {
        free_.push_back({{0, size / alignment_ * alignment_}});
        return static_cast<uint32_t>(free_.size() - 1);
    }
    void give(const Piece& p) {
        if (!p.valid()) return;
        used_ -= p.size;
        auto& f = free_[p.block];
        auto it = f.emplace(p.offset, p.size).first;
        if (const auto next = std::next(it); next != f.end() && it->first + it->second == next->first) {
            it->second += next->second;
            f.erase(next);
        }
        if (it != f.begin()) {
            if (const auto before = std::prev(it); before->first + before->second == it->first) {
                before->second += it->second;
                f.erase(it);
            }
        }
    }
    uint64_t used() const { return used_; }

private:
    uint64_t alignment_, used_ = 0;
    std::vector<std::map<uint64_t, uint64_t>> free_; // by block: offset -> size
};

} // namespace cafe::gpu::vk::ray
