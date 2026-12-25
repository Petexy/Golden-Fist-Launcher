// The part of room_tracer.h that needs no card.

#include "gpu/vulkan/room_tracer.h"

#include "gpu/vulkan/room_tracer_shaders.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace cafe::gpu::vk {
namespace {

constexpr uint32_t kMostPoints = 1u << 25; // (some 1.6 GiB while it works: nothing a stage needs)
constexpr uint32_t kMostSteps = 2000;

bool numbers(const float* v, size_t n) {
    return std::all_of(v, v + n, [](float x) { return std::fabs(x) < 1e12f; }); // (the sun stands 10 km off: its light at a metre is a large number)
}

// Whether a triangle has light at its corners alone for being so far off.
bool corners_alone(const RoomPoints& want, const float* const p[3]) {
    float away = 0;
    for (int a = 0; a < 3; ++a) {
        const float d = std::clamp(want.middle[a], std::min({p[0][a], p[1][a], p[2][a]}), std::max({p[0][a], p[1][a], p[2][a]})) - want.middle[a];
        away += d * d;
    }
    return std::sqrt(away) >= want.corners;
}

} // namespace

uint32_t light_word(const float* c) {
    const float most = std::max({c[0], c[1], c[2]});
    if (!(most > 0)) return 0;
    const int e = std::clamp(static_cast<int>(std::floor(std::log2(most))) + 16, 0, 31);
    const float step = std::exp2(static_cast<float>(e - 24));
    const auto part = [&](float v) { return std::min(static_cast<uint32_t>(std::max(v, 0.0f) / step + 0.5f), 511u); };
    return part(c[0]) | part(c[1]) << 9 | part(c[2]) << 18 | static_cast<uint32_t>(e) << 27;
}

bool scene_sound(const RoomScene& s, std::string& why) {
    const auto no = [&](const char* what) {
        why = what;
        return false;
    };
    if (s.vertices.empty() || s.triangles.empty() || s.materials.empty() || s.lamps.empty() || s.bulbs.size() < 4 || s.bulbs.size() % 4 != 0) return no("a table is empty");
    if (s.vertices.size() > 1u << 24 || s.triangles.size() > 1u << 24 || s.materials.size() > 1u << 20 || s.bulbs.size() > 1u << 16) return no("a table is too large");
    if (s.lamps.size() > 254) return no("too many lamps");
    if (s.triangles.size() * s.lamps.size() > 1u << 27) return no("too many triangles for so many lamps");
    if (s.pictures.size() > tracer_text::kPictures) return no("too many pictures");
    if (s.bursts.size() > 8) return no("too many bursts");
    if (s.beams.size() > 8) return no("too many beams");
    if (!s.drawn.empty() && s.drawn.size() != s.materials.size()) return no("the title's draws");
    if (uint64_t{s.room_solid} + s.room_cut + s.glow_solid + s.glow_cut != s.triangles.size() || s.room_solid + uint64_t{s.room_cut} == 0) return no("the triangles' order");
    static_assert(sizeof(RoomScene::Vertex) == 18 * 4 && sizeof(RoomLight::Lamp) == 40 * 4);
    if (!numbers(s.vertices[0].place, s.vertices.size() * 18) || !numbers(s.lamps[0].place, s.lamps.size() * 40) || !numbers(s.bulbs.data(), s.bulbs.size())) return no("a number");
    for (const RoomLight::Lamp& l : s.lamps) {
        if (!(l.cones >= 1 && l.cones <= 4)) return no("a lamp's cones");
    }
    for (const auto& t : s.triangles) {
        if (t.corner[0] >= s.vertices.size() || t.corner[1] >= s.vertices.size() || t.corner[2] >= s.vertices.size() || t.material >= s.materials.size()) return no("a triangle");
    }
    for (const auto& m : s.materials) {
        const auto picture_ok = [&](int32_t p, int32_t wrap) { return p >= -1 && p < static_cast<int64_t>(s.pictures.size()) && wrap >= 0 && wrap < 9; };
        if (!picture_ok(m.mesh.picture, m.mesh.picture_wrap)) return no("a material's picture");
        const float all[] = {m.mesh.limit, m.mesh.alpha, m.mesh.glow};
        if (!numbers(all, 3) || !numbers(m.throws, 3)) return no("a material's number");
    }
    for (const RoomLight::Picture& p : s.pictures) {
        if (p.width == 0 || p.height == 0 || p.width > 8192 || p.height > 8192 || p.pixels.size() != size_t{p.width} * p.height * 4) return no("a picture");
    }
    for (const auto& b : s.bursts) {
        // (No points: the light of faces that shine in a changing colour.)
        const bool faces = std::any_of(s.pulses.begin(), s.pulses.end(), [&](const RoomLight::Pulse& p) { return &b == s.bursts.data() + p.burst; });
        if (b.points.empty() != faces || b.points.size() % 4 != 0 || !numbers(b.points.data(), b.points.size()) || !(b.seen >= 0 && b.seen <= 1) || !(b.from >= 0 && b.from < 1e7f)) return no("a burst");
    }
    const uint64_t cells = uint64_t{s.air.count[0]} * s.air.count[1] * s.air.count[2];
    if (s.air.count[0] < 2 || s.air.count[1] < 2 || s.air.count[2] < 2 || s.air.count[0] > 4096 || s.air.count[1] > 4096 || s.air.count[2] > 4096 || cells > 1u << 20 ||
        cells * s.lamps.size() > 1u << 27 || !numbers(s.air.at, 3) || !numbers(s.air.step, 3) || !(s.air.step[0] > 0) || !(s.air.step[1] > 0) || !(s.air.step[2] > 0)) {
        return no("the air's points");
    }
    if (!numbers(s.night, 3) || !numbers(s.sky_low, 3) || !numbers(&s.sky_colour, 1)) return no("the night");
    return true;
}

bool lay_points(const RoomScene& s, const RoomPoints& want, const std::vector<uint8_t>& finer, std::vector<RoomGrid>& grids, uint32_t& count) {
    grids.assign(s.triangles.size(), {});
    uint64_t all = 0;
    for (size_t i = 0; i < s.triangles.size(); ++i) {
        const RoomLight::Mesh& m = s.materials[s.triangles[i].material].mesh;
        if ((m.flags & (RoomLight::kSky | RoomLight::kShines)) != 0) continue;
        const float* p[3];
        for (int k = 0; k < 3; ++k) p[k] = s.vertices[s.triangles[i].corner[k]].place;
        float side[3]; // opposite corner k
        for (int k = 0; k < 3; ++k) {
            const float *a = p[(k + 1) % 3], *b = p[(k + 2) % 3];
            side[k] = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        }
        // It starts at the corner that faces the longest side.
        const uint32_t c = side[0] >= side[1] && side[0] >= side[2] ? 0 : side[1] >= side[2] ? 1 : 2;
        bool inside = true;
        float away = 0;
        for (int a = 0; a < 3; ++a) {
            const float low = std::min({p[0][a], p[1][a], p[2][a]}), high = std::max({p[0][a], p[1][a], p[2][a]});
            inside = inside && low > want.low[a] && high < want.high[a];
            const float d = std::clamp(want.middle[a], low, high) - want.middle[a];
            away += d * d;
        }
        float step = corners_alone(want, p) ? 1e9f : !inside ? want.far_step : std::sqrt(away) < want.near ? want.step : want.step * 2.5f;
        if (!finer.empty() && finer[i] != 0) step /= want.finer;
        const auto steps = [&](float length) { return static_cast<uint32_t>(std::clamp(std::ceil(length / step - 1e-3f), 1.0f, static_cast<float>(kMostSteps))); };
        const uint32_t u = steps(side[(c + 2) % 3]), v = steps(side[(c + 1) % 3]);
        const bool both = (m.flags >> RoomLight::kCullShift & 3) == 0 || (m.flags & (RoomLight::kThin | RoomLight::kCloth)) != 0;
        grids[i].first = static_cast<uint32_t>(all);
        grids[i].steps = u | v << 16;
        grids[i].start = c | (both ? 4u : 0u);
        all += (uint64_t{u} + 1) * (v + 1) * (both ? 2 : 1);
        if (all > kMostPoints) return false;
    }
    count = static_cast<uint32_t>(all);
    return all != 0;
}

bool first_lamp_everywhere(const RoomScene& scene) {
    constexpr float kHouse = 5000; // mm
    return scene.sun || (scene.outdoors && !scene.lamps.empty() && scene.lamps[0].radius > kHouse);
}

bool hands_light_on(const RoomScene::Material& material) {
    return (material.mesh.flags & (RoomLight::kThin | RoomLight::kLampPart)) == RoomLight::kThin;
}

void choose_lamps(uint32_t lamps, std::vector<float>& reached, std::vector<uint32_t>& listed, std::vector<float>& shares, std::vector<float>& sums) {
    const size_t n = reached.size() / lamps;
    listed.assign(n * 2, UINT32_MAX);
    shares.assign(n * 8, 0.0f);
    sums.assign(n, 0.0f);
    std::vector<uint32_t> order(lamps);
    for (size_t t = 0; t < n; ++t) {
        float* const e = &reached[t * lamps];
        float sum = 0;
        for (uint32_t l = 0; l < lamps; ++l) sum += e[l];
        sums[t] = sum;
        if (!(sum > 0)) continue;
        uint32_t some = 0;
        for (uint32_t l = 0; l < lamps; ++l) {
            if (e[l] > 0.01f * sum && e[l] > 1e-4f) order[some++] = l;
        }
        const uint32_t kept = std::min(some, 8u);
        std::partial_sort(order.begin(), order.begin() + kept, order.begin() + some, [&](uint32_t a, uint32_t b) { return e[a] != e[b] ? e[a] > e[b] : a < b; });
        for (uint32_t k = 0; k < kept; ++k) {
            const uint32_t shift = 8 * (k & 3);
            listed[t * 2 + (k >> 2)] = (listed[t * 2 + (k >> 2)] & ~(255u << shift)) | order[k] << shift;
            shares[t * 8 + k] = e[order[k]] / sum;
            e[order[k]] = 0;
        }
    }
}

void join_corners(const RoomScene& scene, const RoomPoints& points, const std::vector<RoomGrid>& grids, std::vector<uint32_t>& rest) {
    struct Corner {
        float place[3];
        uint32_t side, point;
        const float* normal;
    };
    std::vector<Corner> all;
    for (size_t t = 0; t < grids.size(); ++t) {
        const RoomGrid& g = grids[t];
        if (g.steps != (1u | 1u << 16)) continue;
        const float* p[3];
        for (int k = 0; k < 3; ++k) p[k] = scene.vertices[scene.triangles[t].corner[k]].place;
        if (!corners_alone(points, p)) continue; // (a small one near by, whose points lie as close as all others')
        for (uint32_t side = 0; side < ((g.start & 4) != 0 ? 2u : 1u); ++side) {
            for (uint32_t k = 0; k < 3; ++k) {
                const RoomScene::Vertex& v = scene.vertices[scene.triangles[t].corner[((g.start & 3) + k) % 3]];
                all.push_back({{v.place[0], v.place[1], v.place[2]}, side, g.first + side * 4 + k, v.normal});
            }
        }
    }
    const auto key = [](const Corner& c) { return std::tie(c.place[0], c.place[1], c.place[2], c.side); };
    std::sort(all.begin(), all.end(), [&](const Corner& a, const Corner& b) { return key(a) != key(b) ? key(a) < key(b) : a.point < b.point; });
    const std::vector<uint32_t> own = rest;
    for (size_t from = 0, to = 0; from < all.size(); from = to) {
        while (to < all.size() && key(all[to]) == key(all[from])) ++to;
        for (size_t i = from; to - from > 1 && i < to; ++i) {
            float sum[3] = {};
            uint32_t many = 0;
            for (size_t j = from; j < to; ++j) {
                const float *a = all[i].normal, *b = all[j].normal;
                if (a[0] * b[0] + a[1] * b[1] + a[2] * b[2] < 0.7f) continue;
                const uint32_t e = own[all[j].point];
                const float scale = std::exp2(static_cast<float>(e >> 27) - 24);
                for (int c = 0; c < 3; ++c) sum[c] += static_cast<float>(e >> (9 * c) & 511) * scale;
                ++many;
            }
            for (float& c : sum) c /= static_cast<float>(std::max(many, 1u));
            if (many > 1) rest[all[i].point] = light_word(sum);
        }
    }
}

void share_air(const uint32_t count[3], uint32_t lamps, std::vector<float>& through, const std::vector<uint32_t>& listed, std::vector<uint32_t>& seen) {
    const uint32_t row = count[0], layer = row * count[1];
    const auto each_cell = [&](const auto& what) {
        for (uint32_t z = 0; z + 1 < count[2]; ++z) {
            for (uint32_t y = 0; y + 1 < count[1]; ++y) {
                for (uint32_t x = 0; x + 1 < row; ++x) what(z * layer + y * row + x);
            }
        }
    };
    const auto corner = [&](uint32_t cell, uint32_t k) { return size_t{cell + (k & 1) + (k >> 1 & 1) * row + (k >> 2) * layer} * lamps; };
    std::vector<uint8_t> left_out(through.size(), 0);
    each_cell([&](uint32_t cell) {
        uint32_t bits[8] = {};
        for (uint32_t k = 0; k < 8; ++k) {
            const uint32_t l = listed[size_t{cell} * 2 + (k >> 2)] >> (8 * (k & 3)) & 255;
            bits[l >> 5] |= 1u << (l & 31);
        }
        for (uint32_t l = 0; l < lamps; ++l) {
            if ((bits[l >> 5] >> (l & 31) & 1) != 0) continue;
            for (uint32_t q = 0; q < 8; ++q) left_out[corner(cell, q) + l] = 1;
        }
    });
    each_cell([&](uint32_t cell) {
        for (uint32_t k = 0; k < 8; ++k) {
            const uint32_t l = listed[size_t{cell} * 2 + (k >> 2)] >> (8 * (k & 3)) & 255;
            if (l >= lamps) continue;
            for (uint32_t q = 0; q < 8; ++q) {
                if (left_out[corner(cell, q) + l] != 0) seen[size_t{cell} * 16 + k * 2 + (q >> 2)] &= ~(255u << (8 * (q & 3)));
            }
        }
    });
    for (size_t i = 0; i < through.size(); ++i) {
        if (left_out[i] == 0) through[i] = 0;
    }
}

std::vector<uint8_t> shadow_edges(const std::vector<RoomGrid>& grids, const std::vector<uint32_t>& listed, const std::vector<float>& shares, const std::vector<float>& sums,
                                  const uint32_t* seen0, const uint32_t* seen1, bool first_too) {
    std::vector<uint8_t> edges(grids.size(), 0);
    for (size_t t = 0; t < grids.size(); ++t) {
        if (grids[t].steps == 0) continue;
        int which[8], some = 0;
        float weight[8];
        for (int k = 0; k < 8; ++k) {
            const uint32_t l = listed[t * 2 + (k >> 2)] >> (8 * (k & 3)) & 255;
            // (Not the first lamp: many bulbs, a soft edge. Not a lamp too weak to be seen here.)
            if (l == 255 || (l == 0 && !first_too) || !(shares[t * 8 + k] > 0.1f) || sums[t] * shares[t * 8 + k] < 0.03f) continue;
            which[some] = k;
            weight[some++] = shares[t * 8 + k];
        }
        if (some == 0) continue;
        const uint32_t u = grids[t].steps & 0xFFFF, v = grids[t].steps >> 16;
        float most = 0;
        for (uint32_t side = 0; side < ((grids[t].start & 4) != 0 ? 2u : 1u); ++side) {
            const uint32_t first = grids[t].first + side * (u + 1) * (v + 1);
            for (int i = 0; i < some; ++i) {
                const uint32_t* const from = (which[i] < 4 ? seen0 : seen1) + first;
                const uint32_t shift = 8 * (which[i] & 3);
                const auto at = [&](uint32_t x, uint32_t y) { return static_cast<int>(from[y * (u + 1) + x] >> shift & 255); };
                int jump = 0;
                for (uint32_t y = 0; y <= v; ++y) {
                    for (uint32_t x = 0; x <= u && uint64_t{x} * v + uint64_t{y} * u <= uint64_t{u} * v; ++x) {
                        if (x < u) jump = std::max(jump, std::abs(at(x, y) - at(x + 1, y)));
                        if (y < v) jump = std::max(jump, std::abs(at(x, y) - at(x, y + 1)));
                    }
                }
                most = std::max(most, static_cast<float>(jump) * weight[i]);
            }
        }
        edges[t] = most > 0.15f * 255;
    }
    return edges;
}

} // namespace cafe::gpu::vk
