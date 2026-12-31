#include "gpu/stage_scene.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <future>
#include <map>
#include <tuple>

namespace cafe::gpu::stage {
namespace {

constexpr size_t kHelpers = 4;                    // threads at once
constexpr size_t kMostVertices = 4u << 20;        // of a room
constexpr uint32_t kMarkIndices = 64;             // a mesh of fewer is too like others to know a stage by
constexpr uint32_t kOwnLookIndices = 32;          // (the same, by the numbers of its strip)
constexpr uint32_t kMostPicture = 1024;           // texels: of a flat card's picture (the smaller levels are made of it)
constexpr float kSunFar = 1e7f;                   // mm: so far off the sun stands
constexpr float kSunWide = 0.00465f;              // the tangent of half the angle it is wide
constexpr float kDull = 1.4f;                      // so much brighter a dull lamp's glass is to us: past what counts as shining
constexpr float kHaze = 40000;                    // added things nearer than that are the room's own air

bool in(const std::vector<Hand::Parts>& list, uint32_t pack, uint32_t model, uint32_t part) {
    return std::any_of(list.begin(), list.end(), [&](const Hand::Parts& p) {
        return p.pack == pack && p.model == model && part >= p.first && part <= p.last;
    });
}

// Calls `work` with 0 to n - 1 on a few threads.
template <typename Work>
void side_by_side(size_t n, Work work) {
    std::atomic<size_t> next{0};
    const auto run = [&] {
        for (size_t i; (i = next++) < n;) work(i);
    };
    std::vector<std::future<void>> helpers;
    for (size_t i = 1; i < std::min(n, kHelpers); ++i) helpers.push_back(std::async(std::launch::async, run));
    run();
    for (auto& h : helpers) h.get();
}

bool decode(const Texture& t, RoomLight::Picture& out) {
    if (!readable(t)) return false;
    out.width = t.width;
    out.height = t.height;
    out.pixels.resize(size_t{t.width} * t.height * 4);
    const uint8_t* at = t.file->data() + t.at;
    if (plain(t.format)) {
        for (size_t i = 0; i < out.pixels.size(); i += 4, at += 4) {
            for (size_t c = 0; c < 4; ++c) out.pixels[i + c] = at[(c + 1) % 4];
        }
        return true;
    }
    Block block;
    for (uint32_t by = 0; by < t.height; by += 4) {
        for (uint32_t bx = 0; bx < t.width; bx += 4, at += block_size(t.format)) {
            decode_block(at, t.format, block);
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t x = bx + i % 4, y = by + i / 4;
                if (x >= t.width || y >= t.height) continue;
                uint8_t* const to = &out.pixels[(size_t{y} * t.width + x) * 4];
                for (int c = 0; c < 4; ++c) to[c] = static_cast<uint8_t>(block[i][c] * 255 + 0.5f);
            }
        }
    }
    return true;
}

// What the title's pixel program makes of a material. `picture`: a texture's
// number in the scene.
template <typename Picture>
RoomScene::Material look(const Material& m, bool flat_mirror, Picture picture) {
    RoomScene::Material out;
    RoomLight::Mesh& o = out.mesh;
    out.blended = m.source != 0;
    out.cut_out = out.blended || m.test != 7;
    const bool lit = (m.bits & (Material::kVertexLight | Material::kLightPicture)) != 0;
    o.flags = (lit ? 0 : RoomLight::kShines) | m.cull << RoomLight::kCullShift | (out.blended ? 1u : 0u) << RoomLight::kLayerShift;
    o.test = m.test;
    o.limit = m.limit;
    o.alpha = 1;
    o.glow = 1;
    o.picture = o.bumps = o.mask = -1;
    const auto take = [&](size_t slot, int32_t& number, int32_t& wrap) {
        if (slot >= m.pictures.size()) return;
        number = picture(m.pictures[slot].id);
        wrap = static_cast<int32_t>(m.pictures[slot].wrap);
    };
    take(0, o.picture, o.picture_wrap);
    // The textures in order: its colour, its light, its bumps, its mask.
    size_t slot = m.bits & Material::kLightPicture ? 2 : 1;
    if (m.bits & Material::kBumps) {
        take(slot++, o.bumps, o.bumps_wrap);
        o.bumps_scale = m.shape[0];
    }
    if (m.bits & Material::kMirrors) {
        o.mirror = m.mirror[3];
        if (m.bits & Material::kMask) {
            take(slot, o.mask, o.mask_wrap);
            o.mirror = 1;
        }
        // (without a normal map, a mask alone: the floors')
        o.mirror_turn = flat_mirror && (m.bits & (Material::kMask | Material::kBumps | Material::kLightPicture | 0x1800)) == (Material::kMask | 0x1800) ? 0 : m.shape[1];
        o.mirror_gain = 1 + m.mirror[1];
        o.mirror_power = 1 + m.mirror[0];
    }
    return out;
}

Vec3 unit(const Vec3& v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(l > 1e-9f)) return {0, 0, 0};
    return {v[0] / l, v[1] / l, v[2] / l};
}

uint32_t half(float v) { // (nearest; what is too small for one is 0)
    const uint32_t b = std::bit_cast<uint32_t>(v), sign = b >> 16 & 0x8000;
    const int32_t e = static_cast<int32_t>(b >> 23 & 255) - 112;
    if (e <= 0) return sign;
    if (e >= 31) return sign | 0x7BFF;
    return sign | std::min(static_cast<uint32_t>(e) << 10 | (b >> 13 & 1023), 0x7BFFu) + (b >> 12 & 1);
}

float unhalf(uint32_t h) {
    const float m = std::ldexp(static_cast<float>(h & 1023) + ((h >> 10 & 31) != 0 ? 1024.0f : 0.0f), static_cast<int>(std::max(h >> 10 & 31, 1u)) - 25);
    return (h & 0x8000) != 0 ? -m : m;
}

// A part's separate pieces, what hangs together by a place: each vertex's.
std::vector<uint32_t> pieces_of(const Part& part) {
    std::vector<uint32_t> of(part.vertices.size());
    const auto root = [&](uint32_t i) {
        while (of[i] != i) i = of[i] = of[of[i]];
        return i;
    };
    std::map<Vec3, uint32_t> places;
    for (uint32_t i = 0; i < of.size(); ++i) of[i] = places.try_emplace(part.vertices[i].place, i).first->second;
    for (const auto& t : part.triangles) {
        of[root(t[0])] = root(t[1]);
        of[root(t[1])] = root(t[2]);
    }
    for (uint32_t i = 0; i < of.size(); ++i) of[i] = root(i);
    return of;
}

// The one whose middle is nearest to a place, no more than 60 mm off, shines.
void light_piece(const Part& part, RoomScene::Vertex* to, const Vec3& place, float light) {
    const std::vector<uint32_t> of = pieces_of(part);
    std::map<uint32_t, std::array<double, 4>> sums;
    for (uint32_t i = 0; i < of.size(); ++i) {
        std::array<double, 4>& s = sums[of[i]];
        for (size_t c = 0; c < 3; ++c) s[c] += to[i].place[c];
        s[3] += 1;
    }
    double least = 60 * 60;
    uint32_t best = UINT32_MAX;
    for (const auto& [piece, s] : sums) {
        double off = 0;
        for (size_t c = 0; c < 3; ++c) off += (s[c] / s[3] - place[c]) * (s[c] / s[3] - place[c]);
        if (off < least) least = off, best = piece;
    }
    for (uint32_t i = 0; i < of.size(); ++i) {
        if (of[i] == best) std::fill_n(to[i].colour, 3, light);
    }
}

// Whether a part's normals point away from the side it is seen from: some
// models are the mirror of another (their matrix, or their file) and kept its
// normals. The title does not mind where it stores their light; for ours the
// normals say which side of a wall is its front.
bool normals_inside_out(const Part& part, const Matrix& matrix) {
    double sum = 0, all = 0;
    for (const auto& t : part.triangles) {
        Vec3 p[3], n{};
        for (size_t k = 0; k < 3; ++k) {
            p[k] = matrix.placed(part.vertices[t[k]].place);
            const Vec3 of = matrix.turned(part.vertices[t[k]].normal);
            for (size_t c = 0; c < 3; ++c) n[c] += of[c];
        }
        const Vec3 a{p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, b{p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
        const double with = double{a[1] * b[2] - a[2] * b[1]} * n[0] + double{a[2] * b[0] - a[0] * b[2]} * n[1] + double{a[0] * b[1] - a[1] * b[0]} * n[2];
        sum += with;
        all += std::fabs(with);
    }
    return sum < -0.5 * all; // (three quarters of it: a mixed one stays as it is)
}

// The same corner by corner, for a part of which only some was mirrored: one half of a curtain.
template <typename Corner>
void turn_mirrored(const Part& part, const Matrix& matrix, Corner* to) {
    std::vector<std::array<double, 2>> sums(part.vertices.size());
    for (const auto& t : part.triangles) {
        Vec3 p[3];
        for (size_t k = 0; k < 3; ++k) p[k] = matrix.placed(part.vertices[t[k]].place);
        const Vec3 a{p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, b{p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
        for (const auto i : t) {
            const Vec3 n = matrix.turned(part.vertices[i].normal);
            const double with = double{a[1] * b[2] - a[2] * b[1]} * n[0] + double{a[2] * b[0] - a[0] * b[2]} * n[1] + double{a[0] * b[1] - a[1] * b[0]} * n[2];
            sums[i][0] += with;
            sums[i][1] += std::fabs(with);
        }
    }
    for (size_t i = 0; i < sums.size(); ++i) {
        if (sums[i][0] >= -0.5 * sums[i][1]) continue;
        for (float& c : to[i].normal) c = -c;
    }
}

// The middles of a lamp's bulbs: of a part's pieces those that are alike. A
// piece of another make, a chain or a socket, is none.
std::vector<Vec3> bulbs_of(const Part& part, const Matrix& matrix) {
    const std::vector<uint32_t> of = pieces_of(part);
    struct Piece {
        std::array<double, 3> sum{};
        size_t triangles = 0, corners = 0;
    };
    std::map<uint32_t, Piece> pieces;
    for (uint32_t i = 0; i < of.size(); ++i) {
        Piece& p = pieces[of[i]];
        const Vec3 at = matrix.placed(part.vertices[i].place);
        for (int c = 0; c < 3; ++c) p.sum[c] += at[c];
        ++p.corners;
    }
    for (const auto& t : part.triangles) ++pieces[of[t[0]]].triangles;
    std::map<size_t, size_t> alike;
    for (const auto& [_, p] : pieces) ++alike[p.triangles];
    const auto most = std::max_element(alike.begin(), alike.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    std::vector<Vec3> out;
    for (const auto& [_, p] : pieces) {
        if (p.triangles != most->first || p.triangles == 0) continue;
        Vec3& o = out.emplace_back();
        for (int c = 0; c < 3; ++c) o[c] = static_cast<float>(p.sum[c] / static_cast<double>(p.corners));
    }
    return out;
}

// A part whose light picture (it stays at its edge) stands before its colour
// (it repeats): the title multiplies the two, whichever is first. (Not of one
// that is blended: which of the two has its alpha is not known.)
void right_way_round(Part& p) {
    std::vector<Material::Picture>& all = p.material.pictures;
    if ((p.material.bits & Material::kLightPicture) == 0 || p.material.source != 0 || all.size() < 2 || all[0].wrap != 8 || all[1].wrap != 0) return;
    std::swap(all[0], all[1]);
    for (Vertex& v : p.vertices) std::swap(v.uv[0], v.uv[1]);
}

// The sun as a lamp far off, whose light is `light` on what faces it, and places on its disc.
RoomLight::Lamp sun(const Hand::Sun& s, std::vector<float>& bulbs) {
    constexpr float kDegree = 0.0174533f;
    const Vec3 to = {std::sin(s.heading * kDegree) * std::cos(s.height * kDegree), std::sin(s.height * kDegree), std::cos(s.heading * kDegree) * std::cos(s.height * kDegree)};
    RoomLight::Lamp o{};
    for (int c = 0; c < 3; ++c) o.place[c] = to[c] * kSunFar, o.way[c] = -to[c];
    o.radius = kSunFar * kSunWide;
    o.cones = 1;
    o.cone[0][0] = std::cos(179 * kDegree);
    o.cone[0][1] = -2;
    for (int c = 0; c < 3; ++c) o.colour[0][c] = s.light[c] * 3.14159265f * (kSunFar * 1e-3f) * (kSunFar * 1e-3f);
    const Vec3 across = unit({to[2], 0, -to[0]}); // (it is never overhead)
    const Vec3 up = {to[1] * across[2] - to[2] * across[1], to[2] * across[0] - to[0] * across[2], to[0] * across[1] - to[1] * across[0]};
    constexpr int kPlaces = 16;
    for (int i = 0; i < kPlaces; ++i) {
        const float a = 2.3999632f * static_cast<float>(i), r = o.radius * 0.875f * std::sqrt((static_cast<float>(i) + 0.5f) / kPlaces);
        for (int c = 0; c < 3; ++c) bulbs.push_back(o.place[c] + r * (std::cos(a) * across[c] + std::sin(a) * up[c]));
        bulbs.push_back(o.radius * 0.125f);
    }
    return o;
}

float brightness(const float* c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }

// A fire on a sheet of its moments: how bright each is, and where the brightest one glows.
bool read_flare(const Part& part, const Model& model, const std::map<uint32_t, Texture>& textures, const Hand::Flare& hand, RoomScene& scene) {
    const auto t = part.material.pictures.empty() ? textures.end() : textures.find(part.material.pictures[0].id);
    RoomLight::Picture sheet;
    if (t == textures.end() || hand.across == 0 || hand.down == 0 || part.vertices.empty() || !decode(t->second, sheet)) return false;
    const uint32_t wide = sheet.width / hand.across, high = sheet.height / hand.down;
    if (wide == 0 || high == 0) return false;
    const auto light = [&](size_t cell, uint32_t x, uint32_t y) { // of a dot of it, as light
        const uint8_t* p = &sheet.pixels[((cell / hand.across * high + y) * sheet.width + cell % hand.across * wide + x) * 4];
        const auto as = [](uint8_t v) { return std::pow(static_cast<float>(v) / 255, 2.2f); };
        return 0.2126f * as(p[0]) + 0.7152f * as(p[1]) + 0.0722f * as(p[2]);
    };
    RoomLight::Flare& o = scene.flares.emplace_back();
    o.moments.resize(size_t{hand.across} * hand.down);
    for (size_t cell = 0; cell < o.moments.size(); ++cell) {
        for (uint32_t y = 0; y < high; ++y) {
            for (uint32_t x = 0; x < wide; ++x) o.moments[cell] += light(cell, x, y);
        }
    }
    const auto most = std::max_element(o.moments.begin(), o.moments.end());
    const float top = *most;
    if (!(top > 0)) return false;
    // The brightest one's glow, by squares, where the sheet hangs. (Its picture coordinates are a whole cell's.)
    RoomScene::Burst& burst = scene.bursts.emplace_back();
    burst.from = hand.from;
    constexpr uint32_t kEach = 12;
    for (uint32_t k = 0; k < kEach * kEach; ++k) {
        const uint32_t x0 = k % kEach * wide / kEach, x1 = (k % kEach + 1) * wide / kEach, y0 = k / kEach * high / kEach, y1 = (k / kEach + 1) * high / kEach;
        float share = 0;
        for (uint32_t y = y0; y < y1; ++y) {
            for (uint32_t x = x0; x < x1; ++x) share += light(static_cast<size_t>(most - o.moments.begin()), x, y) / top;
        }
        if (share < 1e-3f) continue;
        const float u = (static_cast<float>(k % kEach) + 0.5f) / kEach, v = (static_cast<float>(k / kEach) + 0.5f) / kEach;
        for (const auto& c : part.triangles) {
            const Vertex &a = part.vertices[c[0]], &b = part.vertices[c[1]], &d = part.vertices[c[2]];
            const float bu = b.uv[0][0] - a.uv[0][0], bv = b.uv[0][1] - a.uv[0][1], du = d.uv[0][0] - a.uv[0][0], dv = d.uv[0][1] - a.uv[0][1], area = bu * dv - bv * du;
            if (std::fabs(area) < 1e-9f) continue;
            const float pu = u - a.uv[0][0], pv = v - a.uv[0][1], s = (pu * dv - pv * du) / area, q = (bu * pv - bv * pu) / area;
            if (s < 0 || q < 0 || s + q > 1) continue;
            Vec3 at{};
            for (size_t i = 0; i < 3; ++i) at[i] = a.place[i] * (1 - s - q) + b.place[i] * s + d.place[i] * q;
            at = model.placement->matrix.placed(at);
            burst.points.insert(burst.points.end(), {at[0], at[1], at[2], share});
            break;
        }
    }
    if (burst.points.empty()) return false;
    for (float& m : o.moments) m /= top;
    const Vec3& start = part.vertices[part.first < part.vertices.size() ? part.first : 0].place;
    o.known = {part.indices, RoomLight::strip_hash(model.file->data() + part.strip, part.indices), {start[0], start[1], start[2]}};
    o.across = hand.across, o.down = hand.down, o.ticks = hand.ticks;
    o.burst = static_cast<uint32_t>(scene.bursts.size() - 1);
    std::copy(std::begin(hand.colour), std::end(hand.colour), o.colour);
    return true;
}

// The tiles of a field: each part's triangles behind those of the same look.
bool read_field(const std::vector<Model>& models, const Hand& hand, RoomLight::Field& field, std::vector<RoomLight::Passing>& passings, const std::function<int32_t(uint32_t)>& picture) {
    field.period = hand.field_period;
    field.mirrors = hand.field_mirrors;
    for (const Model& model : models) {
        const auto among = [&](const std::vector<Hand::Models>& list) {
            return std::any_of(list.begin(), list.end(), [&](const Hand::Models& h) { return h.pack == model.pack && model.number >= h.first && model.number <= h.last; });
        };
        const bool moves = among(hand.movers);
        if (!moves && !among(hand.field)) continue;
        const auto parts = read_model(Reader{*model.file}, model.at);
        if (!parts || !model.placement) return false;
        RoomLight::Field::Tile& tile = field.tiles.emplace_back();
        tile.moves = moves;
        tile.first_piece = static_cast<uint32_t>(field.pieces.size());
        tile.first_vertex = static_cast<uint32_t>(field.vertices.size());
        const Matrix& m = model.placement->matrix;
        for (int row = 0; row < 4; ++row) std::copy(m.m[row], m.m[row] + 3, tile.world[row]);
        tile.world[3][3] = 1;
        std::vector<uint32_t> bases;
        for (const Part& p : *parts) {
            bases.push_back(static_cast<uint32_t>(field.vertices.size()) - tile.first_vertex);
            for (const Vertex& v : p.vertices) {
                RoomLight::Field::Vertex& o = field.vertices.emplace_back();
                const Vec3 n = unit(v.normal);
                std::copy(v.place.begin(), v.place.end(), o.place);
                std::copy(n.begin(), n.end(), o.normal);
                o.corner = half(v.uv[0][0]) | half(v.uv[0][1]) << 16;
                o.pad = 0;
            }
        }
        const size_t first_draw = field.draws.size();
        std::vector<bool> done(parts->size(), false);
        for (size_t i = 0; i < parts->size(); ++i) {
            const Material& look = (*parts)[i].material;
            if (done[i] || look.source != 0 || look.pictures.empty()) continue; // (nothing of a field is laid over)
            RoomLight::Field::Piece& o = field.pieces.emplace_back();
            o = {static_cast<uint32_t>(field.indices.size() / 3), 0, look.test, look.limit, look.cull, picture(look.pictures[0].id), static_cast<int32_t>(look.pictures[0].wrap), look.cull == 0 && in(hand.thin, model.pack, model.number, static_cast<uint32_t>(i)), static_cast<uint32_t>(field.draws.size()), 0};
            for (size_t k = i; k < parts->size(); ++k) {
                const Material& other = (*parts)[k].material;
                if (done[k] || other.source != 0 || other.pictures.empty() || other.pictures[0].id != look.pictures[0].id || other.pictures[0].wrap != look.pictures[0].wrap || other.test != look.test ||
                    other.limit != look.limit || other.cull != look.cull) continue;
                done[k] = true;
                const Part& p = (*parts)[k];
                RoomLight::Field::Draw& draw = field.draws.emplace_back();
                draw.first = static_cast<uint32_t>(field.indices.size() / 3) - o.first;
                draw.count = static_cast<uint32_t>(p.triangles.size());
                if (p.indices >= kOwnLookIndices) draw.known = {p.indices, RoomLight::strip_hash(model.file->data() + p.strip, p.indices)};
                if (p.first < p.vertices.size()) std::copy(p.vertices[p.first].place.begin(), p.vertices[p.first].place.end(), draw.start);
                ++o.draws;
                for (const auto& t : p.triangles) {
                    for (const uint32_t c : t) field.indices.push_back(bases[k] + c);
                }
            }
            o.count = static_cast<uint32_t>(field.indices.size() / 3) - o.first;
            if (o.count == 0) field.pieces.pop_back();
        }
        tile.pieces = static_cast<uint32_t>(field.pieces.size()) - tile.first_piece;
        tile.vertices = static_cast<uint32_t>(field.vertices.size()) - tile.first_vertex;
        if (tile.pieces == 0 && !moves) return false;
        const bool unknown = std::all_of(field.draws.begin() + static_cast<std::ptrdiff_t>(first_draw), field.draws.end(), [](const auto& d) { return d.known.indices == 0; });
        // (All of it laid over, smoke; or it moves and is too small to know again. Where a tile of the ground lies is known without its draw.)
        if (tile.pieces == 0 || (moves && unknown)) {
            field.tiles.pop_back();
            continue;
        }
        for (size_t i = 0; moves && i < hand.passings.size(); ++i) {
            const Hand::Models& cars = hand.passings[i].cars;
            if (cars.pack == model.pack && model.number >= cars.first && model.number <= cars.last) passings[i].cars.push_back({static_cast<uint32_t>(field.tiles.size() - 1), {m.m[3][0], m.m[3][1], m.m[3][2]}});
        }
    }
    return hand.field.empty() || !field.tiles.empty();
}

// The normal of a flat picture of flowers that cover the ground: up, and only so
// far off that as keeps it on the side the picture is seen from.
void look_up(float (&normal)[3]) {
    const float side = std::max(0.2f - normal[1], 0.0f);
    const Vec3 n = unit({side * normal[0], 1 + side * normal[1], side * normal[2]});
    std::copy(n.begin(), n.end(), normal);
}

// The normals of flat pictures that stand for something round: from the middle
// of each piece (what hangs together by a corner) outwards, as on a ball's
// side; its light is then that of the body and not of the board.
void round_off(const Part& part, const Matrix& matrix, RoomScene::Vertex* to) {
    std::vector<uint32_t> of(part.vertices.size());
    const auto root = [&](uint32_t i) {
        while (of[i] != i) i = of[i] = of[of[i]];
        return i;
    };
    for (uint32_t i = 0; i < of.size(); ++i) of[i] = i;
    for (const auto& t : part.triangles) {
        of[root(t[0])] = root(t[1]);
        of[root(t[1])] = root(t[2]);
    }
    struct Box {
        Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
    };
    std::map<uint32_t, Box> boxes;
    for (uint32_t i = 0; i < of.size(); ++i) {
        Box& b = boxes[root(i)];
        const Vec3 p = matrix.placed(part.vertices[i].place);
        for (int c = 0; c < 3; ++c) b.low[c] = std::min(b.low[c], p[c]), b.high[c] = std::max(b.high[c], p[c]);
    }
    for (uint32_t i = 0; i < of.size(); ++i) {
        const Box& b = boxes[root(i)];
        const Vec3 p = matrix.placed(part.vertices[i].place), size = {b.high[0] - b.low[0], b.high[1] - b.low[1], b.high[2] - b.low[2]};
        const float half = 0.5f * std::max({size[0], size[1], size[2], 1.0f});
        Vec3 n;
        for (int c = 0; c < 3; ++c) n[c] = to[i].normal[c] + (p[c] - 0.5f * (b.low[c] + b.high[c])) / half;
        n = unit(n);
        if (n != Vec3{}) std::copy(n.begin(), n.end(), to[i].normal);
    }
}

Vec3 face_of(const std::vector<RoomScene::Vertex>& vertices, const uint32_t* corner) { // (as long as twice its area)
    const float *a = vertices[corner[0]].place, *b = vertices[corner[1]].place, *c = vertices[corner[2]].place;
    return {(b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]), (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]), (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])};
}
// Triangles of one part: a corner that looks far away from where its triangle does is made anew, with the triangle's
// direction. Which of its two sides that is, all of the part says: one triangle's own corners may all look along it.
void own_faces(std::vector<RoomScene::Vertex>& vertices, std::span<RoomScene::Triangle> triangles) {
    const auto turn = [&](const Vec3& n, uint32_t v) { return n[0] * vertices[v].normal[0] + n[1] * vertices[v].normal[1] + n[2] * vertices[v].normal[2]; };
    double all = 0;
    for (const RoomScene::Triangle& t : triangles) {
        const Vec3 n = face_of(vertices, t.corner);
        for (const uint32_t v : t.corner) all += turn(n, v);
    }
    const float side = all < 0 ? -1.0f : 1.0f;
    for (RoomScene::Triangle& t : triangles) {
        const Vec3 n = unit(face_of(vertices, t.corner));
        if (n == Vec3{}) continue;
        for (uint32_t& corner : t.corner) {
            if (side * turn(n, corner) >= 0.5f) continue;
            RoomScene::Vertex v = vertices[corner];
            for (size_t i = 0; i < 3; ++i) v.normal[i] = side * n[i];
            corner = static_cast<uint32_t>(vertices.size());
            vertices.push_back(v);
        }
    }
}

// The colour of the sky's picture in the lowest third of what is over the horizon.
void sky_low(RoomScene& scene) {
    double sum[3] = {}, all = 0;
    for (const RoomScene::Triangle& t : scene.triangles) {
        const RoomLight::Mesh& m = scene.materials[t.material].mesh;
        if ((m.flags & RoomLight::kSky) == 0 || (m.flags >> RoomLight::kLayerShift & 3) == 2) continue;
        const RoomScene::Vertex* v[3];
        for (int k = 0; k < 3; ++k) v[k] = &scene.vertices[t.corner[k]];
        constexpr int kEach = 8;
        for (int i = 0; i < kEach; ++i) {
            for (int j = 0; i + j < kEach; ++j) {
                const float w[3] = {(static_cast<float>(i) + 0.33f) / kEach, (static_cast<float>(j) + 0.33f) / kEach, 1 - (static_cast<float>(i + j) + 0.66f) / kEach};
                float p[3] = {}, c[3] = {}, uv[2] = {};
                for (int k = 0; k < 3; ++k) {
                    for (int a = 0; a < 3; ++a) p[a] += w[k] * v[k]->place[a], c[a] += w[k] * v[k]->colour[a];
                    for (int a = 0; a < 2; ++a) uv[a] += w[k] * v[k]->uv[a];
                }
                const float flat = std::hypot(p[0], p[2]), far = std::hypot(flat, p[1]);
                if (!(p[1] > 0) || p[1] > 0.577f * flat || !(far > 1)) continue; // (0 to 30 degrees)
                // (By how much of the view it takes, about: its size over the square of its distance.)
                Vec3 a{}, b{};
                for (int x = 0; x < 3; ++x) a[x] = (v[1]->place[x] - v[0]->place[x]) / far, b[x] = (v[2]->place[x] - v[0]->place[x]) / far;
                const double much = std::hypot(a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]);
                const RoomLight::Picture* const picture = m.picture >= 0 ? &scene.pictures[static_cast<size_t>(m.picture)] : nullptr;
                for (int x = 0; x < 3; ++x) {
                    float s = c[x];
                    if (picture != nullptr) {
                        const auto texel = [](float at, uint32_t n) { return std::min(static_cast<uint32_t>((at - std::floor(at)) * static_cast<float>(n)), n - 1); };
                        s *= static_cast<float>(picture->pixels[(size_t{texel(uv[1], picture->height)} * picture->width + texel(uv[0], picture->width)) * 4 + static_cast<size_t>(x)]) / 255;
                    }
                    sum[x] += much * s;
                }
                all += much;
            }
        }
    }
    for (int x = 0; x < 3 && all > 0; ++x) scene.sky_low[x] = static_cast<float>(sum[x] / all);
}

// Half as large, until it is no larger than that.
void shrink(RoomLight::Picture& p, uint32_t most) {
    while (std::max(p.width, p.height) > most && std::min(p.width, p.height) > 1) {
        const uint32_t w = p.width / 2, h = p.height / 2;
        std::vector<uint8_t> to(size_t{w} * h * 4);
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t *const a = &p.pixels[size_t{2 * y} * p.width * 4], *const b = a + size_t{p.width} * 4;
            for (uint32_t x = 0; x < w * 4; ++x) {
                const uint32_t l = (x / 4) * 8 + x % 4;
                to[size_t{y} * w * 4 + x] = static_cast<uint8_t>((a[l] + a[l + 4] + b[l] + b[l + 4] + 2) / 4);
            }
        }
        p = {w, h, std::move(to), p.id};
    }
}

RoomLight::Lamp lamp(const Hand::Kind& kind, const Hand::Lamp& at) {
    RoomLight::Lamp o{};
    const Vec3 way = unit(at.way);
    std::copy(at.place.begin(), at.place.end(), o.place);
    std::copy(way.begin(), way.end(), o.way);
    o.radius = kind.radius;
    const size_t n = std::min<size_t>(kind.rings.size(), 4);
    o.cones = static_cast<float>(n);
    constexpr float kDegree = 0.0174533f;
    for (size_t i = 0; i < n; ++i) {
        const Hand::Ring& r = kind.rings[i];
        o.cone[i][0] = r.angle >= 180 ? std::cos(179 * kDegree) : std::cos(0.9f * r.angle * kDegree);
        o.cone[i][1] = r.angle >= 180 ? -2 : std::cos(1.1f * r.angle * kDegree);
        std::copy(r.colour, r.colour + 3, o.colour[i]);
    }
    o.cone[0][2] = kind.flush ? 1 : 0;
    o.cone[0][3] = kind.beam ? kind.reaches : 0;
    o.cone[1][3] = kind.beam && kind.reaches > 0 ? kind.haze : 0;
    return o;
}

// What the lists by hand name and the files have not, or have so that naming it does nothing. `models`: all of the stage's.
void look_for(const std::vector<Model>& models, const Hand& hand, RoomScene& scene) {
    std::map<std::pair<uint32_t, uint32_t>, std::vector<Known>> all;
    for (const Model& m : models) all[{m.pack, m.number}] = read_known(Reader{*m.file}, m.at);
    const auto among = [](const std::vector<Hand::Models>& list, uint32_t pack, uint32_t number) {
        return std::any_of(list.begin(), list.end(), [&](const Hand::Models& m) { return m.pack == pack && number >= m.first && number <= m.last; });
    };
    const auto say = [&](const char* list, uint32_t pack, uint32_t model, uint32_t part, const std::string& what, bool elsewhere = false) {
        const std::string all = std::string(list) + " " + std::to_string(pack) + "/" + std::to_string(model) + (part == UINT32_MAX ? "" : "/" + std::to_string(part)) + ": " + what;
        if (elsewhere) scene.elsewhere.push_back({pack, model, all});
        else scene.unfound.push_back(all);
    };
    // How a list's parts have to be for their name to do something.
    enum Needs : uint32_t { kFile, kRoom, kDraw }; // there; in the room this state has; known as a draw, of whatever kind
    const auto parts = [&](const char* list, const std::vector<Hand::Parts>& named, Needs needs) {
        for (const Hand::Parts& p : named) {
            const auto of = all.find({p.pack, p.model});
            if (of == all.end()) say(list, p.pack, p.model, UINT32_MAX, "no such model");
            else if (of->second.empty()) say(list, p.pack, p.model, UINT32_MAX, "a damaged model");
            else if (p.first >= of->second.size()) say(list, p.pack, p.model, p.first, "it has " + std::to_string(of->second.size()) + " parts");
            else if (needs == kRoom && !among(hand.models, p.pack, p.model) && !among(hand.movers, p.pack, p.model) && !among(hand.field, p.pack, p.model)) say(list, p.pack, p.model, p.first, "not among the models shown", true);
            else {
                // (To 9 or 99: to its end, wherever that is.)
                if (p.last >= of->second.size() && p.last != 9 && p.last != 99) say(list, p.pack, p.model, p.last, "it has " + std::to_string(of->second.size()) + " parts");
                for (size_t k = p.first; k <= p.last && k < of->second.size(); ++k) {
                    const Known& known = of->second[k];
                    if (needs == kDraw ? !known.good : needs == kRoom && !known.place) say(list, p.pack, p.model, static_cast<uint32_t>(k), known.good ? "it is skinned" : "of an unknown kind");
                }
            }
        }
    };
    // (`least` indices: a part of fewer is not known by them. A range may have such among larger ones; all of it may not.)
    const auto whole = [&](const char* list, const std::vector<Hand::Models>& named, uint32_t least, bool shown) {
        for (const Hand::Models& p : named) {
            bool large = false;
            for (uint32_t n = p.first; n <= p.last; ++n) {
                const auto of = all.find({p.pack, n});
                if (of == all.end()) {
                    say(list, p.pack, n, UINT32_MAX, "no such model");
                    break;
                }
                if (of->second.empty()) say(list, p.pack, n, UINT32_MAX, "a damaged model");
                else if (std::none_of(of->second.begin(), of->second.end(), [](const Known& k) { return k.place.has_value(); })) say(list, p.pack, n, UINT32_MAX, "it is skinned");
                else if (shown && !among(hand.models, p.pack, n)) say(list, p.pack, n, UINT32_MAX, "not among the models shown");
                large |= std::any_of(of->second.begin(), of->second.end(), [&](const Known& k) { return k.indices >= least; });
            }
            if (!large && all.contains({p.pack, p.first})) say(list, p.pack, p.first, UINT32_MAX, "no part is large enough to be known again");
        }
    };
    whole("models", hand.models, 0, false);
    whole("loose", hand.loose, 0, false);
    whole("torn", hand.torn, 0, false);
    whole("marks", hand.marks, kMarkIndices, true);
    whole("stands", hand.stands, kMarkIndices, true);
    whole("field", hand.field, 0, false);
    whole("movers", hand.movers, kOwnLookIndices, false);
    whole("rides", hand.rides, kMarkIndices, true);
    for (const Hand::Passing& p : hand.passings) {
        whole("passings", {p.cars}, kOwnLookIndices, false);
        if (!among(hand.movers, p.cars.pack, p.cars.first) || !among(hand.movers, p.cars.pack, p.cars.last)) say("passings", p.cars.pack, p.cars.first, UINT32_MAX, "not in `movers`");
    }
    for (const Hand::Models& t : hand.torn) {
        if (!among(hand.loose, t.pack, t.first) || !among(hand.loose, t.pack, t.last)) say("torn", t.pack, t.first, UINT32_MAX, "not in `loose`");
    }
    for (const auto& [name, list, needs] : std::initializer_list<std::tuple<const char*, const std::vector<Hand::Parts>&, Needs>>{
             {"left_out", hand.left_out, kRoom}, {"sky", hand.sky, kRoom}, {"far", hand.far, kRoom}, {"lamp_parts", hand.lamp_parts, kRoom}, {"dull_lamps", hand.dull_lamps, kRoom},
             {"unseen", hand.unseen, kRoom}, {"mark_parts", hand.mark_parts, kRoom}, {"cards", hand.cards, kRoom}, {"bodies", hand.bodies, kRoom}, {"faces", hand.faces, kRoom}, {"beds", hand.beds, kRoom}, {"water", hand.water, kRoom},
             {"clear", hand.clear, kRoom}, {"shades", hand.shades, kDraw}, {"under_water", hand.under_water, kDraw}, {"as_is", hand.as_is, kDraw}, {"shining", hand.shining, kRoom}, {"painted", hand.painted, kRoom},
             {"thin", hand.thin, kRoom}, {"thin_one_sided", hand.thin_one_sided, kRoom}, {"cloth", hand.cloth, kRoom}, {"lids", hand.lids, kRoom}, {"under_lids", hand.under_lids, kRoom}}) {
        parts(name, list, needs);
    }
    if (!hand.sun && !hand.overcast) parts("bulbs", {hand.bulbs}, kRoom);
    for (const Hand::Glass& g : hand.lit) parts("lit", {g.part}, kRoom);
    for (const Hand::Glow& g : hand.glows) parts("glows", {g.part}, kRoom);
    for (const Hand::Flare& f : hand.flares) parts("flares", {f.sheet}, kFile);
    for (const Hand::Pulse& p : hand.pulses) parts("pulses", {p.known}, kFile);
    for (const Hand::Sheet& s : hand.sheets) parts("sheets", {s.parts}, kRoom);
}

} // namespace

Hand::Sun chosen_sun(const Hand::Sun& sun, const char* asked) {
    Hand::Sun s = sun;
    float strength = 1;
    if (asked == nullptr || std::sscanf(asked, "%f,%f,%f", &s.heading, &s.height, &strength) < 2) return sun;
    for (float& c : s.light) c *= strength;
    return s;
}

// A mark is known by its indices and its first vertex alone. Where another draw of the stage has the same at another place
// (one of a floor's equal tiles), the title's draw of that one would put the whole stage where it is not: no mark then, as
// long as there is a surer one. `of`: what our list calls each; what it names without any use is said.
static void only_sure(std::vector<RoomLight::Mark>& marks, const std::vector<std::string>& of, RoomScene& scene) {
    using Mark = RoomLight::Mark;
    const auto near = [](const float* a, const float* b, float within) { return std::fabs(a[0] - b[0]) <= within && std::fabs(a[1] - b[1]) <= within && std::fabs(a[2] - b[2]) <= within; };
    std::vector<bool> doubtful(marks.size());
    for (size_t i = 0; i < marks.size(); ++i) {
        const Mark& m = marks[i];
        const auto same = [&](uint32_t indices, const float* start) { return indices == m.indices && near(start, m.place, 0.011f); };
        float at[3];
        for (int c = 0; c < 3; ++c) at[c] = m.place[0] * m.turned[0][c] + m.place[1] * m.turned[1][c] + m.place[2] * m.turned[2][c] + m.at[c];
        doubtful[i] = std::any_of(scene.drawn.begin(), scene.drawn.end(), [&](const RoomLight::Drawn& d) { return same(d.indices, d.start) && !near(d.at, at, 1); }) ||
                      std::any_of(marks.begin(), marks.end(), [&](const Mark& o) { return same(o.indices, o.place) && (std::memcmp(o.turned, m.turned, sizeof(m.turned)) != 0 || !near(o.at, m.at, 1)); }) ||
                      std::any_of(scene.loose.begin(), scene.loose.end(), [&](const RoomLight::Loose& l) { return l.rows == 0 && same(l.indices, l.place); }) ||
                      std::any_of(scene.field.draws.begin(), scene.field.draws.end(), [&](const RoomLight::Field::Draw& d) { return same(d.known.indices, d.start); });
    }
    std::map<std::string, bool> sure;
    for (size_t i = 0; i < marks.size(); ++i) sure[of[i]] |= !doubtful[i];
    for (const auto& [name, is] : sure) {
        if (!is) scene.unfound.push_back(name + ": no sure mark, all of it is drawn at another place as well");
    }
    if (std::find(doubtful.begin(), doubtful.end(), false) == doubtful.end()) return;
    size_t i = 0;
    std::erase_if(marks, [&](const Mark&) { return doubtful[i++]; });
}

bool read_scene(std::span<const File> files, const Hand& hand, RoomScene& scene, std::string& why) {
    scene = {};
    const auto no = [&](const char* what) {
        why = what;
        return false;
    };
    std::vector<Model> models = find_models(files);
    const auto one_of = [](const std::vector<Hand::Models>& list, const Model& m) {
        return std::any_of(list.begin(), list.end(), [&](const Hand::Models& h) { return h.pack == m.pack && m.number >= h.first && m.number <= h.last; });
    };
    // (A fire is no part of the room: the list of what the state shows need not have it.)
    for (const Hand::Flare& f : hand.flares) {
        const auto of = std::find_if(models.begin(), models.end(), [&](const Model& m) { return m.pack == f.sheet.pack && m.number == f.sheet.model; });
        const auto parts = of != models.end() && of->placement ? read_model(Reader{*of->file}, of->at) : std::nullopt;
        if (!parts || f.sheet.first >= parts->size() || !read_flare((*parts)[f.sheet.first], *of, find_textures(files), f, scene)) return no("a fire of it");
    }
    for (const Hand::Pulse& p : hand.pulses) {
        RoomLight::Pulse& o = scene.pulses.emplace_back();
        o.burst = static_cast<uint32_t>(scene.bursts.size());
        scene.bursts.emplace_back();
        std::copy(p.start, p.start + 3, o.start);
        // (The brightest of the glows that follow it is its measure: the others' share is that of their brightness.)
        for (const Hand::Glow& g : hand.glows) {
            if (g.pulse == scene.pulses.size() && brightness(g.light) > brightness(o.colour)) std::copy(g.light, g.light + 3, o.colour);
        }
        if (!(brightness(o.colour) > 0)) return no("a changing colour nothing shines in");
    }
    look_for(models, hand, scene);
    for (const Model& m : models) { // (one that is damaged is none)
        const auto layers_of = [&](const std::vector<Hand::Parts>& list, std::vector<RoomLight::Loose>& to) {
            if (std::none_of(list.begin(), list.end(), [&](const Hand::Parts& p) { return p.pack == m.pack && p.model == m.number; })) return;
            const std::vector<Known> layers = read_known(Reader{*m.file}, m.at);
            for (uint32_t k = 0; k < layers.size(); ++k) {
                const Known& p = layers[k];
                if (!in(list, m.pack, m.number, k) || !p.good) continue;
                RoomLight::Loose& o = to.emplace_back();
                o.indices = p.indices;
                o.strip = RoomLight::strip_hash(m.file->data() + p.strip, p.indices);
                if (p.place) {
                    std::copy(p.place->begin(), p.place->end(), o.place);
                    continue;
                }
                o.rows = std::min(p.count, RoomLight::kRows);
                o.stride = p.stride;
                o.look = RoomLight::bytes_hash(m.file->data() + p.rows, size_t{o.rows} * o.stride);
            }
        };
        layers_of(hand.shades, scene.shades);
        layers_of(hand.under_water, scene.under_water);
        layers_of(hand.as_is, scene.as_is);
        for (size_t i = 0; i < hand.pulses.size(); ++i) {
            std::vector<RoomLight::Loose> known;
            layers_of({hand.pulses[i].known}, known);
            if (!known.empty()) scene.pulses[i].known = known.front();
        }
        const auto parts = one_of(hand.loose, m) ? read_model(Reader{*m.file}, m.at) : std::nullopt;
        for (size_t k = 0; parts && k < parts->size(); ++k) {
            const Part& p = (*parts)[k];
            if (p.material.source != 0 || p.vertices.empty() || p.triangles.empty()) continue;
            const Vec3& at = p.vertices[p.first < p.vertices.size() ? p.first : 0].place;
            scene.loose.push_back({p.indices, RoomLight::strip_hash(m.file->data() + p.strip, p.indices), {at[0], at[1], at[2]}, one_of(hand.torn, m)});
        }
        if (std::none_of(hand.painted.begin(), hand.painted.end(), [&](const Hand::Parts& p) { return p.pack == m.pack && p.model == m.number; })) continue;
        const auto all = read_model(Reader{*m.file}, m.at);
        for (uint32_t k = 0; all && k < all->size(); ++k) {
            const Part& p = (*all)[k];
            if (!in(hand.painted, m.pack, m.number, k)) continue;
            if (p.indices < kOwnLookIndices) { // (too like others to be known by them alone)
                if (p.vertices.empty()) continue;
                const Vec3& at = p.vertices[p.first < p.vertices.size() ? p.first : 0].place;
                scene.small_painted.push_back({p.indices, RoomLight::strip_hash(m.file->data() + p.strip, p.indices), {at[0], at[1], at[2]}});
                continue;
            }
            const RoomLight::OwnLook one{p.indices, RoomLight::strip_hash(m.file->data() + p.strip, p.indices)};
            if (std::none_of(scene.painted.begin(), scene.painted.end(), [&](const RoomLight::OwnLook& o) { return o.indices == one.indices && o.strip == one.strip; })) scene.painted.push_back(one);
        }
    }
    std::map<uint32_t, int32_t> picture_numbers;
    const auto picture = [&](uint32_t id) { return picture_numbers.try_emplace(id, static_cast<int32_t>(picture_numbers.size())).first->second; };
    for (const Hand::Passing& p : hand.passings) {
        RoomLight::Passing& o = scene.passings.emplace_back();
        const Vec3 way = unit(p.way);
        std::copy(way.begin(), way.end(), o.way);
        o.low = p.low, o.high = p.high, o.speed = p.speed, o.end = p.end, o.period = p.period;
        o.first = p.place[0] * way[0] + p.place[1] * way[1] + p.place[2] * way[2];
        for (size_t c = 0; c < 3; ++c) o.beside[c] = p.place[c] - o.first * way[c];
        o.step = p.step, o.bursts = p.places, o.burst = static_cast<uint32_t>(scene.bursts.size());
        std::copy(std::begin(p.colour), std::end(p.colour), o.colour);
        for (uint32_t k = 0; k < p.places; ++k) {
            RoomScene::Burst& burst = scene.bursts.emplace_back();
            burst.from = p.from;
            constexpr int kEach = 6;
            for (int i = 0; i < kEach; ++i) {
                const float along = (static_cast<float>(k) + (static_cast<float>(i) + 0.5f) / kEach - 0.5f) * p.step;
                burst.points.insert(burst.points.end(), {p.place[0] + along * way[0], p.place[1] + along * way[1], p.place[2] + along * way[2], 1.0f / kEach});
            }
        }
    }
    if (!read_field(models, hand, scene.field, scene.passings, picture)) return no("a tile of its ground is damaged");
    std::erase_if(models, [&](const Model& m) { return !one_of(hand.models, m); });
    if (models.empty()) return no("its models are not there");
    std::vector<std::optional<std::vector<Part>>> read(models.size());
    side_by_side(models.size(), [&](size_t i) {
        read[i] = read_model(Reader{*models[i].file}, models[i].at);
        if (read[i]) std::for_each(read[i]->begin(), read[i]->end(), right_way_round);
    });
    const bool beams = std::any_of(hand.lamps.begin(), hand.lamps.end(), [&](const Hand::Lamp& l) { return l.kind < hand.kinds.size() && hand.kinds[l.kind].beam; });

    std::vector<std::string> marks_of, rides_of; // (as our list names them)
    const auto listed = [&](bool rides, bool alone, bool chosen, const Model& model) {
        const auto name = [](const char* list, uint32_t pack, uint32_t first, uint32_t last) { return std::string(list) + " " + std::to_string(pack) + "/" + std::to_string(first) + (last != first ? "-" + std::to_string(last) : ""); };
        if (!rides && !alone && chosen) return name("mark_parts", model.pack, model.number, model.number);
        for (const Hand::Models& m : rides ? hand.rides : alone ? hand.marks : hand.stands) {
            if (m.pack == model.pack && model.number >= m.first && model.number <= m.last) return name(rides ? "rides" : alone ? "marks" : "stands", m.pack, m.first, m.last);
        }
        return std::string();
    };
    std::vector<bool> cards; // a picture's: a card's alone
    std::vector<RoomScene::Triangle> layers[4]; // room solid, room cut out, glow solid, glow cut out
    for (size_t i = 0; i < models.size(); ++i) {
        const Model& model = models[i];
        if (!read[i] || !model.placement) return no("a model of it is damaged");
        const bool rides = one_of(hand.rides, model);
        Matrix matrix = model.placement->matrix;
        if (rides) matrix.m[3][1] += RoomLight::Ride::kParked;
        const bool alone = one_of(hand.marks, model), mark = alone || one_of(hand.stands, model);
        for (uint32_t k = 0; k < read[i]->size(); ++k) {
            if (in(hand.as_is, model.pack, model.number, k)) continue;
            const Part& part = (*read[i])[k];
            const Material& m = part.material;
            const auto is = [&](const Hand::Parts& p) { return p.pack == model.pack && p.model == model.number && p.first == k; };
            const bool chosen = in(hand.mark_parts, model.pack, model.number, k);
            if ((chosen || ((mark || rides) && part.indices >= kMarkIndices)) && !part.vertices.empty()) {
                const Vec3& at = part.vertices[part.first < part.vertices.size() ? part.first : 0].place;
                RoomLight::Mark& o = (rides ? scene.ride.marks : scene.marks).emplace_back();
                o.indices = part.indices;
                o.alone = alone || chosen;
                (rides ? rides_of : marks_of).push_back(listed(rides, alone, chosen, model));
                std::copy(at.begin(), at.end(), o.place);
                std::memcpy(o.turned, matrix.m, sizeof(o.turned));
                std::memcpy(o.at, matrix.m[3], sizeof(o.at));
            }
            if (is(hand.bulbs)) {
                std::vector<Vec3> bulbs = bulbs_of(part, matrix);
                std::sort(bulbs.begin(), bulbs.end(), [](const Vec3& a, const Vec3& b) { return std::atan2(a[0], a[2]) < std::atan2(b[0], b[2]); });
                for (const Vec3& b : bulbs) scene.bulbs.insert(scene.bulbs.end(), {b[0], b[1], b[2], b[1] > hand.high ? hand.high_bulb : hand.bulb});
            }
            if (in(hand.left_out, model.pack, model.number, k) || in(hand.shades, model.pack, model.number, k) || (m.target == 2 && in(hand.under_water, model.pack, model.number, k))) continue;
            const bool sky = in(hand.sky, model.pack, model.number, k), hole = sky && m.source != 0 && m.target == 2;
            if (m.source != 0 && m.target != 1 && !hole) {
                // Added to the picture or darkening it: no part of the room. Added
                // in its air: beams painted under the lamps, which stand still,
                // or haze and dust, which drift.
                const bool here = std::all_of(part.vertices.begin(), part.vertices.end(), [&](const Vertex& v) {
                    const Vec3 p = matrix.placed(v.place);
                    return std::max({std::fabs(p[0]), std::fabs(p[1]), std::fabs(p[2])}) < kHaze;
                });
                const uint32_t what = m.scroll[0] != 0 || m.scroll[1] != 0 ? RoomLight::kInTheAir : RoomLight::kPaintedBeam;
                const auto known = [&](const RoomLight::Added& a) { return a.indices == part.indices; };
                // (What a lamp's part adds is its own glow: it stays. So does all that stands
                // still where no lamp has a beam: the shine on a window, a soap bubble.)
                if (m.target == 2 && here && (beams || what == RoomLight::kInTheAir) && !in(hand.lamp_parts, model.pack, model.number, k) && std::none_of(scene.added.begin(), scene.added.end(), known)) scene.added.push_back({part.indices, what});
                continue;
            }
            RoomScene::Material& material = scene.materials.emplace_back(look(m, hand.flat_mirror, picture));
            const Vec3 start = part.vertices.empty() ? Vec3{} : part.vertices[part.first < part.vertices.size() ? part.first : 0].place, at = matrix.placed(start);
            material.model = static_cast<uint32_t>(i);
            scene.drawn.push_back({part.indices, {start[0], start[1], start[2]}, {at[0], at[1], at[2]}});
            const bool lamp_part = in(hand.lamp_parts, model.pack, model.number, k);
            if (sky) material.mesh.flags |= RoomLight::kSky;
            if (hole) material.mesh.flags += 1u << RoomLight::kLayerShift;
            if (lamp_part) material.mesh.flags |= RoomLight::kLampPart;
            for (const Hand::Glow& g : hand.glows) {
                if (g.part.pack == model.pack && g.part.model == model.number && k >= g.part.first && k <= g.part.last) {
                    std::copy(g.light, g.light + 3, material.throws);
                    if (g.pulse == 0 || g.pulse > scene.pulses.size()) continue;
                    const RoomLight::Pulse& pulse = scene.pulses[g.pulse - 1];
                    material.burst = static_cast<int32_t>(pulse.burst);
                    std::fill(material.throws, material.throws + 3, brightness(g.light) / brightness(pulse.colour));
                }
            }
            if (in(hand.far, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kFar;
            if (in(hand.painted, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kPainted;
            if (in(hand.unseen, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kUnseen;
            const bool card = in(hand.cards, model.pack, model.number, k); // (its program knows no light: nothing to keep in it)
            if (card) material.mesh.flags = (material.mesh.flags & ~uint32_t{RoomLight::kShines}) | RoomLight::kThin; // (of a body that is not there: lit from either side)
            if ((in(hand.thin, model.pack, model.number, k) && m.cull == 0) || in(hand.thin_one_sided, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kThin;
            if (in(hand.cloth, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kCloth;
            if (in(hand.lids, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kLid;
            if (in(hand.under_lids, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kUnderLid;
            if ((material.mesh.flags & (RoomLight::kCloth | RoomLight::kLid)) != 0) material.cut_out = true; // (a ray asks which it is)
            const bool dark = (material.mesh.flags & RoomLight::kShines) != 0; // (the title gives it no light)
            if ((hand.sun || hand.overcast) && dark && !sky && !in(hand.shining, model.pack, model.number, k)) {
                material.mesh.flags &= ~uint32_t{RoomLight::kShines};
                if ((material.mesh.flags & RoomLight::kFar) == 0 && part.indices >= kOwnLookIndices) scene.plain.push_back({part.indices, RoomLight::strip_hash(model.file->data() + part.strip, part.indices)});
            }
            const bool water = in(hand.water, model.pack, model.number, k);
            if (water) scene.water.push_back({part.indices, RoomLight::strip_hash(model.file->data() + part.strip, part.indices), {start[0], start[1], start[2]}});
            if (water) {
                material.mesh.flags |= RoomLight::kWater;
                if (hand.lamps_in_water) material.mesh.bumps = -1; // (its waves move; in the file they stand)
                if (material.mesh.mask < 0 && !(material.mesh.mirror > 0)) material.mesh.mirror = 1; // (its file gives a tint, its program mirrors by the angle)
            }
            if (in(hand.clear, model.pack, model.number, k)) material.mesh.flags |= RoomLight::kClear;
            if (cards.size() < picture_numbers.size()) cards.resize(picture_numbers.size(), true);
            for (const int32_t p : {material.mesh.picture, material.mesh.bumps, material.mesh.mask}) {
                if (p >= 0 && !card) cards[static_cast<size_t>(p)] = false;
            }
            if (!card && (material.mesh.flags & (RoomLight::kSky | RoomLight::kFar)) != 0 && part.indices > 0) { // (read whole above)
                const RoomLight::OwnLook one{part.indices, RoomLight::strip_hash(model.file->data() + part.strip, part.indices)};
                if (part.indices >= kOwnLookIndices) scene.own_looks.push_back(one);
                else scene.small_looks.push_back({one.indices, one.strip, {start[0], start[1], start[2]}});
            }
            const uint32_t base = static_cast<uint32_t>(scene.vertices.size());
            if (scene.vertices.size() + part.vertices.size() > kMostVertices) return no("it is too large");
            for (const Vertex& v : part.vertices) {
                RoomScene::Vertex& o = scene.vertices.emplace_back();
                const auto put = [](const Vec3& from, float* to) { std::copy(from.begin(), from.end(), to); };
                put(matrix.placed(v.place), o.place);
                put(unit(matrix.turned(v.normal)), o.normal);
                put(unit(matrix.turned(v.tangent)), o.tangent);
                put(unit(matrix.turned(v.across)), o.across);
                std::copy(v.uv[0].begin(), v.uv[0].end(), o.uv);
                std::copy(v.colour.begin(), v.colour.end(), o.colour);
            }
            if ((material.mesh.flags >> RoomLight::kCullShift & 3) == 2 && normals_inside_out(part, matrix)) {
                for (size_t v = base; v < scene.vertices.size(); ++v) {
                    for (float& c : scene.vertices[v].normal) c = -c;
                }
            } else if (hand.half_mirrored && (material.mesh.flags >> RoomLight::kCullShift & 3) == 2 && !part.vertices.empty()) {
                turn_mirrored(part, matrix, &scene.vertices[base]);
            }
            for (size_t v = base; in(hand.dull_lamps, model.pack, model.number, k) && v < scene.vertices.size(); ++v) {
                for (int c = 0; c < 3; ++c) scene.vertices[v].colour[c] *= kDull;
            }
            for (const Hand::Glass& g : hand.lit) {
                if (g.part.pack == model.pack && g.part.model == model.number && k >= g.part.first && k <= g.part.last && !part.vertices.empty()) light_piece(part, &scene.vertices[base], g.place, g.light);
            }
            if (in(hand.bodies, model.pack, model.number, k)) round_off(part, matrix, &scene.vertices[base]);
            if (in(hand.beds, model.pack, model.number, k)) {
                material.mesh.flags |= RoomLight::kBed;
                for (size_t v = base; v < scene.vertices.size(); ++v) look_up(scene.vertices[v].normal);
            }
            for (const Hand::Sheet& s : hand.sheets) {
                if (s.parts.pack != model.pack || s.parts.model != model.number || k < s.parts.first || k > s.parts.last || s.across == 0 || s.down == 0) continue;
                for (size_t v = base; v < scene.vertices.size(); ++v) {
                    scene.vertices[v].uv[0] /= static_cast<float>(s.across);
                    scene.vertices[v].uv[1] /= static_cast<float>(s.down);
                }
            }
            auto& layer = layers[(sky || lamp_part || water ? 2 : 0) + (material.cut_out ? 1 : 0)];
            const uint32_t number = static_cast<uint32_t>(scene.materials.size() - 1);
            for (const auto& t : part.triangles) layer.push_back({{base + t[0], base + t[1], base + t[2]}, number});
            if (in(hand.faces, model.pack, model.number, k)) own_faces(scene.vertices, std::span(layer).last(part.triangles.size()));
        }
    }
    if (hand.repeats > 0) {
        for (RoomLight::Mark& m : scene.marks) m.repeats = hand.repeats;
    } else {
        only_sure(scene.marks, marks_of, scene);
    }
    only_sure(scene.ride.marks, rides_of, scene);
    // (Under the fight the scenery has a hole, where the tiles lie. For what is thrown up from there: their solid soil.)
    // (Where they go on under the scenery, `under_lids` names them.)
    const bool covered = std::any_of(hand.under_lids.begin(), hand.under_lids.end(), [&](const Hand::Parts& l) {
        return std::any_of(hand.field.begin(), hand.field.end(), [&](const Hand::Models& f) { return f.pack == l.pack && l.model >= f.first && l.model <= f.last; });
    });
    for (const RoomLight::Field::Tile& tile : scene.field.tiles) {
        for (uint32_t k = tile.first_piece; !tile.moves && k < tile.first_piece + tile.pieces; ++k) {
            const RoomLight::Field::Piece& p = scene.field.pieces[k];
            if (p.test != 7 || p.thin) continue;
            RoomScene::Material& material = scene.materials.emplace_back();
            RoomLight::Mesh& m = material.mesh;
            // (A lid too: the tiles lie as the world does, the scenery turns under
            // them, and what they cover of its ground now is open a little later.
            // One lid all together: what lies under a tile's edge has the next one over it.)
            constexpr uint32_t kTiles = 0xFFFE; // (no model has this number)
            material.model = kTiles;
            m.flags = RoomLight::kUnseen | RoomLight::kLid | (covered ? RoomLight::kUnderLid : 0) | p.cull << RoomLight::kCullShift;
            material.cut_out = true;
            m.test = 7;
            m.alpha = m.glow = 1;
            m.picture = p.picture;
            m.picture_wrap = p.wrap;
            m.bumps = m.mask = -1;
            scene.drawn.emplace_back();
            const uint32_t base = static_cast<uint32_t>(scene.vertices.size()), number = static_cast<uint32_t>(scene.materials.size() - 1);
            for (uint32_t i = p.first * 3; i < (p.first + p.count) * 3; ++i) {
                const RoomLight::Field::Vertex& v = scene.field.vertices[tile.first_vertex + scene.field.indices[i]];
                RoomScene::Vertex& o = scene.vertices.emplace_back();
                Vec3 n;
                for (int c = 0; c < 3; ++c) {
                    o.place[c] = v.place[0] * tile.world[0][c] + v.place[1] * tile.world[1][c] + v.place[2] * tile.world[2][c] + tile.world[3][c];
                    n[c] = v.normal[0] * tile.world[0][c] + v.normal[1] * tile.world[1][c] + v.normal[2] * tile.world[2][c];
                }
                n = unit(n);
                std::copy(n.begin(), n.end(), o.normal);
                o.uv[0] = unhalf(v.corner & 0xFFFF), o.uv[1] = unhalf(v.corner >> 16);
                std::fill_n(o.colour, 4, 1.0f);
            }
            for (uint32_t t = 0; t < p.count; ++t) layers[1].push_back({{base + 3 * t, base + 3 * t + 1, base + 3 * t + 2}, number});
        }
    }
    uint32_t* const counts[4] = {&scene.room_solid, &scene.room_cut, &scene.glow_solid, &scene.glow_cut};
    for (int i = 0; i < 4; ++i) {
        *counts[i] = static_cast<uint32_t>(layers[i].size());
        scene.triangles.insert(scene.triangles.end(), layers[i].begin(), layers[i].end());
    }
    if ((hand.triangles != 0 && scene.triangles.size() != hand.triangles) || scene.marks.empty()) {
        return no(("its files are another version's (" + std::to_string(scene.triangles.size()) + " triangles)").c_str());
    }
    if (hand.sun) {
        scene.sun = true;
        scene.bulbs.clear();
        scene.lamps.push_back(sun(chosen_sun(*hand.sun, std::getenv("TTT2_RT_LIGHT_SUN")), scene.bulbs));
    }
    if (hand.overcast && !hand.lamps.empty() && hand.lamps[0].kind < hand.kinds.size()) {
        const Hand::Lamp& l = hand.lamps[0];
        scene.bulbs = {l.place[0], l.place[1], l.place[2], hand.kinds[l.kind].radius};
    }
    scene.outdoors = hand.sun || hand.overcast;
    if (scene.bulbs.empty()) return no("its first lamp is not there");

    const auto textures = find_textures(files);
    std::vector<uint32_t> ids(picture_numbers.size());
    for (const auto& [id, number] : picture_numbers) ids[static_cast<size_t>(number)] = id;
    scene.pictures.resize(ids.size());
    std::atomic<bool> all{true};
    side_by_side(ids.size(), [&](size_t i) {
        const auto t = textures.find(ids[i]);
        if (t == textures.end() || !decode(t->second, scene.pictures[i])) all = false;
        else {
            scene.pictures[i].id = ids[i];
            if (i < cards.size() && cards[i]) shrink(scene.pictures[i], kMostPicture);
        }
    });
    if (!all) return no("a texture of it is missing or of another kind");

    for (const Hand::Lamp& l : hand.lamps) {
        if (l.kind >= hand.kinds.size()) return no("our list of its lamps");
        if (hand.kinds[l.kind].beam) scene.beams.push_back(static_cast<uint32_t>(scene.lamps.size()));
        scene.lamps.push_back(lamp(hand.kinds[l.kind], l));
    }
    for (Hand::Lamp l : hand.riding_lamps) {
        if (l.kind >= hand.kinds.size()) return no("our list of its lamps");
        l.place[1] += RoomLight::Ride::kParked;
        scene.lamps.push_back(lamp(hand.kinds[l.kind], l));
    }
    if (!hand.rides.empty()) {
        scene.ride.period = hand.ride_period;
        if (!(scene.ride.period > 0) || scene.ride.marks.empty()) return no("our list of what rides");
    }
    std::copy(std::begin(hand.night), std::end(hand.night), scene.night);
    std::copy(std::begin(hand.gloss), std::end(hand.gloss), scene.gloss);
    scene.air = hand.air;
    scene.strongest_leads = hand.strongest_leads;
    scene.sky_picture = hand.sky_picture;
    scene.sky_colour = hand.sky_colour;
    if (scene.outdoors) sky_low(scene);
    scene.throws = hand.throws;
    scene.settings = hand.settings;
    scene.shown = hand.shown;
    scene.look = hand.look;
    scene.eye = hand.eye;
    scene.curtains = hand.curtains;
    scene.sight = hand.sight;
    scene.hair = hand.hair;
    scene.thrown = hand.thrown;
    scene.deep_snow = hand.deep_snow;
    scene.plain_maps = hand.plain_maps;
    scene.backs = hand.backs;
    scene.plain_mirrors = hand.plain_mirrors;
    if (scene.bursts.size() > 8) return no("too many lights that come and go"); // (TracedFrame has so many)
    scene.bright_mirrors = hand.bright_mirrors;
    scene.lamps_in_water = hand.lamps_in_water;
    return true;
}

std::vector<std::string> slips(const Hand& hand, const RoomScene& whole, const RoomScene* broken) {
    std::vector<std::string> out = whole.unfound;
    // (One list may serve both states: what the other one shows is no slip.)
    const auto shows = [](const Hand* h, const RoomScene::Elsewhere& e) {
        if (h == nullptr) return false;
        for (const auto* list : {&h->models, &h->movers, &h->field}) {
            if (std::any_of(list->begin(), list->end(), [&](const Hand::Models& m) { return m.pack == e.pack && e.model >= m.first && e.model <= m.last; })) return true;
        }
        return false;
    };
    for (const RoomScene::Elsewhere& e : whole.elsewhere) {
        if (!shows(hand.broken, e)) out.push_back(e.what);
    }
    if (broken == nullptr) return out;
    for (const std::string& what : broken->unfound) out.push_back("after its break: " + what);
    for (const RoomScene::Elsewhere& e : broken->elsewhere) {
        if (!shows(&hand, e)) out.push_back("after its break: " + e.what);
    }
    return out;
}

const Hand* hand_of(uint32_t number) {
    if (number > 999) return nullptr;
    // An archive's entry goes by the CRC-32 of its name, and a stage's first file differs from stage 0's in three digits
    // of it alone: "stg" and the number, a stroke, thirteen letters more. (Of what differs the CRC is linear.)
    const auto crc = [](uint32_t n) {
        uint8_t name[20] = {'s', 't', 'g', static_cast<uint8_t>('0' + n / 100), static_cast<uint8_t>('0' + n / 10 % 10), static_cast<uint8_t>('0' + n % 10), '/'};
        uint32_t c = 0;
        for (const uint8_t b : name) {
            c ^= b;
            for (int i = 0; i < 8; ++i) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
        }
        return c;
    };
    constexpr uint32_t kFirst = 0x3F8C5396; // stage 0's
    const uint32_t entry = crc(number) ^ crc(0) ^ kFirst;
    for (const Hand* const hand : all_hands()) {
        if (hand->first_entry == entry) return hand;
    }
    return nullptr;
}

void put_bursts(const fireworks::Show& show, const Hand& hand, RoomScene& scene) {
    constexpr size_t kMost = 8;
    const size_t many = std::min<size_t>(show.size(), kMost - std::min(scene.bursts.size(), kMost));
    scene.bursts.insert(scene.bursts.begin(), many, {});
    for (RoomLight::Flare& f : scene.flares) f.burst += static_cast<uint32_t>(many);
    for (RoomLight::Passing& p : scene.passings) p.burst += static_cast<uint32_t>(many);
    for (RoomLight::Pulse& p : scene.pulses) p.burst += static_cast<uint32_t>(many);
    for (RoomScene::Material& m : scene.materials) m.burst += m.burst >= 0 ? static_cast<int32_t>(many) : 0;
    for (size_t b = 0; b < many; ++b) {
        RoomScene::Burst& o = scene.bursts[b];
        for (const fireworks::Point& p : show.points(b)) o.points.insert(o.points.end(), {p.place[0], p.place[1], p.place[2], p.share});
        if (b < hand.burst_seen.size()) o.seen = hand.burst_seen[b];
    }
}

} // namespace cafe::gpu::stage
