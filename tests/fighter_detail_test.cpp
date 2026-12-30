// Added fighters' reduced detail (runtime/src/title/fighter_detail.h) on a made-up fighter: a body cylinder in
// two files (its upper half in <code>.nud, its lower in parts/model/900.nud, sharing the ring between them), a 2P
// colour layer 1 mm over part of the upper half (UVs of its own), a face patch, a donor's bare-body cut and a summon
// (skinned to a summon's bone alone). What must hold: a body within its budget is left as it is; with a budget of half
// the vertices drawn at rest the reduction keeps about half of them (the summon reduced too, not counted), the face
// (smaller than a stock face) whole, every polygon, every material, every index in range; every vertex written is
// one of the file's own (the layer's of the layer's); the cut is not touched; the seam between the files stays
// closed; the layer covers what its polygon still has there; the body keeps its shape (within 1 mm, no hole).
// And the player's choice: the start's until it is taken again (the game's Options), the environment's over it.

#include "title/fighter_detail.h"

#include "host/display_settings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fd = cafe::title::fighter_detail;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    }
}

void be32(std::vector<uint8_t>& v, uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s));
}
void be16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(uint8_t(x >> 8));
    v.push_back(uint8_t(x));
}
void bef(std::vector<uint8_t>& v, float f) {
    uint32_t x;
    std::memcpy(&x, &f, 4);
    be32(v, x);
}
uint16_t to_half(float f) { // (exact for the UVs used: multiples of 1/64 in 0..4)
    uint32_t x;
    std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000;
    const int e = int((x >> 23) & 0xFF) - 127 + 15;
    if ((x & 0x7FFFFFFF) == 0) return uint16_t(sign);
    return uint16_t(sign | uint32_t(e) << 10 | ((x >> 13) & 0x3FF));
}
uint32_t rd32(const std::vector<uint8_t>& d, size_t o) {
    return uint32_t{d[o]} << 24 | uint32_t{d[o + 1]} << 16 | uint32_t{d[o + 2]} << 8 | d[o + 3];
}
uint16_t rd16(const std::vector<uint8_t>& d, size_t o) { return uint16_t(d[o] << 8 | d[o + 1]); }

// A vertex of vertex type 0x13 (position, normal, bitangent, tangent; 4 bones u32 + 4 weights f32: the add block)
// and UV type 0x10 (one UV set of half floats: the vertex block), as the importer writes most of a fighter.
struct V {
    float p[3], n[3], u[2];
    uint32_t bone;
};
struct P { // a polygon: its vertices and triangles
    std::vector<V> v;
    std::vector<std::array<uint32_t, 3>> t;
};
struct M {
    std::string name;
    std::vector<P> polys;
};

std::vector<uint8_t> material(uint32_t texture) {
    std::vector<uint8_t> m;
    be32(m, 0x94010161); // flags
    be32(m, 0);
    be16(m, 1);          // src
    be16(m, 1);          // textures
    be16(m, 0);          // dst
    m.push_back(0);      // alpha test
    m.push_back(0);      // alpha func
    be16(m, 0);          // ref
    be16(m, 0x0405);     // cull
    be32(m, 0);
    be32(m, 0);
    be32(m, 0);
    be32(m, texture);    // a texture: id, 6 bytes, map, wraps, filters, mip, b17, 6 bytes
    for (int i = 0; i < 6; ++i) m.push_back(0);
    be16(m, 0);
    for (int i = 0; i < 6; ++i) m.push_back(1);
    for (int i = 0; i < 6; ++i) m.push_back(0);
    be32(m, 0);          // the property list's terminator (no name, no values)
    be32(m, 0);
    for (int i = 0; i < 8; ++i) m.push_back(0);
    return m;
}

std::vector<uint16_t> strip_of(const std::vector<std::array<uint32_t, 3>>& t) {
    std::vector<uint16_t> s;
    for (size_t i = 0; i < t.size(); ++i) {
        if (i) s.push_back(0xFFFF);
        for (uint32_t x : t[i]) s.push_back(uint16_t(x));
    }
    return s;
}

// nud.write's layout (title/fighter_detail.cpp reads and writes it).
std::vector<uint8_t> nud(const std::vector<M>& meshes) {
    size_t npoly = 0;
    for (const M& m : meshes) npoly += m.polys.size();
    std::vector<uint8_t> strings;
    std::vector<uint32_t> name_at;
    for (const M& m : meshes) {
        name_at.push_back(uint32_t(strings.size()));
        strings.insert(strings.end(), m.name.begin(), m.name.end());
        strings.push_back(0);
        strings.resize((strings.size() + 15) & ~size_t{15}, 0);
    }
    const size_t poly_start = 0x30 + 48 * meshes.size(), mat_start = poly_start + 48 * npoly;
    std::vector<uint8_t> mats;
    std::vector<uint32_t> mat_at;
    for (size_t i = 0; i < npoly; ++i) {
        mat_at.push_back(uint32_t(mat_start + mats.size()));
        const auto m = material(0x40000000u + uint32_t(i));
        mats.insert(mats.end(), m.begin(), m.end());
    }
    const size_t idx_start = (mat_start + mats.size() + 15) & ~size_t{15};
    std::vector<uint8_t> ib, vb, ab;
    std::vector<std::array<uint32_t, 5>> rec; // io, vo, ao, nv, nidx
    for (const M& m : meshes)
        for (const P& p : m.polys) {
            const auto s = strip_of(p.t);
            const uint32_t io = uint32_t(ib.size()), vo = uint32_t(vb.size()), ao = uint32_t(ab.size());
            for (uint16_t x : s) be16(ib, x);
            for (const V& v : p.v) {
                be16(vb, to_half(v.u[0]));
                be16(vb, to_half(v.u[1]));
                for (float x : v.p) bef(ab, x);
                bef(ab, 1.0f);
                for (float x : v.n) bef(ab, x);
                bef(ab, 1.0f);
                for (int k = 0; k < 8; ++k) bef(ab, k == 2 ? 1.0f : 0.0f); // bitangent, tangent
                be32(ab, v.bone);
                for (int k = 0; k < 3; ++k) be32(ab, 0);
                bef(ab, 1.0f);
                for (int k = 0; k < 3; ++k) bef(ab, 0.0f);
            }
            vb.resize((vb.size() + 15) & ~size_t{15}, 0);
            ab.resize((ab.size() + 15) & ~size_t{15}, 0);
            rec.push_back({io, vo, ao, uint32_t(p.v.size()), uint32_t(s.size())});
        }
    ib.resize((ib.size() + 15) & ~size_t{15}, 0);
    std::vector<uint8_t> d;
    d.insert(d.end(), {'N', 'D', 'P', '3'});
    be32(d, uint32_t(idx_start + ib.size() + vb.size() + ab.size() + strings.size()));
    be16(d, 0x0201);
    be16(d, uint16_t(meshes.size()));
    be16(d, 0);
    be16(d, 5);
    be32(d, uint32_t(idx_start - 0x30));
    be32(d, uint32_t(ib.size()));
    be32(d, uint32_t(vb.size()));
    be32(d, uint32_t(ab.size()));
    for (float f : {0.0f, 1000.0f, 0.0f, 1500.0f}) bef(d, f);
    size_t k = 0;
    for (size_t mi = 0; mi < meshes.size(); ++mi) {
        for (float f : {0.0f, 1000.0f, 0.0f, 1000.0f, 0.0f, 1000.0f, 0.0f, 0.0f}) bef(d, f);
        be32(d, name_at[mi]);
        be16(d, 0);
        be16(d, 44);
        be16(d, 0xFFFF); // single bind: none
        be16(d, uint16_t(meshes[mi].polys.size()));
        be32(d, uint32_t(poly_start + 48 * k));
        k += meshes[mi].polys.size();
    }
    k = 0;
    for (const M& m : meshes)
        for (size_t j = 0; j < m.polys.size(); ++j, ++k) {
            be32(d, rec[k][0]);
            be32(d, rec[k][1]);
            be32(d, rec[k][2]);
            be16(d, uint16_t(rec[k][3]));
            d.push_back(0x13);
            d.push_back(0x10);
            be32(d, mat_at[k]);
            for (int z = 0; z < 3; ++z) be32(d, 0);
            be16(d, uint16_t(rec[k][4]));
            be16(d, 4);
            for (int z = 0; z < 12; ++z) d.push_back(0);
        }
    d.insert(d.end(), mats.begin(), mats.end());
    d.resize(idx_start, 0);
    d.insert(d.end(), ib.begin(), ib.end());
    d.insert(d.end(), vb.begin(), vb.end());
    d.insert(d.end(), ab.begin(), ab.end());
    d.insert(d.end(), strings.begin(), strings.end());
    return d;
}

// A BONE skeleton (little-endian): a spine with TTT2's names, upright.
std::vector<uint8_t> bone() {
    const char* names[] = {"cha:HARA_ROT1", "cha:KOSHI_jnt", "cha:MUNE1_jnt", "cha:MUNE2_jnt", "cha:KUBI_jnt",
                           "cha:ATAMA_jnt", "cha:OPT800_summon"};
    const int n = 7;
    std::vector<uint8_t> d(0x40, 0);
    std::memcpy(d.data(), "BONE", 4);
    const auto le = [&](size_t at, uint32_t x) {
        for (int i = 0; i < 4; ++i) d[at + size_t(i)] = uint8_t(x >> (8 * i));
    };
    le(4, 1);
    le(8, 100);
    le(0x10, n);
    const uint32_t parents = 0x40, t = parents + 4 * n, r = t + 12 * n, opt = r + 12 * n, params = opt + 4,
                   names_at = params + 32, scales = names_at + 32 * n, end = scales + 12 * n;
    d.resize(end, 0);
    const uint32_t o[7] = {parents, t, r, opt, params, names_at, scales};
    for (int i = 0; i < 7; ++i) le(0x18 + 4 * size_t(i), o[i]);
    for (int i = 0; i < n; ++i) {
        le(parents + 4 * size_t(i), uint32_t(i - 1));
        float y = i == 0 ? 0.0f : 250.0f;
        uint32_t yb;
        std::memcpy(&yb, &y, 4);
        le(t + 12 * size_t(i) + 4, yb);
        std::strncpy(reinterpret_cast<char*>(&d[names_at + 32 * size_t(i)]), names[i], 31);
    }
    return d;
}

// A ring-by-ring cylinder of radius r from height y0 to y1 (rings x around), UVs over its surface, bones by height.
P cylinder(float r, float y0, float y1, int rings, int around, float uscale) {
    P p;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i <= around; ++i) { // (a UV seam where i = around meets i = 0)
            const float a = 6.2831853f * float(i % around) / float(around), y = y0 + (y1 - y0) * float(j) / float(rings);
            V v{};
            v.p[0] = r * std::cos(a);
            v.p[1] = y;
            v.p[2] = r * std::sin(a);
            v.n[0] = std::cos(a);
            v.n[2] = std::sin(a);
            v.u[0] = std::round(64.0f * uscale * float(i) / float(around)) / 64.0f;
            v.u[1] = std::round(64.0f * float(j) / float(rings)) / 64.0f;
            v.bone = uint32_t(std::min(5.0f, y / 250.0f));
            p.v.push_back(v);
        }
    const uint32_t w = uint32_t(around + 1);
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < around; ++i) {
            const uint32_t a = uint32_t(j) * w + uint32_t(i), b = a + 1, c = a + w, e = c + 1;
            p.t.push_back({a, c, b});
            p.t.push_back({b, c, e});
        }
    return p;
}

struct Read {
    std::map<std::string, std::vector<uint32_t>> vertices; // by mesh: each polygon's count
    std::map<std::string, std::vector<std::vector<std::array<float, 3>>>> positions;
    std::map<std::string, std::vector<std::vector<std::vector<uint8_t>>>> records; // each vertex's add block
    std::map<std::string, std::vector<std::vector<std::array<uint16_t, 3>>>> triangles; // each polygon's (from its strip)
    bool indices_ok = true;
    std::vector<uint8_t> materials;
};

Read read(const std::vector<uint8_t>& d) {
    Read r;
    const uint32_t meshes = rd16(d, 10), desc = rd32(d, 16), isz = rd32(d, 20), vsz = rd32(d, 24), asz = rd32(d, 28);
    const size_t idx0 = desc + 0x30, v0 = idx0 + isz, a0 = v0 + vsz, s0 = a0 + asz;
    const size_t first_poly = rd32(d, 0x30 + 44);
    size_t npoly = 0;
    for (uint32_t k = 0; k < meshes; ++k) npoly += rd16(d, 0x30 + 48 * k + 42);
    r.materials.assign(d.begin() + long(first_poly + 48 * npoly), d.begin() + long(idx0));
    for (uint32_t k = 0; k < meshes; ++k) {
        const size_t p = 0x30 + 48 * k;
        const std::string name(reinterpret_cast<const char*>(&d[s0 + rd32(d, p + 32)]));
        for (uint32_t j = 0; j < rd16(d, p + 42); ++j) {
            const size_t q = rd32(d, p + 44) + 48 * j;
            const uint32_t io = rd32(d, q), ao = rd32(d, q + 8), nv = rd16(d, q + 12), ni = rd16(d, q + 32);
            r.vertices[name].push_back(nv);
            std::vector<uint16_t> strip;
            for (uint32_t i = 0; i < ni; ++i) {
                const uint16_t x = rd16(d, idx0 + io + 2 * i);
                if (x != 0xFFFF && x >= nv) r.indices_ok = false;
                strip.push_back(x);
            }
            std::vector<std::array<uint16_t, 3>> tris;
            for (size_t i = 0, run = 0; i < strip.size(); ++i) {
                if (strip[i] == 0xFFFF) {
                    run = 0;
                    continue;
                }
                if (++run < 3) continue;
                const uint16_t a = strip[i - 2], b = strip[i - 1], c = strip[i];
                if (a == b || b == c || a == c) continue;
                tris.push_back(run % 2 ? std::array<uint16_t, 3>{a, b, c} : std::array<uint16_t, 3>{b, a, c});
            }
            r.triangles[name].push_back(tris);
            std::vector<std::array<float, 3>> pos;
            std::vector<std::vector<uint8_t>> rec;
            for (uint32_t v = 0; v < nv; ++v) {
                const size_t at = a0 + ao + 96 * v;
                std::array<float, 3> f{};
                for (int c = 0; c < 3; ++c) {
                    const uint32_t x = rd32(d, at + 4 * size_t(c));
                    std::memcpy(&f[size_t(c)], &x, 4);
                }
                pos.push_back(f);
                rec.emplace_back(d.begin() + long(at), d.begin() + long(at + 96));
            }
            r.positions[name].push_back(pos);
            r.records[name].push_back(rec);
        }
    }
    return r;
}

std::array<long, 3> weld(const std::array<float, 3>& p) {
    return {std::lround(p[0] / 0.01), std::lround(p[1] / 0.01), std::lround(p[2] / 0.01)};
}

} // namespace

int main() {
    // the upper body (with a layer over its front rings), the face, a bare-body cut; the lower body in the part
    P upper = cylinder(150.0f, 750.0f, 1250.0f, 60, 100, 1.0f);
    P layer; // 1 mm out along the normals over rings 6..18, its own UVs (twice the base's)
    {
        std::map<uint32_t, uint32_t> own;
        for (const auto& t : upper.t) {
            const float y = (upper.v[t[0]].p[1] + upper.v[t[1]].p[1] + upper.v[t[2]].p[1]) / 3.0f;
            if (y < 900.0f || y > 1150.0f) continue;
            std::array<uint32_t, 3> lt;
            for (int c = 0; c < 3; ++c) {
                const auto [it, fresh] = own.try_emplace(t[size_t(c)], uint32_t(layer.v.size()));
                if (fresh) {
                    V v = upper.v[t[size_t(c)]];
                    for (int k = 0; k < 3; ++k) v.p[k] = v.p[k] + v.n[k] * 1.0f;
                    v.u[0] *= 2.0f;
                    v.u[1] *= 2.0f;
                    layer.v.push_back(v);
                }
                lt[size_t(c)] = it->second;
            }
            layer.t.push_back(lt);
        }
    }
    P lower = cylinder(150.0f, 250.0f, 750.0f, 60, 100, 1.0f);
    P face = cylinder(80.0f, 1300.0f, 1450.0f, 12, 32, 1.0f);
    P cut = cylinder(60.0f, 0.0f, 200.0f, 6, 16, 1.0f);
    P summon = cylinder(100.0f, 1500.0f, 2000.0f, 30, 60, 1.0f); // skinned to the summon's bone alone
    for (V& v : summon.v) v.bone = 6;
    const std::vector<uint8_t> body = nud({{"cha:tst_bdu", {upper, layer}}, {"cha:tst_fac", {face}},
                                           {"ude_A_O_OBJ", {cut}}, {"cha:tst_smn", {summon}}});
    const std::vector<uint8_t> part = nud({{"cha:tst_bdl", {lower}}});
    const std::map<std::string, std::vector<uint8_t>> files = {{"tst.nud", body}, {"parts/model/900.nud", part}};

    // a body within its budget is left as it is
    std::string log;
    check(fd::reduce({{"tst.nud", nud({{"cha:tst_fac", {face}}})}}, bone(), "tst", fd::Options{}, &log).empty(),
          "a small body left as it is");

    // the budget: half the vertices drawn at rest (the summon's not counted)
    const size_t at_rest = upper.v.size() + layer.v.size() + lower.v.size() + face.v.size();
    fd::Options options;
    options.budget = at_rest / 2;
    options.summon_bones = {6};
    log.clear();
    const auto out = fd::reduce(files, bone(), "tst", options, &log);
    std::fprintf(stderr, "%s", log.c_str());
    check(out.size() == 2 && out.count("tst.nud") && out.count("parts/model/900.nud"), "both files reduced");
    if (out.size() != 2) return 1;
    const Read a = read(body), b = read(out.at("tst.nud")), pa = read(part), pb = read(out.at("parts/model/900.nud"));
    check(b.indices_ok && pb.indices_ok, "every index in range");
    check(a.materials == b.materials && pa.materials == pb.materials, "the materials as they were");
    for (const auto& [name, counts] : a.vertices)
        check(b.vertices.count(name) && b.vertices.at(name).size() == counts.size(), "every polygon of " + name + " kept");
    check(b.records.at("ude_A_O_OBJ") == a.records.at("ude_A_O_OBJ"), "the bare-body cut untouched");
    // about half the drawn vertices (the cut not counted)
    size_t before = 0, after = 0;
    for (const char* m : {"cha:tst_bdu", "cha:tst_fac"})
        for (size_t i = 0; i < a.vertices.at(m).size(); ++i) before += a.vertices.at(m)[i], after += b.vertices.at(m)[i];
    before += pa.vertices.at("cha:tst_bdl")[0];
    after += pb.vertices.at("cha:tst_bdl")[0];
    check(after < before * 0.7 && after > before * 0.3, "about half the vertices: " + std::to_string(before) + " -> " +
                                                            std::to_string(after));
    check(b.vertices.at("cha:tst_fac")[0] == a.vertices.at("cha:tst_fac")[0],
          "the face whole (fewer than 3,000 vertices: a stock face's)");
    check(b.vertices.at("cha:tst_smn")[0] < a.vertices.at("cha:tst_smn")[0] * 0.8,
          "the summon reduced as well: " + std::to_string(a.vertices.at("cha:tst_smn")[0]) + " -> " +
              std::to_string(b.vertices.at("cha:tst_smn")[0]));
    // every vertex written is one of the file's own (the layer's of the layer's)
    const auto own_records = [](const Read& from, const Read& to, const std::string& m, size_t poly) {
        const std::set<std::vector<uint8_t>> had(from.records.at(m)[poly].begin(), from.records.at(m)[poly].end());
        for (const auto& r : to.records.at(m)[poly])
            if (!had.count(r)) return false;
        return true;
    };
    check(own_records(a, b, "cha:tst_bdu", 0) && own_records(a, b, "cha:tst_bdu", 1) &&
              own_records(a, b, "cha:tst_fac", 0) && own_records(pa, pb, "cha:tst_bdl", 0),
          "every vertex one of its polygon's own");
    // the seam: the ring at 750 mm has the same points in both files
    std::set<std::array<long, 3>> ring_up, ring_down;
    for (const auto& p : b.positions.at("cha:tst_bdu")[0])
        if (std::abs(p[1] - 750.0f) < 0.01f) ring_up.insert(weld(p));
    for (const auto& p : pb.positions.at("cha:tst_bdl")[0])
        if (std::abs(p[1] - 750.0f) < 0.01f) ring_down.insert(weld(p));
    check(!ring_up.empty() && ring_up == ring_down,
          "the seam closed: " + std::to_string(ring_up.size()) + " / " + std::to_string(ring_down.size()) + " points");
    // the layer: fewer vertices, each 1 mm out from a point of its polygon
    std::set<std::array<long, 3>> base_points;
    for (const auto& p : b.positions.at("cha:tst_bdu")[0]) base_points.insert(weld(p));
    bool over = true;
    for (const auto& p : b.positions.at("cha:tst_bdu")[1]) {
        const float l = std::sqrt(p[0] * p[0] + p[2] * p[2]);
        const std::array<float, 3> in = {p[0] * (l - 1.0f) / l, p[1], p[2] * (l - 1.0f) / l};
        over = over && base_points.count(weld(in));
    }
    check(over, "each layer vertex over a vertex its polygon kept");
    check(b.vertices.at("cha:tst_bdu")[1] < a.vertices.at("cha:tst_bdu")[1], "the layer reduced with its polygon");
    // the shape (round 2 had no limit: Tekken 8 skin crushed to boxes, cloth shrunk to holes): every triangle left
    // within 1 mm of the body's round surface (its centre and its edges' middles: a chord sags inwards), and no
    // hole (as much surface as before, less what the chords' sag takes)
    const auto shape = [](const Read& r, const std::string& m, double* least, double* area) {
        const auto& pos = r.positions.at(m)[0];
        for (const auto& t : r.triangles.at(m)[0]) {
            std::array<std::array<double, 3>, 3> q;
            for (int c = 0; c < 3; ++c)
                for (int k = 0; k < 3; ++k) q[size_t(c)][size_t(k)] = pos[t[size_t(c)]][size_t(k)];
            const auto radius = [](const std::array<double, 3>& p) { return std::sqrt(p[0] * p[0] + p[2] * p[2]); };
            for (int c = 0; c < 4; ++c) {
                std::array<double, 3> p{};
                for (int k = 0; k < 3; ++k)
                    p[size_t(k)] = c == 3 ? (q[0][size_t(k)] + q[1][size_t(k)] + q[2][size_t(k)]) / 3.0
                                          : (q[size_t(c)][size_t(k)] + q[size_t((c + 1) % 3)][size_t(k)]) / 2.0;
                *least = std::min(*least, radius(p));
            }
            const std::array<double, 3> e1 = {q[1][0] - q[0][0], q[1][1] - q[0][1], q[1][2] - q[0][2]},
                                        e2 = {q[2][0] - q[0][0], q[2][1] - q[0][1], q[2][2] - q[0][2]};
            const std::array<double, 3> n = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                                             e1[0] * e2[1] - e1[1] * e2[0]};
            *area += 0.5 * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        }
    };
    double least_a = 1e9, least_b = 1e9, area_a = 0, area_b = 0;
    shape(a, "cha:tst_bdu", &least_a, &area_a);
    shape(pa, "cha:tst_bdl", &least_a, &area_a);
    shape(b, "cha:tst_bdu", &least_b, &area_b);
    shape(pb, "cha:tst_bdl", &least_b, &area_b);
    char what[160];
    std::snprintf(what, sizeof what, "the body within 1 mm of its surface: radius %.2f mm at the least (the full "
                  "model's %.2f), surface %.4f of what it was", least_b, least_a, area_b / area_a);
    check(least_b >= least_a - 1.001 && area_b >= 0.99 * area_a && area_b <= 1.0001 * area_a, what);
    std::fprintf(stderr, "%s\n", what);

    namespace display = cafe::host::display;
    ::setenv("XDG_CONFIG_HOME", "/nonexistent", 1); // (never the player's display.ini)
    ::unsetenv("TTT2_FIGHTER_DETAIL");
    display::Settings settings;
    settings.fighter_detail = display::FighterDetail::kStandard;
    display::request(settings);
    check(!fd::on() && !fd::take_choice(), "standard at the start");
    settings.fighter_detail = display::FighterDetail::kReduced;
    display::request(settings);
    check(!fd::on(), "a choice is not taken by itself");
    check(fd::take_choice() && fd::on() && !fd::take_choice(), "reduced once taken, and taken once");
    ::setenv("TTT2_FIGHTER_DETAIL", "standard", 1);
    check(fd::on() && fd::take_choice() && !fd::on(), "the environment's over the choice");
    ::setenv("TTT2_FIGHTER_DETAIL", "full", 1);
    check(!fd::take_choice() && !fd::on(), "... by standard's name before 0.12.0 too");
    ::unsetenv("TTT2_FIGHTER_DETAIL");
    check(fd::take_choice() && fd::on(), "the choice again without it");
    settings.fighter_detail = display::FighterDetail::kImproved;
    display::request(settings);
    check(!fd::take_choice() && fd::on() && !fd::improved(), "the improved models come with the next start");
    settings.fighter_detail = display::FighterDetail::kStandard;
    display::request(settings);
    check(fd::take_choice() && !fd::on(), "standard after it at once");
    std::promise<void> first;
    fd::prepare_in_background({}, [&] { first.set_value(); });
    first.get_future().wait();

    if (failures == 0) std::printf("fighter_detail_test: all passed (%zu -> %zu vertices)\n", before, after);
    return failures == 0 ? 0 : 1;
}
