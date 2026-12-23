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
// (Up to a little behind the receiver, at `depth`: what is further, he does not see.)
float ray_depth(RayFrame f, vec2 uv, float depth) {
    uv = clamp(uv, vec2(0.0), vec2(1.0));
    vec4 p = (2.0 * uv.x - 1.0) * f.back[0] + (1.0 - 2.0 * uv.y) * f.back[1] + f.back[2];
    if (f.tables.xy == uvec2(0u) || !(p.w > 0.0)) return 1.0;
    float per_unit = f.depth.x * p.w;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.tables.xy), gl_RayFlagsCullBackFacingTrianglesEXT, 0xFFu,
                          p.xyz / p.w - f.light.xyz * f.light.w, 0.0, f.light.xyz,
                          f.light.w + (min(depth + 0.05, 1.0) + f.depth.y) / per_unit);
    RayCasters casters = RayCasters(f.tables.zw);
    while (rayQueryProceedEXT(q)) {
        if (ray_blocked(casters, uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false) +
                                      rayQueryGetIntersectionGeometryIndexEXT(q, false)),
                        uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)),
                        rayQueryGetIntersectionBarycentricsEXT(q, false))) {
            rayQueryConfirmIntersectionEXT(q);
        }
    }
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return 1.0;
    uint at = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true) +
                   rayQueryGetIntersectionGeometryIndexEXT(q, true));
    // (Where it is without the move towards the light that its bias gave it.)
    float bias = uintBitsToFloat(casters.v[2u * at + 1u].z);
    return clamp(per_unit * (rayQueryGetIntersectionTEXT(q, true) + bias * uintBitsToFloat(f.rays.z) - f.light.w) - bias, 0.0, 1.0);
}
)";

constexpr std::string_view kRayShadow = R"(vec4 ray_shadow(vec2 uv, float depth) {
    // (A helper's colour is seen by nobody, and no texture is looked up by it.)
    if (helperInvocationEXT()) return vec4(1.0, 1.0, 1.0, 1.0);
    RayFrame f = RayFrame(dc.ps_buf[15].xy);
    vec2 sum = vec2(0.0);
    uint n = f.rays.x;
    if (n == 1u) {
        float z = ray_depth(f, uv, depth);
        sum = vec2(z, z * z);
    } else {
        // Four, on a square turned so that each has its own row and column.
        // The second pair only where the first, across from each other, did
        // not meet things as deep.
        const vec2 a = vec2(-0.25, -0.75), b = vec2(0.75, -0.25);
        float za = ray_depth(f, uv + a * f.depth.zw, depth), zb = ray_depth(f, uv - a * f.depth.zw, depth);
        sum = vec2(za + zb, za * za + zb * zb);
        n = 2u;
        if (abs(za - zb) > uintBitsToFloat(f.rays.y)) {
            za = ray_depth(f, uv + b * f.depth.zw, depth);
            zb = ray_depth(f, uv - b * f.depth.zw, depth);
            sum += vec2(za + zb, za * za + zb * zb);
            n = 4u;
        }
    }
    sum *= 65535.0 / 65280.0 / float(n);
    return vec4(sum.x, 0.0, sum.y, 0.0);
}

)";

// One ray a pixel, shared: the four pixels of a quad each send theirs through
// another of those four places, and take the mean of all. The softness of
// four rays for the price of one. (Helper pixels send theirs too: a triangle's
// edge would show where the quad across it has fewer.)
constexpr std::string_view kRayShadowShared = R"(vec4 ray_shadow(vec2 uv, float depth) {
    RayFrame f = RayFrame(dc.ps_buf[15].xy);
    const vec2 at[4] = vec2[4](vec2(-0.25, -0.75), vec2(0.75, -0.25), vec2(-0.75, 0.25), vec2(0.25, 0.75));
    uvec2 q = uvec2(gl_FragCoord.xy) & 1u;
    float z = ray_depth(f, uv + at[q.x + 2u * q.y] * f.depth.zw, depth);
    vec2 sum = vec2(z, z * z);
    sum += subgroupQuadSwapHorizontal(sum);
    sum += subgroupQuadSwapVertical(sum);
    sum *= 65535.0 / 65280.0 / 4.0;
    return vec4(sum.x, 0.0, sum.y, 0.0);
}

)";

// The receiver's own depth in the map, as an expression of the shader's
// inputs: the coordinates the picture is read at are x / w and y / w of one
// of them, its z / w is the depth. Empty: not plain to see.
std::string receiver_depth(const std::string& glsl) {
    const size_t start = glsl.find("void main() {"), read = glsl.find(kRead);
    const std::string_view before = std::string_view(glsl).substr(start, read - start);
    const std::string_view at = std::string_view(glsl).substr(read + kRead.size(), 120);
    const std::vector<std::string_view> uv = variables(at.substr(0, at.find(")))")));
    if (uv.size() != 2) return {};
    // The last value `name` got before `end`, and where.
    const auto value = [&](std::string_view name, size_t& end) -> std::string_view {
        const std::string assigned = std::string(name) + " = ";
        for (size_t p = before.rfind(assigned, end); p != std::string_view::npos && p != 0; p = before.rfind(assigned, p - 1)) {
            const char c = before[p - 1];
            if (c != ' ') continue;
            const size_t from = p + assigned.size(), stop = before.find(';', from);
            if (stop == std::string_view::npos) return {};
            end = p;
            return before.substr(from, stop - from);
        }
        return {};
    };
    std::string_view reg[2];
    for (int i = 0; i < 2; ++i) {
        size_t end = before.size();
        const std::string_view moved = value(uv[i], end);
        if (moved.empty() || end == 0) return {};
        --end;
        for (const std::string_view v : variables(value(moved, end))) {
            if (v.starts_with("R[") && v.back() == "xy"[i]) reg[i] = v.substr(0, v.find(']') + 1);
        }
    }
    if (reg[0].empty() || reg[0] != reg[1]) return {};
    const std::string input = std::string(reg[0]) + " = floatBitsToInt(v";
    const size_t in = before.find(input);
    if (in == std::string_view::npos) return {};
    const size_t from = in + input.size() - 1, stop = before.find(')', from);
    const std::string v(before.substr(from, stop - from));
    return v + ".z / " + v + ".w";
}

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

bool use_ray_shadows(std::string& glsl, bool share) {
    if (!receives_shadow(glsl)) return false;
    // Shared only where all four pixels come to the read: no thread has been
    // switched off before it.
    const size_t main_at = glsl.find("void main() {");
    const std::string_view before = std::string_view(glsl).substr(main_at, glsl.find(kRead) - main_at);
    share = share && count(before, "act = ") == count(before, "bool act = true;") + count(before, "act = st");
    const size_t version_end = glsl.find('\n'); // (#version, always first)
    if (!glsl.starts_with("#version") || version_end == std::string::npos) return false;
    const std::string depth = receiver_depth(glsl);
    const size_t read = glsl.find(kRead), end = glsl.find("))", read + kRead.size()); // (vec2(a(R[1].x), a(R[1].y)))
    if (end == std::string::npos || glsl.compare(end, 3, ")))") != 0) return false;
    glsl.replace(end + 2, 1, ", " + (depth.empty() ? "1.0" : depth) + ")");
    glsl.replace(read, kRead.size(), "ray_shadow(vec2(");
    glsl.insert(glsl.find("void main() {"), std::string(kRayDepth) + std::string(share ? kRayShadowShared : kRayShadow));
    glsl.insert(version_end + 1, std::string("#extension GL_EXT_ray_query : require\n#extension GL_EXT_demote_to_helper_invocation : require\n") +
                                      (share ? "#extension GL_KHR_shader_subgroup_quad : require\n" : ""));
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
        float z = ray_depth(RayFrame(job.frame), (vec2(at) + 0.5 + step) / float(job.size), 1.0);
        sum += vec2(z, z * z) / 5.0;
    }
    Out(job.to).w[at.y * job.size + at.x] = two_bytes(sum.x) | two_bytes(sum.y) << 16;
}
)";
}

} // namespace cafe::latte
