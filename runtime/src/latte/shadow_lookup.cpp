#include "latte/shadow_lookup.h"

#include <array>
#include <cctype>
#include <cstring>
#include <map>
#include <string_view>
#include <vector>

namespace cafe::latte {
namespace {

constexpr std::string_view kRead = "texture(tex13, vec2(";

bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The translation's variables in an expression: R[n].c, PV.c, r.c, PSv, tx .. tt, red.
std::vector<std::string_view> variables(std::string_view e) {
    std::vector<std::string_view> found;
    for (size_t i = 0; i < e.size();) {
        if (!word(e[i])) {
            ++i;
            continue;
        }
        const size_t start = i;
        while (i < e.size() && word(e[i])) ++i;
        std::string_view name = e.substr(start, i - start);
        if (start > 0 && e[start - 1] == '.') continue; // (a component)
        const auto component = [&](size_t at) {
            return at + 1 < e.size() && e[at] == '.' && std::strchr("xyzw", e[at + 1]) != nullptr &&
                   (at + 2 == e.size() || !word(e[at + 2]));
        };
        if (name == "R" && i < e.size() && e[i] == '[') {
            const size_t close = e.find(']', i);
            if (close == std::string_view::npos || !component(close + 1)) continue;
            found.push_back(e.substr(start, close + 3 - start));
            i = close + 3;
        } else if ((name == "PV" || name == "r") && component(i)) {
            found.push_back(e.substr(start, i + 2 - start));
            i += 2;
        } else if (name == "PSv" || name == "red" || (name.size() == 2 && name[0] == 't' && std::strchr("xyzwt", name[1]))) {
            found.push_back(name);
        }
    }
    return found;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

// The arguments of each max(intBitsToFloat(a), intBitsToFloat(b)) of plain variables.
template <typename F>
void each_max(std::string_view e, F f) {
    constexpr std::string_view head = "max(intBitsToFloat(", middle = "), intBitsToFloat(";
    for (size_t at = e.find(head); at != std::string_view::npos; at = e.find(head, at + 1)) {
        const size_t a = at + head.size(), a_end = e.find_first_of("()", a);
        if (a_end == std::string_view::npos || e.substr(a_end, middle.size()) != middle) continue;
        const size_t b = a_end + middle.size(), b_end = e.find_first_of("()", b);
        if (b_end == std::string_view::npos || e.substr(b_end, 2) != "))") continue;
        f(e.substr(a, a_end - a), e.substr(b, b_end - b));
    }
}

size_t count(std::string_view text, std::string_view what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string_view::npos; at = text.find(what, at + what.size())) ++n;
    return n;
}

// Before main(): the rays. The nearest thing to the light in the pixel's
// column of the map is what the map holds there; its depth is turned into
// what the title's caster shaders write (less their bias, not before the
// front plane), and the mean and the mean square of the pixel's rays into
// what the picture would give (unpacked by the shader as 65280 x + 255 y, over
// 65535: all in x, and as fine as a float is).
constexpr std::string_view kRayDepth = R"(
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer RayFrame {
    vec4 back[3];
    vec4 light;
    vec4 depth;
    uvec4 tables;
    uvec4 rays;
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer RayCasters { uvec4 v[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RayWords { uint w[]; };
int ray_wrap(int i, int n, uint how) {
    if (how == 2u) return clamp(i, 0, n - 1);
    if (how == 1u) {
        int m = i - 2 * n * int(floor(float(i) / float(2 * n)));
        return m < n ? m : 2 * n - 1 - m;
    }
    return i - n * int(floor(float(i) / float(n)));
}
bool ray_blocked(RayCasters casters, uint at, uint triangle, vec2 b) {
    uvec4 where = casters.v[2u * at], how = casters.v[2u * at + 1u];
    if (where.zw == uvec2(0u)) return true;
    RayWords corners = RayWords(where.xy), alpha = RayWords(where.zw);
    vec2 a0 = unpackHalf2x16(corners.w[3u * triangle]), a1 = unpackHalf2x16(corners.w[3u * triangle + 1u]),
         a2 = unpackHalf2x16(corners.w[3u * triangle + 2u]);
    ivec2 size = ivec2(int(how.x & 0xFFFFu), int(how.x >> 16u));
    vec2 t = (a0 * (1.0 - b.x - b.y) + a1 * b.x + a2 * b.y) * vec2(size) - 0.5;
    ivec2 i = ivec2(floor(t));
    vec2 f = t - vec2(i);
    int x0 = ray_wrap(i.x, size.x, how.y & 15u), x1 = ray_wrap(i.x + 1, size.x, how.y & 15u);
    int row = (size.x + 3) & ~3;
    int y0 = ray_wrap(i.y, size.y, how.y >> 4u) * row, y1 = ray_wrap(i.y + 1, size.y, how.y >> 4u) * row;
    ivec4 k = ivec4(y0 + x0, y0 + x1, y1 + x0, y1 + x1);
    vec4 a;
    for (int n = 0; n < 4; ++n) a[n] = float((alpha.w[k[n] >> 2] >> (8 * (k[n] & 3))) & 0xFFu);
    return mix(mix(a.x, a.y, f.x), mix(a.z, a.w, f.x), f.y) >= uintBitsToFloat(how.w) * 255.0;
}
// The nearest caster of `mask` from t0 to t1 on the way: where, and its bias; false: none.
bool ray_nearest(RayFrame f, vec3 from, uint mask, float t0, float t1, out float t, out float bias) {
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.tables.xy), gl_RayFlagsCullBackFacingTrianglesEXT, mask, from, t0,
                          f.light.xyz, t1);
    RayCasters casters = RayCasters(f.tables.zw);
    while (rayQueryProceedEXT(q)) {
        if (ray_blocked(casters, uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false) +
                                      rayQueryGetIntersectionGeometryIndexEXT(q, false)),
                        uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)),
                        rayQueryGetIntersectionBarycentricsEXT(q, false))) {
            rayQueryConfirmIntersectionEXT(q);
        }
    }
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    t = rayQueryGetIntersectionTEXT(q, true);
    uint at = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true) +
                   rayQueryGetIntersectionGeometryIndexEXT(q, true));
    bias = uintBitsToFloat(casters.v[2u * at + 1u].z);
    return true;
}
float ray_depth(RayFrame f, vec2 uv) {
    uv = clamp(uv, vec2(0.0), vec2(1.0));
    vec4 p = (2.0 * uv.x - 1.0) * f.back[0] + (1.0 - 2.0 * uv.y) * f.back[1] + f.back[2];
    if (f.tables.xy == uvec2(0u) || !(p.w > 0.0)) return 1.0;
    float per_unit = f.depth.x * p.w, t, bias;
    vec3 from = p.xyz / p.w - f.light.xyz * f.light.w;
    if (!ray_nearest(f, from, 0xFFu, 0.0, f.light.w + (1.0 + f.depth.y) / per_unit, t, bias)) return 1.0;
    float z = per_unit * (t - f.light.w) - bias;
    // What the title draws nearer than it is (the fighters) may lie a little
    // behind what it does not (the floor under one): the nearer in the map.
    float t2, bias2;
    if (f.rays.w != 0u && bias < f.depth.y &&
        ray_nearest(f, from, 2u, t, t + (f.depth.y - bias) / per_unit, t2, bias2)) {
        z = min(z, per_unit * (t2 - f.light.w) - bias2);
    }
    return clamp(z, 0.0, 1.0);
}
)";

constexpr std::string_view kRayShadow = R"(vec4 ray_shadow(vec2 uv) {
    // (A helper's colour is seen by nobody, and no texture is looked up by it.)
    if (helperInvocationEXT()) return vec4(1.0, 1.0, 1.0, 1.0);
    RayFrame f = RayFrame(dc.ps_buf[15].xy);
    vec2 sum = vec2(0.0);
    uint n = f.rays.x;
    // Neighbouring pixels, two by two, take other places of the square between
    // them: the edge's few steps become a fine pattern.
    vec2 turn = f.rays.y != 0u ? vec2(uvec2(gl_FragCoord.xy) & 1u) - 0.5 : vec2(0.0);
    if (n == 1u) {
        float z = ray_depth(f, uv + turn * f.depth.zw);
        sum = vec2(z, z * z);
    } else {
        // Four, on a square turned so that each has its own row and column
        // (taking turns: at its corners). The second pair only where the
        // first, across from each other, did not meet things as deep.
        vec2 a = f.rays.y != 0u ? vec2(-0.5) : vec2(-0.25, -0.75), b = vec2(-a.y, a.x);
        float za = ray_depth(f, uv + (0.5 * turn + a) * f.depth.zw), zb = ray_depth(f, uv + (0.5 * turn - a) * f.depth.zw);
        sum = vec2(za + zb, za * za + zb * zb);
        n = 2u;
        if (abs(za - zb) > uintBitsToFloat(f.rays.z)) {
            za = ray_depth(f, uv + (0.5 * turn + b) * f.depth.zw);
            zb = ray_depth(f, uv + (0.5 * turn - b) * f.depth.zw);
            sum += vec2(za + zb, za * za + zb * zb);
            n = 4u;
        }
    }
    sum *= 65535.0 / 65280.0 / float(n);
    return vec4(sum.x, 0.0, sum.y, 0.0);
}

)";

} // namespace

bool receives_shadow(const std::string& glsl) {
    const size_t main_at = glsl.find("void main() {");
    if (main_at == std::string::npos) return false;
    if (count(glsl, "sampler2D tex13;") != 1 || count(glsl, "tex13") != 2 || count(glsl, kRead) != 1) return false;
    if (glsl.find("ps_buf[15]") != std::string::npos) return false;
    // Both values unpacked: 65280 and 255 (over 65535).
    if (glsl.find("0x477F0000u") == std::string::npos || glsl.find("0x437F0000u") == std::string::npos) return false;

    // Which variables come from the picture, and which of them are a depth test's result.
    struct Known {
        bool from = false, test = false;
    };
    std::map<std::string, Known, std::less<>> known;
    const auto of = [&](std::string_view v) {
        const auto it = known.find(v);
        return it != known.end() ? it->second : Known{};
    };
    size_t places = 0;
    std::string_view body = std::string_view(glsl).substr(main_at);
    while (!body.empty()) {
        const size_t end = body.find('\n');
        std::string_view line = trimmed(body.substr(0, end));
        body.remove_prefix(end == std::string_view::npos ? body.size() : end + 1);
        const size_t equals = line.find(" = ");
        if (equals == std::string_view::npos || line.back() != ';') continue;
        std::string_view to = line.substr(0, equals), e = line.substr(equals + 3, line.size() - equals - 4);
        for (const std::string_view type : {"int ", "float ", "ivec4 "}) {
            if (to.starts_with(type)) {
                to.remove_prefix(type.size());
                break;
            }
        }
        const std::vector<std::string_view> used = variables(e);
        Known k;
        k.from = e.find("texture(tex13") != std::string_view::npos;
        for (const std::string_view v : used) k.from = k.from || of(v).from;
        std::string_view bare = e;
        while (bare.size() > 2 && bare.front() == '(' && bare.back() == ')') bare = bare.substr(1, bare.size() - 2);
        k.test = (k.from && e.find(">= 0.0) ? 0x3F800000 : 0") != std::string_view::npos) ||
                 (used.size() == 1 && bare == used[0] && of(used[0]).test);
        each_max(e, [&](std::string_view a, std::string_view b) {
            const Known x = of(a), y = of(b);
            if (x.from && y.from && (x.test || y.test)) ++places;
        });
        if (to == "r") {
            for (const char* c : {"r.x", "r.y", "r.z", "r.w"}) known[c] = k;
        } else {
            known[std::string(to)] = k;
        }
    }
    return places == 1;
}

bool use_ray_shadows(std::string& glsl) {
    if (!receives_shadow(glsl)) return false;
    const size_t version_end = glsl.find('\n'); // (#version, always first)
    if (!glsl.starts_with("#version") || version_end == std::string::npos) return false;
    glsl.replace(glsl.find(kRead), kRead.size(), "ray_shadow(vec2(");
    glsl.insert(glsl.find("void main() {"), std::string(kRayDepth) + std::string(kRayShadow));
    glsl.insert(version_end + 1, "#extension GL_EXT_ray_query : require\n#extension GL_EXT_demote_to_helper_invocation : require\n");
    return true;
}

std::string ray_picture_shader() {
    return "#version 460\n"
           "#extension GL_EXT_ray_query : require\n"
           "#extension GL_EXT_buffer_reference : require\n"
           "#extension GL_EXT_buffer_reference_uvec2 : require\n"
           "layout(local_size_x = 8, local_size_y = 8) in;\n" +
           std::string(kRayDepth) + R"(
layout(buffer_reference, std430, buffer_reference_align = 4) writeonly buffer Out { uint w[]; };
layout(push_constant) uniform Job { uvec2 frame; uvec2 to; uint size; } job;
uint two_bytes(float v) {
    uint n = uint(clamp(v, 0.0, 1.0) * 65535.0 + 0.5);
    return n >> 8 | (n & 0xFFu) << 8;
}
void main() {
    uvec2 at = gl_GlobalInvocationID.xy;
    if (at.x >= job.size || at.y >= job.size) return;
    // The five places the title's own conversion takes: the texel and its four corners' neighbours.
    vec2 sum = vec2(0.0);
    for (int i = 0; i < 5; ++i) {
        vec2 step = i == 4 ? vec2(0.0) : vec2((i & 1) * 2 - 1, (i & 2) - 1);
        float z = ray_depth(RayFrame(job.frame), (vec2(at) + 0.5 + step) / float(job.size));
        sum += vec2(z, z * z) / 5.0;
    }
    Out(job.to).w[at.y * job.size + at.x] = two_bytes(sum.x) | two_bytes(sum.y) << 16;
}
)";
}

} // namespace cafe::latte
