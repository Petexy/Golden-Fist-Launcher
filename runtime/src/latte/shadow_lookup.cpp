#include "latte/shadow_lookup.h"

#include <algorithm>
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
    vec4 start[2];
    vec4 size;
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
// A plane of bytes (a texture's alpha or green) at t, filtered, 0 to 1.
float ray_plane(uvec2 address, uint sizes, uint how, vec2 t) {
    RayWords plane = RayWords(address);
    ivec2 size = ivec2(int(sizes & 0xFFFFu), int(sizes >> 16u));
    t = t * vec2(size) - 0.5;
    ivec2 i = ivec2(floor(t));
    vec2 f = t - vec2(i);
    int x0 = ray_wrap(i.x, size.x, how & 15u), x1 = ray_wrap(i.x + 1, size.x, how & 15u);
    int row = (size.x + 3) & ~3;
    int y0 = ray_wrap(i.y, size.y, how >> 4u & 15u) * row, y1 = ray_wrap(i.y + 1, size.y, how >> 4u & 15u) * row;
    ivec4 k = ivec4(y0 + x0, y0 + x1, y1 + x0, y1 + x1);
    vec4 a;
    for (int n = 0; n < 4; ++n) a[n] = float((plane.w[k[n] >> 2] >> (8 * (k[n] & 3))) & 0xFFu);
    return mix(mix(a.x, a.y, f.x), mix(a.z, a.w, f.x), f.y) / 255.0;
}
bool ray_blocked(RayCasters casters, uint at, uint triangle, vec2 b) {
    uvec4 where = casters.v[4u * at], how = casters.v[4u * at + 1u], more = casters.v[4u * at + 2u];
    if (where.zw == uvec2(0u)) return true;
    RayWords corners = RayWords(where.xy);
    vec3 part = vec3(1.0 - b.x - b.y, b.x, b.y);
    uint words = more.z != 0u ? 2u : 1u;
    vec2 t = vec2(0.0);
    for (uint n = 0u; n < 3u; ++n) t += part[n] * unpackHalf2x16(corners.w[(3u * triangle + n) * words]);
    vec2 moved = t + uintBitsToFloat(more.xy);
    if (more.z != 0u) {
        float weight = 0.0;
        for (uint n = 0u; n < 3u; ++n) weight += part[n] * unpackHalf2x16(corners.w[(3u * triangle + n) * 2u + 1u]).x;
        uvec4 sway = casters.v[4u * at + 3u];
        vec2 by = vec2(ray_plane(sway.xy, more.z, how.y >> 8u, moved), ray_plane(sway.zw, more.z, how.y >> 8u, moved));
        moved = t - 0.1 * weight * (2.0 * by - 1.0);
    }
    return ray_plane(where.zw, how.x, how.y, moved) >= uintBitsToFloat(how.w);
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
    float bias = uintBitsToFloat(casters.v[4u * at + 1u].z);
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
// edge would show where the quad across it has fewer.) Where the four differ,
// at a shadow's edge, the quad would be a step of it: each pixel sends the
// other three itself.
constexpr std::string_view kRayShadowShared = R"(vec4 ray_shadow(vec2 uv, float depth) {
    RayFrame f = RayFrame(dc.ps_buf[15].xy);
    const vec2 at[4] = vec2[4](vec2(-0.25, -0.75), vec2(0.75, -0.25), vec2(-0.75, 0.25), vec2(0.25, 0.75));
    uvec2 q = uvec2(gl_FragCoord.xy) & 1u;
    float z = ray_depth(f, uv + at[q.x + 2u * q.y] * f.depth.zw, depth);
    vec2 sum = vec2(z, z * z);
    vec2 all = sum + subgroupQuadSwapHorizontal(sum);
    all += subgroupQuadSwapVertical(all);
    float alike = uintBitsToFloat(f.rays.y);
    if (4.0 * all.y - all.x * all.x > 16.0 * alike * alike && !helperInvocationEXT()) {
        for (uint n = 1u; n < 4u; ++n) {
            z = ray_depth(f, uv + at[(q.x + 2u * q.y) ^ n] * f.depth.zw, depth);
            sum += vec2(z, z * z);
        }
        all = sum;
    }
    all *= 65535.0 / 65280.0 / 4.0;
    return vec4(all.x, 0.0, all.y, 0.0);
}

)";

// RayLook::kNatural: how much of a small round light the pixel sees. Its rays
// go from its place (the map's coordinate and depth turned round) towards the
// light, each to another part of it, and stop at the first thing they meet.
//
// The four pixels of a quad send one each, to the light's rim; where all four
// agree that is the answer. Elsewhere, in a half shadow, every pixel sends
// more, over the light and over its own square of the picture. Those of the
// quad together where the half shadow is wide, the pixel's own where it is
// narrow. The places are the same in every pixel and every frame: no grain,
// nothing that crawls or flickers, and no picture before this one needed.
//
// A surface of few triangles with smooth normals lies in its own shadow in
// steps, along the edge of its lit side (and the title's light, wrapped round
// the body, shows them). So on the fighters the light fades out by the smooth
// normal before that edge, rays start a little above the surface, and what
// they meet counts only from a little way off (RayFrame::start), each ray
// from elsewhere.
constexpr std::string_view kRayVisible = R"(float ray_lit = 1.0;
// How much of the light comes along a ray: all, none, or what hair and lace
// leave of it (asked for after what is solid). `s`: which of the starts, 0 to
// 1; t: how far away what is in the way is.
// It goes to a part `tilt` of the light. For what is further than kBeyond the
// light is a tenth as wide: the fighters' shadows soften over the length of a
// body, as in a lamp's light, those of masts, leaves and roofs far above them
// as in the sun's (they would be gone else).
const float kBeyond = 4000.0;
float ray_light(RayFrame f, RayCasters casters, vec3 from, vec3 tilt, float far, uint surface, float s, out float t) {
    vec2 start = mix(f.start[surface].xz, f.start[surface].yw, s); // (a stage's caster, a skinned one)
    vec3 way = tilt - f.light.xyz;
    float near = min(start.x, start.y), light = 1.0, end = min(far, kBeyond);
    bool beyond = false;
    t = 0.0;
    // (On the stage hair is as solid as the title has it.)
    uint what = surface == 0u ? 3u : 1u;
    rayQueryEXT q;
    for (int turn = 0; turn < 5; ++turn) {
        rayQueryInitializeEXT(q, accelerationStructureEXT(f.tables.xy),
                              gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsCullFrontFacingTrianglesEXT, what, from, near, way, end);
        while (rayQueryProceedEXT(q)) {
            if (ray_blocked(casters, uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false) +
                                          rayQueryGetIntersectionGeometryIndexEXT(q, false)),
                            uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)),
                            rayQueryGetIntersectionBarycentricsEXT(q, false))) {
                rayQueryConfirmIntersectionEXT(q);
            }
        }
        if (rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT) {
            uint at = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true) +
                           rayQueryGetIntersectionGeometryIndexEXT(q, true));
            t = rayQueryGetIntersectionTEXT(q, true);
            float needed = (casters.v[4u * at + 2u].w & 1u) != 0u ? start.y : start.x;
            if (!beyond && t < needed) {
                near = needed; // (too near to count: what lies behind it)
                continue;
            }
            light = what == 2u ? 1.0 - f.size.w : 0.0;
            break;
        }
        if (!beyond && what != 2u && far > kBeyond) { // the rest of the way
            way = 0.1 * tilt - f.light.xyz;
            beyond = true;
            near = kBeyond;
            end = far;
            continue;
        }
        if (what != 1u || f.size.w <= 0.0) break;
        // (Hair, near by.)
        what = 2u;
        way = tilt - f.light.xyz;
        beyond = false;
        near = start.y;
        end = min(far, kBeyond);
    }
    return light;
}
float ray_visible(vec2 uv, float depth) {
    RayFrame f = RayFrame(dc.ps_buf[15].xy);
    uint surface = dc.ps_buf[15].w & 1u;
    vec4 p = (2.0 * uv.x - 1.0) * f.back[0] + (1.0 - 2.0 * uv.y) * f.back[1] + f.back[2];
    float below = depth / (f.depth.x * p.w);
    vec3 here = p.xyz / p.w + f.light.xyz * below;
    vec3 dx = dFdx(here), dy = dFdy(here);
    if (f.tables.xy == uvec2(0u) || !(p.w > 0.0)) return 1.0;
    if (!(dot(here, here) < 1e14)) return 1.0; // (no place at all: a ray must not start there)
    float far = max(below, 0.0) + f.light.w;
    RayCasters casters = RayCasters(f.tables.zw);
    float facing = 1.0;
    vec3 n = surface == 0u ? vec3(0.0) : ray_normal(cross(dy, dx));
    if (n != vec3(0.0)) {
        facing = smoothstep(0.0, f.size.z, -dot(n, f.light.xyz));
        here += f.size.y * n;
    }
    vec3 across = normalize(cross(abs(f.light.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), f.light.xyz)) * f.size.x;
    vec3 along = cross(f.light.xyz, across);
    uvec2 q = uvec2(gl_FragCoord.xy) & 1u;
    float k = float(q.x + 2u * q.y);
    // The first ray: to the light's rim, from the quad's corner.
    vec2 on = 0.55 * (2.0 * vec2(q) - 1.0), in_pixel = 0.4 * (2.0 * vec2(q) - 1.0);
    float s = (k + 0.5) / 4.0, count = float(f.rays.w);
    vec4 own = vec4(0.0), all;
    for (float i = 0.0; i <= count; ++i) {
        float t = 0.0, seen = 0.0;
        if (facing > 0.0) { // (turned away: nothing to ask)
            seen = ray_light(f, casters, here + in_pixel.x * dx + in_pixel.y * dy, on.x * across + on.y * along, far,
                             surface, s, t);
        }
        own += vec4(seen, 1.0, seen < 1.0 ? vec2(t > kBeyond ? 0.1 * t : t, 1.0) : vec2(0.0));
        if (i == 0.0) {
            // (Where only hair makes them differ, their mean will do.)
            all = quad_sum(vec4(seen, seen > 0.0 ? 1.0 : 0.0, 0.0, 0.0));
            if (all.y == 0.0 || all.y == 4.0) return facing * 0.25 * all.x;
        }
        // The next. Over the light: denser towards its middle, so that a half
        // shadow begins and ends softly. Over the pixel and over the starts:
        // other orders of the same.
        float u = (i + (k + 0.5) / 4.0) / count;
        float r = 0.5 - sin(asin(1.0 - 2.0 * u) / 3.0), turn = 2.39996323 * i + 1.57079633 * k;
        on = r * vec2(cos(turn), sin(turn));
        in_pixel = fract(vec2(i * 0.75487767, i * 0.56984029) + 0.5) - 0.5;
        s = fract(i * 0.61803399 + 0.25 * k);
    }
    all = quad_sum(own);
    // How many pixels wide the half shadow is.
    float wide = 2.0 * f.size.x * all.z / max(all.w, 1.0) / max(min(length(dx), length(dy)), 1e-3);
    return facing * mix(own.x / own.y, all.x / all.y, smoothstep(2.0, 6.0, wide));
}
vec4 ray_shadow(vec2 uv, float depth) {
    ray_lit = ray_visible(uv, depth);
    return vec4(1.0, 0.0, 1.0, 0.0); // (as nothing in the map)
}

)";
constexpr std::string_view kQuadSum = R"(vec4 quad_sum(vec4 v) {
    v += subgroupQuadSwapHorizontal(v);
    return v + subgroupQuadSwapVertical(v);
}
)";

// The input that is the smooth surface's normal, by which the title lights a
// fighter: where its shader meets the normal with the key light (constants 8)
// one input alone went into it; or with a normal map three did, of which the
// normal is the one multiplied by the map's third component, a square root.
// (Not the one nearest the triangle's own: where the normals are bent, on a
// coat, that is another one, triangle by triangle.) Empty: not plain to see.
std::string normal_input(const std::string& glsl) {
    std::map<std::string, std::vector<std::string>, std::less<>> from; // by variable
    std::map<std::string, bool, std::less<>> root;                     // (a square root, or a copy)
    std::string by_root;
    bool one_root = true;
    const auto join = [](std::vector<std::string>& to, const std::vector<std::string>& more) {
        for (const std::string& v : more) {
            if (std::find(to.begin(), to.end(), v) == to.end()) to.push_back(v);
        }
    };
    std::vector<std::string> found[3];
    std::string_view body = std::string_view(glsl).substr(glsl.find("void main() {"));
    while (!body.empty()) {
        const size_t end = body.find('\n');
        std::string_view line = trimmed(body.substr(0, end));
        body.remove_prefix(end == std::string_view::npos ? body.size() : end + 1);
        const size_t equals = line.find(" = ");
        if (equals == std::string_view::npos || line.back() != ';') continue;
        std::string_view to = line.substr(0, equals), e = line.substr(equals + 3, line.size() - equals - 4);
        for (const std::string_view type : {"int ", "float ", "ivec4 ", "vec4 "}) {
            if (to.starts_with(type)) {
                to.remove_prefix(type.size());
                break;
            }
        }
        constexpr std::string_view input = "floatBitsToInt(v";
        if (e.starts_with(input) && e.back() == ')' && e.find_first_not_of("0123456789", input.size()) == e.size() - 1) {
            for (const char* c : {".x", ".y", ".z", ".w"}) {
                from[std::string(to) + c] = {std::string(e.substr(input.size() - 1, e.size() - input.size()))};
                root[std::string(to) + c] = false;
            }
            continue;
        }
        // (x of it times the light's x, and so on: the first of each.)
        for (int i = 0; i < 3; ++i) {
            const std::string light = std::string("intBitsToFloat(int(cbp8.v[0u].") + "xyz"[i] + "))";
            for (size_t at = e.find(light); at != std::string_view::npos && found[i].empty(); at = e.find(light, at + 1)) {
                const size_t start = e.rfind("mul_ni(", at);
                if (start == std::string_view::npos) continue;
                const std::vector<std::string_view> by = variables(e.substr(start, at - start));
                if (by.size() != 1) continue;
                if (const auto it = from.find(by[0]); it != from.end()) found[i] = it->second;
            }
        }
        // (A root times what is one input's alone.)
        for (size_t at = e.find("mul_ni("); at != std::string_view::npos; at = e.find("mul_ni(", at + 1)) {
            size_t stop = at + 7;
            for (int depth = 1; stop < e.size() && depth != 0; ++stop) depth += (e[stop] == '(') - (e[stop] == ')');
            const std::vector<std::string_view> by = variables(e.substr(at + 7, stop - at - 7));
            if (by.size() != 2) continue;
            for (int i = 0; i < 2; ++i) {
                const auto is_root = root.find(by[i]);
                const auto of = from.find(by[1 - i]);
                if (is_root == root.end() || !is_root->second || of == from.end() || of->second.size() != 1) continue;
                if (by_root.empty()) by_root = of->second[0];
                else if (by_root != of->second[0]) one_root = false;
            }
        }
        const std::vector<std::string_view> used = variables(e);
        bool rooted = e.find("(sqrt(") != std::string_view::npos;
        if (!rooted && used.size() == 1 && e.find("mul") == std::string_view::npos) {
            const auto it = root.find(used[0]);
            rooted = it != root.end() && it->second;
        }
        std::vector<std::string> all;
        if (e.find("texture(") == std::string_view::npos && e.find("texelFetch(") == std::string_view::npos) {
            for (const std::string_view v : used) {
                if (const auto it = from.find(v); it != from.end()) join(all, it->second);
            }
        }
        if (to == "r") {
            for (const char* c : {"r.x", "r.y", "r.z", "r.w"}) from[c] = all, root[c] = rooted;
        } else {
            from[std::string(to)] = std::move(all);
            root[std::string(to)] = rooted;
        }
    }
    if (found[0].empty() || found[1].empty() || found[2].empty()) return {};
    join(found[0], found[1]);
    join(found[0], found[2]);
    if (found[0].size() == 1) return found[0][0];
    return one_root && std::find(found[0].begin(), found[0].end(), by_root) != found[0].end() ? by_root : std::string();
}

// It, of length 1; turned round where the triangle is seen from its back
// (`flat_one`: its own normal, to the viewer's side). 0: not known.
std::string normal_function(const std::string& glsl) {
    const std::string v = normal_input(glsl);
    if (v.empty()) return "vec3 ray_normal(vec3 flat_one) { return vec3(0.0); }\n";
    return "vec3 ray_normal(vec3 flat_one) {\n    float l = length(" + v + ".xyz), size = length(flat_one);\n"
           "    if (!(l > 0.0 && size > 0.0)) return vec3(0.0);\n"
           "    vec3 n = " + v + ".xyz / l;\n    return dot(n, flat_one) < -0.3 * size ? -n : n;\n}\n";
}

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
    std::vector<std::string_view> reg[2]; // (candidates: each x or y read for it)
    for (int i = 0; i < 2; ++i) {
        size_t end = before.size();
        const std::string_view moved = value(uv[i], end);
        if (moved.empty() || end == 0) return {};
        --end;
        for (const std::string_view v : variables(value(moved, end))) {
            if (v.starts_with("R[") && v.back() == "xy"[i]) reg[i].push_back(v.substr(0, v.find(']') + 1));
        }
    }
    for (const std::string_view r : reg[0]) {
        if (std::find(reg[1].begin(), reg[1].end(), r) == reg[1].end()) continue;
        const std::string input = std::string(r) + " = floatBitsToInt(v";
        const size_t in = before.find(input);
        if (in == std::string_view::npos) continue;
        const size_t from = in + input.size() - 1, stop = before.find(')', from);
        const std::string v(before.substr(from, stop - from));
        return v + ".z / " + v + ".w";
    }
    return {};
}

// Where the larger of the two tests is taken, the one place of a shader that
// receives the shadow as all known ones do; empty: not such a shader. (Into `glsl`.)
std::string_view lit_place(const std::string& glsl) {
    const size_t main_at = glsl.find("void main() {");
    if (main_at == std::string::npos) return {};
    if (count(glsl, "sampler2D tex13;") != 1 || count(glsl, "tex13") != 2 || count(glsl, kRead) != 1) return {};
    if (glsl.find("ps_buf[15]") != std::string::npos) return {};
    // Both values unpacked: 65280 and 255 (over 65535).
    if (glsl.find("0x477F0000u") == std::string::npos || glsl.find("0x437F0000u") == std::string::npos) return {};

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
    std::string_view place;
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
            if (!x.from || !y.from || !(x.test || y.test)) return;
            ++places;
            const char* const from = a.data() - std::strlen("max(intBitsToFloat(");
            place = std::string_view(from, static_cast<size_t>(b.data() + b.size() + 2 - from));
        });
        if (to == "r") {
            for (const char* c : {"r.x", "r.y", "r.z", "r.w"}) known[c] = k;
        } else {
            known[std::string(to)] = k;
        }
    }
    return places == 1 ? place : std::string_view();
}

} // namespace

bool receives_shadow(const std::string& glsl) { return !lit_place(glsl).empty(); }

bool use_ray_shadows(std::string& glsl, bool share, RayLook look) {
    const std::string_view lit = lit_place(glsl);
    if (lit.empty()) return false;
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
    // (From the surface itself, which has to be known, and by the four pixels of a quad: else the title's look.)
    const bool natural = look == RayLook::kNatural && share && !depth.empty();
    if (natural) glsl.replace(static_cast<size_t>(lit.data() - glsl.data()), lit.size(), "ray_lit"); // (behind the read)
    glsl.replace(end + 2, 1, ", " + (depth.empty() ? "1.0" : depth) + ")");
    glsl.replace(read, kRead.size(), "ray_shadow(vec2(");
    std::string rays(kRayDepth);
    if (natural) rays += std::string(kQuadSum) + normal_function(glsl) + std::string(kRayVisible);
    else rays += share ? kRayShadowShared : kRayShadow;
    glsl.insert(glsl.find("void main() {"), rays);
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
