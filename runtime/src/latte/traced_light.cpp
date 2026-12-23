#include "latte/traced_light.h"

#include "latte/glsl_text.h"
#include "latte/shadow_lookup.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace cafe::latte {
namespace {

using namespace text;

// ---------------------------------------------------------------- the library

// Room space: the stage's own, in which its light was worked out. The world is
// the fight's; the stage turns in it.
//
// Every index that goes behind an address is held inside its table, every ray
// is looked at before it is sent, every loop ends: a wrong number is a wrong
// colour, never a fault of the graphics card.
constexpr std::string_view kLibrary = R"(
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer TlRows { vec4 v[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer TlNumbers { uvec4 v[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) buffer TlWords { uint w[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer TlFrame {
    uvec2 movers, casters, vertices, triangles, meshes, lamps, bulbs, rest, seen0, seen1, air, air_lamps, light, depth, shadow,
        normal, room, air_seen;
    uvec4 counts, more, size;
    ivec4 grid;
    vec4 grid_at;
    vec4 eye, right, up, back, lens, viewport;
    vec4 to_room[4], to_world[4];
    vec4 strength;
};
float tl_top(vec3 a) { return max(a.x, max(a.y, a.z)); }
float tl_bright(vec3 a) { return dot(a, vec3(0.2126, 0.7152, 0.0722)); }
uint tl_seed;
uint tl_mix(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; return x ^ (x >> 16); }
float tl_random() {
    tl_seed = tl_seed * 747796405u + 2891336453u;
    uint w = ((tl_seed >> ((tl_seed >> 28) + 4u)) ^ tl_seed) * 277803737u;
    return float((w >> 22) ^ w) * 2.3283064e-10;
}
uint tl_pack(vec3 c) { // RGB9E5
    c = clamp(c, vec3(0.0), vec3(65000.0));
    float m = max(tl_top(c), 1.6e-5);
    int e = max(-16, int(floor(log2(m)))) + 16;
    float d = exp2(float(e - 24));
    if (uint(m / d + 0.5) == 512u) { d *= 2.0; e += 1; }
    uvec3 q = uvec3(c / d + 0.5);
    return q.x | q.y << 9 | q.z << 18 | uint(e) << 27;
}
vec3 tl_unpack(uint x) { return vec3(x & 511u, (x >> 9) & 511u, (x >> 18) & 511u) * exp2(float(x >> 27) - 24.0); }
vec3 tl_unit(vec3 v) { float q = dot(v, v); return q > 1e-30 && q < 1e30 ? v * inversesqrt(q) : vec3(0.0, 1.0, 0.0); }
mat3 tl_basis(vec3 n) { vec3 t = normalize(cross(n, abs(n.x) > 0.5 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0))); return mat3(t, cross(n, t), n); }
vec3 tl_scatter(vec3 n, float u, float v) { float a = 6.2831853 * u, s = sqrt(v); return normalize(tl_basis(n) * vec3(s * cos(a), s * sin(a), sqrt(max(0.0, 1.0 - v)))); }
vec3 tl_room_point(TlFrame f, vec3 p) { return p.x * f.to_room[0].xyz + p.y * f.to_room[1].xyz + p.z * f.to_room[2].xyz + f.to_room[3].xyz; }
vec3 tl_room_way(TlFrame f, vec3 d) { return d.x * f.to_room[0].xyz + d.y * f.to_room[1].xyz + d.z * f.to_room[2].xyz; }
vec3 tl_world_point(TlFrame f, vec3 p) { return p.x * f.to_world[0].xyz + p.y * f.to_world[1].xyz + p.z * f.to_world[2].xyz + f.to_world[3].xyz; }
vec3 tl_world_way(TlFrame f, vec3 d) { return d.x * f.to_world[0].xyz + d.y * f.to_world[1].xyz + d.z * f.to_world[2].xyz; }
// From the eye through a place of the picture, as long as it goes one unit deep (world).
vec3 tl_view(TlFrame f, vec2 pixel) {
    vec2 at = (pixel - f.viewport.xy) / f.viewport.zw * 2.0 - 1.0;
    return at.x * f.lens.x * f.right.xyz + at.y * f.lens.y * f.up.xyz - f.back.xyz;
}

// The lamps.
vec3 tl_lamp(TlFrame f, uint i, vec3 p, out vec3 d, out float far) {
    TlRows l = TlRows(f.lamps);
    uint k = min(i, f.counts.w - 1u) * 10u;
    vec4 a = l.v[k], b = l.v[k + 1u];
    d = a.xyz - p;
    float q = max(dot(d, d), 1e-3);
    far = sqrt(q);
    d /= far;
    float way = -dot(d, b.xyz);
    vec3 e = vec3(0.0);
    int n = clamp(int(b.w), 0, 4);
    for (int c = 0; c < n; ++c) {
        vec4 cone = l.v[k + 2u + uint(c)];
        if (way <= cone.y) continue;
        float w = clamp((way - cone.y) / max(1e-4, cone.x - cone.y), 0.0, 1.0);
        e += l.v[k + 6u + uint(c)].xyz * (w * w * (3.0 - 2.0 * w));
    }
    return e * (1e6 / max(q, 1e5) / 3.14159);
}
// A place on the lamp: bulb `k` of the first one, any part of another.
vec3 tl_lamp_part(TlFrame f, uint i, uint k) {
    float z = 1.0 - 2.0 * tl_random(), s = sqrt(max(0.0, 1.0 - z * z)), a = 6.2831853 * tl_random();
    vec3 j = vec3(s * cos(a), z, s * sin(a)) * pow(tl_random(), 1.0 / 3.0);
    vec4 l = TlRows(f.lamps).v[min(i, f.counts.w - 1u) * 10u];
    if (i != 0u) return l.xyz + j * l.w;
    vec3 b = TlRows(f.bulbs).v[k % max(f.more.x, 1u)].xyz;
    return b + j * (b.y > 13700.0 ? 300.0 : 190.0);
}
uint tl_lamp_number(uvec2 two, int k) { return ((k < 4 ? two.x : two.y) >> (8 * (k & 3))) & 255u; }

// The light stored on the room's triangles: the four points round a place.
struct TlPoints { uint i[4]; float w[4]; };
TlPoints tl_points(TlFrame f, uvec4 t, vec2 b, bool behind) {
    vec3 w = vec3(1.0 - b.x - b.y, b);
    uint c = t.z & 3u;
    vec2 q = c == 0u ? w.yz : c == 1u ? w.zx : w.xy;
    uvec2 steps = uvec2(t.y & 0xFFFFu, t.y >> 16);
    vec2 g = clamp(q, vec2(0.0), vec2(1.0)) * vec2(steps);
    uvec2 a = min(uvec2(g), max(steps, uvec2(1u)) - 1u);
    vec2 r = clamp(g - vec2(a), vec2(0.0), vec2(1.0));
    uint row = steps.x + 1u, last = f.counts.y - 1u;
    uint first = t.x + (behind && (t.z & 4u) != 0u ? row * (steps.y + 1u) : 0u) + a.y * row + a.x;
    TlPoints p;
    p.i[0] = min(first, last); p.i[1] = min(first + 1u, last); p.i[2] = min(first + row, last); p.i[3] = min(first + row + 1u, last);
    p.w[0] = (1.0 - r.x) * (1.0 - r.y); p.w[1] = r.x * (1.0 - r.y); p.w[2] = (1.0 - r.x) * r.y; p.w[3] = r.x * r.y;
    return p;
}
vec3 tl_rest(TlFrame f, TlPoints p) {
    vec3 e = vec3(0.0);
    for (int k = 0; k < 4; ++k) e += tl_unpack(TlWords(f.rest).w[p.i[k]]) * p.w[k];
    return e;
}
void tl_seen(TlFrame f, TlPoints p, out vec4 a, out vec4 b) {
    a = b = vec4(0.0);
    for (int k = 0; k < 4; ++k) {
        a += unpackUnorm4x8(TlWords(f.seen0).w[p.i[k]]) * p.w[k];
        b += unpackUnorm4x8(TlWords(f.seen1).w[p.i[k]]) * p.w[k];
    }
}
// All of it on triangle `t` of the room, seen from its front or from behind.
vec3 tl_stored(TlFrame f, uint t, vec2 b, bool behind, vec3 p, vec3 n) {
    TlNumbers all = TlNumbers(f.triangles);
    t = min(t, f.counts.x - 1u) * 3u;
    uvec4 grid = all.v[t + 1u];
    uvec2 lamps = uvec2(grid.w, all.v[t + 2u].x);
    if (grid.y == 0u) return vec3(0.0);
    TlPoints q = tl_points(f, grid, b, behind);
    vec3 e = tl_rest(f, q);
    vec4 s[2];
    tl_seen(f, q, s[0], s[1]);
    for (int k = 0; k < 8; ++k) {
        uint l = tl_lamp_number(lamps, k);
        if (l == 255u) break;
        float seen = s[k >> 2][k & 3];
        if (seen <= 0.002) continue;
        vec3 d;
        float far;
        vec3 c = tl_lamp(f, l, p, d, far);
        e += c * (max(0.0, dot(n, d)) * seen);
    }
    return e;
}

// The light in the air: from all around, by direction, and which lamps reach there.
struct TlAir { vec3 c[9]; uvec2 lamps; vec3 at; uint cell; };
TlAir tl_air(TlFrame f, vec3 p) {
    vec3 g = clamp((p - f.grid_at.xyz) / f.grid_at.w, vec3(0.0), vec3(f.grid.xyz - 1) - 0.001);
    if (!(dot(g, g) < 1e12)) g = vec3(0.0);
    ivec3 a = clamp(ivec3(g), ivec3(0), max(f.grid.xyz - 2, ivec3(0)));
    vec3 r = g - vec3(a);
    TlAir o;
    for (int k = 0; k < 9; ++k) o.c[k] = vec3(0.0);
    float sum = 0.0;
    TlRows air = TlRows(f.air);
    int last = int(f.more.y) - 1;
    for (int i = 0; i < 8; ++i) {
        ivec3 step = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        vec3 w3 = mix(1.0 - r, r, vec3(step));
        ivec3 at = a + step;
        int c = clamp((at.z * f.grid.y + at.y) * f.grid.x + at.x, 0, last) * 9;
        float w = w3.x * w3.y * w3.z * air.v[c].w;
        sum += w;
        for (int k = 0; k < 9; ++k) o.c[k] += air.v[c + k].xyz * w;
    }
    for (int k = 0; k < 9; ++k) o.c[k] /= max(sum, 1e-5);
    int cell = clamp((a.z * f.grid.y + a.y) * f.grid.x + a.x, 0, last) * 2;
    o.lamps = uvec2(TlWords(f.air_lamps).w[cell], TlWords(f.air_lamps).w[cell + 1]);
    o.at = r;
    o.cell = uint(cell) * 8u;
    return o;
}
// How much of the cell's lamp k gets there past the room: between its corners' shares.
float tl_air_seen(TlFrame f, TlAir a, int k) {
    uint i = a.cell + uint(k & 7) * 2u;
    vec4 low = unpackUnorm4x8(TlWords(f.air_seen).w[i]), high = unpackUnorm4x8(TlWords(f.air_seen).w[i + 1u]);
    vec4 z = mix(low, high, a.at.z);
    vec2 y = mix(z.xy, z.zw, a.at.y);
    return mix(y.x, y.y, a.at.x);
}
vec3 tl_around(TlAir a, vec3 n) { // on a surface that faces n
    vec3 e = a.c[0] * 0.282095;
    e += (a.c[1] * n.y + a.c[2] * n.z + a.c[3] * n.x) * (0.488603 * 0.6666667);
    e += (a.c[4] * (n.x * n.y) + a.c[5] * (n.y * n.z) + a.c[7] * (n.x * n.z)) * (1.092548 * 0.25);
    e += a.c[6] * (0.315392 * 0.25 * (3.0 * n.z * n.z - 1.0)) + a.c[8] * (0.546274 * 0.25 * (n.x * n.x - n.y * n.y));
    return max(e, vec3(0.0));
}

// Rays (world). What moves alone: how much of the light comes along; each layer of hair or lace takes half.
bool tl_good(vec3 from, vec3 way, float far) { return far > 1.0 && far < 1e6 && dot(from, from) < 1e14 && dot(way, way) > 0.5 && dot(way, way) < 2.0; }
bool tl_met(rayQueryEXT q, RayCasters casters) {
    return ray_blocked(casters, uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false) + rayQueryGetIntersectionGeometryIndexEXT(q, false)),
                       uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)), rayQueryGetIntersectionBarycentricsEXT(q, false));
}
float tl_free(TlFrame f, vec3 from, vec3 way, float far) {
    if (f.movers == uvec2(0u) || !tl_good(from, way, far)) return 1.0;
    RayCasters casters = RayCasters(f.casters);
    rayQueryEXT q;
    float left = 1.0;
    int turns = 0;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.movers), gl_RayFlagsTerminateOnFirstHitEXT, 3u, from, 0.5, way, far);
    while (turns++ < 160 && rayQueryProceedEXT(q)) {
        if (!tl_met(q, casters)) continue;
        uint at = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false) + rayQueryGetIntersectionGeometryIndexEXT(q, false));
        if ((casters.v[4u * at + 2u].w & 2u) == 0u) {
            rayQueryConfirmIntersectionEXT(q);
        } else {
            left *= 0.5;
            if (left < 0.05) return 0.0;
        }
    }
    return rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT ? left : 0.0;
}
// The room's triangle right here (a ray of a few centimetres, in room space).
bool tl_find(TlFrame f, vec3 p, vec3 way, out uint triangle, out vec2 b) {
    triangle = 0u;
    b = vec2(0.0);
    way = tl_unit(way);
    if (f.room == uvec2(0u) || !tl_good(p, way, 60.0)) return false;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.room), gl_RayFlagsOpaqueEXT, 0xFFu, p - 30.0 * way, 0.0, way, 60.0);
    rayQueryProceedEXT(q);
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
    b = rayQueryGetIntersectionBarycentricsEXT(q, true);
    return true;
}
const int kTlOrder[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
int tl_cell(ivec2 p) { return kTlOrder[(p.x & 3) + 4 * (p.y & 3)]; }
)";

// ------------------------------------------------------- in the title's shaders

// The stage: the light is worked out before (ray_light.cpp), for the room's
// nearest surface at each pixel. Something else there (glass in front of a
// wall, a leaf's edge): the room's triangle is asked for its stored light;
// none (a thing that moves with the title's vertex light): the air's.
constexpr std::string_view kStage = R"(
vec3 tl_here;
void tl_begin() {
    TlFrame f = TlFrame(dc.ps_buf[15].xy);
    float deep = 1.0 / gl_FragCoord.w;
    vec3 view = tl_view(f, gl_FragCoord.xy), p = f.eye.xyz + deep * view;
    vec3 n = tl_unit(cross(dFdy(p), dFdx(p)));
    if (dot(n, view) > 0.0) n = -n;
    uvec2 at = uvec2(gl_FragCoord.xy);
    if (!kTlInTheAir && at.x < f.size.x && at.y < f.size.y) {
        uint i = at.y * f.size.x + at.x;
        if (abs(uintBitsToFloat(TlWords(f.depth).w[i]) - deep) < max(8.0, 0.002 * deep)) {
            tl_here = tl_unpack(TlWords(f.light).w[i]);
            return;
        }
    }
    uint t;
    vec2 b;
    vec3 q = tl_room_point(f, p), m = tl_room_way(f, n);
    if (kTlInTheAir) { // (a quarter of what comes from every side, as a small ball catches it)
        TlAir a = tl_air(f, q);
        vec3 e = a.c[0] * 0.282095;
        for (int k = 0; k < 8; ++k) {
            uint l = tl_lamp_number(a.lamps, k);
            if (l == 255u) break;
            vec3 d;
            float far;
            e += tl_lamp(f, l, q, d, far) * (0.25 * tl_air_seen(f, a, k));
        }
        tl_here = min(e, vec3(4.0)) * f.strength.x;
        return;
    }
    if (tl_find(f, q, tl_room_way(f, view), t, b)) {
        uvec4 c = TlNumbers(f.triangles).v[min(t, f.counts.x - 1u) * 3u];
        TlRows v = TlRows(f.vertices);
        vec3 s = tl_unit(v.v[c.x * 5u + 1u].xyz * (1.0 - b.x - b.y) + v.v[c.y * 5u + 1u].xyz * b.x + v.v[c.z * 5u + 1u].xyz * b.y);
        bool behind = dot(s, m) < 0.0;
        tl_here = tl_stored(f, t, b, behind, q, behind ? -s : s) * f.strength.x;
    } else {
        TlAir a = tl_air(f, q);
        vec3 e = tl_around(a, m);
        for (int k = 0; k < 8; ++k) {
            uint l = tl_lamp_number(a.lamps, k);
            if (l == 255u) break;
            vec3 d;
            float far;
            vec3 c0 = tl_lamp(f, l, q, d, far);
            e += c0 * (max(0.0, dot(m, d)) * tl_air_seen(f, a, k));
        }
        tl_here = e * f.strength.x;
    }
}
vec4 tl_light(vec4 v) { return vec4(tl_here, v.w); }
)";

// Fighters and the stage's people, in the plain form: the first lamp (the
// chandelier) in the key light's place, by rays to its bulbs, four a quad's
// pixel each time; the air's light and the other lamps in the ambient one's.
constexpr std::string_view kMoving = R"(
uvec4 tl_key = uvec4(0u), tl_way = uvec4(0u), tl_all = uvec4(0u);
vec3 tl_soft = vec3(0.0);
vec2 tl_quad(vec2 v) {
    v += subgroupQuadSwapHorizontal(v);
    return 0.25 * (v + subgroupQuadSwapVertical(v));
}
void tl_begin() {
    TlFrame f = TlFrame(dc.ps_buf[15].xy);
    float deep = 1.0 / gl_FragCoord.w;
    vec3 view = tl_view(f, gl_FragCoord.xy), p = f.eye.xyz + deep * view;
    vec3 flat_one = tl_unit(cross(dFdy(p), dFdx(p)));
    if (dot(flat_one, view) > 0.0) flat_one = -flat_one;
    vec3 n = ray_normal(flat_one);
    n = n == vec3(0.0) ? flat_one : n;
    vec3 q = tl_room_point(f, p), m = tl_unit(tl_room_way(f, n));
    TlAir a = tl_air(f, q);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 corner = pixel & 1;
    int own = corner.x + 2 * corner.y, block = tl_cell(pixel >> 1);
    tl_seed = tl_mix(uint(pixel.x) + uint(pixel.y) * 4099u);
    vec3 d;
    float far;
    vec3 first = tl_lamp(f, 0u, q, d, far);
    vec3 way = tl_world_way(f, d);
    // (Each quad's four pixels ask for bulbs of their own, and share the answer.)
    vec2 open = vec2(0.0);
    uint rays = min(f.size.z, 4u); // (0, a test's: nothing in the way)
    if (rays == 0u) open.x = 1.0;
    for (uint k = 0u; k < rays; ++k) {
        vec3 to = tl_world_point(f, tl_lamp_part(f, 0u, uint(block + own * 4 + int(k) * 5) & 15u)) - p;
        float l = length(to);
        to /= max(l, 1e-3);
        // (Turned away from the lamp: in its own shade. But light goes through hair.)
        if (!kTlHair && dot(n, to) <= 0.0) continue;
        vec3 from = p + 2.0 * flat_one + to * (dot(flat_one, to) < 0.15 ? 14.0 : 3.0);
        open.x += tl_free(f, from, to, l - 150.0) / float(rays);
    }
    open.y = 1.0;
    if ((f.size.w & 1u) != 0u) { // the shade where things are close together
        // (The quad's four to four sides and four heights, turned a little from quad to quad.)
        vec3 s = tl_scatter(n, (float(own) + float(block) / 16.0) / 4.0, (float(own ^ 1) + float(tl_cell(pixel.yx >> 1)) / 16.0) / 4.0);
        if (dot(s, flat_one) <= 0.0) s -= flat_one * (2.0 * dot(s, flat_one));
        open.y = tl_free(f, p + 3.0 * flat_one + 3.0 * s, s, 700.0);
    }
    open = tl_quad(open);
    vec3 e = tl_around(a, m);
    float reach = 0.0; // (of the first lamp: past the room)
    for (int k = 0; k < 8; ++k) {
        uint l = tl_lamp_number(a.lamps, k);
        if (l == 255u) break;
        if (l == 0u) {
            reach = tl_air_seen(f, a, k);
            continue;
        }
        vec3 z;
        float r;
        vec3 c = tl_lamp(f, l, q, z, r);
        e += c * (max(0.0, dot(m, z)) * tl_air_seen(f, a, k));
    }
    tl_soft = e * (mix(0.45, 1.0, open.y) * f.strength.x);
    vec3 key = first * (reach * open.x * f.strength.x);
    tl_key = floatBitsToUint(vec4(key, 1.0));
    tl_way = floatBitsToUint(vec4(-way, 0.0));
    tl_all = floatBitsToUint(vec4(tl_soft + key * max(0.0, dot(m, d)), 1.0));
}
vec4 tl_ambient(vec4 v) { return vec4(tl_soft, v.w); }
vec4 tl_white(vec4 v) { return vec4(1.0, 1.0, 1.0, v.w); }
// The title's highlights, rims and the glow in thin skin have strengths of
// their own, whatever its light: here by how bright the new one is.
float tl_strong(vec3 light) { return min(tl_bright(light), 1.6); }
uvec4 tl_glint(uvec4 v) { return uvec4(floatBitsToUint(uintBitsToFloat(v.x) * tl_strong(uintBitsToFloat(tl_key.xyz))), v.yzw); }
uvec4 tl_glints(uvec4 v) { return uvec4(floatBitsToUint(uintBitsToFloat(v.xyz) * tl_strong(uintBitsToFloat(tl_key.xyz))), v.w); }
uvec4 tl_rim(uvec4 v) { return uvec4(v.xyz, floatBitsToUint(uintBitsToFloat(v.w) * tl_strong(uintBitsToFloat(tl_key.xyz)))); }
uvec4 tl_thin(uvec4 v) {
    float light = tl_bright(uintBitsToFloat(tl_all.xyz));
    return uvec4(floatBitsToUint(uintBitsToFloat(v.xyz) * min(light, 1.0)), floatBitsToUint(uintBitsToFloat(v.w) * smoothstep(0.0, 0.02, light)));
}
uvec4 tl_shine(uvec4 v) { return uvec4(floatBitsToUint(min(uintBitsToFloat(tl_key.xyz), vec3(1.6))), v.w); }
)";

// What the old light's pictures are read as.
constexpr std::string_view kPictures = R"(
ivec4 tl_half(vec4 t) { return floatBitsToInt(vec4(0.5, 0.5, 0.5, t.w)); } // (a light map, times 2)
ivec4 tl_open(vec4 t) { return floatBitsToInt(vec4(1.0, 0.0, 1.0, 0.0)); } // (the shadow's: nothing in the way)
const vec4 kTlOutside = vec4(0.0, 0.0, 0.0, -1.0);                          // (beside what slot 11 throws)
ivec4 tl_mirror(vec4 t) { return floatBitsToInt(vec4(0.0, 0.0, 0.0, 1.0)); } // (painted long ago: none; the mirror's own ray comes later)
)";

size_t replace_all(std::string& s, std::string_view what, std::string_view by) {
    size_t n = 0;
    for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + by.size())) {
        s.replace(at, what.size(), by);
        ++n;
    }
    return n;
}

// The text of main() and before it.
size_t main_at(const std::string& glsl) { return glsl.find("void main() {"); }

bool reads(std::string_view body, int bank, int index) {
    return body.find("cbp" + std::to_string(bank) + ".v[" + std::to_string(index) + "u]") != std::string_view::npos;
}

// What each variable was made from, line by line: names given by `leaf` for a
// line's own sources, and those of the variables it reads.
using Sources = std::set<std::string>;
struct Flow {
    std::map<std::string, Sources, std::less<>> of;
    // (An expression's: "R[1].x", or f.x of a fetch.)
    Sources from(std::string_view e) const {
        Sources s;
        const auto add = [&](std::string_view v) {
            if (const auto it = of.find(v); it != of.end()) s.insert(it->second.begin(), it->second.end());
        };
        for (const std::string_view v : variables(e)) add(v);
        for (size_t at = e.find("f."); at != std::string_view::npos; at = e.find("f.", at + 1)) {
            if ((at == 0 || !word(e[at - 1])) && at + 2 < e.size()) add(e.substr(at, 3));
        }
        return s;
    }
};
template <typename Leaf, typename Line>
void follow(const std::string& glsl, Flow& flow, Leaf leaf, Line line_done) {
    std::string_view body = std::string_view(glsl).substr(main_at(glsl));
    while (!body.empty()) {
        const size_t end = body.find('\n');
        std::string_view line = trimmed(body.substr(0, end));
        body.remove_prefix(end == std::string_view::npos ? body.size() : end + 1);
        const size_t equals = line.find(" = ");
        if (equals == std::string_view::npos || line.back() != ';') continue;
        std::string_view to = line.substr(0, equals), e = line.substr(equals + 3, line.size() - equals - 4);
        for (const std::string_view type : {"int ", "float ", "ivec4 ", "vec4 ", "uint ", "uvec4 "}) {
            if (to.starts_with(type)) {
                to.remove_prefix(type.size());
                break;
            }
        }
        line_done(to, e);
        const bool whole = to == "r" || to == "f" || (to.starts_with("R[") && to.back() == ']');
        for (const char c : std::string_view("xyzw")) {
            Sources s = flow.from(e);
            leaf(to, e, whole ? c : '\0', s);
            if (!whole) {
                flow.of[std::string(to)] = std::move(s);
                break;
            }
            flow.of[std::string(to) + "." + c] = std::move(s);
        }
    }
}

// The input the coordinates of slot 11's picture come from; -1: not one alone.
int thrown_from(const std::string& glsl) {
    Flow flow;
    Sources found;
    follow(glsl, flow, [](std::string_view, std::string_view e, char, Sources& s) {
        constexpr std::string_view input = "floatBitsToInt(v";
        if (e.starts_with(input) && e.back() == ')') s.insert(std::string(e.substr(input.size(), e.size() - input.size() - 1)));
        if (e.find("texture") != std::string_view::npos) s.clear();
    }, [&](std::string_view, std::string_view e) {
        const size_t at = e.find("texture(tex11, ");
        if (at == std::string_view::npos) return;
        const Sources s = flow.from(e.substr(at));
        found.insert(s.begin(), s.end());
    });
    return found.size() == 1 && found.begin()->find_first_not_of("0123456789") == std::string::npos ? std::stoi(*found.begin()) : -1;
}

} // namespace

std::string_view traced_light_library() { return kLibrary; }

std::string_view traced_light_extensions() {
    return "#extension GL_EXT_ray_query : require\n#extension GL_EXT_buffer_reference : require\n#extension GL_EXT_buffer_reference_uvec2 : require\n";
}

LitBy lit_by(const std::string& glsl) {
    const size_t at = main_at(glsl);
    if (at == std::string::npos) return LitBy::kNothing;
    const std::string_view body = std::string_view(glsl).substr(at);
    if (!reads(body, 8, 10)) return LitBy::kNothing; // (the scene's exposure: every shader of the scene ends with it)
    if (reads(body, 8, 0) && reads(body, 8, 4)) {
        if (reads(body, 8, 5) && reads(body, 8, 6)) return LitBy::kFighter;
        if (reads(body, 8, 12)) return LitBy::kPeople;
    }
    return LitBy::kStage;
}

VertexLight vertex_light(const std::string& glsl) {
    VertexLight light;
    if (main_at(glsl) == std::string::npos) return light;
    Flow flow;
    std::string attribute;
    int number = 0;
    const auto ambient_row = [](std::string_view e, Sources& s) {
        for (size_t at = e.find("cbv8.v["); at != std::string_view::npos; at = e.find("cbv8.v[", at + 1)) {
            const int row = std::atoi(std::string(e.substr(at + 7, 4)).c_str());
            if (row >= 6 && row < 30) s.insert("ambient");
            if (row >= 36 && row < 39) s.insert("flash");
        }
        for (size_t at = e.find("cbv"); at != std::string_view::npos; at = e.find("cbv", at + 1)) {
            if (e.substr(at, 5) == "cbv2.") s.insert("place");
        }
    };
    follow(glsl, flow, [&](std::string_view to, std::string_view e, char component, Sources& s) {
        if (to == "f") { // a fetched attribute: a colour is four half floats, or four bytes from 0 to 1
            size_t halves = 0;
            for (size_t at = e.find("unpackHalf2x16"); at != std::string_view::npos; at = e.find("unpackHalf2x16", at + 1)) ++halves;
            const bool bytes = e.find("255.0") != std::string_view::npos || e.find("unpackUnorm4x8") != std::string_view::npos;
            if (component == 'x') ++number;
            s = {std::string(halves == 2 || bytes ? "colour" : "other") + std::to_string(number) + component};
            return;
        }
        ambient_row(e, s);
    }, [&](std::string_view to, std::string_view e) {
        if (to.size() < 2 || to[0] != 'v' || to.find_first_not_of("0123456789", 1) != std::string_view::npos) return;
        const int location = std::atoi(std::string(to.substr(1)).c_str());
        if (location >= 28) return;
        const std::vector<std::string_view> parts = variables(e);
        if (parts.size() < 3) return;
        std::string which;
        bool colour = true, ambient = false, flash = false;
        for (int i = 0; i < 3; ++i) {
            const Sources s = flow.from(parts[static_cast<size_t>(i)]);
            ambient = ambient || s.contains("ambient");
            flash = flash || s.contains("flash");
            if (s.size() != 1 || !s.begin()->starts_with("colour") || s.begin()->back() != "xyz"[i]) {
                colour = false;
                continue;
            }
            const std::string attr = s.begin()->substr(0, s.begin()->size() - 1);
            if (which.empty()) which = attr;
            colour = colour && which == attr;
        }
        if (colour) light.colours |= 1u << location;
        if (ambient && !flash) light.ambient |= 1u << location;
    });
    return light;
}

bool multiplied_pictures(const std::string& glsl) {
    // Slot 1's picture read once, doubled in all three channels, and slot 0's there.
    if (count(glsl, "sampler2D tex0;") != 1 || count(glsl, "sampler2D tex1;") != 1 || count(glsl, "texture(tex1, ") != 1) return false;
    Flow flow;
    Sources doubled;
    follow(glsl, flow, [](std::string_view to, std::string_view e, char c, Sources& s) {
        if (to != "r") return;
        const bool one = e.find("texture(tex1, ") != std::string_view::npos;
        s = one ? Sources{std::string("map") + c} : Sources{};
    }, [&](std::string_view, std::string_view e) {
        // "(x) * 2.0" or a product with 2 or 4 written as a number.
        const bool twice = e.find(") * 2.0)") != std::string_view::npos || e.find(") * 4.0)") != std::string_view::npos ||
                           e.find("0x40000000u") != std::string_view::npos || e.find("0x40800000u") != std::string_view::npos;
        if (!twice) return;
        const Sources s = flow.from(e);
        if (s.size() == 1) doubled.insert(*s.begin());
    });
    return doubled.contains("mapx") && doubled.contains("mapy") && doubled.contains("mapz");
}

bool use_traced_light(std::string& glsl, const LightDraw& draw, std::string& why) {
    const auto no = [&](const char* what) {
        why = what;
        return false;
    };
    const LitBy by = lit_by(glsl);
    if (by == LitBy::kNothing) return no("no shader of the scene");
    if (glsl.find("ps_buf[15]") != std::string::npos) return no("the constants' last buffer is the title's");
    if (glsl.find("kc(8u") != std::string::npos || glsl.find("cbp8.v[int") != std::string::npos) return no("the lights are read by number");
    std::string s = glsl;
    const auto input = [&](int v, std::string_view as) {
        const std::string name = "v" + std::to_string(v);
        std::string to(as);
        replace_all(to, "$", name);
        return replace_all(s, "= floatBitsToInt(" + name + ");", "= floatBitsToInt(" + to + ");");
    };
    // What slot 11 throws: the shader's own switch for a place beside it.
    if (s.find("texture(tex11, ") != std::string::npos) {
        const int from = thrown_from(s);
        if (from < 0 || input(from, "kTlOutside") == 0) return no("slot 11's coordinates");
    }
    // The live shadow: lit, inside its picture and outside.
    if (s.find("texture(tex13, ") != std::string::npos) {
        if (const std::string_view test = shadow_test(s); !test.empty()) s.replace(static_cast<size_t>(test.data() - s.data()), test.size(), "1.0");
        replace_all(s, "floatBitsToInt(texture(tex13, ", "tl_open(texture(tex13, ");
        replace_all(s, "cbp6.v[26u].y", "0x3F800000u");
    }
    // The mirror pictures.
    for (size_t at = s.find("samplerCube tex"); at != std::string::npos; at = s.find("samplerCube tex", at + 1)) {
        const size_t from = at + 12, stop = s.find(';', from);
        const std::string name = s.substr(from, stop - from);
        const size_t body = main_at(s);
        size_t n = 0;
        for (const char* read : {"texture(", "textureLod(", "textureGrad("}) {
            n += replace_all(s, std::string("floatBitsToInt(") + read + name + ", ", std::string("tl_mirror(") + read + name + ", ");
        }
        if (n == 0 || n != count(std::string_view(s).substr(body), name + ", ")) return no("a mirror picture");
    }
    if (by == LitBy::kStage) {
        size_t places = 0;
        for (int v = 0; v < 28; ++v) {
            if (draw.vertex.colours >> v & 1) places += input(v, "tl_light($)");
        }
        if (draw.light_map >= 0) {
            const std::string map = "floatBitsToInt(texture(tex" + std::to_string(draw.light_map) + ", ";
            if (count(s, map) != 1) return no("the light map's read");
            if (places != 0) {
                replace_all(s, map, "tl_half(texture(tex" + std::to_string(draw.light_map) + ", ");
            } else {
                // (No vertex light besides: the new one stands in the map's place, halved, as the shader doubles it.)
                replace_all(s, map, "tl_mapped(texture(tex" + std::to_string(draw.light_map) + ", ");
                ++places;
            }
        }
        // (None of them: it shines by itself.)
        if (places == 0) s.insert(main_at(s), std::string(kPictures));
        else s.insert(main_at(s), std::string(kPictures) + std::string(ray_tables_text()) + std::string(kLibrary) +
                                      (draw.in_the_air ? "const bool kTlInTheAir = true;\n" : "const bool kTlInTheAir = false;\n") + std::string(kStage) +
                                      "ivec4 tl_mapped(vec4 t) { return floatBitsToInt(vec4(0.5 * tl_here, t.w)); }\n\n");
        if (places != 0) s.insert(main_at(s) + std::strlen("void main() {"), "\n    tl_begin();");
    } else {
        const std::string normal = smooth_normal_function(s);
        // (Hair is lit without an ambient light of its own: it stands where the colour of the shadow was.)
        const bool hair = by == LitBy::kFighter && draw.vertex.ambient == 0;
        replace_all(s, "cbp8.v[0u]", "tl_way");
        if (by == LitBy::kFighter) {
            size_t ambient = 0;
            for (int v = 0; v < 28; ++v) {
                if (draw.vertex.ambient >> v & 1) ambient += input(v, "tl_ambient($)");
            }
            replace_all(s, "cbp8.v[4u]", "tl_key");
            replace_all(s, "cbp8.v[5u]", "uvec4(0u)");
            replace_all(s, "cbp8.v[6u]", "uvec4(0u)");
            replace_all(s, "cbp8.v[7u]", "tl_shine(cbp8.v[7u])");
            replace_all(s, "cbp4.v[0u]", "tl_glint(cbp4.v[0u])");
            replace_all(s, "cbp4.v[3u]", "tl_thin(cbp4.v[3u])");
            replace_all(s, "cbp6.v[16u]", "tl_rim(cbp6.v[16u])");
            replace_all(s, "cbp8.v[12u]", ambient != 0 ? "uvec4(0u)" : "uvec4(floatBitsToUint(tl_soft), 0u)");
        } else {
            for (int v = 0; v < 28; ++v) {
                if (draw.vertex.colours >> v & 1) input(v, "tl_white($)");
            }
            replace_all(s, "cbp8.v[4u]", "tl_all");
            replace_all(s, "cbp8.v[12u]", "tl_all");
            replace_all(s, "cbp6.v[17u].z", "0x3F800000u");
            replace_all(s, "cbp4.v[0u]", "tl_glints(cbp4.v[0u])");
        }
        s.insert(main_at(s), std::string(kPictures) + std::string(ray_tables_text()) + normal + std::string(kLibrary) + (hair ? "const bool kTlHair = true;\n" : "const bool kTlHair = false;\n") + std::string(kMoving));
        s.insert(main_at(s) + std::strlen("void main() {"), "\n    tl_begin();");
    }
    const size_t version_end = s.find('\n');
    if (!s.starts_with("#version") || version_end == std::string::npos) return no("no version");
    s.insert(version_end + 1, std::string(traced_light_extensions()) + "#extension GL_KHR_shader_subgroup_quad : require\n");
    glsl = std::move(s);
    return true;
}

} // namespace cafe::latte
