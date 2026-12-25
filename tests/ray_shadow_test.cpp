// The ray traced shadows' parts that need no GPU: a title shader's one read of the shadow picture found and replaced
// (latte/shadow_lookup.h), triangles, the light's map turned round, facing, memory (gpu/vulkan/ray_shadow_math.h).
#include "gpu/vulkan/memory_watch.h"
#include "gpu/vulkan/ray_shadow_math.h"
#include "latte/shadow_lookup.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <random>
#include <string>

using namespace cafe::gpu::vk;
using cafe::latte::receives_shadow;
using cafe::latte::use_ray_shadows;

namespace {

// A receiver as the translator writes them, no title's: the picture read, both values unpacked, a bound and a test of
// them, the larger taken.
std::string shader(const char* test = "max(intBitsToFloat(PSv), intBitsToFloat(R[126].x))") {
    return std::string("#version 460\n#extension GL_EXT_buffer_reference : require\n"
                       "layout(set = 0, binding = 45) uniform sampler2D tex13;\n"
                       "void main() {\n"
                       "            ivec4 r = floatBitsToInt(texture(tex13, vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y))));\n"
                       "            R[1].x = r.x;\n            R[1].y = r.y;\n"
                       "            int tx = floatBitsToInt(intBitsToFloat(R[1].x) * intBitsToFloat(int(0x477F0000u)));\n"
                       "            int ty = floatBitsToInt(intBitsToFloat(R[1].y) * intBitsToFloat(int(0x437F0000u)));\n"
                       "            PV.x = tx;\n            PSv = ty;\n"
                       "            int tz = ((intBitsToFloat(PV.x) >= 0.0) ? 0x3F800000 : 0);\n"
                       "            R[126].x = tz;\n"
                       "            int tw = floatBitsToInt(") +
           test + ");\n            R[127].w = tw;\n}\n";
}

void lookup() {
    std::string s = shader();
    assert(receives_shadow(s));
    assert(use_ray_shadows(s));
    assert(s.find("texture(tex13") == std::string::npos); // nothing of the map is left
    assert(s.find("floatBitsToInt(ray_shadow(vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y)), 1.0))") != std::string::npos);
    assert(s.starts_with("#version 460\n#extension GL_EXT_ray_query : require\n"));
    assert(!receives_shadow(s) && !use_ray_shadows(s)); // once
    // The receiver's own depth, where its place in the map is one of its inputs divided by w.
    s = shader();
    s.insert(s.find("            ivec4 r"), "    R[4] = floatBitsToInt(v3);\n"
             "            int tx = floatBitsToInt(intBitsToFloat(R[4].x) * intBitsToFloat(PSv));\n"
             "            int ty = floatBitsToInt(intBitsToFloat(R[4].y) * intBitsToFloat(PSv));\n"
             "            R[2].x = tx;\n            R[2].y = ty;\n");
    assert(use_ray_shadows(s) && s.find("intBitsToFloat(R[2].y)), v3.z / v3.w))") != std::string::npos);
    // Shared by the quad, but not after a thread may have been switched off.
    s = shader();
    assert(use_ray_shadows(s, true) && s.find("subgroupQuadSwapHorizontal") != std::string::npos);
    s = shader();
    s.insert(s.find("            ivec4 r"), "            act = tx != 0;\n");
    assert(use_ray_shadows(s, true) && s.find("subgroupQuadSwapHorizontal") == std::string::npos);

    // The natural look: the value of the title's tests replaced, not another beside it; from the surface itself, so only
    // where its depth is known.
    using cafe::latte::RayLook;
    const std::string depth_known = "    R[4] = floatBitsToInt(v3);\n"
             "            int tx = floatBitsToInt(intBitsToFloat(R[4].x) * intBitsToFloat(R[125].y));\n"
             "            int ty = floatBitsToInt(intBitsToFloat(R[4].y) * intBitsToFloat(R[125].y));\n"
             "            R[2].x = tx;\n            R[2].y = ty;\n";
    s = shader();
    s.insert(s.find("            ivec4 r"), depth_known);
    assert(use_ray_shadows(s, true, RayLook::kNatural));
    assert(s.find("int tw = floatBitsToInt(ray_lit);") != std::string::npos);
    assert(s.find("max(intBitsToFloat(PSv), intBitsToFloat(R[126].x))") == std::string::npos);
    assert(s.find("texture(tex13") == std::string::npos && s.find("v3.z / v3.w))") != std::string::npos);
    assert(s.find("v5.xyz") == std::string::npos); // no key light in it: no normal looked for
    s = shader();
    s.insert(s.find("            ivec4 r"), depth_known);
    assert(use_ray_shadows(s, false, RayLook::kNatural) && s.find("ray_lit") == std::string::npos); // needs the quad's rays
    s = shader();
    assert(use_ray_shadows(s, true, RayLook::kNatural) && s.find("ray_lit") == std::string::npos); // the title's look by rays
    // On fighters by the smooth normal: the input that reaches the product with the key light, also through others.
    s = shader();
    s.insert(s.find("            ivec4 r"), depth_known + "    R[7] = floatBitsToInt(v5);\n    R[8] = floatBitsToInt(v6);\n"
             "            R[9].x = R[7].x;\n            R[9].y = R[7].y;\n            R[9].z = R[8].x;\n            R[9].z = R[7].z;\n"
             "            int tz = floatBitsToInt(mul_ni(intBitsToFloat(R[9].x), intBitsToFloat(int(cbp8.v[0u].x))) + "
             "mul_ni(intBitsToFloat(R[9].y), intBitsToFloat(int(cbp8.v[0u].y))) + mul_ni(intBitsToFloat(R[9].z), "
             "intBitsToFloat(int(cbp8.v[0u].z))));\n");
    assert(use_ray_shadows(s, true, RayLook::kNatural));
    assert(s.find("length(v5.xyz)") != std::string::npos && s.find("length(v6.xyz)") == std::string::npos && s.find("length(v3.xyz)") == std::string::npos);
    // With a normal map three inputs make it up: the normal is the one the square root is multiplied with.
    for (const bool told : {true, false}) {
        s = shader();
        std::string more = depth_known + "    R[7] = floatBitsToInt(v5);\n    R[8] = floatBitsToInt(v6);\n";
        if (told) more += "            int tt = floatBitsToInt(sqrt(intBitsToFloat(R[1].w)));\n            R[10].w = tt;\n";
        for (const char c : {'x', 'y', 'z'}) {
            const std::string k(1, c);
            more += "            R[9]." + k + " = floatBitsToInt(mul_ni(intBitsToFloat(R[7]." + k + "), intBitsToFloat(R[1].z)));\n";
            more += "            R[10]." + k + " = floatBitsToInt(mul_ni(intBitsToFloat(R[8]." + k + "), intBitsToFloat(R[10].w)));\n";
            more += "            R[9]." + k + " = floatBitsToInt(intBitsToFloat(R[9]." + k + ") + intBitsToFloat(R[10]." + k + "));\n";
        }
        more += "            int tz = floatBitsToInt(mul_ni(intBitsToFloat(R[9].x), intBitsToFloat(int(cbp8.v[0u].x))) + "
                "mul_ni(intBitsToFloat(R[9].y), intBitsToFloat(int(cbp8.v[0u].y))) + mul_ni(intBitsToFloat(R[9].z), "
                "intBitsToFloat(int(cbp8.v[0u].z))));\n";
        s.insert(s.find("            ivec4 r"), more);
        assert(use_ray_shadows(s, true, RayLook::kNatural));
        assert((s.find("length(v6.xyz)") != std::string::npos) == told && s.find("length(v5.xyz)") == std::string::npos);
    }

    // Not of the form: left as they are.
    const auto same = [](std::string x) {
        const std::string before = x;
        assert(!use_ray_shadows(x) && x == before);
    };
    same("");
    same(shader("max(intBitsToFloat(PSv), intBitsToFloat(R[3].x))"));  // something else's maximum
    same(shader("max(intBitsToFloat(PSv), intBitsToFloat(PV.x))"));    // no test in it
    same(shader("min(intBitsToFloat(PSv), intBitsToFloat(R[126].x))"));
    std::string twice = shader();
    twice.insert(twice.rfind('}'), "    tw = floatBitsToInt(max(intBitsToFloat(PSv), intBitsToFloat(R[126].x)));\n");
    same(twice);
    std::string two_reads = shader();
    two_reads.insert(two_reads.rfind('}'), "    o0 = texture(tex13, vec2(0.0));\n");
    same(two_reads);
    std::string other = shader();
    for (size_t at; (at = other.find("tex13")) != std::string::npos;) other.replace(at, 5, "tex12");
    same(other);
}

void triangle_lists() {
    using ray::Topology;
    using V = std::vector<uint32_t>;
    constexpr uint32_t kCut = 0xFFFFFFFFu;
    assert(ray::triangles({0, 1, 2, 3, 4, 5}, Topology::kList, false) == (V{0, 1, 2, 3, 4, 5}));
    assert(ray::triangles({0, 1, 2, 3, 4}, Topology::kStrip, true) == (V{0, 1, 2, 2, 1, 3, 2, 3, 4}));
    // (Each strip starts with an even triangle again; the joints of long ones cover nothing.)
    assert(ray::triangles({0, 1, 2, kCut, 3, 4, 5, 6}, Topology::kStrip, true) == (V{0, 1, 2, 3, 4, 5, 5, 4, 6}));
    assert(ray::triangles({0, 1, 2, 2, 3, 3, 4, 5}, Topology::kStrip, true) == (V{0, 1, 2, 4, 3, 5}));
    assert(ray::triangles({0, 1, 2, 3}, Topology::kFan, false) == (V{1, 2, 0, 2, 3, 0}));
    assert(ray::triangles({0, 1}, Topology::kStrip, true).empty() && ray::triangles({}, Topology::kStrip, true).empty());
    assert(ray::triangles({kCut, kCut, 0, 1, 2, kCut}, Topology::kStrip, true) == (V{0, 1, 2}));

    uint8_t bytes[100] = {};
    const uint64_t h = ray::hash(bytes, 100);
    for (int i = 0; i < 100; ++i) {
        bytes[i] = 1;
        assert(ray::hash(bytes, 100) != h);
        bytes[i] = 0;
    }
    assert(ray::hash(bytes, 99) != h && ray::hash(bytes, 100) == h);
}

struct V3 {
    double x, y, z;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

ray::Matrix times(const ray::Matrix& a, const ray::Matrix& b) {
    ray::Matrix r{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            for (int k = 0; k < 4; ++k) r[4 * i + j] += a[4 * i + k] * b[4 * k + j];
        }
    }
    return r;
}
void clip(const ray::Matrix& m, V3 p, double* c) {
    for (int k = 0; k < 4; ++k) c[k] = p.x * m[k] + p.y * m[4 + k] + p.z * m[8 + k] + m[12 + k];
}

// Maps such as the title's: a light's direction, a perspective across it (w grows along the view, never with the light).
void maps() {
    std::mt19937 random(7);
    std::uniform_real_distribution<double> u(-1, 1);
    for (int n = 0; n < 2000; ++n) {
        V3 l{u(random), u(random), u(random)};
        const double length = std::sqrt(dot(l, l));
        if (length < 0.1) continue;
        l = {l.x / length, l.y / length, l.z / length};
        V3 a = cross(std::abs(l.x) < 0.5 ? V3{1, 0, 0} : V3{0, 1, 0}, l);
        const double al = std::sqrt(dot(a, a));
        a = {a.x / al, a.y / al, a.z / al};
        const V3 b = cross(a, l);
        // World -> light space (x across, y along the view, z with the light), then the perspective.
        const ray::Matrix turned{float(a.x), float(b.x), float(l.x), 0, float(a.y), float(b.y), float(l.y), 0,
                                 float(a.z), float(b.z), float(l.z), 0, float(300 * u(random)), float(300 * u(random)), 5000, 1};
        const float s = u(random) < 0 ? -1.0f : 1.0f; // (either hand)
        const ray::Matrix warp{s * 0.0007f, 0, 0, 0, 0, 0.0009f, 0, 0.0002f, 0, 0, 0.0001f, 0, 0, 0.1f, 0, 1.5f};
        const ray::Matrix m = times(turned, warp);
        const ray::Map map = ray::map_of(m);
        assert(map.ok);
        assert(std::abs(map.light[0] - l.x) < 1e-4 && std::abs(map.light[1] - l.y) < 1e-4 && std::abs(map.light[2] - l.z) < 1e-4);

        // A point, its place in the map, and back along the light: what the shader does.
        const V3 p{1000 * u(random), 1000 * u(random), 1000 * u(random)};
        double c[4];
        clip(m, p, c);
        if (c[3] <= 0.1) continue;
        double q[4];
        for (int k = 0; k < 4; ++k) q[k] = c[0] / c[3] * map.back[0][k] + c[1] / c[3] * map.back[1][k] + map.back[2][k];
        const V3 from{q[0] / q[3], q[1] / q[3], q[2] / q[3]};
        const V3 way = p - from;
        const V3 light{map.light[0], map.light[1], map.light[2]};
        const double far = dot(way, light);
        const V3 off = cross(way, light);
        assert(std::sqrt(dot(off, off)) < 0.05);                                 // the same column of the map
        assert(std::abs(map.depth_step * q[3] * far - c[2] / c[3]) < 1e-4);       // and its depth from the distance

        // Facing: any triangle, any placing (mirrored too), drawn either way up with either front.
        ray::Matrix world{};
        for (int k = 0; k < 16; ++k) world[k] = float(u(random));
        world[3] = world[7] = world[11] = 0;
        world[15] = 1;
        const V3 t[3] = {{100 * u(random), 100 * u(random), 100 * u(random)}, {100 * u(random), 100 * u(random), 100 * u(random)},
                         {100 * u(random), 100 * u(random), 100 * u(random)}};
        double x[3], y[3];
        V3 placed[3];
        bool seen = true;
        const bool up = u(random) < 0, ccw = u(random) < 0;
        for (int k = 0; k < 3; ++k) {
            double w[4], e[4];
            clip(world, t[k], w);
            placed[k] = {w[0], w[1], w[2]};
            clip(m, placed[k], e);
            seen = seen && e[3] > 0.01;
            x[k] = e[0] / e[3];
            y[k] = (up ? -1 : 1) * e[1] / e[3];
        }
        double area = 0;
        for (int k = 0; k < 3; ++k) area -= 0.5 * (x[k] * y[(k + 1) % 3] - x[(k + 1) % 3] * y[k]);
        const double met = dot(cross(placed[1] - placed[0], placed[2] - placed[0]), light);
        const double det = dot(cross({world[0], world[1], world[2]}, {world[4], world[5], world[6]}), {world[8], world[9], world[10]});
        if (!seen || std::abs(area) < 1e-6 || std::abs(met) < 1 || std::abs(det) < 1e-3) continue;
        const bool front = (area > 0) == ccw;                 // in the map's picture
        const bool ray_front = (met < 0) != (det < 0);        // to the ray, taken before the placing
        assert((front == ray_front) == ray::ray_front_is_front(m, world, up, ccw));
    }
    ray::Matrix flat{};
    assert(!ray::map_of(flat).ok);
    flat = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1}; // (a light with a place)
    assert(!ray::map_of(flat).ok);
    flat[0] = NAN;
    assert(!ray::map_of(flat).ok);
}

// Never wrong about a triangle, wherever its corners are and however the texture goes on past its edges.
void cut_outs() {
    std::mt19937 random(3);
    std::uniform_real_distribution<float> u(0, 1);
    size_t told = 0;
    for (int n = 0; n < 300; ++n) {
        const uint32_t w = 8u << (random() % 4), h = 4u << (random() % 5);
        std::vector<uint8_t> alpha(w * h, 255);
        const uint32_t x0 = random() % w, y0 = random() % h; // (a part of it empty, a part between)
        for (uint32_t y = y0; y < h; ++y) {
            for (uint32_t x = x0; x < w; ++x) alpha[y * w + x] = n % 3 == 0 ? 10 : 0;
        }
        const ray::AlphaBlocks blocks = ray::AlphaBlocks::of(alpha.data(), w, h, w);
        for (int t = 0; t < 50; ++t) {
            const float size = t % 5 == 0 ? 3.0f : 0.2f, ou = 6 * u(random) - 3, ov = 6 * u(random) - 3;
            float uv[6];
            for (int k = 0; k < 6; ++k) uv[k] = (k & 1 ? ov : ou) + size * u(random);
            const uint32_t wrap = random() % 3;
            const int what = blocks.triangle(uv, wrap, wrap, 0.1f);
            told += what != 0;
            for (int s = 0; s < 40 && what != 0; ++s) {
                float a = u(random), b = u(random);
                if (a + b > 1) a = 1 - a, b = 1 - b;
                const float p[2] = {(uv[0] * (1 - a - b) + uv[2] * a + uv[4] * b) * float(w) - 0.5f,
                                    (uv[1] * (1 - a - b) + uv[3] * a + uv[5] * b) * float(h) - 0.5f};
                const auto place = [&](int i, int n_) { // (the shader's ray_wrap)
                    if (wrap == 2) return std::clamp(i, 0, n_ - 1);
                    if (wrap == 1) {
                        const int m = i - 2 * n_ * int(std::floor(float(i) / float(2 * n_)));
                        return m < n_ ? m : 2 * n_ - 1 - m;
                    }
                    return i - n_ * int(std::floor(float(i) / float(n_)));
                };
                const int ix = int(std::floor(p[0])), iy = int(std::floor(p[1]));
                const float fx = p[0] - float(ix), fy = p[1] - float(iy);
                const auto at = [&](int x, int y) { return float(alpha[size_t(place(y, int(h))) * w + size_t(place(x, int(w)))]); };
                const float value = (at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) + (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy;
                assert((value >= 25.5f) == (what > 0) || std::abs(value - 25.5f) < 0.01f);
            }
        }
    }
    assert(told > 3000); // (and says something about most)
    assert(ray::half(0x3C00) == 1 && ray::half(0xC000) == -2 && ray::half(0x3555) > 0.333f && ray::half(0x3555) < 0.3334f && ray::half(1) > 0 && ray::half(0) == 0);
}

void memory() {
    ray::Pieces pieces(256);
    assert(!pieces.take(1).valid());
    pieces.add_block(4096);
    const auto a = pieces.take(1000), b = pieces.take(256), c = pieces.take(2000);
    assert(a.valid() && a.size == 1024 && b.offset == 1024 && c.offset == 1280 && c.size == 2048);
    assert(!pieces.take(1024).valid() && pieces.used() == 3328);
    pieces.give(b);
    pieces.give(a); // (joined: one of 1280)
    const auto d = pieces.take(1280);
    assert(d.valid() && d.offset == 0);
    pieces.give(d);
    pieces.give(c);
    assert(pieces.used() == 0 && pieces.take(4096).valid());
    pieces.give({});
}

// What is built is there for its own pass alone (a fight, the menus, the first pass of the next fight, which builds none).
void passes() {
    ray::ThisPass of;
    assert(!of.there());
    of.done();
    assert(of.there());
    of.next();
    assert(!of.there());
    of.done();
    for (int menus = 0; menus < 3600; ++menus) of.next();
    assert(!of.there());
    of.done();
    of.forget();
    assert(!of.there());
}

// TTT2_CHECK_ADDRESSES: which addresses live.
void watched() {
    LivingMemory m;
    std::string why;
    m.born(0x10000, 0x7000);
    m.born(0x20000, 0x100);
    assert(m.lives(0x10000, 0x7000) && m.lives(0x16FFF, 1) && !m.lives(0x16FFF, 2, &why) && why.find("ends before") != std::string::npos);
    assert(!m.lives(0x17000, 1, &why) && why.find("no buffer") != std::string::npos && !m.lives(0, 4, &why) && why == "no address at all");
    m.dead(0x10000);
    m.dead(0x10000);
    assert(!m.lives(0x10010, 4, &why) && why.find("GIVEN BACK") != std::string::npos && m.size() == 1 && m.lives(0x20000, 0x100));
    m.born(0x12000, 0x1000); // (another lies there now)
    assert(m.lives(0x12800, 0x800) && !m.lives(0x10010, 4));
    m.structure_born(0x12100);
    assert(m.structure_lives(0x12100) && !m.structure_lives(0x12000));
    m.structure_dead(0x12100);
    assert(!m.structure_lives(0x12100));
}

} // namespace

int main() {
    passes();
    watched();
    lookup();
    triangle_lists();
    maps();
    cut_outs();
    memory();
    return 0;
}
