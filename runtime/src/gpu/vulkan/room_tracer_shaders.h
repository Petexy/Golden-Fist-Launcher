#pragma once

// The passes of room_tracer.cpp, as text. Each works on a run of numbers
// (points, triangle x lamp, points of the air) that starts at job.first.
//
// Every number that leads into a table behind an address is held inside it: a
// wrong one then gives a wrong colour, never a fault of the graphics card.

#include <string_view>

namespace cafe::gpu::vk::tracer_text {

constexpr uint32_t kPictures = 512;    // of the room, at most
constexpr uint32_t kBurstPlaces = 1024; // of a burst, each with the same share of its light

// (RoomTracer::Block and Material on the processor's side.)
constexpr std::string_view kHead = R"(#version 460
#extension GL_EXT_ray_query : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_control_flow_attributes : require
layout(buffer_reference, std430, buffer_reference_align = 16) buffer Rows { vec4 v[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) buffer Numbers { uvec4 v[]; };
layout(buffer_reference, std430, buffer_reference_align = 8) buffer Pairs { uvec2 v[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) buffer Words { uint v[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) buffer Shares { float v[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Block {
    uvec2 vertices;   // three rows each: place + u, normal + v, colour
    uvec2 triangles;  // corners + material
    uvec2 materials;  // two rows of numbers, a row of four floats
    uvec2 lamps;      // ten rows each (RoomLight::Lamp)
    uvec2 bulbs;      // place + radius
    uvec2 grids;      // a triangle: first point, steps, start corner (+ 4: both faces, + 8: lamps besides its listed ones), first point before (~0: none)
    uvec2 listed;     // its lamps' numbers, a byte each
    uvec2 owners;     // a point's triangle
    uvec2 reached;    // triangle x lamp: how much arrives; then point of the air x lamp: the share that does; last, what of that no cell's list has
    uvec2 others;     // a point: the light of lamps besides the listed ones
    uvec2 next, now;  // a point: light thrown on, as worked out and as used
    uvec2 seen[2];    // a point: the listed lamps' shares
    uvec2 before[3];  // others and seen of the points before
    uvec2 burst_places, burst_direct, burst_next, burst_now;
    uvec2 air, air_bursts;
    uvec2 unused;
    vec4 night; // what a ray brings from the sky (its fourth, outdoors: how much of the sky picture's colour counts)
    vec4 air_at, air_step;
    uvec4 air_count;  // and all of them
    uvec4 first;      // the first triangle of: room solid, room cut out, glow solid, glow cut out
    uvec4 many;       // triangles, vertices, materials, lamps
    uvec4 more;       // points, bulbs, bursts, points before
    vec4 burst_middle; // (and to which power of its colour a surface throws light on)
    vec4 burst_left[2]; // how much of each the far houses leave
    vec4 sky;           // what a way up brings that meets nothing
    vec4 ride;          // RoomLight::Ride: its period (0: none), so far off it is parked; the first of its lamps, how many
} ;
layout(push_constant) uniform Job { uvec2 block; uint first; uint count; uint rays; uint turn; } job;
#define B Block(job.block)
layout(set = 0, binding = 0) uniform texture2D pictures[PICTURES];
layout(set = 0, binding = 1) uniform sampler samplers[9];
layout(set = 0, binding = 2) uniform accelerationStructureEXT room;
const uint SKY = 1u, SHINES = 2u, LAMP_PART = 4u, CUT = 8u, BLENDED = 16u, BACKS_HIDDEN = 32u, PAINTED = 64u, CLOTH = 128u, LID = 256u, UNDER_LID = 512u, CURTAIN = 1024u, WATER = 2048u, THIN = 4096u, CLEAR = 8192u, HOLE = 1u << 14, WALL = 1u << 15, BED = 1u << 16, LID_OF = 17u, PULSES = 1u << 31;
const uint LAMPS_ALONE = 1u, ALL = 9u; // which of the two structures a ray asks

uint seed;
uint mixed(uint x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
float any() {
    seed = seed * 747796405u + 2891336453u;
    uint w = ((seed >> ((seed >> 28) + 4u)) ^ seed) * 277803737u;
    return float((w >> 22) ^ w) * 2.3283064e-10;
}
float bright(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float most(vec3 c) { return max(c.x, max(c.y, c.z)); }
vec3 unit(vec3 v) {
    float q = dot(v, v);
    return q > 1e-30 && q < 1e30 ? v * inversesqrt(q) : vec3(0.0, 1.0, 0.0);
}
// RGB9E5; all bits set is no colour of it: the point lies inside something.
const uint THICK = ~0u;
uint packed(vec3 c) {
    c = clamp(c, vec3(0.0), vec3(60000.0));
    float m = max(most(c), 1.6e-5);
    int e = max(-16, int(floor(log2(m)))) + 16;
    float d = exp2(float(e - 24));
    if (uint(m / d + 0.5) == 512u) { d *= 2.0; e += 1; }
    uvec3 q = uvec3(c / d + 0.5);
    return q.x | q.y << 9 | q.z << 18 | uint(e) << 27;
}
vec3 colour(uint x) { return vec3(x & 511u, (x >> 9) & 511u, (x >> 18) & 511u) * exp2(float(x >> 27) - 24.0); }
// Eight bursts' shares: a byte each, the root of half of it.
uvec2 packed_bursts(float b[8]) {
    vec4 l = vec4(b[0], b[1], b[2], b[3]), h = vec4(b[4], b[5], b[6], b[7]);
    return uvec2(packUnorm4x8(sqrt(clamp(l * 0.5, vec4(0.0), vec4(1.0)))), packUnorm4x8(sqrt(clamp(h * 0.5, vec4(0.0), vec4(1.0)))));
}
void add_bursts(uvec2 p, float k, inout float b[8]) {
    vec4 l = unpackUnorm4x8(p.x), h = unpackUnorm4x8(p.y);
    l *= l * (2.0 * k);
    h *= h * (2.0 * k);
    for (int i = 0; i < 4; ++i) { b[i] += l[i]; b[i + 4] += h[i]; }
}
uvec4 halves(float b[8]) {
    return uvec4(packHalf2x16(vec2(b[0], b[1])), packHalf2x16(vec2(b[2], b[3])), packHalf2x16(vec2(b[4], b[5])), packHalf2x16(vec2(b[6], b[7])));
}
void from_halves(uvec4 h, out float b[8]) {
    for (int i = 0; i < 4; ++i) { vec2 t = unpackHalf2x16(h[i]); b[2 * i] = t.x; b[2 * i + 1] = t.y; }
}

// ---- the room's tables
struct Material { uint flags, test; int picture; uint wrap; float limit, alpha, glow; uint throws; };
Material material(uint m) {
    m = min(m, B.many.z - 1u);
    uvec4 a = Numbers(B.materials).v[2u * m];
    uvec4 more = Numbers(B.materials).v[2u * m + 1u];
    vec4 b = uintBitsToFloat(more);
    return Material(a.x, a.y, int(a.z), a.w, b.x, b.y, b.z, more.w);
}
struct Face { vec3 p[3], n[3]; vec2 u[3]; vec4 c[3]; uint material; };
uvec4 corners(uint t) {
    uvec4 q = Numbers(B.triangles).v[min(t, B.many.x - 1u)];
    return uvec4(min(q.xyz, uvec3(B.many.y - 1u)), q.w);
}
Face face(uint t) {
    uvec4 q = corners(t);
    Face f;
    Rows v = Rows(B.vertices);
    for (int k = 0; k < 3; ++k) {
        vec4 a = v.v[q[k] * 3u], b = v.v[q[k] * 3u + 1u];
        f.p[k] = a.xyz;
        f.n[k] = b.xyz;
        f.u[k] = vec2(a.w, b.w);
        f.c[k] = v.v[q[k] * 3u + 2u];
    }
    f.material = q.w;
    return f;
}
vec4 picture(Material m, vec2 uv, float level) {
    if (m.picture < 0) return vec4(1.0);
    return textureLod(sampler2D(pictures[nonuniformEXT(min(uint(m.picture), PICTURES - 1u))], samplers[nonuniformEXT(min(m.wrap, 8u))]), uv, level);
}

// ---- lamps
// What lamp i sends to p, the way there and how far (square on: its share of a surface's light).
vec3 lamp_light(uint i, vec3 p, out vec3 way, out float far) {
    Rows l = Rows(B.lamps);
    uint at = min(i, B.many.w - 1u) * 10u;
    vec4 q = l.v[at], d = l.v[at + 1u];
    way = q.xyz - p;
    float squared = max(dot(way, way), 1e-3);
    far = sqrt(squared);
    way /= far;
    float a = -dot(way, d.xyz);
    vec3 e = vec3(0.0);
    for (uint k = 0u; k < min(uint(d.w), 4u); ++k) {
        vec2 c = l.v[at + 2u + k].xy;
        if (a <= c.y) continue;
        float w = clamp((a - c.y) / max(1e-4, c.x - c.y), 0.0, 1.0);
        e += l.v[at + 6u + k].xyz * (w * w * (3.0 - 2.0 * w));
    }
    return e * (1e6 / max(squared, 1e5) / 3.14159);
}
vec3 in_ball() {
    float z = 1.0 - 2.0 * any(), s = sqrt(max(0.0, 1.0 - z * z)), f = 6.2831853 * any();
    return vec3(s * cos(f), z, s * sin(f)) * pow(any(), 1.0 / 3.0);
}
// A place in it: in its ball, or in that of the first one's bulb k.
vec3 lamp_place(uint i, uint k) {
    vec4 q = i == 0u ? Rows(B.bulbs).v[k % max(B.more.y, 1u)] : Rows(B.lamps).v[min(i, B.many.w - 1u) * 10u];
    return q.xyz + in_ball() * q.w;
}
const float HOUSING = 150.0; // (mm before a lamp's middle: what is nearer is the lamp itself)

// ---- rays
bool fit(vec3 o, vec3 d, float far) {
    return far > 0.002 && far < 1e9 && dot(o, o) < 1e16 && dot(d, d) > 0.5 && dot(d, d) < 2.0;
}
uint triangle_of(uint instance, uint geometry, uint primitive) {
    return min(B.first[(min(instance, 1u) << 1) + min(geometry, 1u)] + primitive, B.many.x - 1u);
}
bool there(uint test, float limit, float a) { // the title's alpha test: 7 none
    return test == 4u ? a > limit : test == 6u ? a >= limit : test == 1u ? a < limit : test == 3u ? a <= limit : true;
}
float alpha_at(uint t, vec2 b, out Material m) {
    uvec4 q = corners(t);
    m = material(q.w);
    Rows v = Rows(B.vertices);
    vec3 w = vec3(1.0 - b.x - b.y, b);
    vec2 uv = vec2(0.0);
    float a = 0.0;
    for (int k = 0; k < 3; ++k) {
        uv += w[k] * vec2(v.v[q[k] * 3u].w, v.v[q[k] * 3u + 1u].w);
        a += w[k] * v.v[q[k] * 3u + 2u].w;
    }
    a *= picture(m, uv, 0.0).w;
    return m.alpha > 0.0 ? a * m.alpha : a;
}
// Outdoors a blended sheet right over the ground is a path or some grass laid on it, and shades nothing there.
bool layer(Material m, float at) { return B.night.w != 0.0 && (m.flags & BLENDED) != 0u && at < 600.0; }
// What the place a ray starts from does not count as in its way: from an
// awning its own other sheet, a hand off; from ground right under a lid (a
// model the title may hide) that lid, all of its model, for the title hides
// whole models: not the others, which still stand there then.
bool on_cloth = false, uncovered = false;
uvec4 lids_over = uvec4(0u); // the models of the lids over it (Material's flags, from LID_OF on), 0 none
const float SHEETS = 400.0, UNDER = 3000.0, AGAINST = 1000.0, IN_CORNER = 5000.0; // mm
bool skipped_here(Material m, float at) { return (on_cloth && (m.flags & CLOTH) != 0u && at < SHEETS) || (uncovered && (m.flags & LID) != 0u && any(equal(lids_over, uvec4(m.flags >> LID_OF)))); }
// The body that rides past the other (RoomLight::Ride): a ray asks the one it
// starts from, then the other, as it stands at some moment of the ride. (From
// the riding one only where it meets nothing of its own: what stands still is
// past any place of it so soon that its shade there does not count.)
bool parked(vec3 p) { return B.ride.x > 0.0 && p.y < B.ride.y * 0.5; }
vec3 across(vec3 o) {
    float s = B.ride.y + any() * B.ride.x;
    return vec3(0.0, parked(o) ? -s : s, 0.0);
}
// How much light comes along a ray.
float passes_here(vec3 o, vec3 d, float far) {
    if (!fit(o, d, far)) return 1.0;
    float left = 1.0;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, room, gl_RayFlagsTerminateOnFirstHitEXT, LAMPS_ALONE, o, 0.001, d, far);
    for (int i = 0; i < 256 && rayQueryProceedEXT(q); ++i) {
        Material m;
        float a = alpha_at(triangle_of(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false), rayQueryGetIntersectionGeometryIndexEXT(q, false), rayQueryGetIntersectionPrimitiveIndexEXT(q, false)),
                           rayQueryGetIntersectionBarycentricsEXT(q, false), m);
        if (!there(m.test, m.limit, a) || layer(m, rayQueryGetIntersectionTEXT(q, false)) || skipped_here(m, rayQueryGetIntersectionTEXT(q, false))) continue;
        if ((m.flags & BLENDED) != 0u) left *= 1.0 - a;
        else rayQueryConfirmIntersectionEXT(q);
        if (left < 0.02) return 0.0;
    }
    return rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT ? 0.0 : left;
}
float passes(vec3 o, vec3 d, float far) {
    float left = passes_here(o, d, far);
    return left > 0.0 && B.ride.x > 0.0 && !parked(o) ? left * passes_here(o + across(o), d, far) : left;
}
bool meets_here(vec3 o, vec3 d, float far, uint which, out uint t, out vec2 b, out float at) {
    t = 0u;
    b = vec2(0.0);
    at = 0.0;
    if (!fit(o, d, far)) return false;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, room, 0u, which, o, 0.001, d, far);
    for (int i = 0; i < 512 && rayQueryProceedEXT(q); ++i) {
        Material m;
        float a = alpha_at(triangle_of(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false), rayQueryGetIntersectionGeometryIndexEXT(q, false), rayQueryGetIntersectionPrimitiveIndexEXT(q, false)),
                           rayQueryGetIntersectionBarycentricsEXT(q, false), m);
        if (there(m.test, m.limit, a) && !layer(m, rayQueryGetIntersectionTEXT(q, false)) && !skipped_here(m, rayQueryGetIntersectionTEXT(q, false)) && ((m.flags & BLENDED) == 0u || a > ((m.flags & HOLE) != 0u ? any() : 0.5))) rayQueryConfirmIntersectionEXT(q);
    }
    if (rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    t = triangle_of(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true), rayQueryGetIntersectionGeometryIndexEXT(q, true), rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
    b = rayQueryGetIntersectionBarycentricsEXT(q, true);
    at = rayQueryGetIntersectionTEXT(q, true);
    return true;
}
bool meets(vec3 o, vec3 d, float far, uint which, out uint t, out vec2 b, out float at) {
    bool met = meets_here(o, d, far, which, t, b, at);
    if (B.ride.x <= 0.0 || (met && parked(o))) return met;
    uint u;
    vec2 c;
    float there;
    if (!meets_here(o + across(o), d, met ? at : far, which, u, c, there)) return met;
    t = u;
    b = c;
    at = there;
    return true;
}
// Light of the riding lamps on what stands still, evened out over the ride: a
// few of them, each at some moment. The way it comes from, and how much.
vec3 riding_light(uint j, uint n, vec3 o, out vec3 way) {
    uint first = uint(B.ride.z), all = uint(B.ride.w);
    way = vec3(0.0, 1.0, 0.0);
    if (all == 0u) return vec3(0.0);
    uint l = first + min(uint((float(j) + any()) / float(n) * float(all)), all - 1u);
    vec3 from = o + across(o), to;
    float far;
    vec3 e = lamp_light(l, from, to, far);
    vec3 d = lamp_place(l, j) - from;
    far = max(length(d), 1e-3);
    way = d / far;
    if (most(e) * float(all) < 1e-5) return vec3(0.0);
    return e * (float(all) * passes_here(o, way, far - HOUSING) * passes_here(from, way, far - HOUSING));
}
// A sheet whose back the camera skips (a curtain) must not keep the light off
// the same mesh's sheet behind it: how far a ray goes on past such ones.
float past_sheets(vec3 o, vec3 d, uint own, float far) {
    if ((material(own).flags & CURTAIN) == 0u) return 0.0;
    float s = 0.0;
    for (int i = 0; i < 3; ++i) {
        uint t;
        vec2 b;
        float at, l = min(400.0, far - s - 1.0);
        if (l < 1.0 || !meets_here(o + d * s, d, l, LAMPS_ALONE, t, b, at)) break;
        uvec4 q = corners(t);
        if (q.w != own) break;
        Rows v = Rows(B.vertices);
        vec3 p = v.v[q.x * 3u].xyz;
        if (dot(cross(v.v[q.y * 3u].xyz - p, v.v[q.z * 3u].xyz - p), d) >= 0.0) break;
        s += at + 0.5;
    }
    return s;
}

// Whose lids stand along a way (`own`: not these).
void find_lids(vec3 o, vec3 d, float far, uint own) {
    if (!fit(o, d, far)) return;
    rayQueryEXT q;
    rayQueryInitializeEXT(q, room, 0u, LAMPS_ALONE, o, 0.001, d, far);
    for (int i = 0; i < 256 && rayQueryProceedEXT(q); ++i) {
        Material m;
        float a = alpha_at(triangle_of(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false), rayQueryGetIntersectionGeometryIndexEXT(q, false), rayQueryGetIntersectionPrimitiveIndexEXT(q, false)),
                           rayQueryGetIntersectionBarycentricsEXT(q, false), m);
        uvec4 its = uvec4(m.flags >> LID_OF);
        if ((m.flags & LID) == 0u || its.x == own || !there(m.test, m.limit, a) || any(equal(lids_over, its))) continue;
        lids_over = lids_over.x == 0u ? uvec4(its.x, lids_over.yzw) : lids_over.y == 0u ? uvec4(lids_over.x, its.x, lids_over.zw) : lids_over.z == 0u ? uvec4(lids_over.xy, its.x, lids_over.w) : lids_over.w == 0u ? uvec4(lids_over.xyz, its.x) : lids_over;
    }
}
// A wall the title may hide, where another such wall stands against it: hidden
// there as long as both stand, and in the middle of the picture when the other
// one is taken away. It lies inside the other then: a ray out of it meets that
// one's back first, for a wall itself close by, for a part that is never hidden
// as deep as a corner is thick. (Up to four, one round another.)
uint inside_of(uint own, vec3 o, vec3 d, float far) { // (its lid's number, 0 none)
    uint t;
    vec2 b;
    float at;
    if (!meets(o, d, far, LAMPS_ALONE, t, b, at)) return 0u;
    uvec4 q = corners(t);
    uint m = material(q.w).flags;
    Rows v = Rows(B.vertices);
    vec3 p = v.v[q.x * 3u].xyz;
    return (m & LID) == 0u || m >> LID_OF == material(own).flags >> LID_OF || dot(cross(v.v[q.y * 3u].xyz - p, v.v[q.z * 3u].xyz - p), d) <= 0.0 ? 0u : m >> LID_OF;
}
void find_walls(uint own, vec3 o, vec3 d, float far) {
    for (int i = 0; i < 4; ++i) {
        uint lid = inside_of(own, o, d, far);
        if (lid == 0u) return;
        lids_over[i] = lid;
        uncovered = true;
    }
}
// (For all the rays from a place on such a surface.)
void starts_on(uint own, vec3 p, vec3 flat_one) {
    uint what = material(own).flags, lid = (what & WALL) != 0u ? what >> LID_OF : 0u;
    on_cloth = (what & CLOTH) != 0u;
    uncovered = false;
    if ((what & UNDER_LID) == 0u) return;
    bool side = abs(flat_one.y) < 0.5; // (of a hole under a lid: it looks into the hole, which may have a lid below as well)
    vec3 o = p + 2.0 * flat_one, up = side ? vec3(0.0, 1.0, 0.0) : flat_one;
    if (side) {
        lids_over = uvec4(0u);
        // (What is never hidden itself: only where that one is round it on top as well, not at the back of a thin wall.)
        if (lid != 0u || inside_of(own, o, up, IN_CORNER) != 0u) find_walls(own, o, flat_one, lid != 0u ? AGAINST : IN_CORNER);
        if (uncovered || lid != 0u) return;
    }
    if (passes_here(o, up, UNDER) > 0.5) return;
    lids_over = uvec4(0u);
    find_lids(o, up, UNDER, lid);
    if (side) find_lids(o, -up, UNDER, lid);
    uncovered = true;
    uncovered = passes_here(o, up, UNDER) > 0.5;
}

// ---- the points on the triangles
struct Grid { uint first; uvec2 steps; uint start, before; };
Grid grid_of(uint t) {
    uvec4 g = Numbers(B.grids).v[min(t, B.many.x - 1u)];
    return Grid(g.x, uvec2(g.y & 0xFFFFu, g.y >> 16), g.z, g.w);
}
uint lamp_number(uvec2 l, int k) { return (l[k >> 2] >> (8 * (k & 3))) & 255u; }
struct Point { uint triangle; vec3 p, n, flat_one; Grid grid; uint material; };
Point point(uint i) {
    Point o;
    o.triangle = min(Words(B.owners).v[min(i, B.more.x - 1u)], B.many.x - 1u);
    Grid g = grid_of(o.triangle);
    o.grid = g;
    uint k = i - g.first, face_points = (g.steps.x + 1u) * (g.steps.y + 1u);
    bool back = k >= face_points;
    if (back) k -= face_points;
    vec2 steps = vec2(max(g.steps, uvec2(1u)));
    vec2 f = clamp(vec2(k % (g.steps.x + 1u), k / (g.steps.x + 1u)), vec2(0.12), steps - 0.12) / steps;
    float s = f.x + f.y, end = 1.0 - 0.1 / max(steps.x, steps.y);
    if (s > end) f *= end / s;
    uint c = g.start & 3u;
    vec3 w = c == 0u ? vec3(1.0 - f.x - f.y, f) : c == 1u ? vec3(f.y, 1.0 - f.x - f.y, f.x) : vec3(f, 1.0 - f.x - f.y);
    Face t = face(o.triangle);
    o.material = t.material;
    o.p = t.p[0] * w.x + t.p[1] * w.y + t.p[2] * w.z;
    o.flat_one = unit(cross(t.p[1] - t.p[0], t.p[2] - t.p[0]));
    vec3 n = t.n[0] * w.x + t.n[1] * w.y + t.n[2] * w.z;
    o.n = dot(n, n) < 1e-6 ? o.flat_one : unit(n);
    if (dot(o.flat_one, o.n) < 0.0) o.flat_one = -o.flat_one;
    if ((material(o.material).flags & BED) != 0u) o.flat_one = o.n; // (light gets to it from all over the ground it stands for)
    if (back) { o.flat_one = -o.flat_one; o.n = -o.n; }
    return o;
}
// The four points round a place of a triangle.
struct Four { uint i[4]; vec4 w; };
Four four(Grid g, vec2 b, bool back) {
    vec3 w = vec3(1.0 - b.x - b.y, b);
    uint c = g.start & 3u;
    vec2 at = (c == 0u ? w.yz : c == 1u ? w.zx : w.xy) * vec2(g.steps);
    uvec2 a = min(uvec2(max(at, vec2(0.0))), max(g.steps, uvec2(1u)) - 1u);
    vec2 f = clamp(at - vec2(a), vec2(0.0), vec2(1.0));
    uint row = g.steps.x + 1u, first = g.first + (back && (g.start & 4u) != 0u ? row * (g.steps.y + 1u) : 0u), last = B.more.x - 1u;
    Four o;
    o.i[0] = min(first + a.y * row + a.x, last);
    o.i[1] = min(o.i[0] + 1u, last);
    o.i[2] = min(o.i[0] + row, last);
    o.i[3] = min(o.i[2] + 1u, last);
    o.w = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    return o;
}

// The light at a place of triangle t, as far as it is known by now.
vec3 light_on(uint t, Four p, vec3 n, vec3 at_room) {
    vec3 e = vec3(0.0);
    vec4 low = vec4(0.0), high = vec4(0.0);
    for (int i = 0; i < 4; ++i) {
        e += colour(Words(B.now).v[p.i[i]]) * p.w[i];
        low += unpackUnorm4x8(Words(B.seen[0]).v[p.i[i]]) * p.w[i];
        high += unpackUnorm4x8(Words(B.seen[1]).v[p.i[i]]) * p.w[i];
    }
    uvec2 listed = Pairs(B.listed).v[min(t, B.many.x - 1u)];
    for (int k = 0; k < 8; ++k) {
        uint l = lamp_number(listed, k);
        if (l == 255u) break;
        float v = k < 4 ? low[k] : high[k - 4];
        if (v <= 0.002) continue;
        vec3 way;
        float far;
        vec3 q = lamp_light(l, at_room, way, far);
        e += q * (max(0.0, dot(n, way)) * v);
    }
    return e;
}
const float THROUGH = 0.7, THROUGH_CLOTH = 0.3; // (as latte/traced_light.cpp's kTlThrough, kTlThroughCloth)

// What comes along a ray from what it meets: light, and each burst's share.
// `first`: only from what shines by itself. `behind`: it met the back of
// something whose back is not drawn.
void bring(vec3 o, vec3 d, bool first, bool bursts, out vec3 light, inout float burst[8], float share, out bool behind, bool skipped) {
    behind = false;
    light = vec3(0.0);
    uint t;
    vec2 b;
    float at;
    if (!meets(o, d, 1e7, ALL, t, b, at)) {
        if (d.y > 0.0) light = B.sky.xyz;
        return;
    }
    Face f = face(t);
    Material m = material(f.material);
    if ((m.flags & CLEAR) != 0u) { // (clear water: what is on the other side)
        o += d * (at + 1.0);
        if (!meets(o, d, 1e7, ALL, t, b, at)) {
            if (d.y > 0.0) light = B.sky.xyz;
            return;
        }
        f = face(t);
        m = material(f.material);
    }
    vec3 w = vec3(1.0 - b.x - b.y, b);
    if ((m.flags & SKY) != 0u) {
        light = B.night.xyz;
        if (B.night.w != 0.0) {
            vec3 k = picture(m, f.u[0] * w.x + f.u[1] * w.y + f.u[2] * w.z, 1.0).xyz * (f.c[0].xyz * w.x + f.c[1].xyz * w.y + f.c[2].xyz * w.z);
            light *= B.night.w < 1.0 ? mix(vec3(bright(k)), k, B.night.w) : k;
        }
        return;
    }
    vec3 there = B.ride.x > 0.0 ? f.p[0] * w.x + f.p[1] * w.y + f.p[2] * w.z : o + d * at; // (in its own body)
    vec3 c = picture(m, f.u[0] * w.x + f.u[1] * w.y + f.u[2] * w.z, 1.0).xyz;
    vec3 n = f.n[0] * w.x + f.n[1] * w.y + f.n[2] * w.z, flat_one = unit(cross(f.p[1] - f.p[0], f.p[2] - f.p[0]));
    if (dot(flat_one, n) < 0.0) flat_one = -flat_one;
    bool back = dot(flat_one, d) > 0.0;
    behind = back && (m.flags & (BACKS_HIDDEN | THIN)) == BACKS_HIDDEN; // (behind a leaf is no inside)
    if (skipped && behind) return; // (past a curtain, into something closed)
    // What shines in a colour that changes: its light is a burst's.
    bool pulses = (m.flags & (PULSES | LID)) == PULSES;
    float pulse = 0.0;
    if ((m.flags & SHINES) != 0u && !pulses) { light = m.throws != 0u ? colour(m.throws) : c * m.glow; return; }
    bool shines = false;
    if ((m.flags & LAMP_PART) != 0u) {
        vec3 k = f.c[0].xyz * w.x + f.c[1].xyz * w.y + f.c[2].xyz * w.z;
        float q = clamp((most(k) - 0.9) / 0.5, 0.0, 1.0);
        q = q * q * (3.0 - 2.0 * q);
        if (pulses) pulse = q;
        else if (q > 0.0) { light = m.throws != 0u ? colour(m.throws) * q : c * k * (m.glow * q); shines = true; }
    }
    // (What shines through something the lamps light as all else: a pane over a lit panel, a screen.)
    if (pulses) {
        if ((m.flags & LAMP_PART) == 0u) pulse = 1.0;
        if (bursts) burst[(m.flags >> 28) & 7u] += pulse * colour(m.throws).x * share;
        shines = pulse > 0.0 && (m.flags & (LAMP_PART | SHINES)) != 0u;
    }
    vec3 own = !pulses && !shines && (m.flags & LAMP_PART) == 0u && m.throws != 0u ? colour(m.throws) : vec3(0.0);
    if (first) { light += own; return; }
    Grid g = grid_of(t);
    if (g.steps.x == 0u) { light += own; return; }
    if ((m.flags & PAINTED) != 0u) {
        vec3 k = f.c[0].xyz * w.x + f.c[1].xyz * w.y + f.c[2].xyz * w.z;
        c *= (m.flags & WATER) != 0u ? k : k / max(most(k), 1e-3); // (dark water: its darkness is its own)
    }
    vec3 thrown = min(pow(max(c, vec3(0.0)), vec3(B.burst_middle.w)), vec3(0.85));
    Four p = four(g, b, back);
    if (bursts) {
        float k = bright(thrown) * share;
        for (int i = 0; i < 4; ++i) add_bursts(Pairs(B.burst_now).v[p.i[i]], k * p.w[i], burst);
    }
    if (shines) return;
    n = unit(n);
    if (back) n = -n;
    vec3 e = light_on(t, p, n, there);
    if ((m.flags & (CLOTH | THIN)) != 0u) e += ((m.flags & THIN) != 0u ? THROUGH : THROUGH_CLOTH) * light_on(t, four(g, b, !back), -n, there);
    e *= thrown;
    float q = most(e);
    light = (q > 6.0 ? e * (6.0 / q) : e) + own;
}
// Sample j of n of a burst from o: the way, how far, and what it gives square on.
float burst_light(uint b, uint j, uint n, vec3 o, out vec3 way, out float far) {
    uint k = min(uint((float(j) + any()) / float(n) * BURST_PLACES), uint(BURST_PLACES) - 1u);
    vec4 q = Rows(B.burst_places).v[min(b, 7u) * uint(BURST_PLACES) + k];
    if (q.w < 0.0) { // (faces: bring())
        way = vec3(0.0, 1.0, 0.0);
        far = 1.0;
        return 0.0;
    }
    vec3 m = q.xyz - B.burst_middle.xyz;
    way = q.xyz - o;
    far = max(length(way), 1.0);
    way /= far;
    return (q.w > 0.0 ? q.w * q.w : dot(m, m)) / (far * far);
}
vec3 air_place(uint c) {
    uvec3 n = B.air_count.xyz;
    return B.air_at.xyz + vec3(c % n.x, (c / n.x) % n.y, c / (n.x * n.y)) * B.air_step.xyz;
}
// The nine numbers of light from all around.
void waves(vec3 n, out float y[9]) {
    y[0] = 0.282095;
    y[1] = 0.488603 * n.y; y[2] = 0.488603 * n.z; y[3] = 0.488603 * n.x;
    y[4] = 1.092548 * n.x * n.y; y[5] = 1.092548 * n.y * n.z; y[6] = 0.315392 * (3.0 * n.z * n.z - 1.0);
    y[7] = 1.092548 * n.x * n.z; y[8] = 0.546274 * (n.x * n.x - n.y * n.y);
}
)";

// How much each lamp gives to each triangle, roughly: which it keeps.
constexpr std::string_view kReached = R"(
layout(local_size_x = 64) in;
void main() {
    if (gl_GlobalInvocationID.x >= job.count) return;
    uint i = job.first + gl_GlobalInvocationID.x, t = i / B.many.w, l = i % B.many.w;
    Grid g = grid_of(t);
    if (t >= B.many.x) return;
    if (g.steps.x == 0u) { Shares(B.reached).v[i] = 0.0; return; }
    seed = mixed(i);
    Face f = face(t);
    if (parked(f.p[0]) != parked(Rows(B.lamps).v[l * 10u].xyz)) { Shares(B.reached).v[i] = 0.0; return; }
    vec3 flat_one = unit(cross(f.p[1] - f.p[0], f.p[2] - f.p[0]));
    if (dot(flat_one, f.n[0] + f.n[1] + f.n[2]) < 0.0) flat_one = -flat_one;
    uint n = min(job.rays, (g.steps.x + 1u) * (g.steps.y + 1u));
    float s = 0.0;
    for (uint j = 0u; j < n; ++j) {
        float u = sqrt(any()), v = any();
        vec3 w = vec3(1.0 - u, u * (1.0 - v), u * v), p = f.p[0] * w.x + f.p[1] * w.y + f.p[2] * w.z, d;
        float far;
        vec3 e = lamp_light(l, p, d, far);
        float c = dot(flat_one, d);
        vec3 o = p + flat_one * (c > 0.0 ? 2.0 : -2.0);
        starts_on(f.material, p, flat_one * (c > 0.0 ? 1.0 : -1.0));
        if ((g.start & 4u) != 0u) c = abs(c);
        if (c <= 0.0 || most(e) <= (B.ride.x > 0.0 ? 5e-4 : 0.0)) continue; // (a house as high has hundreds of lamps, next to none of which reach here)
        d = lamp_place(l, j) - o;
        far = max(length(d), 1e-3);
        d /= far;
        float on = past_sheets(o, d, f.material, far - HOUSING);
        s += bright(e) * c * passes(o + d * on, d, far - HOUSING - on);
    }
    Shares(B.reached).v[i] = s / float(max(n, 1u));
}
)";

// What each point sees of its lamps; the others' light. (Points of a triangle
// that kept its grid take what was found before.)
constexpr std::string_view kSeen = R"(
layout(local_size_x = 64) in;
float share(uint l, uint n, vec3 o, vec3 flat_one, uint own) {
    float v = 0.0;
    for (uint j = 0u; j < n; ++j) {
        vec3 d = lamp_place(l, j) - o;
        float far = max(length(d), 1e-3);
        d /= far;
        if (dot(d, flat_one) <= 0.0) continue;
        float on = past_sheets(o, d, own, far - HOUSING);
        v += passes(o + d * on, d, far - HOUSING - on);
    }
    return v / float(n);
}
void main() {
    uint i = job.first + gl_GlobalInvocationID.x;
    if (gl_GlobalInvocationID.x >= job.count || i >= B.more.x) return;
    uint own = min(Words(B.owners).v[i], B.many.x - 1u);
    Grid g = grid_of(own);
    if (g.before != ~0u && B.more.w != 0u) {
        uint k = min(g.before + (i - g.first), B.more.w - 1u);
        Words(B.others).v[i] = Words(B.before[0]).v[k];
        Words(B.seen[0]).v[i] = Words(B.before[1]).v[k];
        Words(B.seen[1]).v[i] = Words(B.before[2]).v[k];
        return;
    }
    Point p = point(i);
    seed = mixed(i * 3u + 1u);
    vec4 low = vec4(0.0), high = vec4(0.0);
    vec3 o = p.p + p.flat_one * 2.0, rest = vec3(0.0), d;
    starts_on(p.material, p.p, p.flat_one);
    float far;
    uvec2 listed = Pairs(B.listed).v[own];
    for (int k = 0; k < 8; ++k) {
        uint l = lamp_number(listed, k);
        if (l == 255u) break;
        lamp_light(l, p.p, d, far);
        if (dot(p.flat_one, d) < -0.2) continue;
        float v = share(l, l == 0u ? 16u : job.rays, o, p.flat_one, p.material);
        if (k < 4) low[k] = v;
        else high[k - 4] = v;
    }
    if ((g.start & 8u) != 0u) {
        for (uint l = 0u; l < B.many.w; ++l) {
            if (Shares(B.reached).v[own * B.many.w + l] <= 0.0) continue; // (none, or listed)
            vec3 e = lamp_light(l, p.p, d, far);
            float c = dot(p.n, d);
            if (c <= 0.0 || most(e) <= 0.0 || dot(p.flat_one, d) < -0.2) continue;
            rest += e * (c * share(l, l == 0u ? 16u : job.rays, o, p.flat_one, p.material));
        }
    }
    const uint RIDING = 128u;
    for (uint j = 0u; j < RIDING && B.ride.w > 0.0 && !parked(p.p); ++j) {
        vec3 e = riding_light(j, RIDING, o, d);
        if (dot(d, p.flat_one) > 0.0) rest += e * (max(0.0, dot(p.n, d)) / float(RIDING));
    }
    Words(B.others).v[i] = packed(rest);
    Words(B.seen[0]).v[i] = packUnorm4x8(low);
    Words(B.seen[1]).v[i] = packUnorm4x8(high);
}
)";

// Each burst's own light at each point (for a light of 1 in the middle of the fight).
constexpr std::string_view kBursts = R"(
layout(local_size_x = 64) in;
void main() {
    uint i = job.first + gl_GlobalInvocationID.x;
    if (gl_GlobalInvocationID.x >= job.count || i >= B.more.x) return;
    Point p = point(i);
    seed = mixed(i * 11u);
    vec3 o = p.p + p.flat_one * 2.0;
    float all[8];
    for (uint b = 0u; b < 8u; ++b) {
        float s = 0.0;
        for (uint j = 0u; b < B.more.z && j < job.rays; ++j) {
            vec3 d;
            float far, e = burst_light(b, j, job.rays, o, d, far), c = dot(p.n, d);
            if (c <= 0.0 || dot(p.flat_one, d) <= 0.0) continue;
            float on = past_sheets(o, d, p.material, far - HOUSING);
            s += e * c * passes(o + d * on, d, far - HOUSING - on);
        }
        all[b] = s / float(job.rays);
    }
    Numbers(B.burst_direct).v[i] = halves(all);
    Pairs(B.burst_now).v[i] = packed_bursts(all);
}
)";

// The light thrown on: `rays` ways from each point; turn 0 only from what
// shines by itself, then with what the turn before found. One way serves the
// room's light and all bursts.
constexpr std::string_view kThrown = R"(
const float MORE_RAYS = 16.0, MORE_NEAR = 12000.0; // mm
layout(local_size_x = 64) in;
void main() {
    uint i = job.first + gl_GlobalInvocationID.x;
    if (gl_GlobalInvocationID.x >= job.count || i >= B.more.x) return;
    Point p = point(i);
    seed = mixed(i * 5u + job.turn * 77777u);
    starts_on(p.material, p.p, p.flat_one);
    // (A small triangle has too few points to even its grain out.)
    uint n = job.rays * (p.grid.steps.x * p.grid.steps.y <= 4u ? 4u : 1u), behind_ones = 0u;
    // (Where the sky comes in through a gap alone, few ways find it: the darker the turn before left a place against the sky, the
    // more it takes, round the fight. Not by what this turn's own ways find: that would make it darker than it is. A place without any light: none.)
    if (B.night.w != 0.0 && job.turn == LAST_TURN && distance(p.p, B.burst_middle.xyz) < MORE_NEAR) {
        float before = bright(colour(Words(B.now).v[i])), open = bright(B.sky.xyz);
        if (before > 1e-6) n = uint(float(n) * clamp(0.1 * open / before, 1.0, MORE_RAYS));
    }
    bool bursts = B.more.z != 0u && job.turn != 0u;
    float share = 1.0 / float(n), burst[8];
    from_halves(bursts ? Numbers(B.burst_direct).v[i] : uvec4(0u), burst);
    vec3 s = vec3(0.0), o = p.p + p.flat_one * 2.0, across = unit(cross(p.n, abs(p.n.x) > 0.5 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    vec3 along = cross(p.n, across);
    float turn = any(), high = any();
    for (uint j = 0u; j < n; ++j) {
        float a = 6.2831853 * fract(turn + float(j) * 0.7548777), v = fract(high + (float(j) + 0.5) * share), r = sqrt(v);
        vec3 d = normalize(across * (r * cos(a)) + along * (r * sin(a)) + p.n * sqrt(max(0.0, 1.0 - v))), e;
        if (dot(d, p.flat_one) <= 0.0) continue;
        bool behind;
        float on = past_sheets(o, d, p.material, 1e5);
        bring(o + d * on, d, job.turn == 0u, bursts, e, burst, share, behind, on > 0.0);
        s += e;
        if (behind) ++behind_ones;
    }
    bool inside = behind_ones * 2u > n;
    Words(B.next).v[i] = inside ? THICK : packed(s * share + colour(Words(B.others).v[i]));
    if (bursts) Numbers(B.burst_next).v[i] = halves(burst);
}
)";

// That evened out over the triangle's neighbouring points (single bright ones
// count less), and points inside something take their neighbours'.
constexpr std::string_view kEven = R"(
layout(local_size_x = 64) in;
void main() {
    uint i = job.first + gl_GlobalInvocationID.x;
    if (gl_GlobalInvocationID.x >= job.count || i >= B.more.x) return;
    Grid g = grid_of(Words(B.owners).v[i]);
    Words next = Words(B.next);
    Numbers bursts_next = Numbers(B.burst_next);
    bool bursts = B.more.z != 0u && job.turn != 0u;
    ivec2 n = ivec2(g.steps) + 1;
    int k = int(i - g.first), all = n.x * n.y, first = int(g.first);
    if (k >= all) { k -= all; first += all; }
    ivec2 at = ivec2(k % n.x, k / n.x);
    uint own = next.v[i];
    bool inside = own == THICK;
    vec3 c = inside ? vec3(0.0) : colour(own), s = vec3(0.0);
    float w = 0.0, burst[8], sums[8], weights[8];
    from_halves(bursts && !inside ? bursts_next.v[i] : uvec4(0u), burst);
    for (int b = 0; b < 8; ++b) { sums[b] = 0.0; weights[b] = 0.0; }
    int last = int(B.more.x) - 1;
    if (inside) {
        for (int r = 1; r <= 4 && w == 0.0; ++r) {
            for (int y = max(-r, -at.y); y <= min(r, n.y - 1 - at.y); ++y) {
                for (int x = max(-r, -at.x); x <= min(r, n.x - 1 - at.x); ++x) {
                    int j = min(first + (at.y + y) * n.x + at.x + x, last);
                    uint e = next.v[j];
                    if (e == THICK) continue;
                    s += colour(e);
                    ++w;
                    if (!bursts) continue;
                    float o[8];
                    from_halves(bursts_next.v[j], o);
                    for (int b = 0; b < 8; ++b) { sums[b] += o[b]; ++weights[b]; }
                }
            }
        }
    } else {
        int r = int(job.rays);
        float wide = -2.0 / float(r * r);
        for (int y = max(-r, -at.y); y <= min(r, n.y - 1 - at.y); ++y) {
            for (int x = max(-r, -at.x); x <= min(r, n.x - 1 - at.x); ++x) {
                ivec2 h = at + ivec2(x, y);
                if (h.x * (n.y - 1) + h.y * (n.x - 1) > (n.x - 1) * (n.y - 1)) continue;
                int j = min(first + h.y * n.x + h.x, last);
                uint e = next.v[j];
                if (e == THICK) continue;
                vec3 q = colour(e);
                float far = float(x * x + y * y), a = exp(wide * far) / (1.0 + most(q) * 4.0);
                s += q * a;
                w += a;
                if (!bursts || max(abs(x), abs(y)) > 2) continue;
                float o[8], z = exp(-0.5 * far);
                from_halves(bursts_next.v[j], o);
                for (int b = 0; b < 8; ++b) {
                    float a1 = z / (1.0 + o[b] * 4.0);
                    sums[b] += o[b] * a1;
                    weights[b] += a1;
                }
            }
        }
    }
    if (w > 0.0) c = s / w;
    Words(B.now).v[i] = packed(c);
    if (!bursts) return;
    for (int b = 0; b < 8; ++b) {
        if (weights[b] > 0.0) burst[b] = sums[b] / weights[b];
        if (job.turn == LAST_TURN) burst[b] *= B.burst_left[b >> 2][b & 3];
    }
    Pairs(B.burst_now).v[i] = packed_bursts(burst);
}
)";

// The share of each lamp that reaches each point of the air.
constexpr std::string_view kAirLamps = R"(
layout(local_size_x = 64) in;
void main() {
    if (gl_GlobalInvocationID.x >= job.count) return;
    uint i = job.first + gl_GlobalInvocationID.x, c = i / B.many.w, l = i % B.many.w;
    if (c >= B.air_count.w) return;
    seed = mixed(i);
    vec3 p = air_place(c), d;
    float far, v = 0.0;
    if (most(lamp_light(l, p, d, far)) > 0.0 && parked(p) == parked(Rows(B.lamps).v[l * 10u].xyz)) {
        for (uint j = 0u; j < job.rays; ++j) {
            d = lamp_place(l, j) - p;
            far = max(length(d), 1e-3);
            v += passes(p, d / far, far - HOUSING);
        }
    }
    Shares(B.reached).v[i] = v / float(job.rays);
}
)";

// The light from all around at the points of the air: 256 ways each, 64
// threads, and the bursts' own light, 32 ways a burst. A group is a point.
//
// Nine numbers cannot hold a place lit from one side alone (tall windows, a
// cave's mouth): on what faces away from there they say less than nothing, and
// a fighter had black patches with an edge. So the eight that tell one side
// from the other are made smaller together, just so far that a surface facing
// any of 64 ways has at least four fifths of what really falls on it. Where that is
// so already, nothing changes; the light as a whole stays the same.
constexpr std::string_view kAir = R"(
layout(local_size_x = 64) in;
shared uint light[256];
shared uvec2 rode[1024];
shared uint bad;
shared vec3 numbers[9];
shared uint least; // (a number from 0 to 1: its bits go up as it does)
void main() {
    uint c = min(job.first + gl_WorkGroupID.x, B.air_count.w - 1u), r = gl_LocalInvocationIndex;
    seed = mixed(c * 64u + r); // (a hole in the sky is met by chance)
    if (r == 0u) bad = 0u;
    barrier();
    vec3 p = air_place(c);
    float none[8];
    for (uint j = 0u; j < 4u; ++j) {
        float i = float(r + j * 64u) + 0.5, z = 1.0 - i / 128.0, f = i * 2.3999632 + float(c), s = sqrt(max(0.0, 1.0 - z * z));
        bool behind;
        vec3 e;
        bring(p, vec3(s * cos(f), z, s * sin(f)), false, false, e, none, 0.0, behind, false);
        if (B.ride.w > 0.0) { // (the riding lamps' light, with that from the way it comes from: put where the sum takes it for one of the 256)
            for (uint k = 0u; k < 4u; ++k) {
                vec3 to, q = riding_light((r + j * 64u) * 4u + k, 1024u, p, to);
                rode[(r + j * 64u) * 4u + k] = uvec2(packed(q), packSnorm4x8(vec4(to, 0.0)));
            }
        }
        light[r + j * 64u] = packed(e);
        if (behind) atomicAdd(bad, 1u);
    }
    if (r == 0u) least = floatBitsToUint(1.0);
    barrier();
    vec3 sum = vec3(0.0);
    float y[9];
    for (uint k = 0u; r < 9u && k < 256u; ++k) {
        float i = float(k) + 0.5, z = 1.0 - i / 128.0, f = i * 2.3999632 + float(c), s = sqrt(max(0.0, 1.0 - z * z));
        waves(vec3(s * cos(f), z, s * sin(f)), y);
        sum += colour(light[k]) * (y[r] * (12.56637 / 256.0));
    }
    for (uint k = 0u; k < 1024u && B.ride.w > 0.0; ++k) {
        waves(unit(unpackSnorm4x8(rode[k].y).xyz), y);
        sum += colour(rode[k].x) * (y[r] * (3.14159 / 1024.0));
    }
    // What falls on a surface that faces `n`, one way a thread.
    float up = 1.0 - (float(r) + 0.5) / 32.0, round = (float(r) + 0.5) * 2.3999632, wide = sqrt(max(0.0, 1.0 - up * up));
    vec3 n = vec3(wide * cos(round), up, wide * sin(round)), there = vec3(0.0);
    for (uint k = 0u; k < 256u; ++k) {
        float i = float(k) + 0.5, z = 1.0 - i / 128.0, f = i * 2.3999632 + float(c), s = sqrt(max(0.0, 1.0 - z * z));
        there += colour(light[k]) * (max(0.0, dot(vec3(s * cos(f), z, s * sin(f)), n)) * (4.0 / 256.0));
    }
    for (uint k = 0u; k < 1024u && B.ride.w > 0.0; ++k) there += colour(rode[k].x) * (max(0.0, dot(unit(unpackSnorm4x8(rode[k].y).xyz), n)) / 1024.0);
    // (What the lists of the cells round it leave out.)
    for (uint l = 0u; l < B.many.w; ++l) {
        if (Shares(B.reached).v[c * B.many.w + l] <= 0.0) continue;
        vec3 d;
        float far;
        vec3 e = lamp_light(l, p, d, far) * Shares(B.reached).v[c * B.many.w + l];
        there += e * max(0.0, dot(d, n));
        waves(d, y);
        if (r < 9u) sum += e * (y[r] * 3.14159);
    }
    if (r < 9u) numbers[r] = sum;
    barrier();
    waves(n, y);
    vec3 even = numbers[0] * y[0], side = vec3(0.0);
    for (int k = 1; k < 9; ++k) side += numbers[k] * (y[k] * (k < 4 ? 0.6666667 : 0.25));
    float w = 1.0;
    for (int k = 0; k < 3; ++k) {
        if (side[k] < 0.0) w = min(w, max(even[k] - 0.8 * there[k], 0.0) / max(-side[k], 1e-9));
    }
    atomicMin(least, floatBitsToUint(w));
    barrier();
    if (r < 9u) Rows(B.air).v[c * 9u + r] = r == 0u ? vec4(sum, bad * 4u > 256u ? 1e-4 : 1.0) : vec4(sum * uintBitsToFloat(least), 0.0);
}
)";
constexpr std::string_view kAirBursts = R"(
layout(local_size_x = 128) in;
shared uvec4 thrown[128];
shared vec4 own[256];
void main() {
    uint c = min(job.first + gl_WorkGroupID.x, B.air_count.w - 1u), r = gl_LocalInvocationIndex;
    seed = mixed(c * 128u + r);
    vec3 p = air_place(c), e;
    {
        float i = float(r) + 0.5, z = 1.0 - i / 64.0, f = i * 2.3999632 + float(c), s = sqrt(max(0.0, 1.0 - z * z)), b[8];
        for (int k = 0; k < 8; ++k) b[k] = 0.0;
        bool behind;
        bring(p, vec3(s * cos(f), z, s * sin(f)), false, true, e, b, 1.0, behind, false);
        thrown[r] = halves(b);
    }
    for (uint j = r; j < 256u; j += 128u) {
        vec3 d = vec3(0.0, 1.0, 0.0);
        float far, s = 0.0;
        if ((j >> 5) < B.more.z) {
            s = burst_light(j >> 5, j & 31u, 32u, p, d, far);
            s *= passes(p, d, far - HOUSING);
        }
        own[j] = vec4(d, s);
    }
    barrier();
    if (r >= 72u) return;
    uint k = r / 8u, b = r & 7u;
    float y[9], s = 0.0;
    for (uint j = 0u; j < 128u; ++j) {
        float i = float(j) + 0.5, z = 1.0 - i / 64.0, f = i * 2.3999632 + float(c), q = sqrt(max(0.0, 1.0 - z * z));
        waves(vec3(q * cos(f), z, q * sin(f)), y);
        s += unpackHalf2x16(thrown[j][b >> 1])[b & 1u] * (y[k] * (12.56637 / 128.0));
    }
    for (uint j = 0u; j < 32u; ++j) {
        vec4 o = own[b * 32u + j];
        waves(o.xyz, y);
        s += o.w * (y[k] * (3.14159 / 32.0)) * B.burst_left[b >> 2][b & 3u]; // (what is thrown on has it already)
    }
    Shares(B.air_bursts).v[c * 72u + r] = s;
}
)";

} // namespace cafe::gpu::vk::tracer_text
