#include "gpu/room_light.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <utility>

namespace cafe::gpu {
namespace {

constexpr uint32_t kMagic = 0x4D524C54u, kVersion = 2; // "TLRM"
constexpr uint32_t kMost = 1u << 26;                   // of anything

struct Reader {
    const uint8_t* at;
    size_t left;
    bool ok = true;
    void take(void* to, size_t bytes) {
        if (!ok || bytes > left) {
            ok = false;
            return;
        }
        std::memcpy(to, at, bytes);
        at += bytes;
        left -= bytes;
    }
    template <typename T>
    void table(std::vector<T>& to, size_t n) {
        if (!ok || n > left / sizeof(T)) {
            ok = false;
            return;
        }
        to.resize(n);
        take(to.data(), n * sizeof(T));
    }
};

bool numbers(const float* v, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (!(std::fabs(v[i]) < 1e12f)) return false;
    }
    return true;
}

} // namespace

bool RoomLight::sound(std::string& why) const {
    const auto no = [&](const char* what) {
        why = what;
        return false;
    };
    if (vertices.empty() || triangles.empty() || meshes.empty() || rest.empty() || lamps.empty() || bulbs.size() < 4) return no("a table is empty");
    if (seen[0].size() != rest.size() || seen[1].size() != rest.size()) return no("the lamps' shares");
    if (lamps.size() > 255) return no("too many lamps");
    const uint64_t cells = uint64_t{grid[0]} * grid[1] * grid[2];
    if (grid[0] < 2 || grid[1] < 2 || grid[2] < 2 || cells > kMost || air.size() != cells * 36 || air_lamps.size() != cells * 2 ||
        air_seen.size() != cells * 16 ||
        !(grid_step[0] > 0) || !(grid_step[1] > 0) || !(grid_step[2] > 0)) {
        return no("the air's points");
    }
    if (!numbers(&vertices[0].place[0], vertices.size() * sizeof(Vertex) / 4) || !numbers(air.data(), air.size()) ||
        !numbers(bulbs.data(), bulbs.size()) || !numbers(grid_at, 4) || !numbers(grid_step, 4) || !numbers(gloss, 7)) {
        return no("a number");
    }
    if (bursts > 8 || burst_seen.size() != (bursts != 0 ? rest.size() * 2 : 0) || burst_air.size() != (bursts != 0 ? cells * 36 : 0)) return no("the bursts");
    if (beams.size() > 8) return no("too many beams");
    for (const uint32_t b : beams) {
        if (b >= lamps.size()) return no("a beam's lamp");
    }
    const auto known_lamps = [&](const uint32_t* two) {
        for (int k = 0; k < 8; ++k) {
            const uint32_t l = two[k >> 2] >> (8 * (k & 3)) & 255;
            if (l != 255 && l >= lamps.size()) return false;
        }
        return true;
    };
    for (const Triangle& t : triangles) {
        if (t.corner[0] >= vertices.size() || t.corner[1] >= vertices.size() || t.corner[2] >= vertices.size() || t.mesh >= meshes.size()) return no("a triangle");
        if ((t.start & 3) == 3) return no("a triangle's corner");
        const uint64_t points = uint64_t{(t.steps & 0xFFFF) + 1} * ((t.steps >> 16) + 1) * (t.start & 4 ? 2 : 1);
        if (t.steps != 0 && t.first + points > rest.size()) return no("a triangle's points");
        if (!known_lamps(t.lamps)) return no("a triangle's lamps");
    }
    for (size_t i = 0; i < air_lamps.size(); i += 2) {
        if (!known_lamps(&air_lamps[i])) return no("a cell's lamps");
    }
    for (const Mesh& m : meshes) {
        const auto picture_ok = [&](int32_t p, int32_t wrap) { return p >= -1 && p < static_cast<int64_t>(pictures.size()) && wrap >= 0 && wrap < 9; };
        if (!picture_ok(m.picture, m.picture_wrap) || !picture_ok(m.bumps, m.bumps_wrap) || !picture_ok(m.mask, m.mask_wrap)) return no("a mesh's picture");
        const float all[] = {m.limit, m.alpha, m.glow, m.bumps_scale, m.mirror, m.mirror_turn, m.mirror_gain, m.mirror_power};
        if (!numbers(all, std::size(all))) return no("a mesh's number");
    }
    for (const Field::Piece& p : field.pieces) {
        if (p.count == 0 || (uint64_t{p.first} + p.count) * 3 > field.indices.size() || p.picture < 0 || p.picture >= static_cast<int64_t>(pictures.size()) || p.wrap < 0 || p.wrap >= 9 || !numbers(&p.limit, 1) || uint64_t{p.first_draw} + p.draws > field.draws.size()) return no("a tile's part");
        for (uint32_t d = p.first_draw; d < p.first_draw + p.draws; ++d) {
            if (uint64_t{field.draws[d].first} + field.draws[d].count > p.count) return no("a tile's draw");
        }
    }
    for (const Field::Tile& t : field.tiles) {
        if (t.vertices == 0 || uint64_t{t.first_vertex} + t.vertices > field.vertices.size() || t.pieces == 0 || uint64_t{t.first_piece} + t.pieces > field.pieces.size() || !numbers(&t.world[0][0], 16)) return no("a tile");
        for (uint32_t k = t.first_piece; k < t.first_piece + t.pieces; ++k) {
            const Field::Piece& p = field.pieces[k];
            if (std::any_of(field.indices.begin() + p.first * size_t{3}, field.indices.begin() + (p.first + size_t{p.count}) * 3, [&](uint32_t i) { return i >= t.vertices; })) return no("a tile's corner");
        }
    }
    if (std::any_of(field.tiles.begin(), field.tiles.end(), [](const Field::Tile& t) { return !t.moves; }) && !(field.period > 0 && field.period < 1e6f)) return no("a tile's step");
    for (const Lamp& l : lamps) {
        if (!numbers(l.place, sizeof(Lamp) / 4) || !(l.cones >= 1 && l.cones <= 4)) return no("a lamp");
    }
    if (!drawn.empty() && drawn.size() != meshes.size()) return no("the title's draws");
    for (const Picture& p : pictures) {
        if (p.width == 0 || p.height == 0 || p.width > 8192 || p.height > 8192 || p.pixels.size() != size_t{p.width} * p.height * 4) return no("a picture");
    }
    return true;
}

// Each triangle's colour: its picture's, over the 8 x 8 texels round its middle's.
void RoomLight::mean_colours() {
    struct Small {
        uint32_t width = 0, height = 0;
        std::vector<float> texels;
    };
    std::vector<Small> small(pictures.size());
    for (size_t i = 0; i < pictures.size(); ++i) {
        const Picture& p = pictures[i];
        Small& s = small[i];
        s.width = (p.width + 7) / 8;
        s.height = (p.height + 7) / 8;
        s.texels.assign(size_t{s.width} * s.height * 4, 0.0f);
        for (uint32_t y = 0; y < p.height; ++y) {
            for (uint32_t x = 0; x < p.width; ++x) {
                float* const to = &s.texels[(size_t{y / 8} * s.width + x / 8) * 4];
                const uint8_t* const from = &p.pixels[(size_t{y} * p.width + x) * 4];
                for (int c = 0; c < 3; ++c) to[c] += static_cast<float>(from[c]) / 255.0f;
                to[3] += 1;
            }
        }
    }
    const auto packed = [](const float* c) { // RGB9E5
        const float most = std::max({c[0], c[1], c[2], 1.6e-5f});
        int e = std::max(-16, static_cast<int>(std::floor(std::log2(most)))) + 16;
        float unit = std::ldexp(1.0f, e - 24);
        if (static_cast<int>(most / unit + 0.5f) == 512) unit *= 2, ++e;
        const auto part = [&](float v) { return static_cast<uint32_t>(v / unit + 0.5f); };
        return part(c[0]) | part(c[1]) << 9 | part(c[2]) << 18 | static_cast<uint32_t>(e) << 27;
    };
    for (Triangle& t : triangles) {
        const Mesh& m = meshes[t.mesh];
        float colour[3] = {1, 1, 1};
        if (m.picture >= 0) {
            const Small& s = small[static_cast<size_t>(m.picture)];
            float u = 0, v = 0;
            for (const uint32_t c : t.corner) {
                u += vertices[c].u / 3;
                v += vertices[c].v / 3;
            }
            const auto place = [](float x, uint32_t n, int32_t wrap) { // (0 repeats, 1 mirrors, 2 stays at the edge)
                if (!std::isfinite(x)) x = 0;
                if (wrap == 2) x = std::clamp(x, 0.0f, 1.0f);
                else {
                    const float turns = std::floor(x);
                    x -= turns;
                    if (wrap == 1 && std::fmod(std::fabs(turns), 2.0f) == 1.0f) x = 1 - x;
                }
                return std::min(static_cast<uint32_t>(x * static_cast<float>(n)), n - 1);
            };
            const float* const texel = &s.texels[(size_t{place(v, s.height, m.picture_wrap / 3)} * s.width + place(u, s.width, m.picture_wrap % 3)) * 4];
            for (int c = 0; c < 3; ++c) colour[c] = texel[c] / std::max(texel[3], 1.0f);
        }
        t.colour = packed(colour);
    }
}

void RoomLight::mark_joints() {
    struct V {
        double x, y, z;
    };
    const auto place = [&](uint32_t v) { return V{vertices[v].place[0], vertices[v].place[1], vertices[v].place[2]}; };
    const auto less = [](const V& a, const V& b) { return V{a.x - b.x, a.y - b.y, a.z - b.z}; };
    const auto cross = [](const V& a, const V& b) { return V{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    const auto dot = [](const V& a, const V& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    // (RGB9E5: next to nothing, and no lamp.)
    const auto dark = [&](const Triangle& t) {
        const uint32_t u = t.steps & 0xFFFF, v = t.steps >> 16;
        for (uint32_t side = 0; side < (t.start & 4 ? 2u : 1u); ++side) {
            const size_t first = t.first + size_t{side} * (u + 1) * (v + 1);
            for (uint32_t y = 0; y <= v; ++y) {
                for (uint32_t x = 0; x <= u && uint64_t{x} * v + uint64_t{y} * u <= uint64_t{u} * v; ++x) {
                    const size_t i = first + size_t{y} * (u + 1) + x;
                    const uint32_t c = rest[i];
                    const float most = static_cast<float>(std::max({c & 511u, c >> 9 & 511u, c >> 18 & 511u})) * std::ldexp(1.0f, static_cast<int>(c >> 27) - 24);
                    if (most >= 0.01f || seen[0][i] != 0 || seen[1][i] != 0) return false;
                }
            }
        }
        return true;
    };
    // The planes the triangles lie in, by a rounded normal (the same for both
    // ways it may look) and steps of 5 mm.
    struct Flat {
        uint32_t triangle;
        V n;
        double d;
    };
    std::vector<bool> some(meshes.size()); // (has a dark one: all others are no joint)
    std::vector<uint8_t> is_dark(triangles.size());
    for (size_t i = 0; i < triangles.size(); ++i) {
        triangles[i].start &= ~kJoint;
        if (triangles[i].steps != 0 && dark(triangles[i])) is_dark[i] = 1, some[triangles[i].mesh] = true;
    }
    const auto key = [](const V& n, double d, int off) {
        const auto r = [](double v) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(v * 16 + 0.5)) & 63); };
        const bool turned = std::fabs(n.x) > 0.5 ? n.x < 0 : std::fabs(n.y) > 0.5 ? n.y < 0 : n.z < 0;
        const double s = turned ? -1 : 1;
        return r(s * n.x) | r(s * n.y) << 6 | r(s * n.z) << 12 | static_cast<uint64_t>(static_cast<int64_t>(std::floor(s * d / 5)) + off) << 18;
    };
    std::unordered_map<uint64_t, std::vector<Flat>> planes;
    std::vector<Flat> flats;
    for (uint32_t i = 0; i < triangles.size(); ++i) {
        const Triangle& t = triangles[i];
        if (t.steps == 0 || !some[t.mesh] || (meshes[t.mesh].flags >> kLayerShift & 3) != 0) continue;
        const V a = place(t.corner[0]), g = cross(less(place(t.corner[1]), a), less(place(t.corner[2]), a));
        const double l = std::sqrt(dot(g, g));
        if (!(l > 1)) continue;
        const V n{g.x / l, g.y / l, g.z / l};
        flats.push_back({i, n, dot(n, a)});
        planes[key(n, dot(n, a), 0)].push_back(flats.back());
    }
    // Which other mesh covers each of them from the front: at its middle and near its corners.
    struct Pair {
        uint32_t dark = 0, all = 0;
        std::vector<uint32_t> of;
    };
    std::map<std::pair<uint32_t, uint32_t>, Pair> pairs;
    for (const Flat& f : flats) {
        const Triangle& t = triangles[f.triangle];
        const V c[3] = {place(t.corner[0]), place(t.corner[1]), place(t.corner[2])};
        std::map<uint32_t, uint32_t> covered; // mesh: which of the four places
        for (int off = -1; off <= 1; ++off) {
            const auto there = planes.find(key(f.n, f.d, off));
            if (there == planes.end()) continue;
            for (const Flat& o : there->second) {
                const Triangle& b = triangles[o.triangle];
                if (b.mesh == t.mesh || dot(o.n, f.n) > -0.999 || std::fabs(o.d + f.d) > 3) continue;
                const V q[3] = {place(b.corner[0]), place(b.corner[1]), place(b.corner[2])};
                for (int k = 0; k < 4; ++k) {
                    double w[3] = {1 / 3.0, 1 / 3.0, 1 / 3.0};
                    if (k < 3) w[0] = w[1] = w[2] = 0.06, w[k] = 0.88;
                    const V p{c[0].x * w[0] + c[1].x * w[1] + c[2].x * w[2], c[0].y * w[0] + c[1].y * w[1] + c[2].y * w[2], c[0].z * w[0] + c[1].z * w[1] + c[2].z * w[2]};
                    bool in = true;
                    for (int e = 0; e < 3; ++e) in = in && dot(cross(less(q[(e + 1) % 3], q[e]), less(p, q[e])), o.n) >= -100;
                    if (in) covered[b.mesh] |= 1u << k;
                }
            }
        }
        for (const auto& [mesh, places] : covered) {
            if (places != 15) continue;
            Pair& pair = pairs[{std::min(mesh, t.mesh), std::max(mesh, t.mesh)}];
            pair.dark += is_dark[f.triangle];
            ++pair.all;
            pair.of.push_back(f.triangle);
        }
    }
    // (A little light gets into some at their rims: most of them tell.)
    for (const auto& [_, pair] : pairs) {
        if (pair.dark * 2 < pair.all) continue;
        for (const uint32_t t : pair.of) triangles[t].start |= kJoint;
    }
}

ShownMeshes::ShownMeshes(const RoomLight& room) {
    if (room.drawn.empty()) return;
    meshes_.resize(room.meshes.size());
    for (size_t i = 0; i < meshes_.size(); ++i) {
        Mesh& m = meshes_[i];
        m.as = room.drawn[i];
        std::fill_n(m.low, 3, std::numeric_limits<float>::max());
        std::fill_n(m.high, 3, std::numeric_limits<float>::lowest());
        by_indices_.emplace(m.as.indices, static_cast<uint32_t>(i));
        m.own = std::any_of(room.marks.begin(), room.marks.end(), [&](const RoomLight::Mark& k) {
            return k.alone && k.indices == m.as.indices && std::fabs(k.place[0] - m.as.start[0]) < 0.01f && std::fabs(k.place[1] - m.as.start[1]) < 0.01f && std::fabs(k.place[2] - m.as.start[2]) < 0.01f;
        });
    }
    for (const RoomLight::Triangle& t : room.triangles) {
        Mesh& m = meshes_[t.mesh];
        for (const uint32_t c : t.corner) {
            for (int a = 0; a < 3; ++a) {
                m.low[a] = std::min(m.low[a], room.vertices[c].place[a]);
                m.high[a] = std::max(m.high[a], room.vertices[c].place[a]);
            }
        }
    }
}

void ShownMeshes::drew(uint32_t indices, const float start[3], const float at[3]) {
    const auto near = [](const float* a, const float* b, float most) {
        return std::fabs(a[0] - b[0]) < most && std::fabs(a[1] - b[1]) < most && std::fabs(a[2] - b[2]) < most;
    };
    const float none[3] = {};
    const auto [first, last] = by_indices_.equal_range(indices);
    bool there = false;
    for (auto i = first; i != last; ++i) {
        Mesh& m = meshes_[i->second];
        const float* const by = RoomLight::Ride::parked(m.as.at[1]) ? by_ : none;
        const float there_now[3] = {m.as.at[0] + by[0], m.as.at[1] + by[1], m.as.at[2] + by[2]};
        if (!near(m.as.start, start, 0.01f) || !near(there_now, at, 30.0f)) continue;
        m.seen = there = true;
    }
    if (there) return;
    // (One of the same make that stands at none of their places: it may be any of them.)
    for (auto i = first; i != last; ++i) {
        Mesh& m = meshes_[i->second];
        if (near(m.as.start, start, 0.01f)) m.elsewhere = true;
    }
}

void ShownMeshes::forget() {
    if (out_ != 0) {
        for (Mesh& m : meshes_) m.left_out = false;
    }
    out_ = 0;
}

void ShownMeshes::next(const View& v) {
    out_ = 0;
    for (Mesh& m : meshes_) {
        // (Not in view if all of its box is beside one of the picture's sides, or behind the eye: those the title need not draw.)
        const bool rides = RoomLight::Ride::parked(m.as.at[1]);
        const auto in_view = [&] {
            uint32_t beside = 31;
            for (int k = 0; k < 8 && beside != 0; ++k) {
                float x = 0, y = 0, deep = 0;
                for (int a = 0; a < 3; ++a) {
                    const float d = (k >> a & 1 ? m.high[a] : m.low[a]) + (rides ? by_[a] : 0) - v.eye[a];
                    x += d * v.right[a];
                    y += d * v.up[a];
                    deep -= d * v.back[a];
                }
                beside &= (x < -v.wide * deep ? 1u : 0u) | (x > v.wide * deep ? 2u : 0u) | (y < -v.high * deep ? 4u : 0u) | (y > v.high * deep ? 8u : 0u) | (deep < v.near ? 16u : 0u);
            }
            return beside == 0;
        };
        m.left_out = !m.seen && !m.elsewhere && m.low[0] <= m.high[0] && in_view();
        out_ += m.left_out;
        m.drawn = m.seen || m.elsewhere;
        m.seen = m.elsewhere = false;
    }
}

bool ShownMeshes::gone(const View& view, const float fight[3]) const {
    constexpr float kOff = 1000;
    bool missed = false;
    for (const Mesh& m : meshes_) {
        if (!m.own) continue;
        if (m.drawn) return false;
        for (int a = 0; a < 3; ++a) {
            missed |= m.left_out && ((std::max(view.eye[a], fight[a]) + kOff < m.low[a]) || (std::min(view.eye[a], fight[a]) - kOff > m.high[a]));
        }
    }
    return missed;
}

bool parse_room_light(const uint8_t* data, size_t size, RoomLight& room, std::string& why) {
    room = {};
    Reader in{data, size};
    uint32_t head[16] = {};
    in.take(head, sizeof(head));
    if (!in.ok || head[0] != kMagic || head[1] != kVersion) {
        why = "not a room of this version";
        return false;
    }
    for (int i = 2; i < 13; ++i) {
        if (head[i] > kMost) {
            why = "too large";
            return false;
        }
    }
    in.take(room.grid_at, 16);
    in.take(room.grid_step, 16);
    struct FileVertex {
        float place[3], normal[3], tangent[3], across[3], uv[2], colour[4];
    };
    struct FileTriangle {
        uint32_t corner[3], mesh, first, steps, start, lamps[2];
    };
    struct FileMesh {
        uint32_t flags, test;
        float limit, alpha, glow;
        int32_t picture, picture_wrap, bumps, bumps_wrap;
        float bumps_scale;
        int32_t mask, mask_wrap;
        float mirror, turn, gain, power, floor;
    };
    struct FileLamp {
        float place[3], radius, way[3];
        int32_t cones;
        float cone[4][4], colour[4][4];
    };
    std::vector<FileVertex> vertices;
    std::vector<FileTriangle> triangles;
    std::vector<FileMesh> meshes;
    std::vector<FileLamp> lamps;
    in.table(vertices, head[2]);
    in.table(triangles, head[3]);
    in.table(meshes, head[4]);
    in.table(lamps, head[6]);
    in.table(room.bulbs, size_t{head[7]} * 4);
    in.table(room.rest, head[8]);
    in.table(room.seen[0], head[8]);
    in.table(room.seen[1], head[8]);
    in.table(room.air, size_t{head[9]} * 36);
    in.table(room.air_lamps, size_t{head[9]} * 2);
    for (uint32_t i = 0; i < head[5] && in.ok; ++i) {
        RoomLight::Picture& p = room.pictures.emplace_back();
        uint32_t wh[2] = {};
        in.take(wh, 8);
        if (wh[0] > 8192 || wh[1] > 8192) in.ok = false;
        p.width = wh[0];
        p.height = wh[1];
        in.table(p.pixels, size_t{p.width} * p.height * 4);
    }
    if (in.ok && in.left != 0) { // (a file may end before)
        uint32_t n = 0;
        in.take(&n, 4);
        in.table(room.added, n);
        in.table(room.air_seen, size_t{head[9]} * 16);
    } else { // (all of each)
        room.air_seen.assign(in.ok ? size_t{head[9]} * 16 : 0, ~0u);
    }
    if (in.ok && in.left != 0) {
        uint32_t n = 0;
        in.take(&n, 4);
        in.table(room.beams, n);
        in.take(room.gloss, sizeof(room.gloss));
        in.take(&room.bursts, 4);
        if (room.bursts != 0) {
            in.table(room.burst_seen, size_t{head[8]} * 2);
            in.table(room.burst_air, size_t{head[9]} * 36);
        }
    }
    if (!in.ok) {
        why = "cut short";
        return false;
    }
    std::memcpy(room.grid, &head[10], 12);
    RoomLight::Mark mark;
    mark.indices = head[13];
    std::memcpy(&mark.place[0], &head[14], 4);
    std::memcpy(&mark.place[2], &head[15], 4);
    mark.place[1] = std::numeric_limits<float>::quiet_NaN();
    if (mark.indices != 0) room.marks.push_back(mark);
    room.vertices.reserve(vertices.size());
    for (const FileVertex& v : vertices) {
        RoomLight::Vertex o{};
        std::memcpy(o.place, v.place, 12);
        std::memcpy(o.normal, v.normal, 12);
        std::memcpy(o.tangent, v.tangent, 12);
        std::memcpy(o.across, v.across, 12);
        o.u = v.uv[0];
        o.v = v.uv[1];
        std::memcpy(o.colour, v.colour, 16);
        room.vertices.push_back(o);
    }
    for (const FileTriangle& t : triangles) {
        RoomLight::Triangle o{};
        std::memcpy(&o, &t, sizeof(t));
        room.triangles.push_back(o);
    }
    for (const FileMesh& m : meshes) {
        room.meshes.push_back({m.flags, m.test, m.limit, m.alpha, m.glow, m.picture, m.picture_wrap, m.bumps, m.bumps_wrap, m.bumps_scale,
                               m.mask, m.mask_wrap, m.mirror, m.turn, m.gain, m.power});
    }
    for (const FileLamp& l : lamps) {
        RoomLight::Lamp o{};
        std::memcpy(&o, &l, sizeof(l));
        o.cones = static_cast<float>(l.cones);
        room.lamps.push_back(o);
    }
    if (!room.sound(why)) return false;
    room.mean_colours();
    return true;
}

bool read_room_light(const std::string& path, RoomLight& room, std::string& why) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        why = "cannot be opened";
        return false;
    }
    std::vector<uint8_t> data(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
        why = "cannot be read";
        return false;
    }
    return parse_room_light(data.data(), data.size(), room, why);
}

bool RoomLight::thrown_from(const float m[4][4], float place[3]) {
    // (There all three of x, y and the fourth are 0.)
    const auto cross = [](const float* a, const float* b, float* o) {
        for (int i = 0; i < 3; ++i) o[i] = a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3];
    };
    float a[3][3], c[3][3], right[3];
    constexpr int kColumn[3] = {0, 1, 3};
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < 3; ++i) a[k][i] = m[i][kColumn[k]];
        right[k] = -m[3][kColumn[k]];
    }
    for (int k = 0; k < 3; ++k) cross(a[(k + 1) % 3], a[(k + 2) % 3], c[k]);
    const float whole = a[0][0] * c[0][0] + a[0][1] * c[0][1] + a[0][2] * c[0][2], way = a[2][0] * a[2][0] + a[2][1] * a[2][1] + a[2][2] * a[2][2];
    if (!(std::fabs(whole) > 1e-3f) || !(std::fabs(whole) < 1e6f) || !(std::fabs(way - 1) < 1e-2f)) return false; // (its fourth is a distance)
    for (int i = 0; i < 3; ++i) {
        place[i] = (right[0] * c[0][i] + right[1] * c[1][i] + right[2] * c[2][i]) / whole;
        if (!(std::fabs(place[i]) < 1e6f)) return false;
    }
    return true;
}

} // namespace cafe::gpu
