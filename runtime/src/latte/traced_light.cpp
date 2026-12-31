#include "latte/traced_light.h"

#include "latte/glsl_text.h"
#include "latte/shadow_lookup.h"

#include <algorithm>
#include <cstdlib>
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
        normal, room, air_seen, things, vertex_lit, open, open_depth, tiles, mirror, half_, beams, reach, air_still, bursts, air_bursts, field, more_tables;
    uvec4 counts, more, many, size;
    ivec4 grid;
    vec4 grid_at, grid_step;
    vec4 eye, right, up, back, lens, viewport;
    vec4 to_room[4], to_world[4];
    vec4 strength, burst[8], gloss[2];
    uvec4 beam_lamps[2];
    vec4 sky;
    vec4 thrown[4], thrown_place;
    vec4 look, tint;
    vec4 ride;
};
float tl_top(vec3 a) { return max(a.x, max(a.y, a.z)); }
float tl_bright(vec3 a) { return dot(a, vec3(0.2126, 0.7152, 0.0722)); }
// What light is multiplied by to be shown (RoomLight::shown, ::Look). How bright
// it is goes by its brightness; its hue is left as deep as the light's own is
// (look.x 1), or as pale as three screens' worth of it would be (0). And what
// hardly any light falls on (look.y) stays in the dark.
vec3 tl_shown(TlFrame f, vec3 e) {
    float power = f.gloss[1].w;
    if ((power == 0.0 || power == 1.0) && f.look.y == 0.0) return f.tint.xyz;
    e = clamp(e, vec3(1e-4), vec3(1e4));
    float g = power == 0.0 ? 1.0 : power, all = tl_bright(e), to = pow(all, g);
    vec3 hue = pow(e / all, vec3(g + (1.0 - g) * f.look.x));
    return hue * (to * to / ((to + f.look.y) * max(tl_bright(hue), 1e-3))) * f.tint.xyz / e;
}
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
// How far a parked place of the room (RoomLight::Ride) is from where it stands now; else nothing.
vec3 tl_ride(TlFrame f, vec3 p) { return p.y < f.ride.w ? f.ride.xyz : vec3(0.0); }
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
// A place on the lamp: bulb `k` of the first one (its glow as wide as its fourth number says), any part of another.
const int kTlOrder[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
vec3 tl_lamp_part(TlFrame f, uint i, uint k) {
    float z = 1.0 - 2.0 * tl_random(), s = sqrt(max(0.0, 1.0 - z * z)), a = 6.2831853 * tl_random();
    vec3 j = vec3(s * cos(a), z, s * sin(a)) * pow(tl_random(), 1.0 / 3.0);
    vec4 l = TlRows(f.lamps).v[min(i, f.counts.w - 1u) * 10u];
    if (i != 0u) return l.xyz + j * l.w;
    if (f.more.x < 2u) { // (one alone, a sun or a wide opening: each of the sixteen has its own share of the ball, or the soft edge of a shadow is blotchy)
        z = 1.0 - (float(kTlOrder[k & 15u]) + tl_random()) / 8.0;
        s = sqrt(max(0.0, 1.0 - z * z));
        a = 6.2831853 * (float(k & 15u) + tl_random()) / 16.0;
        j = vec3(s * cos(a), z, s * sin(a)) * pow(tl_random(), 1.0 / 3.0);
    }
    vec4 b = TlRows(f.bulbs).v[k % max(f.more.x, 1u)];
    return b.xyz + j * (b.w > 0.0 ? b.w : b.y > 13700.0 ? 300.0 : 190.0);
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
    if (f.many.z != 0u) { // the bursts: each one's share (its root, a byte) x what it gives now
        vec4 a = vec4(0.0), b = vec4(0.0);
        for (int k = 0; k < 4; ++k) {
            vec4 low = unpackUnorm4x8(TlWords(f.bursts).w[2u * p.i[k]]), high = unpackUnorm4x8(TlWords(f.bursts).w[2u * p.i[k] + 1u]);
            a += low * low * (2.0 * p.w[k]);
            b += high * high * (2.0 * p.w[k]);
        }
        for (int k = 0; k < 4; ++k) e += a[k] * f.burst[k].xyz + b[k] * f.burst[k + 4].xyz;
    }
    return e;
}
void tl_seen(TlFrame f, TlPoints p, out vec4 a, out vec4 b) {
    a = b = vec4(0.0);
    for (int k = 0; k < 4; ++k) {
        a += unpackUnorm4x8(TlWords(f.seen0).w[p.i[k]]) * p.w[k];
        b += unpackUnorm4x8(TlWords(f.seen1).w[p.i[k]]) * p.w[k];
    }
}
vec3 tl_in_air(TlFrame f, vec3 p, vec3 n);
// All of it on triangle `t` of the room, seen from its front or from behind.
vec3 tl_stored(TlFrame f, uint t, vec2 b, bool behind, vec3 p, vec3 n) {
    TlNumbers all = TlNumbers(f.triangles);
    t = min(t, f.counts.x - 1u) * 3u;
    uvec4 grid = all.v[t + 1u];
    uvec2 lamps = uvec2(grid.w, all.v[t + 2u].x);
    if (grid.y == 0u) return vec3(0.0);
    if ((grid.z & 16u) != 0u) return tl_in_air(f, p, n); // (a joint: the piece before it is hidden)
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

// Leaves and petals, and an awning's cloth: so much of what falls on their other side comes through.
const float kTlThrough = 0.7, kTlThroughCloth = 0.3;
float tl_through(uint what) { return (what & 2048u) != 0u ? kTlThrough : (what & 8192u) != 0u ? kTlThroughCloth : 0.0; }
// (With that.)
vec3 tl_stored_all(TlFrame f, uint t, vec2 b, bool behind, vec3 p, vec3 n) {
    vec3 e = tl_stored(f, t, b, behind, p, n);
    float through = tl_through(TlNumbers(f.meshes).v[min(TlNumbers(f.triangles).v[min(t, f.counts.x - 1u) * 3u].w, f.counts.z - 1u) * 4u].x);
    if (through > 0.0) e += through * tl_stored(f, t, b, !behind, p, -n);
    return e;
}

// The light in the air: from all around, by direction, and which lamps reach there.
// (burst: what the bursts throw straight there, and from where: rows 1 to 6
// have it in their fourth numbers, with the way as long as it is bright.)
struct TlAir { vec3 c[9]; uvec2 lamps; vec3 at; uint cell; vec3 burst, burst_way; };
TlAir tl_air(TlFrame f, vec3 p) {
    vec3 g = clamp((p - f.grid_at.xyz) / f.grid_step.xyz, vec3(0.0), vec3(f.grid.xyz - 1) - 0.001);
    if (!(dot(g, g) < 1e12)) g = vec3(0.0);
    ivec3 a = clamp(ivec3(g), ivec3(0), max(f.grid.xyz - 2, ivec3(0)));
    vec3 r = g - vec3(a);
    TlAir o;
    for (int k = 0; k < 9; ++k) o.c[k] = vec3(0.0);
    o.burst = o.burst_way = vec3(0.0);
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
        for (int k = 0; k < 9; ++k) {
            vec4 v = air.v[c + k];
            o.c[k] += v.xyz * w;
            if (k >= 1 && k < 4) o.burst_way[k - 1] += v.w * w;
            else if (k >= 4 && k < 7) o.burst[k - 4] += v.w * w;
        }
    }
    for (int k = 0; k < 9; ++k) o.c[k] /= max(sum, 1e-5);
    o.burst = f.many.z != 0u ? max(o.burst / max(sum, 1e-5), vec3(0.0)) : vec3(0.0);
    o.burst_way = tl_unit(o.burst_way);
    int cell = clamp((a.z * f.grid.y + a.y) * f.grid.x + a.x, 0, last) * 2;
    o.lamps = uvec2(TlWords(f.air_lamps).w[cell], TlWords(f.air_lamps).w[cell + 1]);
    o.at = r;
    o.cell = uint(cell) * 8u;
    return o;
}
// The same without the light from all around: which lamps, and where in the cell.
TlAir tl_cell_lamps(TlFrame f, vec3 p) {
    vec3 g = clamp((p - f.grid_at.xyz) / f.grid_step.xyz, vec3(0.0), vec3(f.grid.xyz - 1) - 0.001);
    if (!(dot(g, g) < 1e12)) g = vec3(0.0);
    ivec3 a = clamp(ivec3(g), ivec3(0), max(f.grid.xyz - 2, ivec3(0)));
    TlAir o;
    for (int k = 0; k < 9; ++k) o.c[k] = vec3(0.0);
    o.burst = o.burst_way = vec3(0.0);
    if (f.many.z != 0u) {
        vec3 r = g - vec3(a);
        float sum = 0.0;
        TlRows air = TlRows(f.air);
        for (int i = 0; i < 8; ++i) {
            ivec3 step = ivec3(i & 1, (i >> 1) & 1, i >> 2), at = a + step;
            vec3 w3 = mix(1.0 - r, r, vec3(step));
            int c = clamp((at.z * f.grid.y + at.y) * f.grid.x + at.x, 0, int(f.more.y) - 1) * 9;
            float w = w3.x * w3.y * w3.z * air.v[c].w;
            sum += w;
            o.burst_way += w * vec3(air.v[c + 1].w, air.v[c + 2].w, air.v[c + 3].w);
            o.burst += w * vec3(air.v[c + 4].w, air.v[c + 5].w, air.v[c + 6].w);
        }
        o.burst = max(o.burst / max(sum, 1e-5), vec3(0.0));
        o.burst_way = tl_unit(o.burst_way);
    }
    int cell = clamp((a.z * f.grid.y + a.y) * f.grid.x + a.x, 0, int(f.more.y) - 1) * 2;
    o.lamps = uvec2(TlWords(f.air_lamps).w[cell], TlWords(f.air_lamps).w[cell + 1]);
    o.at = g - vec3(a);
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

// A surface that has no light of its own takes the air's.
vec3 tl_in_air(TlFrame f, vec3 p, vec3 n) {
    TlAir a = tl_air(f, p);
    vec3 e = tl_around(a, n);
    for (int k = 0; k < 8; ++k) {
        uint l = tl_lamp_number(a.lamps, k);
        if (l == 255u) break;
        vec3 d;
        float far;
        vec3 c = tl_lamp(f, l, p, d, far);
        e += c * (max(0.0, dot(n, d)) * tl_air_seen(f, a, k));
    }
    return e;
}

// What comes from one side of it.
vec3 tl_from_side(TlAir a, vec3 d) {
    vec3 e = a.c[0] * 0.282095 + (a.c[1] * d.y + a.c[2] * d.z + a.c[3] * d.x) * 0.488603;
    e += (a.c[4] * (d.x * d.y) + a.c[5] * (d.y * d.z) + a.c[7] * (d.x * d.z)) * 1.092548;
    e += a.c[6] * (0.315392 * (3.0 * d.z * d.z - 1.0)) + a.c[8] * (0.546274 * (d.x * d.x - d.y * d.y));
    return max(e, vec3(0.0));
}

// What of that is the burst's own, on a surface that faces n: the same nine numbers' of a light from one side.
vec3 tl_around_burst(TlAir a, vec3 n) {
    float c = dot(a.burst_way, n);
    return a.burst * max(0.0, 0.25 + 0.5 * c + 0.15625 * (3.0 * c * c - 1.0));
}
// To a place of a burst's glow, hundreds of metres off (as wide as they are at the most: 6 cm a metre).
vec3 tl_burst_part(vec3 way) {
    float a = 6.2831853 * tl_random(), r = 0.06 * sqrt(tl_random());
    return normalize(tl_basis(way) * vec3(r * cos(a), r * sin(a), 1.0));
}

// Rays (world). What moves alone: how much of the light comes along; each layer of hair or lace takes half.
bool tl_good(vec3 from, vec3 way, float far) { return far > 1.0 && far < 2e7 && dot(from, from) < 1e14 && dot(way, way) > 0.5 && dot(way, way) < 2.0; }
bool tl_met(rayQueryEXT q, RayCasters casters) {
    return ray_blocked(casters, uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false) + rayQueryGetIntersectionGeometryIndexEXT(q, false)),
                       uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)), rayQueryGetIntersectionBarycentricsEXT(q, false));
}
// `solid_first`: what is solid is asked for alone before (where the ray starts
// on a fighter it often ends the search: hair costs a look at its picture for
// each layer). The same answer.
float tl_free(TlFrame f, vec3 from, vec3 way, float far, bool solid_first) {
    if (f.movers == uvec2(0u) || !tl_good(from, way, far)) return 1.0;
    far = min(far, 1e6); // (the sun)
    RayCasters casters = RayCasters(f.casters);
    rayQueryEXT q;
    float left = 1.0;
    int turns = 0;
    bool close = false;
    if (solid_first) {
        rayQueryInitializeEXT(q, accelerationStructureEXT(f.movers), gl_RayFlagsTerminateOnFirstHitEXT, 1u, from, 0.5, way, far);
        while (turns++ < 160 && rayQueryProceedEXT(q)) {
            if (tl_met(q, casters)) rayQueryConfirmIntersectionEXT(q);
        }
        if (rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT) return 0.0;
        turns = 0;
    }
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.movers), gl_RayFlagsTerminateOnFirstHitEXT, solid_first ? 2u : 3u, from, 0.5, way, far);
    while (turns++ < 160 && rayQueryProceedEXT(q)) {
        uint at = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false) + rayQueryGetIntersectionGeometryIndexEXT(q, false));
        bool strands = (casters.v[4u * at + 2u].w & 2u) != 0u;
        if (strands && close && rayQueryGetIntersectionTEXT(q, false) < 45.0) continue; // (see below: one with that)
        if (!tl_met(q, casters)) continue;
        if (!strands) {
            rayQueryConfirmIntersectionEXT(q);
        } else {
            // (Fur is many layers one just over the other: those within a few
            // centimetres of the place are one, or it stands in its own night.)
            close = close || rayQueryGetIntersectionTEXT(q, false) < 45.0;
            left *= 0.5;
            if (left < 0.05) return 0.0;
        }
    }
    return rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT ? left : 0.0;
}
float tl_free(TlFrame f, vec3 from, vec3 way, float far) { return tl_free(f, from, way, far, false); }
// The room's triangle right here (a ray of a few centimetres, in room space):
// of all that lie so near the one nearest to the place. Not one that is never
// drawn from this side (the back of a sheet that lies in a wall's own plane
// has the night inside of the wall), nor one without light of its own.
bool tl_find(TlFrame f, vec3 p, vec3 way, out uint triangle, out vec2 b) {
    triangle = 0u;
    b = vec2(0.0);
    way = tl_unit(way);
    if (f.room == uvec2(0u) || !tl_good(p, way, 60.0)) return false;
    TlNumbers all = TlNumbers(f.triangles), meshes = TlNumbers(f.meshes);
    TlRows v = TlRows(f.vertices);
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.room), gl_RayFlagsNoOpaqueEXT, 0xFFu, p - 30.0 * way, 0.0, way, 60.0);
    float best = 1e9;
    int turns = 0;
    while (turns++ < 64 && rayQueryProceedEXT(q)) {
        uint t = min(uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)), f.counts.x - 1u);
        if (all.v[t * 3u + 1u].y == 0u) continue;
        uvec4 c = all.v[t * 3u];
        uint what = meshes.v[min(c.w, f.counts.z - 1u) * 4u].x, unseen = (what >> 4) & 3u;
        vec3 o = v.v[c.x * 5u].xyz;
        float side = dot(cross(v.v[c.y * 5u].xyz - o, v.v[c.z * 5u].xyz - o), way);
        if ((unseen == 2u && side > 0.0) || (unseen == 1u && side < 0.0)) continue;
        float off = abs(rayQueryGetIntersectionTEXT(q, false) - 30.0) + ((what & 0x300u) != 0u ? 0.5 : 0.0); // (of two in one plane the solid one)
        if (off >= best) continue;
        best = off;
        triangle = t;
        b = rayQueryGetIntersectionBarycentricsEXT(q, false);
    }
    return best < 1e9;
}
// The nearest moving thing on the way: which, which triangle, where on it, how far.
bool tl_nearest(TlFrame f, vec3 from, vec3 way, float far, out uint thing, out uint triangle, out vec2 b, out float t) {
    thing = triangle = 0u;
    b = vec2(0.0);
    t = far;
    if (f.movers == uvec2(0u) || f.many.x == 0u || !tl_good(from, way, far)) return false;
    RayCasters casters = RayCasters(f.casters);
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.movers), 0u, 3u, from, 0.5, way, far);
    int turns = 0;
    while (turns++ < 160 && rayQueryProceedEXT(q)) {
        if (tl_met(q, casters)) rayQueryConfirmIntersectionEXT(q);
    }
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    thing = min(uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true) + rayQueryGetIntersectionGeometryIndexEXT(q, true)), f.many.x - 1u);
    triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
    b = rayQueryGetIntersectionBarycentricsEXT(q, true);
    t = rayQueryGetIntersectionTEXT(q, true);
    return true;
}
// The nearest of the room's triangles (room space), solid all over.
bool tl_room_nearest(TlFrame f, vec3 from, vec3 way, float far, out uint triangle, out vec2 b, out float t) {
    triangle = 0u;
    b = vec2(0.0);
    t = far;
    if (f.room == uvec2(0u) || !tl_good(from, way, far)) return false;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.room), gl_RayFlagsOpaqueEXT, 0xFFu, from, 0.5, way, far);
    rayQueryProceedEXT(q);
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    triangle = min(uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true)), f.counts.x - 1u);
    b = rayQueryGetIntersectionBarycentricsEXT(q, true);
    t = rayQueryGetIntersectionTEXT(q, true);
    return true;
}
// The moving things' own triangles.
uvec4 tl_thing(TlFrame f, uint g, uint row) { return TlNumbers(f.things).v[min(g, max(f.many.x, 1u) - 1u) * 8u + row]; }
uint tl_thing_vertex(TlFrame f, uint g, uint triangle, uint k) {
    uvec4 a = tl_thing(f, g, 0u), b = tl_thing(f, g, 1u);
    return min(TlWords(a.zw).w[min(triangle, max(b.y, 1u) - 1u) * 3u + k], b.z);
}
void tl_thing_place(TlFrame f, uint g, uint vertex, out vec3 p, out vec3 n) {
    uvec4 a = tl_thing(f, g, 0u), b = tl_thing(f, g, 1u);
    TlWords v = TlWords(a.xy);
    uint i = min(vertex, b.z) * b.x;
    p = uintBitsToFloat(uvec3(v.w[i], v.w[i + 1u], v.w[i + 2u]));
    n = b.x >= 8u ? uintBitsToFloat(uvec3(v.w[i + 4u], v.w[i + 5u], v.w[i + 6u])) : vec3(0.0);
    vec3 x = uintBitsToFloat(tl_thing(f, g, 4u).xyz), y = uintBitsToFloat(tl_thing(f, g, 5u).xyz), z = uintBitsToFloat(tl_thing(f, g, 6u).xyz);
    p = p.x * x + p.y * y + p.z * z + uintBitsToFloat(tl_thing(f, g, 7u).xyz);
    n = n.x * x + n.y * y + n.z * z;
}
vec2 tl_thing_corner(TlFrame f, uint g, uint vertex) {
    uvec4 c = tl_thing(f, g, 2u);
    if (c.xy == uvec2(0u)) return vec2(0.0);
    uint at = (c.x & 3u) + min(vertex, tl_thing(f, g, 1u).z) * c.z, i = at >> 2u;
    TlWords v = TlWords(uvec2(c.x & ~3u, c.y));
    uint w = (at & 3u) == 0u ? v.w[i] : v.w[i] >> 16u | v.w[i + 1u] << 16u;
    if ((tl_thing(f, g, 1u).w & 2u) != 0u) w = (w & 0x00FF00FFu) << 8u | (w >> 8u) & 0x00FF00FFu;
    return unpackHalf2x16(w);
}

// Where things are close together. x: whether the way is free; y: how lit what is in it is:
// deep in a fold hardly, a hand or the floor a little off all but whole.
vec2 tl_close(TlFrame f, vec3 from, vec3 way) {
    uint g, k;
    vec2 b;
    float t = 700.0, r;
    // (Cloth in layers a few millimetres apart, that sink into each other: what
    // lies on it so near is the same cloth, and one that is met from its inside
    // is one the place has come through. Neither shuts it in.)
    const float kSkin = 8.0;
    bool met = tl_nearest(f, from + kSkin * way, way, 700.0 - kSkin, g, k, b, t);
    t += kSkin;
    if (met && t < 45.0) {
        vec3 p, n, sum = vec3(0.0);
        for (uint c = 0u; c < 3u; ++c) {
            tl_thing_place(f, g, tl_thing_vertex(f, g, k, c), p, n);
            sum += n;
        }
        if (dot(sum, way) > 0.0) {
            met = tl_nearest(f, from + 45.0 * way, way, 655.0, g, k, b, t);
            t += 45.0;
        }
    }
    vec3 at = tl_room_point(f, from);
    if (at.y < f.grid_at.y + 700.0 && way.y < 0.0 && tl_room_nearest(f, at, tl_room_way(f, way), t, k, b, r)) {
        met = true;
        t = min(t, r);
    }
    return met ? vec2(0.0, 0.2 + 0.8 * clamp(t / 60.0, 0.0, 1.0)) : vec2(1.0);
}

int tl_cell(ivec2 p) { return kTlOrder[(p.x & 3) + 4 * (p.y & 3)]; }
)";

// What is seen along a ray, in the light there is now: for mirrors. The
// colours of what it meets come from tl_room_colour() and tl_thing_colour(),
// of which there are two kinds: means (in the title's shaders, which have no
// other pictures at hand), and the pictures themselves (ray_light.cpp).
constexpr std::string_view kMeans = R"(
vec3 tl_room_colour(TlFrame f, uint t, vec2 b, float wide) { return tl_unpack(TlNumbers(f.triangles).v[min(t, f.counts.x - 1u) * 3u + 2u].y); }
vec3 tl_thing_colour(TlFrame f, uint g, uint k, vec2 b, float wide) { return tl_unpack(tl_thing(f, g, 3u).y); }
const bool tl_holes = false;
bool tl_room_there(TlFrame f, uint t, vec2 b) { return true; }
)";
constexpr std::string_view kLook = R"(
// The room's nearest: solid all over, or (tl_holes: water that mirrors trees) with the holes in its pictures.
bool tl_look_room(TlFrame f, vec3 from, vec3 way, float far, out uint triangle, out vec2 b, out float t) {
    if (!tl_holes) return tl_room_nearest(f, from, way, far, triangle, b, t);
    triangle = 0u;
    b = vec2(0.0);
    t = far;
    if (f.room == uvec2(0u) || !tl_good(from, way, far)) return false;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, accelerationStructureEXT(f.room), gl_RayFlagsNoOpaqueEXT, 0xFFu, from, 0.5, way, far);
    int turns = 0;
    while (turns++ < 128 && rayQueryProceedEXT(q)) {
        if (tl_room_there(f, uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false)), rayQueryGetIntersectionBarycentricsEXT(q, false))) rayQueryConfirmIntersectionEXT(q);
    }
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    triangle = min(uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true)), f.counts.x - 1u);
    b = rayQueryGetIntersectionBarycentricsEXT(q, true);
    t = rayQueryGetIntersectionTEXT(q, true);
    return true;
}
vec3 tl_look(TlFrame f, vec3 from, vec3 way, float wide) {
    vec3 at = tl_room_point(f, from), d = tl_room_way(f, way), c = vec3(0.0);
    uint t, g, k;
    vec2 b, h;
    float far, near;
    bool room = tl_look_room(f, at, d, f.strength.z, t, b, far);
    vec3 rode = vec3(0.0); // (what rides past is asked where it is parked)
    if (f.ride.w != 0.0) {
        uint t1;
        vec2 b1;
        float far1;
        if (tl_look_room(f, at - f.ride.xyz, d, room ? far : f.strength.z, t1, b1, far1)) {
            room = true;
            t = t1;
            b = b1;
            far = far1;
            rode = f.ride.xyz;
        }
    }
    if (tl_nearest(f, from, way, min(far, 60000.0), g, k, h, near)) {
        far = near;
        vec3 p[3], n[3];
        for (uint i = 0u; i < 3u; ++i) tl_thing_place(f, g, tl_thing_vertex(f, g, k, i), p[i], n[i]);
        vec3 m = tl_unit(tl_room_way(f, n[0] * (1.0 - h.x - h.y) + n[1] * h.x + n[2] * h.y)), q = at + near * d;
        if (dot(m, d) > 0.0) m = -m;
        TlAir a = tl_air(f, q);
        vec3 e = 0.8 * tl_around(a, m);
        for (int i = 0; i < 8; ++i) {
            uint l = tl_lamp_number(a.lamps, i);
            if (l == 255u) break;
            vec3 z;
            float r;
            vec3 l0 = tl_lamp(f, l, q, z, r);
            e += l0 * (max(0.0, dot(m, z)) * tl_air_seen(f, a, i));
        }
        e *= f.strength.x;
        c = min(e * tl_shown(f, e), vec3(4.0)) * tl_thing_colour(f, g, k, h, wide * near);
    } else if (room) {
        TlNumbers all = TlNumbers(f.triangles), meshes = TlNumbers(f.meshes);
        TlRows v = TlRows(f.vertices);
        uvec4 o = all.v[t * 3u];
        uint mesh = min(o.w, f.counts.z - 1u) * 4u;
        uvec4 m = meshes.v[mesh];
        float glow = uintBitsToFloat(meshes.v[mesh + 1u].x);
        vec3 w = vec3(1.0 - b.x - b.y, b), q = at + far * d - rode;
        vec3 own = v.v[o.x * 5u + 4u].xyz * w.x + v.v[o.y * 5u + 4u].xyz * w.y + v.v[o.z * 5u + 4u].xyz * w.z;
        c = tl_room_colour(f, t, b, wide * far);
        if ((m.x & 11u) != 0u) {
            c *= own * glow;
            // (A sky painted bluer than air: polished stone gives back what falls on it, as pale as the light is.)
            if ((m.x & 1u) != 0u && !tl_holes && f.sky.w > 0.0) c = mix(vec3(tl_bright(c)), c, f.sky.w);
            // (Rays that ask for no picture's holes meet a hole in the sky wherever its sheet is: so much of it as it is open there.)
            if (!tl_holes && (m.x & 0x301u) == 0x201u) c = mix(f.sky.xyz, c, clamp(v.v[o.x * 5u + 4u].w * w.x + v.v[o.y * 5u + 4u].w * w.y + v.v[o.z * 5u + 4u].w * w.z, 0.0, 1.0));
        } else {
            if ((m.x & 1024u) != 0u) c *= (m.x & 4096u) != 0u ? own : own / max(tl_top(own), 1e-3);
            vec3 n = tl_unit(v.v[o.x * 5u + 1u].xyz * w.x + v.v[o.y * 5u + 1u].xyz * w.y + v.v[o.z * 5u + 1u].xyz * w.z);
            vec3 flat_one = cross(v.v[o.y * 5u].xyz - v.v[o.x * 5u].xyz, v.v[o.z * 5u].xyz - v.v[o.x * 5u].xyz);
            if (dot(flat_one, n) < 0.0) flat_one = -flat_one;
            bool behind = dot(flat_one, d) > 0.0;
            vec3 e = tl_stored_all(f, t, b, behind, q, behind ? -n : n) * f.strength.x;
            e *= tl_shown(f, e);
            if ((m.x & 4u) != 0u) {
                float part = clamp((tl_top(own) - 0.9) / 0.5, 0.0, 1.0);
                e = mix(e, own * glow, part * part * (3.0 - 2.0 * part));
            }
            c *= e;
        }
    } else if (d.y > 0.0) c = f.sky.xyz;
    // (The lamps themselves: a bright spot as large as each.)
    for (uint i = 1u; i < min(f.counts.w, 64u); ++i) {
        TlRows l = TlRows(f.lamps);
        vec4 a = l.v[i * 10u], z = l.v[i * 10u + 1u];
        if (l.v[i * 10u + 2u].z != 0.0) continue; // (what it stands for shines there by itself)
        vec3 to = a.xyz + tl_ride(f, a.xyz) - at;
        float along = dot(to, d);
        if (along <= 0.0 || along > far + 400.0) continue;
        vec3 off = to - along * d;
#ifdef TL_SOFT_LAMPS
        float edge = 1.0 - smoothstep(max(a.w - 0.15 * along, 0.0), a.w + 0.15 * along, length(off));
        if (edge == 0.0) continue;
#else
        if (dot(off, off) > a.w * a.w) continue;
#endif
        float turn = -dot(d, z.xyz);
        vec3 e = vec3(0.0);
        int n = clamp(int(z.w), 0, 4);
        for (int j = 0; j < n; ++j) {
            vec4 cone = l.v[i * 10u + 2u + uint(j)];
            if (turn > cone.y) e += l.v[i * 10u + 6u + uint(j)].xyz * clamp((turn - cone.y) / max(1e-4, cone.x - cone.y), 0.0, 1.0);
        }
        e *= 1e6 / (9.87 * max(a.w * a.w, 1.0));
#ifdef TL_SOFT_LAMPS
        c += e * (edge * min(0.5 * f.strength.x, 1.0 / max(tl_top(e), 1e-3))); // (no brighter than white, or its edge is as hard as ever)
#else
        c += e * (0.5 * min(1.0, 60.0 / max(tl_top(e), 1e-3)) * f.strength.x);
#endif
    }
    return min(c, vec3(60.0));
}
)";

// ------------------------------------------------------- in the title's shaders

// The stage: the light is worked out before (ray_light.cpp), for the room's
// nearest surface at each pixel. Something else there (glass in front of a
// wall, a leaf's edge): the room's triangle is asked for its stored light;
// none (a thing that moves with the title's vertex light, one of the stage's
// people): the air's, with what the rays found for it, as a fighter.
constexpr std::string_view kStage = R"(
// Water with lamps in it: how much of their light it throws back itself, the bottom, and the bright lines the waves draw on that; a tenth of the slope of the title's waves; what is left of red, green and blue after six metres of it.
const float kTlMurk = 2.5, kTlBottom = 2.5, kTlLines = 60.0, kTlSteep = 10.0;
const vec3 kTlDeep = vec3(0.12, 0.5, 0.6);
vec3 tl_here, tl_there = vec3(0.0), tl_at = vec3(0.0), tl_still = vec3(0.0);
#ifndef TL_CRACK
bool tl_no_mirror = false;
#endif
// (From under water the surface is a mirror: a lamp's light comes down from there as well, from as high over it.)
const vec3 kTlMirrored = vec3(0.0, 600.0, 0.0);
// What a small ball catches at a place, a quarter of what comes from every side.
vec3 tl_ball(TlFrame f, vec3 q, vec3 around) { // (`around`: how much of what comes from no lamp)
    TlAir a = tl_air(f, q);
    vec3 e = a.c[0] * 0.282095 * around;
    for (int k = 0; k < 8; ++k) {
        uint l = tl_lamp_number(a.lamps, k);
        if (l == 255u) break;
        vec3 d;
        float far;
        vec3 c = tl_lamp(f, l, q, d, far) * (0.25 * tl_air_seen(f, a, k));
        e += kTlLampsUnder ? c * pow(kTlDeep, vec3(far / 6000.0)) : c;
    }
    return min(e, vec3(4.0)) * f.strength.x;
}
// Its ray was sent before, as the light's. On water that was the way a still
// surface sends it; `way` has the waves in it. What lies that way is what a
// still one shows a few pixels on: it is taken from there.
#ifdef TL_PANE
vec3 tl_pane(vec3 way); // (glass, a wet film: not in the picture of the room's nearest surfaces, so with a ray of its own)
#endif
ivec4 tl_mirrored(vec3 way) {
#ifdef TL_BRIGHT
    if (tl_no_mirror) return floatBitsToInt(vec4(0.0, 0.0, 0.0, 1.0));
#endif
#ifdef TL_ICE
    {
        TlFrame f = TlFrame(dc.ps_buf[15].xy);
        vec3 p = f.eye.xyz + tl_view(f, gl_FragCoord.xy) / gl_FragCoord.w, n = cross(dFdy(p), dFdx(p));
        if (dot(n, tl_view(f, gl_FragCoord.xy)) > 0.0) n = -n;
        if (dot(way, n) < 0.0) return floatBitsToInt(vec4(tl_pane(way), 1.0)); // (through it)
    }
#endif
#ifdef TL_PANE
    if (tl_there == vec3(0.0)) return floatBitsToInt(vec4(tl_pane(way), 1.0));
#endif
    if (kTlWater && tl_still != vec3(0.0)) {
        TlFrame f = TlFrame(dc.ps_buf[15].xy);
        vec3 d = reflect(tl_unit(way), tl_still);
        float along = -dot(d, f.back.xyz);
        if (along > 0.05) {
            vec2 to = (vec2(dot(d, f.right.xyz) / f.lens.x, dot(d, f.up.xyz) / f.lens.y) / along * 0.5 + 0.5) * f.viewport.zw + f.viewport.xy - gl_FragCoord.xy;
            to *= min(1.0, 0.05 * float(f.size.y) / max(length(to), 1e-3));
            ivec2 at = ivec2(gl_FragCoord.xy + to);
            if (at.x >= 0 && at.y >= 0 && at.x < int(f.size.x) && at.y < int(f.size.y)) {
                uint i = uint(at.y) * f.size.x + uint(at.x), there = TlWords(f.mirror).w[i];
                vec3 p = f.eye.xyz + uintBitsToFloat(TlWords(f.depth).w[i]) * tl_view(f, vec2(at) + 0.5);
                if (there != 0u && abs(dot(p - tl_at, tl_still)) < 20.0) return floatBitsToInt(vec4(tl_unpack(there), 1.0)); // (on the same water)
            }
        }
    }
    return floatBitsToInt(vec4(tl_there, 1.0));
}
void tl_find_light(TlFrame f) {
    float deep = 1.0 / gl_FragCoord.w;
    vec3 view = tl_view(f, gl_FragCoord.xy), p = f.eye.xyz + deep * view;
    vec3 n = tl_unit(cross(dFdy(p), dFdx(p)));
    if (dot(n, view) > 0.0) n = -n;
    uvec2 at = uvec2(gl_FragCoord.xy);
    vec4 open = vec4(1.0); // (one of the stage's people: what still arrives there, as a fighter's)
    bool person = false;
    if (!kTlInTheAir && at.x < f.size.x && at.y < f.size.y) {
        uint i = at.y * f.size.x + at.x;
        bool moves = f.many.x != 0u && abs(uintBitsToFloat(TlWords(f.open_depth).w[i]) - deep) < max(8.0, 0.002 * deep);
        uint ground = moves && f.field != uvec2(0u) ? TlWords(f.field).w[i] : 0u;
        if (ground != 0u) { // (before the room: its own ground lies in the dark right under the tiles)
            tl_here = tl_unpack(ground);
            return;
        }
        if (abs(uintBitsToFloat(TlWords(f.depth).w[i]) - deep) < max(8.0, 0.002 * deep)) {
            tl_here = tl_unpack(TlWords(f.light).w[i]);
            tl_there = tl_unpack(TlWords(f.mirror).w[i]);
            if (kTlWater) {
                tl_at = p;
                tl_still = n;
                if (kTlLampsUnder) tl_here = kTlMurk * tl_ball(f, tl_room_point(f, p) + 0.5 * kTlMirrored, 0.6 * kTlDeep);
            }
            if (kTlMark) tl_here *= vec3(0.2, 0.2, 2.0);
            return;
        }
        if (moves) {
            person = true;
            open = unpackUnorm4x8(TlWords(f.open).w[i]);
        }
    }
    uint t;
    vec2 b;
    vec3 q = tl_room_point(f, p), m = tl_room_way(f, n);
    if (kTlLaid && !person && (!kTlPainted || kTlWater) && m.y > 0.7 && at.x < f.size.x && at.y < f.size.y) {
        // (A layer over the ground, a hand's breadth above or below it: whatever stands there now shades both.)
        uint i = at.y * f.size.x + at.x, ground = f.field == uvec2(0u) ? 0u : TlWords(f.field).w[i];
        float slant = abs(dot(view, n)), over_room = abs(uintBitsToFloat(TlWords(f.depth).w[i]) - deep) * slant,
              over_ground = ground != 0u ? abs(uintBitsToFloat(TlWords(f.open_depth).w[i]) - deep) * slant : 1e9;
        if (min(over_room, over_ground) < 400.0) {
            tl_here = tl_unpack(over_ground < over_room + 100.0 ? ground : TlWords(f.light).w[i]);
            return;
        }
    }
    if (kTlInTheAir) { // (a quarter of what comes from every side, as a small ball catches it)
        tl_here = kTlLampsUnder ? min(kTlLines * tl_ball(f, q + kTlMirrored, 0.1 * kTlDeep), vec3(8.0)) : tl_ball(f, q, vec3(1.0));
        return;
    }
    bool found = !person && tl_find(f, q, tl_room_way(f, view), t, b);
    if (!person && !found && f.ride.w != 0.0 && tl_find(f, q - f.ride.xyz, tl_room_way(f, view), t, b)) {
        found = true;
        q -= f.ride.xyz;
    }
    if (found) {
        uvec4 c = TlNumbers(f.triangles).v[min(t, f.counts.x - 1u) * 3u];
        TlRows v = TlRows(f.vertices);
        vec3 s = tl_unit(v.v[c.x * 5u + 1u].xyz * (1.0 - b.x - b.y) + v.v[c.y * 5u + 1u].xyz * b.x + v.v[c.z * 5u + 1u].xyz * b.y);
        bool behind = dot(s, m) < 0.0;
        tl_here = tl_stored_all(f, t, b, behind, q, behind ? -s : s) * f.strength.x;
        if (kTlLampsUnder) tl_here = tl_here * kTlDeep + kTlBottom * tl_ball(f, q + kTlMirrored, vec3(0.0));
        if (kTlMark) tl_here = vec3(2.0, 0.0, 2.0);
    } else {
        TlAir a = tl_air(f, q);
        vec3 e = tl_around(a, m);
        float through = kTlLaid && kTlPainted ? kTlThrough : 0.0; // (a tulip that fades before the camera)
        e += through * tl_around(a, -m);
        if (person && f.many.z != 0u) e = max(e - tl_around_burst(a, m) * (1.0 - open.y), vec3(0.0));
        for (int k = 0; k < 8; ++k) {
            uint l = tl_lamp_number(a.lamps, k);
            if (l == 255u) break;
            vec3 d;
            float far;
            vec3 c0 = tl_lamp(f, l, q, d, far);
            e += c0 * ((max(0.0, dot(m, d)) + through * max(0.0, -dot(m, d))) * tl_air_seen(f, a, k) * (l == 0u ? open.x : open.y));
        }
        tl_here = e * ((open.z + 0.3 * max(0.0, open.w - open.z)) * f.strength.x);
        if (kTlMark) tl_here = person ? vec3(0.0, 2.0, 0.0) : vec3(2.0, 2.0, 0.0);
    }
}
void tl_begin() {
    TlFrame f = TlFrame(dc.ps_buf[15].xy);
    tl_find_light(f);
#ifdef TL_THROWN
    if (!kTlInTheAir) {
        vec3 view = tl_view(f, gl_FragCoord.xy), p = f.eye.xyz + view / gl_FragCoord.w, n = tl_unit(cross(dFdy(p), dFdx(p)));
        tl_here += tl_thrown(f, p, dot(n, view) > 0.0 ? -n : n);
    }
#endif
    tl_here *= tl_shown(f, tl_here);
}
ivec4 tl_dark(vec4 t) { return floatBitsToInt(vec4(min(t.xyz, vec3(0.5)) * tl_here, t.w)); } // (a painted water's light picture: how dark its body is)
ivec4 tl_plain(vec4 t) {
    if (kTlLampsUnder) t.xyz *= 3.0 * t.xyz; // (the lines the waves draw: thin and bright)
    return floatBitsToInt(vec4(t.xyz * tl_here, t.w));
} // (a picture the title gives no light)
#ifdef TL_CRACK
vec4 tl_light(vec4 v) { return vec4(tl_here * clamp(v.xyz, 0.0, 1.0), v.w); } // (how dark its lines are stands there)
#else
vec4 tl_light(vec4 v) { return vec4(kTlPainted ? tl_here * max(v.xyz, vec3(0.0)) / (kTlWater ? 1.0 : max(tl_top(v.xyz), 1e-3)) : tl_here, v.w); }
#endif
// (The deep snow's shader knows nothing of the scene's exposure: that stands beside the tables' address.)
vec4 tl_snow(vec4 v) { return vec4(tl_here * uintBitsToFloat(dc.ps_buf[15].w), v.w); }
// Water whose mirror is no cube map: the title draws what stands over it (the
// sky and the fighters alone) into a small flat picture and reads that where
// the pixel is, moved by the waves. What our ray found lies there as well.
// The title puts next to nothing of it on the water (a twentieth, or what the
// sides of the waves have): water seen from low down is a mirror first and
// shows its body after. So the title's shader gets none, and what it made of
// the body and what is mirrored are laid together at its end, as light, by
// Fresnel's share for water. The wave's side is half as steep as it bends the
// mirrored way; a tenth more for the waves that are smaller than a pixel.
// Where the water is not what our picture shows: the title's.
vec4 tl_water = vec4(0.0); // what is mirrored, its share
ivec4 tl_flat_mirror(vec4 t, vec2 at) {
    if (tl_still == vec3(0.0)) return floatBitsToInt(t);
    TlFrame f = TlFrame(dc.ps_buf[15].xy);
    vec2 size = vec2(f.size.xy), off = at * size - gl_FragCoord.xy;
    vec3 wave = tl_still;
    if (kTlLampsUnder) { // (the title's own waves, a hundredth of their slope in `at`: where a surface that leans so sends the ray)
        vec3 way = tl_unit(tl_view(f, gl_FragCoord.xy));
        wave = tl_unit(tl_still + kTlSteep * vec3(off.x / size.x, 0.0, off.y / size.y));
        vec3 d = reflect(reflect(way, wave), tl_still);
        float along = max(-dot(d, f.back.xyz), 0.05);
        off = (vec2(dot(d, f.right.xyz) / f.lens.x, dot(d, f.up.xyz) / f.lens.y) / along * 0.5 + 0.5) * f.viewport.zw + f.viewport.xy - gl_FragCoord.xy;
        off /= sqrt(1.0 + dot(off, off) / (0.01 * size.y * size.y));
    } else off *= min(1.0, 0.05 * size.y / max(length(off), 1e-3));
    ivec2 to = clamp(ivec2(gl_FragCoord.xy + off), ivec2(0), ivec2(f.size.xy) - 1);
    uint i = uint(to.y) * f.size.x + uint(to.x), there = TlWords(f.mirror).w[i];
    vec3 p = f.eye.xyz + uintBitsToFloat(TlWords(f.depth).w[i]) * tl_view(f, vec2(to) + 0.5);
    vec3 c = there != 0u && abs(dot(p - tl_at, tl_still)) < 20.0 ? tl_unpack(there) : tl_there; // (on the same water)
    if (kTlLampsUnder) { // (between its pixels and a little along the wave's way; nearer by where that leaves the water)
        vec4 sum = vec4(0.0);
        for (int j = 0; j < 8 && (j < 2 || sum.w < 0.3); ++j) {
            vec2 at = gl_FragCoord.xy - 0.5 + off * (j < 2 ? 0.9 + 0.2 * float(j) : 0.9 - 0.12 * float(j));
            ivec2 base = ivec2(floor(at));
            at -= vec2(base);
            for (int k = 0; k < 4; ++k) {
                ivec2 o = base + ivec2(k & 1, k >> 1);
                if (o.x < 0 || o.y < 0 || o.x >= int(f.size.x) || o.y >= int(f.size.y)) continue;
                uint n = uint(o.y) * f.size.x + uint(o.x), seen = TlWords(f.mirror).w[n];
                vec3 r = f.eye.xyz + uintBitsToFloat(TlWords(f.depth).w[n]) * tl_view(f, vec2(o) + 0.5);
                if (seen == 0u || abs(dot(r - tl_at, tl_still)) >= 20.0) continue;
                sum += vec4(tl_unpack(seen), 1.0) * (((k & 1) != 0 ? at.x : 1.0 - at.x) * ((k >> 1) != 0 ? at.y : 1.0 - at.y));
            }
        }
        if (sum.w > 0.0) c = sum.xyz / sum.w;
    }
    vec3 look = tl_unit(tl_unit(tl_view(f, gl_FragCoord.xy)) + tl_unit(tl_view(f, vec2(to) + 0.5)));
    float into = abs(kTlLampsUnder ? dot(tl_unit(tl_view(f, gl_FragCoord.xy)), wave) : dot(look, tl_still));
    tl_water = vec4(c, 0.02 + 0.98 * pow(1.0 - min(sqrt(into * into + 0.01), 1.0), kTlLampsUnder ? 4.0 : 5.0)); // (waves too small to see: one sees more of those that lean to one's side)
    return floatBitsToInt(vec4(vec3(0.0), t.w));
}
vec3 tl_on_water(vec3 body, vec3 all) { // (`all`: what the title multiplies every colour by at the end)
    if (tl_water.w == 0.0) return body;
    return pow(mix(pow(max(body, vec3(0.0)), vec3(2.2)), pow(max(tl_water.xyz * all, vec3(0.0)), vec3(2.2)), tl_water.w), vec3(1.0 / 2.2));
}
)";

// Fighters and the stage's people. The first lamp (the chandelier) in the key
// light's place, the air's light and the other lamps in the ambient one's.
//
// What of it arrives past the fighters was asked before their draws, once for
// each pixel that shows them (ray_light.cpp): four numbers, those of the
// surface that is there. Hair has them from its vertices: no grain, and
// nothing evened out over its strands. A lash or a frill takes those of what
// is close behind it. Only what is found in neither way sends rays here.
constexpr std::string_view kMoving = R"(
uvec4 tl_key = uvec4(0u), tl_way = uvec4(0u), tl_all = uvec4(0u), tl_fill = uvec4(0u), tl_fill_way = uvec4(0u), tl_other = uvec4(0u), tl_other_way = uvec4(0u);
uvec4 tl_shine_way = uvec4(0u);
vec3 tl_soft = vec3(0.0), tl_bulb = vec3(0.0), tl_from = vec3(0.0), tl_shining = vec3(0.0), tl_dim = vec3(0.0);
float tl_glinting = 0.0;
bool tl_hidden = false;
vec4 tl_ask(TlFrame f, vec3 p, vec3 q, vec3 n, vec3 flat_one) {
    vec4 open = vec4(1.0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    int cell = tl_cell(pixel);
    tl_seed = tl_mix(uint(pixel.x) + uint(pixel.y) * 4099u);
    if (f.size.z != 0u) {
        vec3 to = tl_world_point(f, tl_lamp_part(f, 0u, uint(cell))) - p;
        float l = length(to);
        to /= max(l, 1e-3);
        if (kTlHair || dot(n, to) > 0.0) open.xy = vec2(tl_free(f, p + 2.0 * flat_one + to * (kTlHair ? 15.0 : 5.0), to, l - 150.0));
        else open.xy = vec2(0.0);
    }
    if ((f.size.w & 1u) != 0u) {
        vec3 s = tl_scatter(n, (float(cell) + tl_random()) / 16.0, fract(float(kTlOrder[cell]) / 16.0 + tl_random() / 16.0));
        if (dot(s, flat_one) <= 0.0) s -= flat_one * (2.0 * dot(s, flat_one));
        open.zw = tl_close(f, p + 3.0 * flat_one + 3.0 * s, s);
    }
    return open;
}
float tl_strong(vec3 light) { return min(tl_bright(light), 1.6); }
// The wall of light behind a fighter in his intro (gpu/studio.h). From the front one sees next to nothing of what falls on
// his back; what draws the bright line round him is that skin and cloth throw back most of the light that only just grazes
// them. So: the wall's light there where the mirrored way meets it, blurred, as nothing of what he wears is polished. (For
// the same reason that way is turned by half of a mirror's angle: with all of it the line is as thin as a hair.)
vec3 tl_grazed = vec3(0.0);
vec3 tl_beside = vec3(0.0); // (what the second lamp in front gives here: a good part of all that falls on him, to one who asks how bright that is)
float tl_rims = 1.0; // (the title's own such line, which it draws by its key light: not beside this one)
void tl_graze(TlFrame f, vec3 p, vec3 n, vec3 way, float fold) {
    TlRows s = TlRows(f.more_tables);
    vec4 low = s.v[0], how = s.v[1];
    float turn = max(-dot(way, n), 0.0), part = how.x * pow(1.0 - turn, how.y) * fold;
    vec3 d = tl_unit(way + turn * n), c = vec3(0.0);
    float far = (low.z - p.z) / min(d.z, -1e-3);
    vec2 at = p.xy + far * d.xy - low.xy, size = vec2(low.w, how.w), seen = vec2(0.0);
    if (!gl_HelperInvocation && part > 0.004 && d.z < -0.1 && far > 0.0) {
        vec2 soft = vec2(how.z * far), inside = smoothstep(-soft, soft, min(at, size - at)), g = clamp(at / size * vec2(16.0, 8.0) - 0.5, vec2(0.0), vec2(14.999, 6.999));
        uvec2 a = uvec2(g);
        vec2 r = g - vec2(a);
        uint i = 2u + a.y * 16u + a.x;
        c = mix(mix(s.v[i].xyz, s.v[i + 1u].xyz, r.x), mix(s.v[i + 16u].xyz, s.v[i + 17u].xyz, r.x), r.y) * (part * inside.x * inside.y);
        c /= 1.0 + tl_top(c) / 0.55; // (it never burns)
    }
    if (kTlHair) { // (light goes through it from strand to strand)
        tl_grazed = c;
        return;
    }
    // Two rays to places all over the wall, and those of the three pixels beside this one.
    if ((f.size.w & 16u) != 0u) { // (kLightFew: faint there, and the folds' shade is on it already)
        tl_grazed = c;
        return;
    }
    if (tl_top(c) > 0.004) {
        uvec2 pixel = uvec2(gl_FragCoord.xy) & 1u;
        for (uint k = 0u; k < 2u; ++k) {
            vec2 to = clamp(at + (fract(vec2(0.7549, 0.5698) * float(pixel.x + 2u * pixel.y + 4u * k + 1u)) - 0.5) * vec2(0.7, 0.9) * size, vec2(0.0), size);
            vec3 there = tl_unit(vec3(low.xy + to, low.z) - p);
            there = tl_unit(there + n * max(0.05 - dot(there, n), 0.0));
            seen += vec2(tl_free(f, p + 15.0 * n + 10.0 * there, there, 2500.0), 1.0);
        }
    }
    seen += subgroupQuadSwapHorizontal(seen);
    seen += subgroupQuadSwapVertical(seen);
    tl_grazed = c * (seen.x / max(seen.y, 1.0));
}
vec3 tl_with_graze(vec3 c, vec3 all) { // (`all`: what the title multiplies every colour by at the end)
    if (tl_grazed == vec3(0.0)) return c;
    all = max(all, vec3(1e-3));
    c = pow(max(c, vec3(0.0)) / all, vec3(2.2));
    // (A good half of it has been in the cloth or skin and has its colour. On hair only as far as its strands are bright:
    // they are but a picture on a card.)
    vec3 own = mix(vec3(0.4), vec3(1.0), c / max(tl_top(c), 1e-3));
    return pow(c + tl_grazed * own * (kTlHair ? min(0.05 + 2.0 * tl_bright(c), 0.7) : 1.0), vec3(1.0 / 2.2)) * all;
}
// The light of a still thing in the places of the title's shadow colour and
// key: its shader goes from one to the other by its own relief, half round.
void tl_stand(vec3 soft, vec3 m, vec3 d, float turn, TlFrame f) {
    float wrapped = pow(clamp(0.5 * dot(m, d) + 0.5, 1e-3, 1.0), max(tl_wrap(), 0.01));
    tl_soft = soft;
    tl_all = floatBitsToUint(vec4(soft + tl_bulb * turn, 1.0));
    tl_fill = floatBitsToUint(vec4(soft, 1.0));
    tl_key = floatBitsToUint(vec4(soft + tl_bulb * min(turn / max(wrapped, 0.02), 4.0), 1.0));
    tl_way = floatBitsToUint(vec4(-tl_world_way(f, d), 0.0));
    tl_shining = min(tl_bulb, vec3(1.6));
    tl_glinting = tl_strong(tl_bulb);
    tl_shine_way = tl_way;
}
void tl_find_light(TlFrame f) {
    float deep = 1.0 / gl_FragCoord.w;
    vec3 view = tl_view(f, gl_FragCoord.xy), p = f.eye.xyz + deep * view;
    vec3 flat_one = tl_unit(cross(dFdy(p), dFdx(p)));
    if (dot(flat_one, view) > 0.0) flat_one = -flat_one;
    vec3 n = ray_normal(flat_one);
    n = n == vec3(0.0) ? flat_one : n;
    float rough = tl_back(), gloss = tl_gloss(); // (texture reads: their size on the screen is known here alone)
    vec3 q = tl_room_point(f, p), m = tl_unit(tl_room_way(f, n));
    tl_from = p + 3.0 * flat_one;
    ivec2 pixel = ivec2(gl_FragCoord.xy), size = ivec2(f.size.xy);
    vec4 open = vec4(-1.0);
    bool handed = tl_handed.x >= 0.0 && tl_handed.w > 0.98; // (0 there: nobody worked it out this time)
    if (kTlStands && pixel.x < size.x && pixel.y < size.y) { // (a part of the stage, lit by the title's own key light: the light worked out for its place)
        uint i = uint(pixel.y * size.x + pixel.x);
        if (abs(uintBitsToFloat(TlWords(f.depth).w[i]) - deep) < max(8.0, 0.002 * deep)) {
            TlAir a = tl_air(f, q);
            vec3 all = tl_unpack(TlWords(f.light).w[i]), d;
            float far;
            vec3 first = tl_lamp(f, 0u, q, d, far) * f.strength.x;
            float turn = max(dot(m, d), 0.0), rest = tl_bright(tl_around(a, m)) * f.strength.x, part = clamp((tl_bright(all) - rest) / max(tl_bright(first) * turn, 1e-3), 0.0, 1.0);
            tl_bulb = first * part;
            tl_stand(max(all - tl_bulb * turn, vec3(0.0)), m, d, turn, f);
            return;
        }
    }
    if (kTlHair && handed) open = tl_handed;
    else if (pixel.x < size.x && pixel.y < size.y && f.many.x != 0u) {
        TlWords there = TlWords(f.open_depth), numbers = TlWords(f.open);
        int i = pixel.y * size.x + pixel.x;
        float away = uintBitsToFloat(there.w[i]) - deep;
        tl_hidden = away < -max(30.0, 0.006 * deep);
        if (abs(away) < max(8.0, 0.002 * deep)) open = unpackUnorm4x8(numbers.w[i]);
        else if (handed) open = tl_handed;
        else { // the nearest in depth of those close by, at most 15 cm off
            float best = 150.0;
            for (int k = 0; k < 9; ++k) {
                ivec2 at = pixel + ivec2(k % 3 - 1, k / 3 - 1) * 2;
                if (at.x < 0 || at.y < 0 || at.x >= size.x || at.y >= size.y) continue;
                i = at.y * size.x + at.x;
                away = abs(uintBitsToFloat(there.w[i]) - deep);
                if (away >= best) continue;
                best = away;
                open = unpackUnorm4x8(numbers.w[i]);
            }
        }
    }
    if (open.x < 0.0 || (kTlGlass && !tl_hidden)) open = tl_hidden || gl_HelperInvocation ? vec4(1.0) : tl_ask(f, p, q, n, flat_one);
    TlAir a = tl_air(f, q);
    vec3 d;
    float far;
    vec3 first = tl_lamp(f, 0u, q, d, far);
    vec3 e = tl_around(a, m) + tl_thrown(f, p + 3.0 * flat_one, n);
    if (f.many.z != 0u) e = max(e - tl_around_burst(a, m) * (1.0 - open.y), vec3(0.0));
    // The title has one highlight. It is that of the light whose own would be
    // the brightest here, by the width and the strength it is drawn with (so
    // there is no edge where another takes over).
    vec3 mirrored = reflect(tl_unit(tl_room_way(f, view)), m), glint = a.burst * open.y, glint_way = a.burst_way;
    float glints = tl_strong(glint * f.strength.x) * pow(max(dot(mirrored, glint_way), 0.0), gloss);
    float reach = 0.0, most = 0.0; // (of the first lamp: past the room)
    bool studio = f.more_tables != uvec2(0u);
    vec3 other = vec3(0.0), other_way = m;
    for (int k = 0; k < 8; ++k) {
        uint l = tl_lamp_number(a.lamps, k);
        if (l == 255u) break;
        if (l == 0u) {
            reach = tl_air_seen(f, a, k);
            continue;
        }
        vec3 z;
        float r;
        vec3 c = tl_lamp(f, l, q, z, r) * (tl_air_seen(f, a, k) * open.y);
        float bright = tl_bright(c), shines = tl_strong(c * f.strength.x) * pow(max(dot(mirrored, z), 0.0), gloss);
        if (studio) bright *= max(dot(m, z), 0.0); // (behind him: only for what looks there)
        if (shines > glints) {
            glints = shines;
            glint = c;
            glint_way = z;
        }
        if (kTlTwoFills && !kTlHair && bright > most) { // (the brightest of them in a fill light's place, over the cloth's own relief)
            e += other * max(0.0, dot(m, other_way));
            other = c;
            other_way = z;
            most = bright;
        } else e += c * max(0.0, dot(m, z));
    }
    // (Where the first lamp hardly gets, the strongest other one takes its place: highlights and rims answer to it.)
    if (kTlTwoFills && !kTlHair && (f.size.w & 4u) != 0u && most > tl_bright(first) * reach * open.x) {
        vec3 c = other, z = other_way;
        other = first * (reach * open.x);
        other_way = d;
        first = c;
        d = z;
        reach = open.x = 1.0;
    }
    // (A fold: what is in the way throws some light back itself, the brighter the more.)
    if (kTlHair) rough = max(rough, f.strength.w);
    float fold = (open.z + rough * max(0.0, open.w - open.z)) * f.strength.x;
    tl_soft = e * fold;
    if (studio) tl_rims = 0.0;
    if (studio && !kTlHair) tl_beside = other * (max(dot(m, other_way), 0.0) * f.strength.x);
    if (kTlGrazes && studio) tl_graze(f, p, n, tl_unit(view), fold);
    tl_dim = tl_from_side(a, mirrored) * fold;
    // (In a fill light's place, that shines square on: then hair, which the
    // title lights by its key and fills alone, has it like all else. A card of
    // hair has two sides, and the title does not turn its normal.)
    vec3 up = tl_world_way(f, m);
    tl_fill = floatBitsToUint(vec4(tl_soft, 1.0));
    tl_fill_way = floatBitsToUint(vec4(-up, 0.0));
    tl_other = floatBitsToUint(vec4(kTlHair ? tl_around(a, -m) * fold : other * f.strength.x, 1.0));
    tl_other_way = floatBitsToUint(vec4(kTlHair ? up : -tl_world_way(f, other_way), 0.0));
    tl_bulb = first * (reach * open.x * f.strength.x);
    // The title lets its key light wrap round the body, by a power of its own;
    // a lamp's falls off by the angle alone, a little further on skin.
    float turn = dot(m, d), wrapped = pow(clamp(0.5 * turn + 0.5, 1e-3, 1.0), max(tl_wrap(), 0.01));
    vec3 key = tl_bulb * (kTlHair ? 1.0 : min(max(0.0, kTlSkin ? (turn + 0.25) / 1.25 : turn) / max(wrapped, 0.02), 4.0));
    tl_key = floatBitsToUint(vec4(key, 1.0));
    tl_way = floatBitsToUint(vec4(-tl_world_way(f, d), 0.0));
    tl_shining = min(tl_bulb, vec3(1.6));
    tl_glinting = tl_strong(tl_bulb);
    tl_shine_way = tl_way;
    if (!kTlHair && kTlGlints && glints > tl_bright(min(tl_shining, vec3(1.0))) * tl_glinting * pow(max(dot(mirrored, d), 0.0), gloss)) {
        glint = min(glint * f.strength.x, vec3(1.6));
        tl_glinting = max(tl_glinting, tl_strong(glint));
        tl_shining = glint / max(tl_glinting, 1e-4);
        tl_shine_way = floatBitsToUint(vec4(-tl_world_way(f, glint_way), 0.0));
    }
    // (The title keeps such a part's normal, that looks away: the lights are
    // turned over with it, or it would stand in the dark whatever falls on it.)
    if ((f.size.w & 8u) != 0u && !kTlHair && tl_side(n) < 0.0) {
        tl_way = floatBitsToUint(vec4(-tl_world_way(f, reflect(d, m)), 0.0));
        tl_fill_way = floatBitsToUint(vec4(up, 0.0));
        tl_other_way = floatBitsToUint(vec4(-tl_world_way(f, reflect(other_way, m)), 0.0));
        tl_shine_way = tl_way;
        if (kTlGlints) tl_shining = min(tl_bulb, vec3(1.6));
    }
    tl_all = floatBitsToUint(vec4(tl_soft + tl_bulb * max(0.0, turn), 1.0));
    if (kTlStands) tl_stand(tl_soft, m, d, max(turn, 0.0), f);
    if (kTlMark && kTlHair && !handed) tl_key = tl_fill = floatBitsToUint(vec4(2.0, 0.0, 2.0, 1.0));
    if (kTlFills) tl_soft = vec3(0.0); // (it has its place)
}
void tl_begin() {
    TlFrame f = TlFrame(dc.ps_buf[15].xy);
    tl_find_light(f);
    vec3 k = tl_shown(f, uintBitsToFloat(tl_all.xyz) + tl_beside); // (the same for all that falls here)
    if (k == vec3(1.0)) return;
    tl_key = floatBitsToUint(vec4(uintBitsToFloat(tl_key.xyz) * k, 1.0));
    tl_all = floatBitsToUint(vec4(uintBitsToFloat(tl_all.xyz) * k, 1.0));
    tl_fill = floatBitsToUint(vec4(uintBitsToFloat(tl_fill.xyz) * k, 1.0));
    tl_other = floatBitsToUint(vec4(uintBitsToFloat(tl_other.xyz) * k, 1.0));
    tl_soft *= k;
    tl_dim *= k;
    tl_bulb *= k;
    tl_glinting = min(tl_glinting * tl_bright(k), 1.6);
}
vec4 tl_ambient(vec4 v) { return vec4(tl_soft, v.w); }
vec4 tl_white(vec4 v) { return vec4(1.0, 1.0, 1.0, v.w); }
// The title's highlights, rims and the glow in thin skin have strengths of
// their own, whatever its light: here by how bright the new one is.
uvec4 tl_glint(uvec4 v) { return uvec4(floatBitsToUint(uintBitsToFloat(v.x) * tl_glinting), v.yzw); }
uvec4 tl_glints(uvec4 v) { return uvec4(floatBitsToUint(uintBitsToFloat(v.xyz) * tl_strong(tl_bulb)), v.w); }
// (With the rim's strength stands that of the title's "dark light": on some
// stages it takes light away where a fighter faces the camera, painted shade
// that no light there makes. Under a strong light of its own it does not show;
// here it was a black patch with an edge.)
uvec4 tl_no_dark(uvec4 v) { return uvec4(v.x, 0u, v.zw); }
uvec4 tl_rim(uvec4 v) { return uvec4(v.x, 0u, v.z, floatBitsToUint(uintBitsToFloat(v.w) * tl_strong(tl_bulb) * tl_rims)); }
uvec4 tl_thin(uvec4 v) {
    float light = tl_bright(uintBitsToFloat(tl_all.xyz));
    return uvec4(floatBitsToUint(uintBitsToFloat(v.xyz) * min(light, 1.0)), floatBitsToUint(uintBitsToFloat(v.w) * smoothstep(0.0, 0.02, light)));
}
uvec4 tl_shine(uvec4 v) { return uvec4(floatBitsToUint(tl_shining), v.w); }
// (A liquid that covers a part of the skin has a colour and a shine that ask no light at all.)
uvec4 tl_liquid(uvec4 v) { return uvec4(floatBitsToUint(uintBitsToFloat(v.xyz) * min(uintBitsToFloat(tl_all.xyz), vec3(1.6))), v.w); }
uvec4 tl_wet(uvec4 v) { return uvec4(floatBitsToUint(uintBitsToFloat(v.xyz) * tl_strong(max(tl_bulb, uintBitsToFloat(tl_all.xyz)))), v.w); }
)";

// What it mirrors: a ray, where it is what the pixel shows.
constexpr std::string_view kMirrorsHere = R"(
ivec4 tl_mirrored(vec3 way) {
    if (tl_hidden || gl_HelperInvocation) return ivec4(0);
    vec3 there = tl_look(TlFrame(dc.ps_buf[15].xy), tl_from, tl_unit(way), 0.05);
    return floatBitsToInt(vec4(there, tl_highlight(there)));
}
)";
constexpr std::string_view kPane = R"(
vec3 tl_pane(vec3 way) {
    if (gl_HelperInvocation) return vec3(0.0);
    TlFrame f = TlFrame(dc.ps_buf[15].xy);
    vec3 d = tl_unit(way), p = f.eye.xyz + tl_view(f, gl_FragCoord.xy) / gl_FragCoord.w;
#ifdef TL_BRIGHT
    // (Both sides of a pane.)
    float one = 0.04 + 0.96 * pow(1.0 - min(abs(dot(tl_unit(cross(dFdy(p), dFdx(p))), tl_unit(tl_view(f, gl_FragCoord.xy)))), 1.0), 5.0);
    if (tl_no_mirror) return vec3(0.0);
    return tl_look(f, p + 2.0 * d, d, 0.02) * pow(2.0 * one / (1.0 + one), 1.0 / 2.2);
#else
    return tl_look(f, p + 2.0 * d, d, 0.02);
#endif
}
)";
// What one sees through ice is as bright as it is: the title's colour for it
// (up to 20, for a picture that is nearly black) keeps its hue alone.
constexpr std::string_view kIce = R"(
uint tl_ice(uint own) { return floatBitsToUint(uintBitsToFloat(own) / max(max(uintBitsToFloat(cbp8.v[10u].x), uintBitsToFloat(cbp8.v[10u].y)), max(uintBitsToFloat(cbp8.v[10u].z), 1.0))); }
)";
// The same behind the title's own shader, which has one such read: how strongly
// a part mirrors is in its pictures and its angle, and most parts of a fighter
// (skin, cloth) do by a trace. So the shader is worked out with nothing in the
// mirror and with white: only where that changes the pixel by more than a 64th
// is a ray worth its price. Elsewhere, and going over by a 48th, stands the
// light that comes from that side. (What does not depend on the mirror the
// compiler works out once.)
constexpr std::string_view kMirrorsLast = R"(
vec3 tl_there = vec3(0.0), tl_there_way = vec3(0.0, 1.0, 0.0);
ivec4 tl_mirrored(vec3 way) {
    tl_there_way = way;
    return floatBitsToInt(vec4(tl_there, tl_highlight(tl_there)));
}
vec3 tl_mirror(vec3 change) {
    if (tl_hidden || gl_HelperInvocation) return vec3(0.0);
    float most = tl_top(change);
    if (!(most > 1.0 / 64.0)) return tl_dim;
    return mix(tl_dim, tl_look(TlFrame(dc.ps_buf[15].xy), tl_from, tl_unit(tl_there_way), 0.05), smoothstep(1.0 / 64.0, 1.0 / 48.0, most));
}
)";

// Feathers: a wide part the title draws as if it shone by itself (kMoving's
// light besides). White does not: it has a little of that still and light like
// all else, a part of the lamp's comes through it. Strong colours are a glow
// (fire), and keep it.
constexpr std::string_view kGlowing = R"(
vec3 tl_glowing(vec3 c) {
    float top = tl_top(c), strong = smoothstep(0.35, 0.7, (top - min(c.x, min(c.y, c.z))) / max(top, 1e-3));
    return min(mix(0.12, 1.0, strong) + 0.9 * uintBitsToFloat(tl_all.xyz) + 0.2 * tl_bulb, vec3(1.0));
}
)";

// What the old light's pictures are read as.
constexpr std::string_view kPictures = R"(
ivec4 tl_half(vec4 t) { return floatBitsToInt(vec4(0.5, 0.5, 0.5, t.w)); } // (a light map, times 2)
ivec4 tl_open(vec4 t) { return floatBitsToInt(vec4(1.0, 0.0, 1.0, 0.0)); } // (the shadow's: nothing in the way)
const vec4 kTlOutside = vec4(0.0, 0.0, 0.0, -1.0);                          // (beside what slot 11 throws)
// (A mirror picture painted long ago: a ray's way in its place.)
vec3 tl_first(vec3 way) { return way; }
vec3 tl_first(vec3 way, float level) { return way; }
vec3 tl_first(vec3 way, vec3 dx, vec3 dy) { return way; }
)";

// The picture the title throws over the place from its slot 11, as the light of
// the lamp it comes from: that moves, so nothing of it is stored, and one ray
// asks whether a fighter is in its way. (No more than a few pixels in a
// hundred are in its light.)
constexpr std::string_view kThrown = R"(
#ifdef TL_THROWN
vec3 tl_thrown(TlFrame f, vec3 p, vec3 n) { // (world)
    if (!(f.thrown_place.w > 0.0)) return vec3(0.0);
    vec4 c = p.x * f.thrown[0] + p.y * f.thrown[1] + p.z * f.thrown[2] + f.thrown[3];
    if (!(c.w > 1.0) || min(c.x, c.y) < 0.0 || max(c.x, c.y) > c.w) return vec3(0.0);
    vec3 e = max(textureLod(tex11, c.xy / c.w, 0.0).rgb, vec3(0.0)), d = f.thrown_place.xyz - p;
    if (f.gloss[1].w != 0.0 && f.gloss[1].w != 1.0) e = pow(e, vec3(2.2));
    float q = max(dot(d, d), 1e4), far = sqrt(q);
    d /= far;
    e *= max(dot(n, d), 0.0) * f.thrown_place.w / q * f.strength.x;
    return tl_top(e) > 0.004 ? e * tl_free(f, p + 5.0 * d, d, far, false) : vec3(0.0);
}
#else
vec3 tl_thrown(TlFrame f, vec3 p, vec3 n) { return vec3(0.0); }
#endif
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
        const bool whole = to == "r" || to == "f" || (std::string_view(to).starts_with("R[") && to.back() == ']');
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

// Where a slot's picture is read, as an expression of the shader's inputs: its
// coordinates' register holds one unchanged. Empty: not plain to see.
std::string picture_place(const std::string& glsl, int slot) {
    const std::string open = "(tex" + std::to_string(slot) + ", ", read = "texture" + open + "vec2(intBitsToFloat(R[";
    const size_t start = main_at(glsl), at = glsl.find(read, start == std::string::npos ? 0 : start);
    if (start == std::string::npos || at == std::string::npos || count(std::string_view(glsl).substr(start), open) != 1) return {};
    const std::string line = glsl.substr(at + read.size() - 2, glsl.find('\n', at) - at - read.size() + 2); // "R[n].x), intBitsToFloat(R[n].y..."
    const std::string reg = line.substr(0, line.find(']') + 1);
    if (!line.starts_with(reg + ".x), intBitsToFloat(" + reg + ".y))")) return {};
    const std::string_view before = std::string_view(glsl).substr(start, at - start);
    const std::string whole = reg + " = floatBitsToInt(v";
    const size_t in = before.rfind(whole);
    if (in == std::string_view::npos) return {};
    const std::string_view after = before.substr(in + whole.size());
    if (after.find(reg + ".x = ") != std::string_view::npos || after.find(reg + ".y = ") != std::string_view::npos || after.find(reg + " = ") != std::string_view::npos) return {};
    const std::string number(after.substr(0, after.find(')')));
    if (number.empty() || number.find_first_not_of("0123456789") != std::string::npos) return {};
    return "v" + number + ".xy";
}

// The title's own water (a stage's pond): slot 3 its flat mirror picture, slot
// 5 the rings the fighters' steps make on it, no cube map. False: no such read.
bool flat_mirror(std::string& glsl) {
    constexpr std::string_view read = "floatBitsToInt(texture(tex3, ";
    if (glsl.find("samplerCube") != std::string::npos || glsl.find("sampler2D tex5;") == std::string::npos || count(glsl, read) != 1) return false;
    const size_t at = glsl.find(read), from = at + read.size();
    size_t to = from;
    for (int deep = 0; to < glsl.size() && (deep > 0 || glsl[to] != ')'); ++to) deep += glsl[to] == '(' ? 1 : glsl[to] == ')' ? -1 : 0;
    if (glsl.compare(to, 2, "))") != 0) return false;
    const std::string where = glsl.substr(from, to - from);
    const size_t end = glsl.rfind('}');
    if (end == std::string::npos || glsl.find("    o0 = ") == std::string::npos) return false;
    glsl.insert(end, std::string("    o0.xyz = tl_on_water(o0.xyz, ") + (reads(std::string_view(glsl).substr(main_at(glsl)), 8, 10) ? "uintBitsToFloat(cbp8.v[10u].xyz)" : "vec3(1.0)") + ");\n");
    glsl.replace(at, to + 2 - at, "tl_flat_mirror(texture(tex3, " + where + "), " + where + ")");
    return true;
}

// Fur (the bears'): a vertex colour chooses between the light all the others
// have and the key light on the strands alone. Where it is all strands (their
// backs and bellies) nothing would be there but the lamp: the strands get what
// comes from around as well. That is the shader's last use of the key light,
// once a channel, but for the one in its rim ("+ 1.0"). Known by the strengths
// of its two kinds of strands (block 4's rows 3 and 4) without a light for
// highlights (block 8's row 3).
void fur_strands(std::string& glsl) {
    const size_t start = main_at(glsl);
    const std::string_view body = std::string_view(glsl).substr(start);
    if (reads(body, 8, 3) || !reads(body, 4, 3) || !reads(body, 4, 4) || count(body, "cbp8.v[4u]") < 9) return;
    for (const char c : std::string_view("xyz")) {
        const std::string key = std::string("intBitsToFloat(int(cbp8.v[4u].") + c + "))", moved = std::string("= int(cbp8.v[4u].") + c + ");";
        size_t last = std::string::npos;
        for (size_t at = glsl.find("cbp8.v[4u]", start); at != std::string::npos; at = glsl.find("cbp8.v[4u]", at + 1)) {
            const bool whole = at >= 6 && glsl.compare(at - 6, moved.size(), moved) == 0;
            const bool read = at >= 19 && glsl.compare(at - 19, key.size(), key) == 0;
            if (whole || (read && glsl.compare(at - 19 + key.size(), 6, " + 1.0") != 0)) last = at;
        }
        if (last != std::string::npos) glsl.replace(last, 10, "tl_all");
    }
}

// The title's shader as a function, to be worked out more than once. Its
// variables, as the translator writes them, start anew each time.
void as_function(std::string& glsl, std::string_view before) {
    const size_t start = main_at(glsl);
    std::string again;
    for (const std::string_view v : {"ivec4 PV = ivec4(0);", "int PSv = 0;", "bool pred = false;", "ivec4 AR = ivec4(0);", "ivec4 ARn = ivec4(0);",
                                     "int AL = 0;", "vec4 gradH = vec4(0.0);", "vec4 gradV = vec4(0.0);"}) {
        if (glsl.find("\n" + std::string(v)) < start) again += "\n    " + std::string(v.substr(v.find(' ') + 1));
    }
    glsl.replace(start, std::strlen("void main() {"), std::string(before) + "void tl_title() {" + again);
}

// Three times: see kMirrorsLast.
void mirror_last(std::string& glsl) {
    as_function(glsl, kMirrorsLast);
    glsl += "void main() {\n    tl_begin();\n    tl_title();\n    vec3 tl_none = o0.xyz;\n    tl_there = vec3(1.0);\n    tl_title();\n"
            "    tl_there = tl_mirror(abs(o0.xyz - tl_none));\n    tl_title();\n}\n";
}

// Twice, for a bright room (RoomLight::bright_mirrors): without what it
// mirrors and with it. What that adds is put on as light.
void mirror_as_light(std::string& glsl) {
    as_function(glsl, "");
    glsl += "void main() {\n    tl_begin();\n    tl_no_mirror = true;\n    tl_title();\n    vec3 tl_body = max(o0.xyz, vec3(0.0));\n    tl_no_mirror = false;\n    tl_title();\n"
            "    vec3 tl_more = o0.xyz - tl_body;\n"
            "    o0.xyz = mix(o0.xyz, pow(pow(tl_body, vec3(2.2)) + pow(max(tl_more, vec3(0.0)), vec3(2.2)), vec3(1.0 / 2.2)), greaterThan(tl_more, vec3(0.0)));\n}\n";
}

} // namespace

std::string_view traced_light_library() { return kLibrary; }
std::string_view traced_light_look() { return kLook; }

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
    } else if (reads(body, 8, 0) && !reads(body, 8, 12) && glsl.find("sampler2D tex11;") != std::string::npos &&
               glsl.find("sampler2D tex13;") != std::string::npos) {
        return LitBy::kGlowing;
    }
    return LitBy::kStage;
}

LitBy lit_by(const std::string& glsl, const LightDraw& draw) {
    if (draw.snow) return LitBy::kStage;
    const LitBy by = lit_by(glsl);
    // (Such a part where a stage throws no picture from its ceiling: one picture
    // of its own and no light at all. A fighter's by its vertices, which the
    // GPU wrote, and by the fifth of the haze its parts take.)
    if (by == LitBy::kStage && draw.wide && draw.vertex.skinned && draw.vertex.colours == 0 && draw.light_map < 0 && count(glsl, "uniform sampler") == 1 &&
        glsl.find("sampler2D tex0;") != std::string::npos && glsl.find("0x3E4CCCCDu", main_at(glsl)) != std::string::npos) {
        return LitBy::kGlowing;
    }
    return by;
}

bool hand_on_light(std::string& glsl) {
    const size_t start = main_at(glsl), end = glsl.rfind('}');
    if (start == std::string::npos || end == std::string::npos || end < start || glsl.find("vs_buf[15]") != std::string::npos ||
        glsl.find("buffer GuestWords ") == std::string::npos) {
        return false;
    }
    glsl.insert(end, "    uint tl_vertex = uint(gl_VertexIndex) + dc.vtx.x;\n"
                     "    tl_handed = tl_vertex < dc.vs_buf[15].z ? unpackUnorm4x8(GuestWords(dc.vs_buf[15].xy).w[tl_vertex]) : vec4(-1.0);\n");
    glsl.insert(start, "layout(location = " + std::to_string(kVertexLit) + ") out vec4 tl_handed;\n\n");
    return true;
}

VertexLight vertex_light(const std::string& glsl) {
    VertexLight light;
    if (main_at(glsl) == std::string::npos) return light;
    // (Four whole words as they are, the first things it reads: written by the GPU, not the title's file.)
    if (const size_t fetch = glsl.find("w = uvec4(p.w[i], p.w[i + 1u], p.w[i + 2u], p.w[i + 3u]);", main_at(glsl)); fetch != std::string::npos) {
        const size_t used = glsl.find("ivec4 f = ", fetch);
        light.skinned = used != std::string::npos && glsl.compare(used, 19, "ivec4 f = ivec4(w);") == 0 &&
                        glsl.substr(fetch, used - fetch).find("swap") == std::string::npos && glsl.find("vs_buf[15]") == std::string::npos;
    }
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
        // (A light has all three: where a picture's place goes out, two numbers, the third may be left over from one.)
        bool colour = true, ambient = true, flash = false;
        for (int i = 0; i < 3; ++i) {
            const Sources s = flow.from(parts[static_cast<size_t>(i)]);
            ambient = ambient && s.contains("ambient");
            flash = flash || s.contains("flash");
            if (s.size() != 1 || !std::string_view(*s.begin()).starts_with("colour") || s.begin()->back() != "xyz"[i]) {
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

bool multiplied_pictures(const std::string& glsl, bool plain_maps) {
    // Slot 1's picture read once, doubled in all three channels, and slot 0's there. Or read three times: light maps
    // for three ways light can come from lie side by side in it, and a normal map (slot 2) mixes them.
    const size_t reads = count(glsl, "texture(tex1, ");
    if (count(glsl, "sampler2D tex0;") != 1 || count(glsl, "sampler2D tex1;") != 1 || (reads != 1 && (reads != 3 || count(glsl, "sampler2D tex2;") != 1))) return false;
    Flow flow;
    Sources doubled;
    // "(x) * 2.0" or a product with 2 or 4 written as a number. (Twice a number less one: a normal map's.)
    const auto twice = [](std::string_view e) {
        return (e.find(") * 2.0)") != std::string_view::npos || e.find(") * 4.0)") != std::string_view::npos || e.find("0x40000000u") != std::string_view::npos || e.find("0x40800000u") != std::string_view::npos) &&
               e.find("+ (-1.0)") == std::string_view::npos;
    };
    follow(glsl, flow, [](std::string_view to, std::string_view e, char c, Sources& s) {
        if (to != "r") return;
        const bool one = e.find("texture(tex1, ") != std::string_view::npos;
        s = one ? Sources{std::string("map") + c} : Sources{};
    }, [&](std::string_view, std::string_view e) {
        if (!twice(e)) return;
        const Sources s = flow.from(e);
        if (s.size() == 1) doubled.insert(*s.begin());
    });
    const auto all = [&] { return doubled.contains("mapx") && doubled.contains("mapy") && doubled.contains("mapz"); };
    if (all() || !plain_maps || reads != 1) return all();
    // Or slot 0's is doubled, and that times slot 1's.
    flow = {};
    doubled.clear();
    follow(glsl, flow, [&](std::string_view to, std::string_view e, char c, Sources& s) {
        if (to == "r") s = e.find("texture(tex1, ") != std::string_view::npos ? Sources{std::string("map") + c} : e.find("texture(tex0, ") != std::string_view::npos ? Sources{"own"} : Sources{};
        else if (s == Sources{"own"} && twice(e)) s.insert("twice");
    }, [&](std::string_view, std::string_view e) {
        if (e.find("mul_ni(") == std::string_view::npos && e.find(" * ") == std::string_view::npos) return;
        const std::vector<std::string_view> parts = variables(e);
        Sources map;
        bool other = false;
        for (const std::string_view v : parts) {
            const Sources one = flow.from(v);
            if (one == Sources{"own", "twice"}) other = true;
            else if (one.size() == 1 && one.begin()->starts_with("map")) map.insert(*one.begin());
            else if (!one.empty()) return;
        }
        if (other && map.size() == 1) doubled.insert(*map.begin());
    });
    return all();
}

bool use_traced_light(std::string& glsl, const LightDraw& draw, std::string& why) {
    const auto no = [&](const char* what) {
        why = what;
        return false;
    };
    const LitBy by = lit_by(glsl, draw);
    if (by == LitBy::kNothing) return no("no shader of the scene");
    if (glsl.find("ps_buf[15]") != std::string::npos) return no("the constants' last buffer is the title's");
    if (glsl.find("kc(8u") != std::string::npos || glsl.find("cbp8.v[int") != std::string::npos) return no("the lights are read by number");
    // (TTT2_RT_LIGHT_MARK=1, a test: the stage's pixels whose light is not the one worked out for their place in loud
    // colours: yellow the air's, magenta that of a triangle close by, green one of its people; blue: the room's own; magenta
    // on hair: without light of its vertices.)
    static const bool mark = [] {
        const char* const v = std::getenv("TTT2_RT_LIGHT_MARK");
        return v != nullptr && *v == '1';
    }();
    constexpr std::string_view kNoMirror = "ivec4 tl_mirrored(vec3 way) { return floatBitsToInt(vec4(0.0, 0.0, 0.0, 1.0)); }\n";
    std::string s = glsl;
    const auto input = [&](int v, std::string_view as) {
        const std::string name = "v" + std::to_string(v);
        std::string to(as);
        replace_all(to, "$", name);
        return replace_all(s, "= floatBitsToInt(" + name + ");", "= floatBitsToInt(" + to + ");");
    };
    // What slot 11 throws: the shader's own switch for a place beside it. (Where it is a lamp's, tl_thrown() has it.)
    const std::string thrown = std::string(s.find("uniform sampler2D tex11;") != std::string::npos ? "#define TL_THROWN\n" : "") + std::string(kThrown);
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
    // The mirror pictures. (What keeps its own look keeps that as well: the far sea.)
    for (size_t at = draw.own_look ? std::string::npos : s.find("samplerCube tex"); at != std::string::npos; at = s.find("samplerCube tex", at + 1)) {
        const size_t from = at + 12, stop = s.find(';', from);
        const std::string name = s.substr(from, stop - from);
        size_t n = 0;
        for (const char* read : {"texture(", "textureLod(", "textureGrad("}) {
            n += replace_all(s, std::string("floatBitsToInt(") + read + name + ", ", "tl_mirrored(tl_first(");
        }
        if (n == 0 || count(std::string_view(s).substr(main_at(s)), name + ", ") != 0) return no("a mirror picture");
    }
    if (by == LitBy::kGlowing && !draw.wide) {
        // (A lamp, an eye, a blade of light: it shines whatever falls on it.)
        s.insert(main_at(s), std::string(kPictures) + std::string(kNoMirror));
    } else if (by == LitBy::kStage) {
        size_t places = 0;
        for (int v = 0; v < 28; ++v) {
            if (draw.vertex.colours >> v & 1) places += input(v, draw.snow ? "tl_snow($)" : "tl_light($)");
        }
        if (draw.light_map >= 0) {
            const std::string map = "floatBitsToInt(texture(tex" + std::to_string(draw.light_map) + ", ";
            if (const size_t reads = count(s, map); reads != 1 && reads != 3) return no("the light map's read");
            // (A painted water's stays: how dark its body is stands there.)
            if (places != 0 && draw.water && draw.painted) {
            } else if (places != 0) {
                replace_all(s, map, "tl_half(texture(tex" + std::to_string(draw.light_map) + ", ");
            } else {
                // (No vertex light besides: the new one stands in the map's place, halved, as the shader doubles it.)
                replace_all(s, map, (draw.water && draw.painted ? "tl_dark(texture(tex" : "tl_mapped(texture(tex") + std::to_string(draw.light_map) + ", ");
                ++places;
            }
        }
        if (places == 0 && draw.plain) {
            constexpr std::string_view read = "floatBitsToInt(texture(tex0, ";
            if (count(s, read) != 1) return no("its picture");
            replace_all(s, read, "tl_plain(texture(tex0, ");
            ++places;
        }
        if (draw.water && flat_mirror(s)) ++places;
        // (None of them: it shines by itself.)
        // (Ice reads its mirror picture twice: what it mirrors, and what is behind it, bent, in a colour of its own.)
        const bool ice = places != 0 && !draw.water && count(std::string_view(s).substr(main_at(s)), "tl_mirrored(") == 2 && reads(std::string_view(s).substr(main_at(s)), 8, 10);
        const bool pane = ice || ((draw.laid || draw.tile) && !draw.water && s.find("tl_mirrored(") != std::string::npos);
        if (ice) {
            for (const char* c : {"x", "y", "z"}) replace_all(s, std::string("int(cbp8.v[10u].") + c + ")", std::string("int(tl_ice(cbp8.v[10u].") + c + "))");
        }
        // (A crack over the floor: the dark of its lines is its vertices', and it has the floor's mask at places that are not its: they would be mirrors.)
        const bool crack = draw.bright && draw.laid && reads(std::string_view(s).substr(main_at(s)), 4, 2);
        const bool bright = draw.bright && !crack && places != 0 && !ice && !draw.water && s.find("tl_mirrored(") != std::string::npos && s.find("    o0 = ", main_at(s)) != std::string::npos;
        if (places == 0) s.insert(main_at(s), std::string(kPictures) + std::string(kNoMirror));
        else s.insert(main_at(s), std::string(bright ? "#define TL_BRIGHT\n" : crack ? "#define TL_BRIGHT\nconst bool tl_no_mirror = true;\n#define TL_CRACK\n" : "") + std::string(pane ? "#define TL_PANE\n" : "") + (ice ? "#define TL_ICE\n" + std::string(kIce) : std::string()) + std::string(kPictures) + std::string(ray_tables_text()) + std::string(kLibrary) + thrown +
                                      (draw.in_the_air ? "const bool kTlInTheAir = true;\n" : "const bool kTlInTheAir = false;\n") +
                                      (draw.laid ? "const bool kTlLaid = true;\n" : "const bool kTlLaid = false;\n") +
                                      (mark ? "const bool kTlMark = true;\n" : "const bool kTlMark = false;\n") +
                                      (draw.water ? "const bool kTlWater = true;\n" : "const bool kTlWater = false;\n") +
                                      (draw.lamps_under ? "const bool kTlLampsUnder = true;\n" : "const bool kTlLampsUnder = false;\n") +
                                      (draw.painted ? "const bool kTlPainted = true;\n" : "const bool kTlPainted = false;\n") + std::string(kStage) + (pane ? std::string(kMeans) + std::string(kLook) + std::string(kPane) : std::string()) +
                                      "ivec4 tl_mapped(vec4 t) { return floatBitsToInt(vec4(0.5 * tl_here, t.w)); }\n\n");
        if (bright) mirror_as_light(s);
        else if (places != 0) s.insert(main_at(s) + std::strlen("void main() {"), "\n    tl_begin();");
    } else {
        const std::string normal = smooth_normal_function(s);
        // What the plain form takes from this shader: whether its lights are
        // where they are looked for; skin; how far its key light wraps round;
        // and how light its picture is, for what a fold throws back.
        const std::string_view body = std::string_view(s).substr(main_at(s));
        // (Hair is lit without an ambient light of its own: it stands where the
        // colour of the shadow was. So are all of a fighter's parts on some
        // stages: those have highlights with strengths of their own.)
        const bool hair = by == LitBy::kFighter && draw.vertex.ambient == 0 && !reads(body, 8, 3) && !reads(body, 4, 0) && !reads(body, 4, 3);
        const bool fighter = by == LitBy::kFighter, fills = fighter && reads(body, 8, 1) && reads(body, 8, 5);
        const bool two = fighter && reads(body, 8, 2) && reads(body, 8, 6), skin = fighter && !hair && reads(body, 4, 3);
        const bool liquid = fighter && reads(body, 4, 19) && reads(body, 4, 21) && reads(body, 4, 22);
        const bool stands = draw.stands && by == LitBy::kPeople && !draw.vertex.skinned && reads(body, 6, 11);
        std::string form = std::string(mark ? "const bool kTlMark = true;\n" : "const bool kTlMark = false;\n") + "const bool kTlHair = " + (hair ? "true" : "false") + ", kTlSkin = " + (skin ? "true" : "false") +
                           ", kTlFills = " + (fills ? "true" : "false") + ", kTlTwoFills = " + (two ? "true" : "false") +
                           ", kTlStands = " + (stands ? "true" : "false") + ", kTlGlass = " + (draw.glass && fighter && !hair ? "true" : "false") + ";\n";
        form += draw.vertex.skinned ? "layout(location = " + std::to_string(kVertexLit) + ") in vec4 tl_handed;\n" : std::string("const vec4 tl_handed = vec4(-1.0);\n");
        form += fighter && reads(body, 6, 11) ? std::string("float tl_wrap() { return uintBitsToFloat(cbp6.v[11u].x)") + (skin ? " * 0.75" : "") + "; }\n"
                             : stands ? std::string("float tl_wrap() { return uintBitsToFloat(cbp6.v[11u].z); }\n")
                                              : std::string("float tl_wrap() { return 1.0; }\n");
        // (Whether the title's normal looks to where `n` does.)
        const size_t own = normal.find("length(v");
        const std::string from = own == std::string::npos ? std::string() : normal.substr(own + 7, normal.find('.', own) - own - 7);
        form += from.empty() ? std::string("float tl_side(vec3 n) { return 1.0; }\n") : "float tl_side(vec3 n) { return dot(" + from + ".xyz, n); }\n";
        // How narrow its highlight is: a number (an eye's, a layer's), or from the alpha of its shine picture in slot 2,
        // (1.08 - A) * 25, that is from 2 to 27: skin's by that alone, cloth's and metal's by whichever a second number says.
        const bool glints = fighter && reads(body, 4, 0) && reads(body, 8, 3), wide = fighter && body.find("0x3F8A3D71u") != std::string_view::npos;
        const bool numbered = body.find("cbp4.v[0u].w") != std::string_view::npos;
        std::string gloss = "10.0";
        if (glints) {
            const std::string shine = wide ? picture_place(s, 2) : std::string();
            gloss = "uintBitsToFloat(cbp4.v[0u].w)";
            if (!shine.empty()) {
                const std::string own = "(1.08 - texture(tex2, " + shine + ").w) * 25.0";
                gloss = numbered ? "mix(" + gloss + ", " + own + ", uintBitsToFloat(cbp4.v[6u].w))" : own;
            }
            gloss = "clamp(" + gloss + ", 2.0, 40.0)";
        }
        form += std::string("const bool kTlGlints = ") + (glints ? "true" : "false") + ";\nfloat tl_gloss() { return " + gloss + "; }\n";
        // In the alpha of its mirror cubes the title keeps a painted highlight, soft all round, and raises it, times a
        // number of the stage's that may be over 1, to that same power. Here it is what the mirror shows: a lamp, or
        // nothing. That is right on an eye, on metal and on polished leather, where the lamp's edge is soft
        // (TL_SOFT_LAMPS). Skin is no mirror (its exponent is 2 to 5): there it was a pale patch with a hard edge, on a
        // neck, a brow, a thigh. The lamps have their highlight on it as it is: none.
        const bool bare = wide && !numbered;
        form += std::string("float tl_highlight(vec3 there) { return ") + (bare ? "0.0" : "min(tl_top(there), 1.0)") +
                (!bare && reads(body, 6, 17) && reads(body, 6, 22) ? " / max(max(uintBitsToFloat(cbp6.v[17u].w), uintBitsToFloat(cbp6.v[22u].w)), 1.0)" : "") + "; }\n";
        const bool grazes = fighter && s.find("    o0 = ", main_at(s)) != std::string::npos;
        form += grazes ? "const bool kTlGrazes = true;\n" : "const bool kTlGrazes = false;\n";
        const std::string at = picture_place(s, 0);
        form += at.empty() ? std::string("float tl_back() { return 0.3; }\n")
                           : "float tl_back() { return min(0.85, pow(tl_bright(texture(tex0, " + at + ", 2.0).xyz), 2.2) + 0.1); }\n";
        replace_all(s, "cbp8.v[0u]", "tl_way");
        if (by == LitBy::kFighter) {
            fur_strands(s);
            for (int v = 0; v < 28; ++v) {
                if (draw.vertex.ambient >> v & 1) input(v, "tl_ambient($)");
            }
            replace_all(s, "cbp8.v[1u]", "tl_fill_way");
            replace_all(s, "cbp8.v[2u]", "tl_other_way");
            replace_all(s, "cbp8.v[3u]", "tl_shine_way");
            replace_all(s, "cbp8.v[4u]", "tl_key");
            replace_all(s, "cbp8.v[5u]", fills ? "tl_fill" : "uvec4(0u)");
            replace_all(s, "cbp8.v[6u]", two ? "tl_other" : "uvec4(0u)");
            replace_all(s, "cbp8.v[7u]", "tl_shine(cbp8.v[7u])");
            replace_all(s, "cbp4.v[0u]", "tl_glint(cbp4.v[0u])");
            replace_all(s, "cbp4.v[3u]", "tl_thin(cbp4.v[3u])");
            replace_all(s, "cbp6.v[16u]", "tl_rim(cbp6.v[16u])");
            replace_all(s, "cbp6.v[21u]", "tl_no_dark(cbp6.v[21u])"); // (the same where the title has shade)
            if (liquid) {
                replace_all(s, "cbp4.v[21u]", "tl_wet(cbp4.v[21u])");
                replace_all(s, "cbp4.v[22u]", "tl_liquid(cbp4.v[22u])");
            }
            replace_all(s, "cbp8.v[12u]", hair && !fills ? "uvec4(floatBitsToUint(tl_soft), 0u)" : "uvec4(0u)");
        } else if (by == LitBy::kGlowing) {
            const size_t end = s.rfind('}');
            if (end == std::string::npos || s.find("    o0 = ") == std::string::npos) return no("its colour");
            s.insert(end, "    o0.xyz *= tl_glowing(o0.xyz);\n");
        } else {
            for (int v = 0; v < 28; ++v) {
                if (draw.vertex.colours >> v & 1) input(v, "tl_white($)");
            }
            replace_all(s, "cbp8.v[4u]", stands ? "tl_key" : "tl_all");
            replace_all(s, "cbp8.v[12u]", stands ? "tl_fill" : "tl_all");
            replace_all(s, "cbp6.v[17u].z", "0x3F800000u");
            replace_all(s, "cbp4.v[0u]", "tl_glints(cbp4.v[0u])");
        }
        s.insert(main_at(s), std::string(wide ? "#define TL_SOFT_LAMPS\n" : "") + std::string(kPictures) + std::string(ray_tables_text()) + normal + std::string(kLibrary) + thrown + std::string(kMeans) + std::string(kLook) + form + std::string(kMoving) +
                                  (by == LitBy::kGlowing ? std::string(kGlowing) : std::string()));
        if (count(std::string_view(s).substr(main_at(s)), "tl_mirrored(") == 1 && s.find("    o0 = ", main_at(s)) != std::string::npos) {
            mirror_last(s);
        } else {
            s.insert(main_at(s), std::string(kMirrorsHere));
            s.insert(main_at(s) + std::strlen("void main() {"), "\n    tl_begin();");
        }
        if (grazes) s.insert(s.rfind('}'), "    o0.xyz = tl_with_graze(o0.xyz, uintBitsToFloat(cbp8.v[10u].xyz));\n");
    }
    const size_t version_end = s.find('\n');
    if (!std::string_view(s).starts_with("#version") || version_end == std::string::npos) return no("no version");
    s.insert(version_end + 1, std::string(traced_light_extensions()) + "#extension GL_KHR_shader_subgroup_quad : require\n");
    glsl = std::move(s);
    return true;
}

} // namespace cafe::latte
