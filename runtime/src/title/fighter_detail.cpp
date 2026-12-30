// Fighters' detail: an added fighter's drawn model with fewer vertices (fighter_detail.h says what and why).
//
// The steps follow the importer's decimate.py (decimate() without a definition's classes) so that its C core,
// decimate.c, gets what it gets there; what differs is said where it is: the model comes from NUD files (each
// polygon a primitive, its vertex records kept whole), the poses from the TTT2 skeleton (BONE), and the 2P colour
// layers ride on their polygons.

#include "title/fighter_detail.h"

#include "host/display_settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <set>
#include <sstream>
#include <tuple>
#include <thread>
#include <unordered_map>

#if defined(__linux__) || defined(__ANDROID__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

extern "C" int64_t ttt2_decimate_surface(int npos, const double* pos, int nw, const int* wpos, int k, const double* attr,
                                         const int* sj, const double* sw, const double* wnrm, const double* pfactor,
                                         const unsigned char* lock_in, int ntri, int* tri, const int* wpart, int nparts,
                                         const int64_t* quota, const double* params, int64_t target, double* stats,
                                         int npose, const double* ppose, int ngroup, const float* gw, float* gmin,
                                         float* gmax, const double* gsens, const double* pstep, double* bound,
                                         double* dev, int notri, const int* otri, const int* wsurf, double surf_max,
                                         const double* wtex);

namespace cafe::title::fighter_detail {
namespace {

// decimate.py's constants (the generic path's)
constexpr double kWeld = 0.01, kFeatureWeight = 10.0, kFlipCos = 0.2, kNormalCos = 0.0, kCornerCos = -0.5,
                 kSkinWeight = 1.0, kUvWeight = 1.0, kCardUvWeight = 4.0, kNormalScale = 0.5, kRegular = 1e-3,
                 kCardBoundary = 0.5, kMostRelative = 100.0, kFoldStep = 0.25, kFoldBend = 90.0, kPoseWeight = 1.0,
                 kMostRemoved = 0.95;
constexpr int kRelative = 4, kPasses = 6, kInfluences = 8, kStats = 5, kAttr = 5;
// What each part gives up against the body (1): the face 0.7 (and never below kFaceKeep or kFaceShare of its own),
// the hair 0.85, a beard 0.7, the fingers 0.5, the eyelids and eyes nothing (their wedges: any weight on a lid or
// eye joint; the fingers': most weight on a finger joint; both pseudo-parts of the face's and the body's meshes).
// Summons and parked meshes (out of sight at rest: their own pseudo-part, 'away') give up twice the body's share,
// down to kAwayShare of the body's.
const std::map<std::string, double> kPartWeights = {{"fac", 0.7}, {"har", 0.85}, {"fah", 0.7}, {"lid", 0.0},
                                                    {"hand", 0.5}, {"away", 2.0}};
constexpr double kAwayShare = 0.5;
constexpr double kFaceKeep = 3000, kFaceShare = 0.5; // a stock face (kao_O_OBJ) has about 2,400 vertices
constexpr double kParkedBelow = -1000.0; // mm: a polygon wholly below this in the bind pose waits out of sight (the
                                         // tiger) and is not counted in the budget
// model.py's LAYER_OFFSET (mm): a 2P colour layer lies this far along its polygon's vertex normals
constexpr float kLayerOffset = 1.0f;
constexpr double kLayerNear = 0.02; // mm: a layer vertex this close to its polygon's vertex moved by the offset
constexpr double kPi = 3.14159265358979323846;
constexpr size_t kWholeBody = 20000; // vertices: a part this large is a body whatever its name (Azazel's 'fac')
// mm: how far a changed triangle may lie from the first surface of its own polygon, and a removed point from the
// triangles that stand for it (decimate.c's surface and bound rules). Below a pixel at the closest the game shows a
// fighter (an intro's face at 1440p: about 0.3 mm a pixel; a fight's whole body at 1080p: 4 mm): at 2 mm cards
// and thin cloth began to change their outline (local notes, round 3).
constexpr double kSurfaceMm = 1.0;
// degrees: how far the test poses turn every bone that is not one of ttt2_bends' joints (a cloth or hair chain's
// links, the fingers, the face's, the twist helpers): the surface rule holds in those poses too, so no two rows on
// different bones become one (at rest a chain lies flat and straight; Master Raven's ribbons lost half their rows
// and in a fight could not bend: local notes, round 3)
constexpr double kOtherBend = 45.0;
// What a cached reduction is made with (a change here makes the cache's files new ones).
constexpr const char* kVersion = "fighter-detail 5";

// ------------------------------------------------------------------------------------------------ bytes
uint32_t be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }
uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
float bef32(const uint8_t* p) {
    const uint32_t v = be32(p);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
float half(uint16_t h) {
    const uint32_t sign = uint32_t{h & 0x8000u} << 16, e = (h >> 10) & 0x1F, m = h & 0x3FF;
    uint32_t bits;
    if (e == 0) {
        if (m == 0) {
            bits = sign;
        } else { // subnormal
            int exp = -1;
            uint32_t mm = m;
            do {
                ++exp;
                mm <<= 1;
            } while ((mm & 0x400) == 0);
            bits = sign | uint32_t(127 - 15 - exp) << 23 | (mm & 0x3FF) << 13;
        }
    } else if (e == 31) {
        bits = sign | 0x7F800000u | m << 13;
    } else {
        bits = sign | (e + 112) << 23 | m << 13;
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
float behalf(const uint8_t* p) { return half(be16(p)); }
void put32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24);
    p[1] = uint8_t(v >> 16);
    p[2] = uint8_t(v >> 8);
    p[3] = uint8_t(v);
}
void put16(uint8_t* p, uint16_t v) {
    p[0] = uint8_t(v >> 8);
    p[1] = uint8_t(v);
}
uint32_t le32(const uint8_t* p) { return uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24; }
float lef32(const uint8_t* p) {
    const uint32_t v = le32(p);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
void pad16(std::vector<uint8_t>& v) { v.resize((v.size() + 15) & ~size_t{15}, 0); }

// ------------------------------------------------------------------------------------------------ NUD
// (ttt2char/ttt2/nud.py: header 0x30, mesh records of 48 bytes, polygon records of 48, materials, the index,
// vertex and vertex-add clumps, the string table. A vertex type's high nibble picks the skin layout, kept in the
// vertex-add clump with the position and normals; its low nibble the normals; the UV type's high nibble the UV
// sets, bits 1-3 the colour, bit 0 full-precision UVs.)
struct Layout {
    uint32_t a = 0, b = 0;      // bytes a vertex in the vertex clump, the vertex-add clump (0: none)
    bool pos_in_b = false;      // position (3 f32 at the block's start) in the add block
    int nrm = 0;                // 0 none, 4 f32, 2 f16 (in the position's block, at nrm_at)
    uint32_t nrm_at = 0;
    int uv = 0;                 // 0 none, 4 f32, 2 f16: the first UV set, in the vertex block at uv_at
    uint32_t uv_at = 0;
    int skin = 0;               // 0, 0x10 (4 u32 + 4 f32), 0x20 (4 u16 + 4 f16), 0x40 (4 u8 + 4 u8): add block, skin_at
    uint32_t skin_at = 0;
};

bool layout_of(uint8_t vtype, uint8_t uvtype, Layout& l) {
    static const int kPos[8] = {16, 32, 64, 64, -1, -1, 20, 36};
    const int nt = vtype & 0x0F, bt = vtype & 0xF0;
    if (nt > 7 || kPos[nt] < 0) return false;
    const int pos = kPos[nt];
    const int ct = uvtype & 0x0E;
    const int colour = ct == 0 ? 0 : ct == 2 ? 4 : ct == 4 ? 8 : -1;
    if (colour < 0) return false;
    const int sets = uvtype >> 4, set = (uvtype & 1) ? 8 : 4;
    const int skin = bt == 0 ? 0 : bt == 0x10 ? 32 : bt == 0x20 ? 16 : bt == 0x40 ? 8 : -1;
    if (skin < 0) return false;
    l.nrm = (nt >= 1 && nt <= 3) ? 4 : (nt == 6 || nt == 7) ? 2 : 0;
    l.nrm_at = l.nrm == 4 ? 16 : 12;
    l.uv = sets ? ((uvtype & 1) ? 4 : 2) : 0;
    l.skin = bt;
    if (bt == 0) {
        l.a = uint32_t(pos + colour + sets * set);
        l.b = 0;
        l.pos_in_b = false;
        l.uv_at = uint32_t(pos + colour);
    } else {
        l.a = uint32_t(colour + sets * set);
        l.b = uint32_t(pos + skin);
        l.pos_in_b = true;
        l.uv_at = uint32_t(colour);
        l.skin_at = uint32_t(pos);
    }
    return true;
}

struct Poly {
    size_t record = 0;
    uint8_t vtype = 0, uvtype = 0;
    Layout l;
    uint32_t nv = 0;
    std::vector<uint16_t> indices;
    std::vector<uint8_t> a, b; // the vertex records (nv x l.a, nv x l.b)

    const uint8_t* pos_block(uint32_t v) const { return l.pos_in_b ? &b[size_t{v} * l.b] : &a[size_t{v} * l.a]; }
    std::array<double, 3> pos(uint32_t v) const {
        const uint8_t* p = pos_block(v);
        return {bef32(p), bef32(p + 4), bef32(p + 8)};
    }
    std::array<double, 3> nrm(uint32_t v) const {
        if (l.nrm == 0) return {0, 0, 0};
        const uint8_t* p = pos_block(v) + l.nrm_at;
        if (l.nrm == 4) return {bef32(p), bef32(p + 4), bef32(p + 8)};
        return {behalf(p), behalf(p + 2), behalf(p + 4)};
    }
    std::array<double, 2> uv(uint32_t v) const {
        if (l.uv == 0) return {0, 0};
        const uint8_t* p = &a[size_t{v} * l.a + l.uv_at];
        if (l.uv == 4) return {bef32(p), bef32(p + 4)};
        return {behalf(p), behalf(p + 2)};
    }
    void skin(uint32_t v, int joints[4], double weights[4]) const {
        for (int k = 0; k < 4; ++k) joints[k] = 0, weights[k] = 0;
        if (l.skin == 0) return;
        const uint8_t* p = &b[size_t{v} * l.b + l.skin_at];
        for (int k = 0; k < 4; ++k) {
            if (l.skin == 0x10) {
                joints[k] = static_cast<int>(be32(p + 4 * k));
                weights[k] = bef32(p + 16 + 4 * k);
            } else if (l.skin == 0x20) {
                joints[k] = be16(p + 2 * k);
                weights[k] = behalf(p + 8 + 2 * k);
            } else {
                joints[k] = p[k];
                weights[k] = p[4 + k] / 255.0;
            }
        }
    }
};

struct Mesh {
    std::string name;
    std::vector<Poly> polys;
};

struct Nud {
    std::vector<uint8_t> d;
    size_t idx0 = 0, strings = 0;
    std::vector<Mesh> meshes;
};

std::optional<Nud> parse(const std::vector<uint8_t>& d) {
    if (d.size() < 0x30 || std::memcmp(d.data(), "NDP3", 4) != 0) return std::nullopt;
    Nud n;
    n.d = d;
    const uint32_t meshes = be16(&d[10]), desc = be32(&d[16]), isz = be32(&d[20]), vsz = be32(&d[24]),
                   asz = be32(&d[28]);
    const uint64_t idx0 = uint64_t{desc} + 0x30, v0 = idx0 + isz, a0 = v0 + vsz, s0 = a0 + asz;
    if (s0 > d.size()) return std::nullopt;
    n.idx0 = idx0;
    n.strings = s0;
    for (uint32_t k = 0; k < meshes; ++k) {
        const uint64_t p = 0x30 + uint64_t{48} * k;
        if (p + 48 > d.size()) return std::nullopt;
        Mesh mesh;
        const uint64_t name = s0 + be32(&d[p + 32]);
        if (name >= d.size()) return std::nullopt;
        const void* end = std::memchr(&d[name], 0, d.size() - name);
        if (!end) return std::nullopt;
        mesh.name.assign(reinterpret_cast<const char*>(&d[name]), static_cast<const char*>(end));
        const uint32_t npoly = be16(&d[p + 42]), poff = be32(&d[p + 44]);
        for (uint32_t j = 0; j < npoly; ++j) {
            const uint64_t q = poff + uint64_t{48} * j;
            if (q + 48 > d.size()) return std::nullopt;
            Poly poly;
            poly.record = q;
            const uint32_t io = be32(&d[q]), vo = be32(&d[q + 4]), ao = be32(&d[q + 8]);
            poly.nv = be16(&d[q + 12]);
            poly.vtype = d[q + 14];
            poly.uvtype = d[q + 15];
            const uint32_t nidx = be16(&d[q + 32]);
            if (!layout_of(poly.vtype, poly.uvtype, poly.l)) return std::nullopt;
            if (idx0 + io + 2ull * nidx > v0 || v0 + vo + uint64_t{poly.nv} * poly.l.a > a0 ||
                (poly.l.b && a0 + ao + uint64_t{poly.nv} * poly.l.b > s0))
                return std::nullopt;
            poly.indices.resize(nidx);
            for (uint32_t i = 0; i < nidx; ++i) poly.indices[i] = be16(&d[idx0 + io + 2 * i]);
            poly.a.assign(d.begin() + static_cast<ptrdiff_t>(v0 + vo),
                          d.begin() + static_cast<ptrdiff_t>(v0 + vo + uint64_t{poly.nv} * poly.l.a));
            if (poly.l.b)
                poly.b.assign(d.begin() + static_cast<ptrdiff_t>(a0 + ao),
                              d.begin() + static_cast<ptrdiff_t>(a0 + ao + uint64_t{poly.nv} * poly.l.b));
            mesh.polys.push_back(std::move(poly));
        }
        n.meshes.push_back(std::move(mesh));
    }
    return n;
}

// The file again with its polygons' indices and vertices as they are now (nud.write's layout: everything before
// the index clump and the string table as they were; the clumps rebuilt, each polygon's vertex blocks padded to
// 16 bytes, the index clump at its end).
std::vector<uint8_t> write(const Nud& n) {
    std::vector<uint8_t> out(n.d.begin(), n.d.begin() + static_cast<ptrdiff_t>(n.idx0));
    std::vector<uint8_t> ib, vb, ab;
    for (const Mesh& m : n.meshes) {
        for (const Poly& p : m.polys) {
            const uint32_t io = static_cast<uint32_t>(ib.size()), vo = static_cast<uint32_t>(vb.size());
            for (uint16_t x : p.indices) ib.push_back(uint8_t(x >> 8)), ib.push_back(uint8_t(x));
            vb.insert(vb.end(), p.a.begin(), p.a.end());
            pad16(vb);
            uint32_t ao = 0;
            if (p.l.b) {
                ao = static_cast<uint32_t>(ab.size());
                ab.insert(ab.end(), p.b.begin(), p.b.end());
                pad16(ab);
            }
            put32(&out[p.record], io);
            put32(&out[p.record + 4], vo);
            put32(&out[p.record + 8], ao);
            put16(&out[p.record + 12], static_cast<uint16_t>(p.nv));
            put16(&out[p.record + 32], static_cast<uint16_t>(p.indices.size()));
        }
    }
    pad16(ib);
    const size_t strings = n.d.size() - n.strings;
    put32(&out[4], static_cast<uint32_t>(n.idx0 + ib.size() + vb.size() + ab.size() + strings));
    put32(&out[20], static_cast<uint32_t>(ib.size()));
    put32(&out[24], static_cast<uint32_t>(vb.size()));
    put32(&out[28], static_cast<uint32_t>(ab.size()));
    out.insert(out.end(), ib.begin(), ib.end());
    out.insert(out.end(), vb.begin(), vb.end());
    out.insert(out.end(), ab.begin(), ab.end());
    out.insert(out.end(), n.d.begin() + static_cast<ptrdiff_t>(n.strings), n.d.end());
    return out;
}

// nud.strip_to_tris: a strip's triangle k is (s[k], s[k+1], s[k+2]) for even k, (s[k+1], s[k], s[k+2]) for odd,
// 0xFFFF between strips; triangles with a repeated corner left out.
std::vector<std::array<uint32_t, 3>> triangles(const std::vector<uint16_t>& ix) {
    std::vector<std::array<uint32_t, 3>> out;
    size_t start = 0;
    for (size_t i = 0; i <= ix.size(); ++i) {
        if (i < ix.size() && ix[i] != 0xFFFF) continue;
        for (size_t k = start; k + 2 < i; ++k) {
            const uint32_t a = ix[k], b = ix[k + 1], c = ix[k + 2];
            if (a == b || b == c || a == c) continue;
            if ((k - start) % 2 == 0) out.push_back({a, b, c});
            else out.push_back({b, a, c});
        }
        start = i + 1;
    }
    return out;
}

// convert/strips.py stripify: greedy strips (each triangle keeps its orientation), 0xFFFF between them.
std::vector<uint16_t> stripify(const std::vector<std::array<uint32_t, 3>>& input) {
    std::vector<std::array<uint32_t, 3>> tris;
    for (const auto& t : input)
        if (t[0] != t[1] && t[1] != t[2] && t[0] != t[2]) tris.push_back(t);
    std::map<std::pair<uint32_t, uint32_t>, std::vector<size_t>> edge;
    for (size_t i = 0; i < tris.size(); ++i) {
        const auto& t = tris[i];
        edge[{t[0], t[1]}].push_back(i);
        edge[{t[1], t[2]}].push_back(i);
        edge[{t[2], t[0]}].push_back(i);
    }
    std::vector<char> used(tris.size(), 0);
    const auto take = [&](uint32_t a, uint32_t b) -> long {
        const auto it = edge.find({a, b});
        if (it == edge.end()) return -1;
        for (size_t i : it->second)
            if (!used[i]) return static_cast<long>(i);
        return -1;
    };
    const auto third = [&](size_t i, uint32_t a, uint32_t b) {
        for (uint32_t x : tris[i])
            if (x != a && x != b) return x;
        return tris[i][2];
    };
    const auto grow = [&](std::vector<uint32_t> s) {
        while (true) {
            const size_t k = s.size() - 2;
            const uint32_t a = s[s.size() - 2], b = s.back();
            const long i = k % 2 == 0 ? take(a, b) : take(b, a);
            if (i < 0) return s;
            used[static_cast<size_t>(i)] = 1;
            s.push_back(third(static_cast<size_t>(i), a, b));
        }
    };
    const auto free_neighbours = [&](size_t i) {
        const auto& t = tris[i];
        int n = 0;
        const std::pair<uint32_t, uint32_t> es[3] = {{t[0], t[1]}, {t[1], t[2]}, {t[2], t[0]}};
        for (const auto& [x, y] : es) {
            const auto it = edge.find({y, x});
            if (it == edge.end()) continue;
            for (size_t j : it->second)
                if (!used[j]) ++n;
        }
        return n;
    };
    std::vector<int> key(tris.size());
    for (size_t i = 0; i < tris.size(); ++i) key[i] = free_neighbours(i);
    std::vector<size_t> order(tris.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return key[x] < key[y]; });
    std::vector<uint16_t> out;
    for (size_t i : order) {
        if (used[i]) continue;
        used[i] = 1;
        const auto& t = tris[i];
        const std::array<std::array<uint32_t, 3>, 3> rot = {{{t[0], t[1], t[2]}, {t[1], t[2], t[0]}, {t[2], t[0], t[1]}}};
        std::vector<uint32_t> best;
        std::vector<char> best_used;
        for (const auto& r : rot) {
            const std::vector<char> saved = used;
            std::vector<uint32_t> s = grow({r[0], r[1], r[2]});
            if (best.empty() || s.size() > best.size()) {
                best = std::move(s);
                best_used = used;
            }
            used = saved;
        }
        used = std::move(best_used);
        if (!out.empty()) out.push_back(0xFFFF);
        for (uint32_t x : best) out.push_back(static_cast<uint16_t>(x));
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ skeleton
using M4 = std::array<double, 16>; // row-major 4x4

M4 identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }
M4 mul(const M4& a, const M4& b) {
    M4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += a[4 * i + k] * b[4 * k + j];
            r[4 * i + j] = s;
        }
    return r;
}

struct Skeleton {
    std::vector<std::string> names;
    std::vector<int> parents;
    std::vector<M4> world;
};

// ttt2/bone.py: BONE (little-endian): parents, local translations, Euler angles (R = Rz Ry Rx), names (32 bytes).
std::optional<Skeleton> parse_bone(const std::vector<uint8_t>& d) {
    if (d.size() < 0x40 || std::memcmp(d.data(), "BONE", 4) != 0) return std::nullopt;
    const uint32_t n = le32(&d[0x10]);
    uint32_t o[7];
    for (int i = 0; i < 7; ++i) o[i] = le32(&d[0x18 + 4 * i]);
    if (n == 0 || n > 4096 || uint64_t{o[0]} + 4ull * n > d.size() || uint64_t{o[1]} + 12ull * n > d.size() ||
        uint64_t{o[2]} + 12ull * n > d.size() || uint64_t{o[5]} + 32ull * n > d.size())
        return std::nullopt;
    Skeleton s;
    for (uint32_t i = 0; i < n; ++i) {
        const int p = static_cast<int>(le32(&d[o[0] + 4 * i]));
        if (p >= static_cast<int>(i)) return std::nullopt; // (parents first)
        s.parents.push_back(p);
        const char* nm = reinterpret_cast<const char*>(&d[o[5] + 32 * i]);
        s.names.emplace_back(nm, strnlen(nm, 32));
        const double x = lef32(&d[o[2] + 12 * i]), y = lef32(&d[o[2] + 12 * i + 4]), z = lef32(&d[o[2] + 12 * i + 8]);
        const double cx = std::cos(x), sx = std::sin(x), cy = std::cos(y), sy = std::sin(y), cz = std::cos(z),
                     sz = std::sin(z);
        // Rz Ry Rx
        const double rx[9] = {1, 0, 0, 0, cx, -sx, 0, sx, cx}, ry[9] = {cy, 0, sy, 0, 1, 0, -sy, 0, cy},
                     rz[9] = {cz, -sz, 0, sz, cz, 0, 0, 0, 1};
        double zy[9], r[9];
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) {
                zy[3 * a + b] = 0;
                for (int k = 0; k < 3; ++k) zy[3 * a + b] += rz[3 * a + k] * ry[3 * k + b];
            }
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) {
                r[3 * a + b] = 0;
                for (int k = 0; k < 3; ++k) r[3 * a + b] += zy[3 * a + k] * rx[3 * k + b];
            }
        M4 local = identity();
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) local[4 * a + b] = r[3 * a + b];
            local[4 * a + 3] = lef32(&d[o[1] + 12 * i + 4 * a]);
        }
        s.world.push_back(p < 0 ? local : mul(s.world[static_cast<size_t>(p)], local));
    }
    return s;
}

// skeleton.BENDS for TTT2's joints: (joint, the next joint down, degrees)
std::vector<std::tuple<std::string, std::string, double>> ttt2_bends() {
    std::vector<std::tuple<std::string, std::string, double>> b = {
        {"cha:MUNE1_jnt", "cha:MUNE2_jnt", 30}, {"cha:MUNE2_jnt", "cha:KUBI_jnt", 30}, {"cha:KUBI_jnt", "cha:ATAMA_jnt", 30}};
    for (const char* s : {"R", "L"}) {
        const std::string x = s;
        b.emplace_back("cha:SAKOTSU_" + x + "_jnt", "cha:KATA_" + x + "_jnt", 20);
        b.emplace_back("cha:KATA_" + x + "_jnt", "cha:UDE_" + x + "_jnt", 60);
        b.emplace_back("cha:UDE_" + x + "_jnt", "cha:TE_" + x + "_jnt", 90);
        b.emplace_back("cha:MOMO_" + x + "_jnt", "cha:HIZA_" + x + "_jnt", 60);
        b.emplace_back("cha:HIZA_" + x + "_jnt", "cha:ASHI_" + x + "_jnt", 90);
        b.emplace_back("cha:ASHI_" + x + "_jnt", "cha:TSUMASAKI_" + x + "_jnt", 45);
    }
    return b;
}

std::array<double, 9> rotation(const std::array<double, 3>& axis, double angle) {
    const double k[9] = {0, -axis[2], axis[1], axis[2], 0, -axis[0], -axis[1], axis[0], 0};
    double kk[9];
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) {
            kk[3 * a + b] = 0;
            for (int c = 0; c < 3; ++c) kk[3 * a + b] += k[3 * a + c] * k[3 * c + b];
        }
    std::array<double, 9> r{};
    const double s = std::sin(angle), c1 = 1 - std::cos(angle);
    for (int i = 0; i < 9; ++i) r[i] = (i % 4 == 0 ? 1.0 : 0.0) + s * k[i] + c1 * kk[i];
    return r;
}

// skeleton.bend_poses: two test poses ([(bones) changes: posed world x inverse bind]); none without bends. every:
// each other bone turned too, by kOtherBend about its own joint (towards its first child, or on from its parent)
std::vector<std::vector<M4>> bend_poses(const Skeleton& s, bool every) {
    const size_t n = s.names.size();
    std::map<std::string, size_t> idx;
    for (size_t i = 0; i < n; ++i) idx[s.names[i]] = i;
    const auto from_to = [&](size_t a, size_t b) { // (b's joint less a's)
        return std::array<double, 3>{s.world[b][3] - s.world[a][3], s.world[b][7] - s.world[a][7],
                                     s.world[b][11] - s.world[a][11]};
    };
    std::map<size_t, std::pair<std::array<double, 3>, double>> bends; // each turned joint: its segment, the angle
    for (const auto& [a, b, deg] : ttt2_bends())
        if (idx.count(a) && idx.count(b)) bends[idx[a]] = {from_to(idx[a], idx[b]), deg * kPi / 180.0};
    if (bends.empty()) return {};
    if (every) {
        std::vector<int> child(n, -1);
        for (size_t i = n; i-- > 0;)
            if (s.parents[i] >= 0) child[static_cast<size_t>(s.parents[i])] = static_cast<int>(i);
        const auto apart = [](const std::array<double, 3>& v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 1e-6; };
        for (size_t i = 0; i < n; ++i) {
            if (bends.count(i)) continue;
            const int c = child[i], p = s.parents[i];
            std::array<double, 3> seg = {0, 1, 0};
            if (c >= 0 && apart(from_to(i, static_cast<size_t>(c)))) seg = from_to(i, static_cast<size_t>(c));
            else if (p >= 0 && apart(from_to(static_cast<size_t>(p), i))) seg = from_to(static_cast<size_t>(p), i);
            bends[i] = {seg, kOtherBend * kPi / 180.0};
        }
    }
    std::vector<char> carries(n, 0);
    for (const auto& [i, _] : bends) {
        int j = s.parents[i];
        while (j >= 0 && !carries[static_cast<size_t>(j)]) {
            carries[static_cast<size_t>(j)] = 1;
            j = s.parents[static_cast<size_t>(j)];
        }
    }
    std::vector<std::vector<M4>> poses;
    for (int which = 0; which < 2; ++which) {
        std::vector<M4> D(n);
        for (size_t i = 0; i < n; ++i) {
            const int p = s.parents[i];
            const M4 dp = p >= 0 ? D[static_cast<size_t>(p)] : identity();
            const auto it = bends.find(i);
            if (it == bends.end()) {
                D[i] = dp;
                continue;
            }
            auto [seg, angle] = it->second;
            const double sl = std::max(std::sqrt(seg[0] * seg[0] + seg[1] * seg[1] + seg[2] * seg[2]), 1e-9);
            for (double& x : seg) x /= sl;
            const std::array<double, 3> ref = std::abs(seg[2]) < 0.7 ? std::array<double, 3>{0, 0, 1}
                                                                        : std::array<double, 3>{0, 1, 0};
            const auto cross = [](const std::array<double, 3>& u, const std::array<double, 3>& v) {
                return std::array<double, 3>{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                                             u[0] * v[1] - u[1] * v[0]};
            };
            std::array<double, 3> axis = cross(seg, ref);
            if (which) axis = cross(seg, axis);
            const double al = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
            for (double& x : axis) x /= al;
            std::array<double, 3> ra{};
            for (int r = 0; r < 3; ++r) ra[r] = dp[4 * r] * axis[0] + dp[4 * r + 1] * axis[1] + dp[4 * r + 2] * axis[2];
            const auto R = rotation(ra, angle);
            std::array<double, 3> pivot{};
            for (int r = 0; r < 3; ++r)
                pivot[r] = dp[4 * r] * s.world[i][3] + dp[4 * r + 1] * s.world[i][7] + dp[4 * r + 2] * s.world[i][11] +
                           dp[4 * r + 3];
            M4 about = identity();
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) about[4 * r + c] = R[3 * r + c];
                about[4 * r + 3] = pivot[r] - (R[3 * r] * pivot[0] + R[3 * r + 1] * pivot[1] + R[3 * r + 2] * pivot[2]);
            }
            D[i] = mul(about, dp);
        }
        for (size_t i = 0; i < n; ++i) {
            if (bends.count(i) || carries[i]) continue;
            if (s.parents[i] >= 0) D[i] = D[static_cast<size_t>(s.parents[i])];
        }
        poses.push_back(std::move(D));
    }
    return poses;
}

// decimate.skin_groups: each bone's group (bones whose changes are the same in every pose) and each group's bend
void skin_groups(const Skeleton& s, const std::vector<std::vector<M4>>& poses, std::vector<int>& group,
                 std::vector<double>& bend) {
    const size_t n = s.names.size();
    std::vector<std::vector<double>> key(n);
    for (size_t i = 0; i < n; ++i)
        for (const auto& D : poses)
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) {
                    const double v = std::nearbyint(D[i][4 * r + c] * 1e5) / 1e5;
                    key[i].push_back(v == 0 ? 0.0 : v);
                }
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return key[a] < key[b]; });
    group.assign(n, 0);
    int g = -1;
    for (size_t k = 0; k < n; ++k) {
        if (k == 0 || key[order[k]] != key[order[k - 1]]) ++g;
        group[order[k]] = g;
    }
    bend.assign(static_cast<size_t>(g + 1), 0.0);
    for (size_t i = 0; i < n; ++i) {
        int p = s.parents[i];
        while (p >= 0 && group[static_cast<size_t>(p)] == group[i]) p = s.parents[static_cast<size_t>(p)];
        if (p < 0) continue;
        for (const auto& D : poses) {
            double tr = 0;
            for (int a = 0; a < 3; ++a)
                for (int k = 0; k < 3; ++k) tr += D[i][4 * a + k] * D[static_cast<size_t>(p)][4 * a + k];
            const double angle = std::acos(std::clamp((tr - 1) / 2, -1.0, 1.0)) * 180.0 / kPi;
            bend[static_cast<size_t>(group[i])] = std::max(bend[static_cast<size_t>(group[i])], angle / kFoldBend);
        }
    }
}

// ------------------------------------------------------------------------------------------------ the model
bool is_cut(const std::string& mesh) { // the donor's bare-body cuts: never drawn by a default costume
    return mesh.size() >= 6 && mesh.compare(mesh.size() - 6, 6, "_O_OBJ") == 0;
}

std::string short_name(const std::string& mesh) {
    const size_t colon = mesh.rfind(':');
    return colon == std::string::npos ? mesh : mesh.substr(colon + 1);
}

// The part a mesh is of (model.py's part tags: `<body>_fac`, `_har`, `_fah`, ...; anything else 'body').
std::string part_of(const std::string& mesh, const std::string& body) {
    const std::string n = short_name(mesh);
    if (n.size() >= body.size() + 4 && n.compare(0, body.size(), body) == 0 && n[body.size()] == '_') {
        const std::string t = n.substr(body.size() + 1, 3);
        if (std::all_of(t.begin(), t.end(), [](char c) { return c >= 'a' && c <= 'z'; })) return t;
    }
    return "body";
}

// decimate.CARD_NAMES: 'hair|(?:^|_)har(?:_|$)|lash|brow', any case
bool card_name(const std::string& material) {
    std::string m = material;
    for (char& c : m) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (m.find("hair") != std::string::npos || m.find("lash") != std::string::npos ||
        m.find("brow") != std::string::npos)
        return true;
    for (size_t at = m.find("har"); at != std::string::npos; at = m.find("har", at + 1)) {
        const bool before = at == 0 || m[at - 1] == '_', after = at + 3 == m.size() || m[at + 3] == '_';
        if (before && after) return true;
    }
    return false;
}

struct Source { // a polygon of the model: its file, mesh, number, and its 2P colour layer (if any)
    std::string file;
    size_t mesh = 0, poly = 0;
    long layer = -1; // the layer polygon's number in the same mesh
};

double tri_area3(const double* a, const double* b, const double* c) {
    const double e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const double x = e1[1] * e2[2] - e1[2] * e2[1], y = e1[2] * e2[0] - e1[0] * e2[2], z = e1[0] * e2[1] - e1[1] * e2[0];
    return 0.5 * std::sqrt(x * x + y * y + z * z);
}
double tri_area2(const double* a, const double* b, const double* c) {
    const double e1[2] = {b[0] - a[0], b[1] - a[1]}, e2[2] = {c[0] - a[0], c[1] - a[1]};
    return 0.5 * std::abs(e1[0] * e2[1] - e1[1] * e2[0]);
}

// decimate._quotas
std::vector<int64_t> quotas(const std::vector<int64_t>& sizes, const std::vector<double>& share, int64_t target,
                            const std::vector<char>& stuck, const std::vector<int64_t>& floor) {
    const size_t n = sizes.size();
    std::vector<char> free(n);
    bool any = false;
    int64_t total = 0;
    for (size_t i = 0; i < n; ++i) {
        free[i] = !stuck[i] && share[i] > 0 && sizes[i] > floor[i];
        any = any || free[i];
        total += sizes[i];
    }
    const double need = static_cast<double>(total - target);
    if (!any || need <= 0) return sizes;
    const auto removed = [&](double r, std::vector<double>* out) {
        double sum = 0;
        for (size_t i = 0; i < n; ++i) {
            const double v = free[i] ? std::min(std::min(kMostRemoved, share[i] * r) * static_cast<double>(sizes[i]),
                                                static_cast<double>(sizes[i] - floor[i]))
                                     : 0.0;
            if (out) (*out)[i] = v;
            sum += v;
        }
        return sum;
    };
    double lo = 0, hi = 1;
    while (removed(hi, nullptr) < need && hi < 1e6) hi *= 2;
    for (int k = 0; k < 60; ++k) {
        const double mid = 0.5 * (lo + hi);
        if (removed(mid, nullptr) < need) lo = mid;
        else hi = mid;
    }
    std::vector<double> r(n);
    removed(hi, &r);
    std::vector<int64_t> q(n);
    for (size_t i = 0; i < n; ++i) q[i] = sizes[i] - static_cast<int64_t>(std::ceil(r[i]));
    return q;
}

std::vector<int64_t> live_by_part(const std::vector<int>& tri, const std::vector<int>& wpart, size_t nparts) {
    std::vector<int64_t> out(nparts, 0);
    std::vector<char> seen(wpart.size(), 0);
    for (size_t t = 0; t + 2 < tri.size(); t += 3) {
        if (tri[t] < 0) continue;
        for (int c = 0; c < 3; ++c) {
            const int w = tri[t + static_cast<size_t>(c)];
            if (!seen[static_cast<size_t>(w)]) seen[static_cast<size_t>(w)] = 1, ++out[static_cast<size_t>(wpart[static_cast<size_t>(w)])];
        }
    }
    return out;
}

using Key3 = std::array<int64_t, 3>;
struct Key3Hash {
    size_t operator()(const Key3& k) const {
        return std::hash<int64_t>()(k[0] * 73856093 ^ k[1] * 19349663 ^ k[2] * 83492791);
    }
};

} // namespace

std::vector<std::string> drawn_files(const fs::path& pack, const std::string& body, bool own) {
    std::vector<std::string> out{body + ".nud"};
    std::error_code ec;
    if (own) {
        for (const char* part : {"parts/model/900.nud", "parts/model/901.nud"})
            if (fs::is_regular_file(pack / part, ec)) out.emplace_back(part);
    }
    return out;
}

std::map<std::string, std::vector<uint8_t>> reduce(const std::map<std::string, std::vector<uint8_t>>& files,
                                                   const std::vector<uint8_t>& bon, const std::string& body,
                                                   const Options& options, std::string* log) {
    const auto say = [&](const std::string& s) {
        if (log) *log += s + "\n";
    };
    std::map<std::string, Nud> nuds;
    for (const auto& [name, bytes] : files) {
        auto n = parse(bytes);
        if (!n) {
            say(name + ": not a model this reads; left as it is");
            return {};
        }
        nuds.emplace(name, std::move(*n));
    }
    const auto skeleton = parse_bone(bon);
    if (!skeleton) {
        say(body + ".bon: not a skeleton this reads");
        return {};
    }

    // ---- the polygons and their layers
    std::vector<Source> sources;
    std::map<std::tuple<std::string, size_t, size_t>, char> layer_polys;
    for (auto& [name, nud] : nuds) {
        for (size_t mi = 0; mi < nud.meshes.size(); ++mi) {
            const Mesh& mesh = nud.meshes[mi];
            if (is_cut(mesh.name)) continue;
            // a layer: every vertex within kLayerNear of another polygon's vertex moved kLayerOffset along its
            // (unit) normal
            std::vector<long> layer_of(mesh.polys.size(), -1);
            for (size_t bi = 0; bi < mesh.polys.size(); ++bi) {
                const Poly& b = mesh.polys[bi];
                if (b.l.nrm == 0) continue;
                std::unordered_map<Key3, std::vector<std::array<double, 3>>, Key3Hash> grid;
                for (uint32_t v = 0; v < b.nv; ++v) {
                    auto p = b.pos(v);
                    auto nr = b.nrm(v);
                    const double l = std::max(std::sqrt(nr[0] * nr[0] + nr[1] * nr[1] + nr[2] * nr[2]), 1e-12);
                    for (int k = 0; k < 3; ++k) p[k] += nr[k] / l * kLayerOffset;
                    grid[{int64_t(std::floor(p[0] / 0.1)), int64_t(std::floor(p[1] / 0.1)), int64_t(std::floor(p[2] / 0.1))}]
                        .push_back(p);
                }
                for (size_t li = 0; li < mesh.polys.size(); ++li) {
                    if (li == bi || layer_of[li] >= 0 || mesh.polys[li].nv == 0) continue;
                    const Poly& L = mesh.polys[li];
                    uint32_t near = 0;
                    for (uint32_t v = 0; v < L.nv; ++v) {
                        const auto p = L.pos(v);
                        bool found = false;
                        const int64_t cx = int64_t(std::floor(p[0] / 0.1)), cy = int64_t(std::floor(p[1] / 0.1)),
                                      cz = int64_t(std::floor(p[2] / 0.1));
                        for (int64_t dx = -1; dx <= 1 && !found; ++dx)
                            for (int64_t dy = -1; dy <= 1 && !found; ++dy)
                                for (int64_t dz = -1; dz <= 1 && !found; ++dz) {
                                    const auto it = grid.find({cx + dx, cy + dy, cz + dz});
                                    if (it == grid.end()) continue;
                                    for (const auto& q : it->second) {
                                        const double d0 = q[0] - p[0], d1 = q[1] - p[1], d2 = q[2] - p[2];
                                        if (d0 * d0 + d1 * d1 + d2 * d2 < kLayerNear * kLayerNear) {
                                            found = true;
                                            break;
                                        }
                                    }
                                }
                        near += found;
                    }
                    if (near >= L.nv * 0.999) layer_of[li] = static_cast<long>(bi);
                }
            }
            std::vector<long> layer_over(mesh.polys.size(), -1); // base -> its layer
            for (size_t li = 0; li < mesh.polys.size(); ++li)
                if (layer_of[li] >= 0 && layer_over[static_cast<size_t>(layer_of[li])] < 0)
                    layer_over[static_cast<size_t>(layer_of[li])] = static_cast<long>(li);
                else if (layer_of[li] >= 0)
                    layer_of[li] = -1; // (a second layer over one polygon: an ordinary polygon)
            for (size_t pi = 0; pi < mesh.polys.size(); ++pi) {
                if (layer_of[pi] >= 0) {
                    layer_polys[{name, mi, pi}] = 1;
                    continue;
                }
                sources.push_back({name, mi, pi, layer_over[pi]});
            }
        }
    }

    // ---- one vertex stream: each polygon's vertices; a vertex the polygon's layer covers is one of its own per
    // layer vertex (the layer's UV in its key: a wedge of its own, so the layer's border and seams stay seams)
    struct Vertex {
        size_t source = 0;
        uint32_t base = 0;
        long layer = -1;
    };
    std::vector<Vertex> verts;
    std::vector<std::vector<std::array<uint32_t, 3>>> prim_tris(sources.size()); // over the stream
    size_t layered = 0;
    for (size_t si = 0; si < sources.size(); ++si) {
        const Source& src = sources[si];
        const Poly& p = nuds.at(src.file).meshes[src.mesh].polys[src.poly];
        const auto base_tris = triangles(p.indices);
        std::map<std::pair<uint32_t, long>, uint32_t> stream; // (base vertex, layer vertex) -> stream vertex
        const auto add = [&](uint32_t v, long l) {
            const auto [it, fresh] = stream.try_emplace({v, l}, static_cast<uint32_t>(verts.size()));
            if (fresh) verts.push_back({si, v, l});
            return it->second;
        };
        std::vector<std::array<long, 3>> twin(base_tris.size(), {-1, -1, -1});
        if (src.layer >= 0) {
            // the layer's triangles over its polygon's (by the points under them: a layer vertex less the offset
            // along the nearest base vertex's normal, welded)
            const Poly& L = nuds.at(src.file).meshes[src.mesh].polys[static_cast<size_t>(src.layer)];
            const auto weld = [](const std::array<double, 3>& q) {
                return Key3{static_cast<int64_t>(std::nearbyint(q[0] / kWeld)), static_cast<int64_t>(std::nearbyint(q[1] / kWeld)),
                            static_cast<int64_t>(std::nearbyint(q[2] / kWeld))};
            };
            std::unordered_map<Key3, std::vector<uint32_t>, Key3Hash> moved; // base vertices by their moved point (0.1 cells)
            std::vector<std::array<double, 3>> moved_pos(p.nv);
            for (uint32_t v = 0; v < p.nv; ++v) {
                auto q = p.pos(v);
                auto nr = p.nrm(v);
                const double l = std::max(std::sqrt(nr[0] * nr[0] + nr[1] * nr[1] + nr[2] * nr[2]), 1e-12);
                for (int k = 0; k < 3; ++k) q[k] += nr[k] / l * kLayerOffset;
                moved_pos[v] = q;
                moved[{int64_t(std::floor(q[0] / 0.1)), int64_t(std::floor(q[1] / 0.1)), int64_t(std::floor(q[2] / 0.1))}]
                    .push_back(v);
            }
            std::vector<Key3> lpoint(L.nv);
            for (uint32_t v = 0; v < L.nv; ++v) {
                const auto q = L.pos(v);
                double best = 1e300;
                long bv = -1;
                const int64_t cx = int64_t(std::floor(q[0] / 0.1)), cy = int64_t(std::floor(q[1] / 0.1)), cz = int64_t(std::floor(q[2] / 0.1));
                for (int64_t dx = -1; dx <= 1; ++dx)
                    for (int64_t dy = -1; dy <= 1; ++dy)
                        for (int64_t dz = -1; dz <= 1; ++dz) {
                            const auto it = moved.find({cx + dx, cy + dy, cz + dz});
                            if (it == moved.end()) continue;
                            for (uint32_t b : it->second) {
                                const auto& m = moved_pos[b];
                                const double d = (m[0] - q[0]) * (m[0] - q[0]) + (m[1] - q[1]) * (m[1] - q[1]) +
                                                 (m[2] - q[2]) * (m[2] - q[2]);
                                if (d < best) best = d, bv = b;
                            }
                        }
                lpoint[v] = bv >= 0 ? weld(p.pos(static_cast<uint32_t>(bv))) : Key3{INT64_MIN, INT64_MIN, INT64_MIN};
            }
            // a layer triangle by its points (rotated so the smallest comes first; winding kept)
            std::map<std::array<Key3, 3>, std::array<uint32_t, 3>> by_points;
            for (const auto& t : triangles(L.indices)) {
                std::array<Key3, 3> k = {lpoint[t[0]], lpoint[t[1]], lpoint[t[2]]};
                std::array<uint32_t, 3> c = t;
                while (!(k[0] <= k[1] && k[0] <= k[2])) {
                    std::rotate(k.begin(), k.begin() + 1, k.end());
                    std::rotate(c.begin(), c.begin() + 1, c.end());
                }
                by_points.emplace(k, c);
            }
            for (size_t t = 0; t < base_tris.size(); ++t) {
                std::array<Key3, 3> k;
                for (int c = 0; c < 3; ++c) k[static_cast<size_t>(c)] = weld(p.pos(base_tris[t][static_cast<size_t>(c)]));
                int r = 0;
                while (!(k[0] <= k[1] && k[0] <= k[2])) {
                    std::rotate(k.begin(), k.begin() + 1, k.end());
                    ++r;
                }
                const auto it = by_points.find(k);
                if (it == by_points.end()) continue;
                for (int c = 0; c < 3; ++c) twin[t][static_cast<size_t>((c + r) % 3)] = it->second[static_cast<size_t>(c)];
            }
        }
        for (size_t t = 0; t < base_tris.size(); ++t) {
            const bool covered = twin[t][0] >= 0;
            layered += covered;
            std::array<uint32_t, 3> s;
            for (int c = 0; c < 3; ++c)
                s[static_cast<size_t>(c)] = add(base_tris[t][static_cast<size_t>(c)], covered ? twin[t][static_cast<size_t>(c)] : -1);
            prim_tris[si].push_back(s);
        }
    }
    const size_t n = verts.size();
    if (n == 0) return {};
    std::vector<double> pos(3 * n), nrm(3 * n), uv(2 * n), lu(2 * n, 1e30), weights(4 * n);
    std::vector<int> joints(4 * n);
    for (size_t i = 0; i < n; ++i) {
        const Source& src = sources[verts[i].source];
        const Poly& p = nuds.at(src.file).meshes[src.mesh].polys[src.poly];
        const auto q = p.pos(verts[i].base);
        const auto nr = p.nrm(verts[i].base);
        const auto u = p.uv(verts[i].base);
        for (int k = 0; k < 3; ++k) pos[3 * i + k] = q[static_cast<size_t>(k)], nrm[3 * i + k] = nr[static_cast<size_t>(k)];
        uv[2 * i] = u[0];
        uv[2 * i + 1] = u[1];
        p.skin(verts[i].base, &joints[4 * i], &weights[4 * i]);
        if (verts[i].layer >= 0) {
            const Poly& L = nuds.at(src.file).meshes[src.mesh].polys[static_cast<size_t>(src.layer)];
            const auto v = L.uv(static_cast<uint32_t>(verts[i].layer));
            lu[2 * i] = v[0];
            lu[2 * i + 1] = v[1];
        }
    }
    size_t before = 0;
    for (const auto& t : prim_tris) {
        std::set<uint32_t> used;
        for (const auto& x : t) used.insert(x.begin(), x.end());
        before += used.size();
    }
    // ---- the budget: the vertices drawn (layers' included) of the polygons out at rest; a polygon skinned to
    // summons' bones alone, or wholly below kParkedBelow, waits out of sight: not counted ('away' below)
    std::vector<char> summoned(skeleton->names.size(), 0);
    for (int b : options.summon_bones)
        if (b >= 0 && static_cast<size_t>(b) < summoned.size()) summoned[static_cast<size_t>(b)] = 1;
    for (size_t b = 0; b < summoned.size(); ++b) // (parents first)
        if (const int up = skeleton->parents[b]; up >= 0 && summoned[static_cast<size_t>(up)]) summoned[b] = 1;
    std::vector<char> hidden(sources.size(), 0);
    size_t visible = 0, waiting = 0;
    for (size_t si = 0; si < sources.size(); ++si) {
        const Source& src = sources[si];
        const Poly& p = nuds.at(src.file).meshes[src.mesh].polys[src.poly];
        std::set<uint32_t> used;
        for (const auto& t : prim_tris[si])
            for (uint32_t x : t) used.insert(verts[x].base);
        bool by_skin = p.l.skin != 0 && !used.empty(), parked = !used.empty();
        for (uint32_t v : used) {
            int j[4];
            double w[4];
            p.skin(v, j, w);
            for (int c = 0; c < 4; ++c)
                if (w[c] > 0 && (j[c] < 0 || static_cast<size_t>(j[c]) >= summoned.size() || !summoned[static_cast<size_t>(j[c])]))
                    by_skin = false;
            parked = parked && p.pos(v)[1] < kParkedBelow;
        }
        hidden[si] = by_skin || parked;
        const size_t drawn = used.size() + (src.layer >= 0 ? nuds.at(src.file).meshes[src.mesh].polys[static_cast<size_t>(src.layer)].nv : 0);
        (hidden[si] ? waiting : visible) += drawn;
    }
    if (visible <= options.budget) {
        say(body + ": " + std::to_string(visible) + " vertices drawn at rest (" + std::to_string(waiting) +
            " more waiting): left as it is");
        return {};
    }
    const double share = static_cast<double>(options.budget) / static_cast<double>(visible);
    const int64_t target = static_cast<int64_t>(static_cast<double>(before) * share);

    // ---- points: vertices within kWeld (sorted as numpy.unique sorts the rounded rows)
    std::vector<Key3> wkey(n);
    for (size_t i = 0; i < n; ++i)
        for (int k = 0; k < 3; ++k) wkey[i][static_cast<size_t>(k)] = static_cast<int64_t>(std::nearbyint(pos[3 * i + k] / kWeld));
    std::vector<size_t> ord(n);
    std::iota(ord.begin(), ord.end(), 0);
    std::stable_sort(ord.begin(), ord.end(), [&](size_t a, size_t b) { return wkey[a] < wkey[b]; });
    std::vector<int> pid(n);
    int npos = 0;
    for (size_t k = 0; k < n; ++k) {
        if (k > 0 && wkey[ord[k]] != wkey[ord[k - 1]]) ++npos;
        pid[ord[k]] = npos;
    }
    ++npos;
    std::vector<size_t> rep(static_cast<size_t>(npos));
    for (size_t i = 0; i < n; ++i) rep[static_cast<size_t>(pid[i])] = i; // (the last vertex at a point)

    // ---- wedges: a primitive's vertices at a point with the same normal, UV, skin (and layer UV)
    const auto round_to = [](double x, double scale) {
        const double r = std::nearbyint(x * scale) / scale;
        return r == 0 ? 0.0 : r;
    };
    std::vector<uint32_t> wvert;
    std::vector<int> wprim;
    std::vector<int> tri; // wedge triangles
    std::vector<int> tprim;
    for (size_t si = 0; si < sources.size(); ++si) {
        std::vector<uint32_t> used;
        for (const auto& t : prim_tris[si]) used.insert(used.end(), t.begin(), t.end());
        std::sort(used.begin(), used.end());
        used.erase(std::unique(used.begin(), used.end()), used.end());
        if (used.empty()) continue;
        std::vector<std::vector<double>> akey(used.size());
        for (size_t k = 0; k < used.size(); ++k) {
            const size_t i = used[k];
            auto& a = akey[k];
            a.push_back(pid[i]);
            for (int c = 0; c < 3; ++c) a.push_back(round_to(nrm[3 * i + c], 1e4));
            for (int c = 0; c < 2; ++c) a.push_back(round_to(uv[2 * i + c], 1e6));
            for (int c = 0; c < kInfluences; ++c) a.push_back(c < 4 ? joints[4 * i + c] : 0);
            for (int c = 0; c < kInfluences; ++c) a.push_back(c < 4 ? round_to(weights[4 * i + c], 1e4) : 0.0);
            a.push_back(lu[2 * i] == 1e30 ? 1e30 : round_to(lu[2 * i], 1e6));
            a.push_back(lu[2 * i + 1] == 1e30 ? 1e30 : round_to(lu[2 * i + 1], 1e6));
        }
        std::vector<size_t> o(used.size());
        std::iota(o.begin(), o.end(), 0);
        std::stable_sort(o.begin(), o.end(), [&](size_t a, size_t b) { return akey[a] < akey[b]; });
        std::unordered_map<uint32_t, int> vmap;
        const int base = static_cast<int>(wvert.size());
        int w = -1;
        for (size_t k = 0; k < o.size(); ++k) {
            if (k == 0 || akey[o[k]] != akey[o[k - 1]]) {
                ++w;
                wvert.push_back(used[o[k]]); // (the first of its equals: numpy.unique's return_index)
                wprim.push_back(static_cast<int>(si));
            }
            vmap[used[o[k]]] = base + w;
        }
        for (const auto& t : prim_tris[si]) {
            for (uint32_t x : t) tri.push_back(vmap.at(x));
            tprim.push_back(static_cast<int>(si));
        }
    }
    const int nw = static_cast<int>(wvert.size());
    std::vector<int> wpos(static_cast<size_t>(nw));
    for (int w = 0; w < nw; ++w) wpos[static_cast<size_t>(w)] = pid[wvert[static_cast<size_t>(w)]];
    // triangles over one point twice left out
    {
        std::vector<int> t2, p2;
        for (size_t t = 0; t < tprim.size(); ++t) {
            const int a = wpos[static_cast<size_t>(tri[3 * t])], b = wpos[static_cast<size_t>(tri[3 * t + 1])],
                      c = wpos[static_cast<size_t>(tri[3 * t + 2])];
            if (a == b || b == c || a == c) continue;
            t2.insert(t2.end(), {tri[3 * t], tri[3 * t + 1], tri[3 * t + 2]});
            p2.push_back(tprim[t]);
        }
        tri.swap(t2);
        tprim.swap(p2);
    }
    const size_t ntri = tprim.size();
    if (ntri == 0) return {};
    const auto P = [&](int point, int k) { return pos[3 * rep[static_cast<size_t>(point)] + static_cast<size_t>(k)]; };
    // positions in mean edge lengths
    std::vector<double> edge(3 * ntri);
    double esum = 0;
    for (size_t t = 0; t < ntri; ++t)
        for (int k = 0; k < 3; ++k) {
            const int a = wpos[static_cast<size_t>(tri[3 * t + k])], b = wpos[static_cast<size_t>(tri[3 * t + (k + 1) % 3])];
            const double d0 = P(b, 0) - P(a, 0), d1 = P(b, 1) - P(a, 1), d2 = P(b, 2) - P(a, 2);
            edge[3 * t + k] = std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
            esum += edge[3 * t + k];
        }
    const double scale = 1.0 / std::max(esum / static_cast<double>(3 * ntri), 1e-12);
    std::vector<double> ppos(3 * static_cast<size_t>(npos));
    for (int p = 0; p < npos; ++p)
        for (int k = 0; k < 3; ++k) ppos[3 * static_cast<size_t>(p) + static_cast<size_t>(k)] = P(p, k) * scale;
    // the bent poses (posed_points: linear blend skinning by each point's own joints and weights): every bone turned,
    // for the surface rule and the poses' quadrics; the folds' groups below from the joints' bends alone (with every
    // bone its own group the groups' weights would take nw x 260 floats three times over)
    const auto poses = bend_poses(*skeleton, true);
    const size_t nbones = skeleton->names.size();
    std::vector<double> ppose(poses.empty() ? 3 : poses.size() * 3 * static_cast<size_t>(npos), 0.0);
    for (size_t k = 0; k < poses.size(); ++k)
        for (int p = 0; p < npos; ++p) {
            const size_t i = rep[static_cast<size_t>(p)];
            double sum = 0;
            for (int c = 0; c < 4; ++c) sum += weights[4 * i + c];
            sum = std::max(sum, 1e-12);
            double M[12] = {};
            for (int c = 0; c < 4; ++c) {
                const size_t j = static_cast<size_t>(joints[4 * i + c]);
                if (j >= nbones) continue;
                const double w = weights[4 * i + c] / sum;
                for (int e = 0; e < 12; ++e) M[e] += w * poses[k][j][static_cast<size_t>(e)];
            }
            for (int r = 0; r < 3; ++r)
                ppose[(k * static_cast<size_t>(npos) + static_cast<size_t>(p)) * 3 + static_cast<size_t>(r)] =
                    (M[4 * r] * pos[3 * i] + M[4 * r + 1] * pos[3 * i + 1] + M[4 * r + 2] * pos[3 * i + 2] + M[4 * r + 3]) * scale;
        }

    // ---- attributes (UVs in what their texture covers, normals), cards, parts
    std::vector<double> attr(static_cast<size_t>(nw) * kAttr);
    // the surface's length a unit of a wedge's UV channels stands for (round its corner: a face's texture is denser
    // at the front than behind): its texture may slide along the surface no further than its shape may move (a hair
    // card's strands are its texture)
    std::vector<double> wtex(static_cast<size_t>(nw), 0.0), wa3(static_cast<size_t>(nw), 0.0),
        wauv(static_cast<size_t>(nw), 0.0);
    for (int w = 0; w < nw; ++w)
        for (int c = 0; c < 3; ++c)
            attr[static_cast<size_t>(w) * kAttr + 2 + static_cast<size_t>(c)] = nrm[3 * wvert[static_cast<size_t>(w)] + static_cast<size_t>(c)] * kNormalScale;
    std::set<std::string> tag_set;
    std::vector<std::string> prim_part(sources.size()), prim_material(sources.size());
    for (size_t si = 0; si < sources.size(); ++si) {
        const Mesh& m = nuds.at(sources[si].file).meshes[sources[si].mesh];
        prim_part[si] = part_of(m.name, body);
        prim_material[si] = short_name(m.name) + "#" + std::to_string(sources[si].poly);
        tag_set.insert(prim_part[si]);
    }
    for (const char* pseudo : {"lid", "hand", "away"}) tag_set.erase(pseudo);
    std::vector<std::string> tags(tag_set.begin(), tag_set.end());
    tags.push_back("lid");  // (pseudo-parts: wedges taken from the meshes' parts below)
    tags.push_back("hand");
    tags.push_back("away");
    const int lid_tag = static_cast<int>(tags.size()) - 3, hand_tag = static_cast<int>(tags.size()) - 2,
              away_tag = static_cast<int>(tags.size()) - 1;
    std::vector<double> share_of(tags.size());
    std::vector<char> face(tags.size(), 0);
    for (size_t t = 0; t < tags.size(); ++t) {
        const auto it = kPartWeights.find(tags[t]);
        share_of[t] = it == kPartWeights.end() ? 1.0 : it->second;
        face[t] = tags[t] == "fac";
    }
    {   // (a 'face' that is a whole body, Azazel's one mesh, gives up as a body does)
        std::vector<size_t> part_vertices(tags.size(), 0);
        for (size_t si = 0; si < sources.size(); ++si)
            part_vertices[static_cast<size_t>(std::find(tags.begin(), tags.end(), prim_part[si]) - tags.begin())] +=
                nuds.at(sources[si].file).meshes[sources[si].mesh].polys[sources[si].poly].nv;
        for (size_t t = 0; t < tags.size(); ++t)
            if (part_vertices[t] > kWholeBody) share_of[t] = 1.0, face[t] = 0;
    }
    std::vector<int> wpart(static_cast<size_t>(nw));
    std::vector<unsigned char> lock(static_cast<size_t>(npos), 0);
    std::string cards;
    for (size_t si = 0; si < sources.size(); ++si) {
        std::vector<size_t> sel;
        for (size_t t = 0; t < ntri; ++t)
            if (tprim[t] == static_cast<int>(si)) sel.push_back(t);
        if (sel.empty()) continue;
        // a card: named like hair, lashes or brows, or most of its points on its open boundary
        std::map<std::pair<int, int>, int> ecount;
        std::set<int> points;
        for (size_t t : sel)
            for (int k = 0; k < 3; ++k) {
                const int a = wpos[static_cast<size_t>(tri[3 * t + k])], b = wpos[static_cast<size_t>(tri[3 * t + (k + 1) % 3])];
                ++ecount[{std::min(a, b), std::max(a, b)}];
                points.insert(a);
            }
        std::set<int> boundary;
        for (const auto& [e, c] : ecount)
            if (c == 1) boundary.insert(e.first), boundary.insert(e.second);
        const bool card = card_name(prim_material[si]) ||
                          static_cast<double>(boundary.size()) / std::max<double>(points.size(), 1) > kCardBoundary;
        if (card) cards += (cards.empty() ? "" : ", ") + prim_material[si];
        double a3 = 0, auv = 0;
        for (size_t t : sel) {
            const int p0 = wpos[static_cast<size_t>(tri[3 * t])], p1 = wpos[static_cast<size_t>(tri[3 * t + 1])],
                      p2 = wpos[static_cast<size_t>(tri[3 * t + 2])];
            const double t3 = tri_area3(&ppos[3 * static_cast<size_t>(p0)], &ppos[3 * static_cast<size_t>(p1)],
                                        &ppos[3 * static_cast<size_t>(p2)]);
            const size_t v0 = wvert[static_cast<size_t>(tri[3 * t])], v1 = wvert[static_cast<size_t>(tri[3 * t + 1])],
                         v2 = wvert[static_cast<size_t>(tri[3 * t + 2])];
            const double tuv = tri_area2(&uv[2 * v0], &uv[2 * v1], &uv[2 * v2]);
            a3 += t3;
            auv += tuv;
            for (int c = 0; c < 3; ++c)
                wa3[static_cast<size_t>(tri[3 * t + c])] += t3, wauv[static_cast<size_t>(tri[3 * t + c])] += tuv;
        }
        double k = auv > 1e-20 ? std::sqrt(a3 / auv) : 0.0;
        const double weight = std::sqrt(card ? kCardUvWeight : kUvWeight);
        k *= weight;
        const int tag = static_cast<int>(std::find(tags.begin(), tags.end(), prim_part[si]) - tags.begin());
        for (int w = 0; w < nw; ++w) {
            if (wprim[static_cast<size_t>(w)] != static_cast<int>(si)) continue;
            attr[static_cast<size_t>(w) * kAttr] = uv[2 * wvert[static_cast<size_t>(w)]] * k;
            attr[static_cast<size_t>(w) * kAttr + 1] = uv[2 * wvert[static_cast<size_t>(w)] + 1] * k;
            const size_t x = static_cast<size_t>(w);
            const double local = wauv[x] > 1e-20 ? std::sqrt(wa3[x] / wauv[x]) : k / weight;
            wtex[x] = k > 0 ? local / k : 0.0;
            wpart[static_cast<size_t>(w)] = tag;
        }
    }
    // the eyelids and eyes, the fingers: pseudo-parts by the skin; the summons and parked meshes: 'away'
    {
        std::vector<char> lid_joint(skeleton->names.size(), 0), finger(skeleton->names.size(), 0);
        for (size_t b = 0; b < skeleton->names.size(); ++b) {
            std::string nm = skeleton->names[b];
            if (nm.compare(0, 4, "cha:") == 0) nm = nm.substr(4);
            lid_joint[b] = nm.find("Mabuta") != std::string::npos || nm == "L_Eye_Joint" || nm == "R_Eye_Joint";
            for (const char* f : {"OYA", "HITO", "NAKA", "KUSU", "KO"}) {
                const size_t l = std::strlen(f);
                if (nm.size() == l + 3 && nm.compare(0, l, f) == 0 && nm[l] >= '1' && nm[l] <= '3' && nm[l + 1] == '_' &&
                    (nm[l + 2] == 'R' || nm[l + 2] == 'L'))
                    finger[b] = 1;
            }
        }
        for (int w = 0; w < nw; ++w) {
            if (hidden[static_cast<size_t>(wprim[static_cast<size_t>(w)])]) {
                wpart[static_cast<size_t>(w)] = away_tag;
                continue;
            }
            const size_t i = wvert[static_cast<size_t>(w)];
            bool lid = false;
            int most = -1;
            double best = 0;
            for (int c = 0; c < 4; ++c) {
                const int j = joints[4 * i + static_cast<size_t>(c)];
                const double x = weights[4 * i + static_cast<size_t>(c)];
                if (j < 0 || static_cast<size_t>(j) >= lid_joint.size() || x <= 0) continue;
                lid = lid || lid_joint[static_cast<size_t>(j)];
                if (x > best) best = x, most = j;
            }
            if (lid) wpart[static_cast<size_t>(w)] = lid_tag;
            else if (most >= 0 && finger[static_cast<size_t>(most)]) wpart[static_cast<size_t>(w)] = hand_tag;
        }
    }
    // exactly doubled triangles (the same three points) stay as they are
    {
        std::map<std::array<int, 3>, int> count;
        for (size_t t = 0; t < ntri; ++t) {
            std::array<int, 3> k = {wpos[static_cast<size_t>(tri[3 * t])], wpos[static_cast<size_t>(tri[3 * t + 1])],
                                    wpos[static_cast<size_t>(tri[3 * t + 2])]};
            std::sort(k.begin(), k.end());
            ++count[k];
        }
        for (const auto& [k, c] : count)
            if (c > 1)
                for (int x : k) lock[static_cast<size_t>(x)] = 1;
    }
    // skin, the folds' groups
    std::vector<int> sj(static_cast<size_t>(nw) * kInfluences, 0);
    std::vector<double> sw(static_cast<size_t>(nw) * kInfluences, 0.0);
    for (int w = 0; w < nw; ++w)
        for (int c = 0; c < 4; ++c) {
            sj[static_cast<size_t>(w) * kInfluences + static_cast<size_t>(c)] = joints[4 * wvert[static_cast<size_t>(w)] + static_cast<size_t>(c)];
            sw[static_cast<size_t>(w) * kInfluences + static_cast<size_t>(c)] = weights[4 * wvert[static_cast<size_t>(w)] + static_cast<size_t>(c)];
        }
    std::vector<int> group;
    std::vector<double> bend;
    int ngroup = 0;
    std::vector<float> gw(1, 0.0f);
    if (!poses.empty()) {
        skin_groups(*skeleton, bend_poses(*skeleton, false), group, bend);
        ngroup = static_cast<int>(bend.size());
        gw.assign(static_cast<size_t>(nw) * static_cast<size_t>(ngroup), 0.0f);
        for (int w = 0; w < nw; ++w) {
            double row[4] = {};
            size_t at[4] = {};
            double sum = 0;
            for (int c = 0; c < 4; ++c) {
                const size_t j = static_cast<size_t>(joints[4 * wvert[static_cast<size_t>(w)] + static_cast<size_t>(c)]);
                at[c] = j < group.size() ? static_cast<size_t>(group[j]) : 0;
                row[c] = weights[4 * wvert[static_cast<size_t>(w)] + static_cast<size_t>(c)];
            }
            std::vector<double> acc(static_cast<size_t>(ngroup), 0.0);
            for (int c = 0; c < 4; ++c) acc[at[c]] += row[c];
            for (double x : acc) sum += x;
            sum = std::max(sum, 1e-12);
            for (int g = 0; g < ngroup; ++g)
                gw[static_cast<size_t>(w) * static_cast<size_t>(ngroup) + static_cast<size_t>(g)] =
                    static_cast<float>(acc[static_cast<size_t>(g)] / sum);
        }
    } else {
        bend.assign(1, 0.0);
    }
    std::vector<float> gmin = gw, gmax = gw;
    std::vector<double> bound(static_cast<size_t>(npos), kSurfaceMm * scale), dev(static_cast<size_t>(npos), 0.0);
    std::vector<double> wnrm(static_cast<size_t>(nw) * 3);
    for (int w = 0; w < nw; ++w) {
        const size_t i = wvert[static_cast<size_t>(w)];
        const double l = std::max(std::sqrt(nrm[3 * i] * nrm[3 * i] + nrm[3 * i + 1] * nrm[3 * i + 1] + nrm[3 * i + 2] * nrm[3 * i + 2]), 1e-12);
        for (int c = 0; c < 3; ++c) wnrm[static_cast<size_t>(w) * 3 + static_cast<size_t>(c)] = nrm[3 * i + static_cast<size_t>(c)] / l;
    }
    // each point's cost in its own scale
    std::vector<double> loc(static_cast<size_t>(npos), 0.0), cnt(static_cast<size_t>(npos), 0.0);
    for (int k = 0; k < 3; ++k)
        for (size_t t = 0; t < ntri; ++t) {
            const size_t p = static_cast<size_t>(wpos[static_cast<size_t>(tri[3 * t + static_cast<size_t>(k)])]);
            loc[p] += edge[3 * t + static_cast<size_t>(k)] + edge[3 * t + static_cast<size_t>((k + 2) % 3)];
            cnt[p] += 2;
        }
    std::vector<double> pfactor(static_cast<size_t>(npos));
    for (int p = 0; p < npos; ++p) {
        const double l = cnt[static_cast<size_t>(p)] > 0 ? loc[static_cast<size_t>(p)] * scale / cnt[static_cast<size_t>(p)] : 1.0;
        pfactor[static_cast<size_t>(p)] = std::clamp(1.0 / std::pow(std::max(l, 1e-6), kRelative), 1.0, kMostRelative);
    }

    // ---- the passes (decimate.py's loop). Each part keeps at least its own share (a part of weight w gives up at
    // most w times what the body gives up): where a part cannot give its share (Noctis's weapons: a hard edge or
    // seam at almost every point, two vertices a point, so their points stay), the others do not pay for it
    // (decimate.py's floors; without them Noctis's face gave up 91 % of its vertices for his weapons', Miary Zo's
    // 83 %). Nothing is relaxed to reach the target (decimate.py relaxes the folds' step, the corners, the flips and
    // the normals' test; done here, in round 2, that crushed Tekken 8 skin to boxes, shrank cloth to holes and turned
    // triangles into spikes): no triangle leaves its polygon's first surface by more than kSurfaceMm, so the target
    // is mostly missed (a Tekken 8 body keeps 85-95 % of its vertices, a Tekken 7 one 60-90 %) and the model is only
    // a little lighter, never another shape.
    std::vector<char> stuck(tags.size(), 0);
    for (size_t t = 0; t < tags.size(); ++t) stuck[t] = share_of[t] <= 0;
    const std::vector<double> step(tags.size(), poses.empty() ? 1e300 : kFoldStep);
    double stats[kStats] = {};
    long collapses = 0;
    const auto first_sizes = live_by_part(tri, wpart, tags.size());
    std::vector<int64_t> floors(tags.size());
    for (size_t t = 0; t < tags.size(); ++t) {
        const double first = static_cast<double>(first_sizes[t]);
        double keep = first * (1.0 - (1.0 - share) * std::min(share_of[t], 1.0));
        if (face[t]) keep = std::max(keep, std::min(first, std::max(kFaceKeep, kFaceShare * first)));
        if (static_cast<int>(t) == away_tag) keep = first * share * kAwayShare;
        floors[t] = static_cast<int64_t>(std::ceil(keep));
    }
    const std::vector<int> surface = tri; // (the first triangles: what the new ones may not leave)
    std::vector<int> wsurf(wprim.begin(), wprim.end());
    long first_locked = 0, first_doubled = 0, first_feature = 0, first_nonmanifold = 0;
    for (unsigned char x : lock) first_doubled += x;
    for (int pass = 0; pass < 3 * kPasses; ++pass) {
        const auto sizes = live_by_part(tri, wpart, tags.size());
        int64_t total = 0;
        for (int64_t s : sizes) total += s;
        if (total <= target) break;
        std::vector<int64_t> floor(tags.size());
        for (size_t t = 0; t < tags.size(); ++t) floor[t] = std::min(floors[t], sizes[t]);
        const auto quota = quotas(sizes, share_of, target, stuck, floor);
        const double params[8] = {kFeatureWeight, kFlipCos, kCornerCos, kSkinWeight, kRegular, 1e300, kNormalCos, kPoseWeight};
        const int64_t got = ttt2_decimate_surface(
            npos, ppos.data(), nw, wpos.data(), kAttr, attr.data(), sj.data(), sw.data(), wnrm.data(), pfactor.data(),
            lock.data(), static_cast<int>(tri.size() / 3), tri.data(), wpart.data(), static_cast<int>(tags.size()),
            quota.data(), params, target, stats, static_cast<int>(poses.size()), ppose.data(), ngroup, gw.data(),
            gmin.data(), gmax.data(), bend.data(), step.data(), bound.data(), dev.data(),
            static_cast<int>(surface.size() / 3), surface.data(), wsurf.data(), kSurfaceMm * scale, wtex.data());
        if (got < 0) {
            say(body + ": out of memory while reducing");
            return {};
        }
        collapses += static_cast<long>(stats[0]);
        if (pass == 0) first_locked = static_cast<long>(stats[2]), first_feature = static_cast<long>(stats[3]),
                       first_nonmanifold = static_cast<long>(stats[4]);
        std::vector<int> t2, p2;
        for (size_t t = 0; t < tri.size() / 3; ++t) {
            if (tri[3 * t] < 0) continue;
            t2.insert(t2.end(), {tri[3 * t], tri[3 * t + 1], tri[3 * t + 2]});
            p2.push_back(tprim[t]);
        }
        tri.swap(t2);
        tprim.swap(p2);
        const auto now = live_by_part(tri, wpart, tags.size());
        bool all = true;
        for (size_t t = 0; t < tags.size(); ++t) {
            stuck[t] = stuck[t] || now[t] > quota[t] || now[t] <= floors[t];
            all = all && stuck[t];
        }
        if (all) break;
    }

    // ---- the files again: each polygon's kept vertices (records whole, in their order) and its triangles; its
    // layer over the triangles it covered, with its own vertices
    std::vector<std::vector<std::array<uint32_t, 3>>> kept_tris(sources.size()); // over the stream
    for (size_t t = 0; t < tprim.size(); ++t)
        kept_tris[static_cast<size_t>(tprim[t])].push_back({wvert[static_cast<size_t>(tri[3 * t])], wvert[static_cast<size_t>(tri[3 * t + 1])],
                                                            wvert[static_cast<size_t>(tri[3 * t + 2])]});
    size_t after = 0, kept_whole = 0;
    for (size_t si = 0; si < sources.size(); ++si) {
        const Source& src = sources[si];
        Nud& nud = nuds.at(src.file);
        Poly& p = nud.meshes[src.mesh].polys[src.poly];
        const auto& kt = kept_tris[si];
        if (kt.empty()) { // (nothing left: the polygon and its layer as they were)
            ++kept_whole;
            after += p.nv;
            if (src.layer >= 0) after += nud.meshes[src.mesh].polys[static_cast<size_t>(src.layer)].nv;
            continue;
        }
        // the polygon
        std::vector<uint32_t> used;
        for (const auto& t : kt)
            for (uint32_t x : t) used.push_back(verts[x].base);
        std::sort(used.begin(), used.end());
        used.erase(std::unique(used.begin(), used.end()), used.end());
        std::vector<uint32_t> remap(p.nv, 0);
        for (size_t k = 0; k < used.size(); ++k) remap[used[k]] = static_cast<uint32_t>(k);
        std::vector<std::array<uint32_t, 3>> nt;
        for (const auto& t : kt) nt.push_back({remap[verts[t[0]].base], remap[verts[t[1]].base], remap[verts[t[2]].base]});
        Poly old = p;
        p.nv = static_cast<uint32_t>(used.size());
        p.a.clear();
        p.b.clear();
        for (uint32_t v : used) {
            p.a.insert(p.a.end(), old.a.begin() + static_cast<ptrdiff_t>(size_t{v} * p.l.a),
                       old.a.begin() + static_cast<ptrdiff_t>(size_t{v + 1} * p.l.a));
            if (p.l.b)
                p.b.insert(p.b.end(), old.b.begin() + static_cast<ptrdiff_t>(size_t{v} * p.l.b),
                           old.b.begin() + static_cast<ptrdiff_t>(size_t{v + 1} * p.l.b));
        }
        p.indices = stripify(nt);
        after += p.nv;
        if (src.layer < 0) continue;
        // the layer
        Poly& L = nud.meshes[src.mesh].polys[static_cast<size_t>(src.layer)];
        std::vector<std::array<uint32_t, 3>> lt;
        for (const auto& t : kt)
            if (verts[t[0]].layer >= 0 && verts[t[1]].layer >= 0 && verts[t[2]].layer >= 0)
                lt.push_back({static_cast<uint32_t>(verts[t[0]].layer), static_cast<uint32_t>(verts[t[1]].layer),
                              static_cast<uint32_t>(verts[t[2]].layer)});
        if (lt.empty()) {
            after += L.nv;
            continue;
        }
        std::vector<uint32_t> lused;
        for (const auto& t : lt) lused.insert(lused.end(), t.begin(), t.end());
        std::sort(lused.begin(), lused.end());
        lused.erase(std::unique(lused.begin(), lused.end()), lused.end());
        std::vector<uint32_t> lremap(L.nv, 0);
        for (size_t k = 0; k < lused.size(); ++k) lremap[lused[k]] = static_cast<uint32_t>(k);
        for (auto& t : lt)
            for (uint32_t& x : t) x = lremap[x];
        Poly lold = L;
        L.nv = static_cast<uint32_t>(lused.size());
        L.a.clear();
        L.b.clear();
        for (uint32_t v : lused) {
            L.a.insert(L.a.end(), lold.a.begin() + static_cast<ptrdiff_t>(size_t{v} * L.l.a),
                       lold.a.begin() + static_cast<ptrdiff_t>(size_t{v + 1} * L.l.a));
            if (L.l.b)
                L.b.insert(L.b.end(), lold.b.begin() + static_cast<ptrdiff_t>(size_t{v} * L.l.b),
                           lold.b.begin() + static_cast<ptrdiff_t>(size_t{v + 1} * L.l.b));
        }
        L.indices = stripify(lt);
        after += L.nv;
    }
    std::map<std::string, std::vector<uint8_t>> out;
    for (auto& [name, nud] : nuds) {
        for (const Mesh& m : nud.meshes)
            for (const Poly& p : m.polys)
                if (p.indices.size() >= 0x10000 || p.nv >= 0x10000) {
                    say(body + ": a polygon of " + m.name + " too large for its file; left as it is");
                    return {};
                }
        out[name] = write(nud);
    }
    std::string parts;
    {
        const auto last = live_by_part(tri, wpart, tags.size());
        for (size_t t = 0; t < tags.size(); ++t)
            if (first_sizes[t] > 0)
                parts += (parts.empty() ? "" : ", ") + tags[t] + " " + std::to_string(first_sizes[t]) + " -> " +
                         std::to_string(last[t]);
    }
    say(body + ": wedges by part: " + parts + "; " + std::to_string(first_locked) + " of " + std::to_string(npos) +
        " points locked (" + std::to_string(first_doubled) + " by doubled triangles; " + std::to_string(first_feature) +
        " on features, " + std::to_string(first_nonmanifold) + " non-manifold edges)");
    size_t after_visible = 0;
    {
        // (the drawn vertices of the polygons out at rest, as the budget counts them)
        for (size_t si = 0; si < sources.size(); ++si) {
            if (hidden[si]) continue;
            const Source& src = sources[si];
            after_visible += nuds.at(src.file).meshes[src.mesh].polys[src.poly].nv;
            if (src.layer >= 0) after_visible += nuds.at(src.file).meshes[src.mesh].polys[static_cast<size_t>(src.layer)].nv;
        }
    }
    char line[400];
    std::snprintf(line, sizeof line,
                  "%s: %zu -> %zu vertices drawn at rest (budget %zu, surfaces within %.1f mm; %zu -> %zu with the %zu waiting: summons, "
                  "parked; 2P colour layers' included; target %lld before them), %ld "
                  "collapses, %zu triangles covered by layers, %zu polygons kept whole%s%s",
                  body.c_str(), visible, after_visible, options.budget, kSurfaceMm, visible + waiting, after, waiting,
                  static_cast<long long>(target), collapses, layered, kept_whole,
                  cards.empty() ? "" : "; cards: ", cards.size() > 120 ? (cards.substr(0, 117) + "...").c_str() : cards.c_str());
    say(line);
    return out;
}

std::vector<int> summon_bones(const fs::path& pack, const std::vector<uint8_t>& bon) {
    const auto skeleton = parse_bone(bon);
    std::ifstream ini(pack / "character.ini");
    if (!skeleton || !ini) return {};
    std::vector<std::string> weapons;
    std::set<int> rest;
    for (std::string line; std::getline(ini, line);) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line.empty() || line[0] == '#') continue;
        std::string key = line.substr(0, eq);
        key.erase(key.find_last_not_of(" \t") + 1);
        std::istringstream words(line.substr(eq + 1));
        if (key == "weapons") {
            for (std::string w; words >> w;) weapons.push_back(w);
        } else if (key == "rest_summons") {
            for (int n; words >> n;) rest.insert(n);
        }
    }
    std::vector<int> out;
    for (const std::string& w : weapons) { // k:parent:points[:summon[:...]]: the bone OPT<800 + k>, out with its summon
        std::vector<std::string> f;
        std::stringstream ss(w);
        for (std::string x; std::getline(ss, x, ':');) f.push_back(x);
        if (f.size() < 4 || f[3].empty()) continue;
        const int k = std::atoi(f[0].c_str()), summon = std::atoi(f[3].c_str());
        if (rest.count(summon)) continue;
        const std::string prefix = "cha:OPT" + std::to_string(800 + k) + "_";
        for (size_t b = 0; b < skeleton->names.size(); ++b)
            if (skeleton->names[b].compare(0, prefix.size(), prefix) == 0) out.push_back(static_cast<int>(b));
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ cache, setting
namespace {

std::optional<std::vector<uint8_t>> read_all(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

uint64_t fnv(uint64_t h, const void* data, size_t size) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

fs::path cache_root() {
    fs::path d;
#ifdef _WIN32
    if (const char* x = std::getenv("LOCALAPPDATA"); x && *x) d = fs::path(x) / "TTT2Ultimate/cache/fighters";
#else
    if (const char* x = std::getenv("XDG_CACHE_HOME"); x && *x) d = fs::path(x) / "ttt2/fighters";
    else if (const char* h = std::getenv("HOME"); h && *h) d = fs::path(h) / ".cache/ttt2/fighters";
#endif
    return d;
}

std::mutex g_mutex;
std::map<std::string, std::shared_ptr<std::once_flag>> g_once;
std::map<std::string, fs::path> g_dirs;                                         // body -> its cache folder
std::map<std::string, std::map<std::string, std::vector<uint8_t>>> g_made;     // body -> files (no cache folder)

// A body's reduction: in its cache folder (named by the drawn files' names, sizes and times: a new import makes
// new files) once made; made here when it is not there yet. Empty path: no cache folder (the files in g_made).
fs::path prepare(const fs::path& pack, const std::string& body, bool own) {
    const std::string id = (pack / body).generic_string();
    std::shared_ptr<std::once_flag> once;
    {
        std::lock_guard lock(g_mutex);
        auto& o = g_once[id];
        if (!o) o = std::make_shared<std::once_flag>();
        once = o;
    }
    std::call_once(*once, [&] {
        std::error_code ec;
        const std::vector<std::string> names = drawn_files(pack, body, own);
        uint64_t h = 0xCBF29CE484222325ull;
        h = fnv(h, kVersion, std::strlen(kVersion));
        h = fnv(h, &kBudget, sizeof kBudget);
        if (const auto ini_size = fs::file_size(pack / "character.ini", ec); !ec) h = fnv(h, &ini_size, sizeof ini_size);
        for (const std::string& name : names) {
            const uint64_t size = fs::file_size(pack / name, ec);
            const auto time = fs::last_write_time(pack / name, ec).time_since_epoch().count();
            h = fnv(h, name.data(), name.size() + 1);
            h = fnv(h, &size, sizeof size);
            h = fnv(h, &time, sizeof time);
        }
        const uint64_t bon_size = fs::file_size(pack / (body + ".bon"), ec);
        const auto bon_time = fs::last_write_time(pack / (body + ".bon"), ec).time_since_epoch().count();
        h = fnv(h, &bon_size, sizeof bon_size);
        h = fnv(h, &bon_time, sizeof bon_time);
        char hex[17];
        std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
        const fs::path root = cache_root(), dir = root.empty() ? fs::path() : root / (body + "-" + hex);
        if (!dir.empty() && fs::is_regular_file(dir / "done", ec)) {
            std::lock_guard lock(g_mutex);
            g_dirs[id] = dir;
            return;
        }
        std::map<std::string, std::vector<uint8_t>> files;
        for (const std::string& name : names) {
            auto bytes = read_all(pack / name);
            if (!bytes) return;
            files[name] = std::move(*bytes);
        }
        const auto bon = read_all(pack / (body + ".bon"));
        if (!bon) return;
        const auto t0 = std::chrono::steady_clock::now();
        std::string log;
        Options options;
        options.summon_bones = summon_bones(pack, *bon);
        auto made = reduce(files, *bon, body, options, &log);
        std::fprintf(stderr, "ttt2: fighter detail (%.2f s): %s",
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), log.c_str());
        bool ok = !dir.empty();
        if (ok) {
            fs::remove_all(dir, ec);
            fs::create_directories(dir, ec);
            ok = !ec;
            for (const auto& [name, bytes] : made) {
                fs::create_directories((dir / name).parent_path(), ec);
                std::ofstream out(dir / name, std::ios::binary);
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                ok = ok && static_cast<bool>(out);
            }
            if (ok) std::ofstream(dir / "done") << kVersion << "\n";
            ok = ok && fs::is_regular_file(dir / "done", ec);
            if (ok) { // (the body's folders made from its files before they were imported again)
                for (const auto& e : fs::directory_iterator(root, ec)) {
                    const std::string n = e.path().filename().string();
                    if (n != dir.filename().string() && n.size() == body.size() + 17 && n.compare(0, body.size() + 1, body + "-") == 0)
                        fs::remove_all(e.path(), ec);
                }
            }
        }
        std::lock_guard lock(g_mutex);
        if (ok) g_dirs[id] = dir;
        else g_made[id] = std::move(made);
    });
    std::lock_guard lock(g_mutex);
    const auto it = g_dirs.find(id);
    return it == g_dirs.end() ? fs::path() : it->second;
}

} // namespace

std::optional<std::vector<uint8_t>> reduced_file(const fs::path& pack, const std::string& body, bool own,
                                                 const std::string& name) {
    const fs::path dir = prepare(pack, body, own);
    std::error_code ec;
    if (!dir.empty()) return fs::is_regular_file(dir / name, ec) ? read_all(dir / name) : std::nullopt;
    std::lock_guard lock(g_mutex);
    const auto made = g_made.find((pack / body).generic_string());
    if (made == g_made.end()) return std::nullopt;
    const auto it = made->second.find(name);
    return it == made->second.end() ? std::nullopt : std::optional<std::vector<uint8_t>>(it->second);
}

void prepare_in_background(std::vector<Body> bodies, std::function<void()> first) {
    std::thread([bodies = std::move(bodies), first = std::move(first)] {
#if defined(__linux__) || defined(__ANDROID__)
        setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 15); // (below the game's threads)
#endif
        if (first) first();
        for (const Body& b : bodies) prepare(b.pack, b.body, b.own);
    }).detach();
}

int command_line(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s --reduce-fighters PACKS [OUT]\n", argv[0]);
        return 2;
    }
    const fs::path packs = argv[2], out = argc > 3 ? fs::path(argv[3]) : fs::path();
    std::error_code ec;
    std::vector<fs::path> dirs;
    for (const auto& e : fs::directory_iterator(packs, ec))
        if (e.is_directory() && fs::is_regular_file(e.path() / "character.ini")) dirs.push_back(e.path());
    std::sort(dirs.begin(), dirs.end());
    int failed = 0;
    for (const fs::path& dir : dirs) {
        std::ifstream ini(dir / "character.ini");
        std::string line, code;
        std::vector<std::string> outfits;
        while (std::getline(ini, line)) {
            const size_t eq = line.find('=');
            if (eq == std::string::npos || line[0] == '#') continue;
            auto trim = [](std::string x) {
                const size_t a = x.find_first_not_of(" \t\r"), b = x.find_last_not_of(" \t\r");
                return a == std::string::npos ? std::string() : x.substr(a, b - a + 1);
            };
            const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
            if (k == "code") code = v;
            if (k == "outfits") {
                std::istringstream words(v);
                for (std::string w; words >> w;) outfits.push_back(w);
            }
        }
        if (code.empty()) continue;
        std::vector<std::pair<std::string, bool>> bodies{{code, true}};
        for (const auto& o : outfits) bodies.push_back({o, false});
        for (const auto& [body, own] : bodies) {
            std::map<std::string, std::vector<uint8_t>> files;
            for (const std::string& name : drawn_files(dir, body, own))
                if (auto b = read_all(dir / name)) files[name] = std::move(*b);
            const auto bon = read_all(dir / (body + ".bon"));
            if (files.empty() || !bon) {
                std::printf("%s: no model or skeleton\n", body.c_str());
                ++failed;
                continue;
            }
            const auto t0 = std::chrono::steady_clock::now();
            std::string log;
            Options options;
            options.summon_bones = summon_bones(dir, *bon);
            const auto made = reduce(files, *bon, body, options, &log);
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::printf("%s(%.2f s) %s", made.empty() ? "" : "", secs, log.c_str());
            std::fflush(stdout);
            for (const auto& [name, bytes] : made) {
                if (out.empty()) continue;
                const fs::path to = out / code / name;
                fs::create_directories(to.parent_path(), ec);
                std::ofstream f(to, std::ios::binary);
                f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            }
        }
    }
    return failed ? 1 : 0;
}

namespace {
using host::display::FighterDetail;
FighterDetail chosen() {
    if (const char* e = std::getenv("TTT2_FIGHTER_DETAIL"); e && *e)
        return host::display::fighter_detail_named(e).value_or(FighterDetail::kStandard);
    return host::display::chosen().fighter_detail;
}
std::atomic<FighterDetail>& drawn() {
    static std::atomic<FighterDetail> value{chosen()};
    return value;
}
} // namespace

bool on() { return drawn().load() == FighterDetail::kReduced; }

bool improved() { return drawn().load() == FighterDetail::kImproved; }

bool take_choice() {
    const FighterDetail wanted = chosen();
    if (improved() || wanted == FighterDetail::kImproved) return false;
    return drawn().exchange(wanted) != wanted;
}

} // namespace cafe::title::fighter_detail
