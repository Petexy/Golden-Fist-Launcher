// Traced light in place of all the title's own (display.ini's ray_tracing, or
// TTT2_RT_LIGHT: 0 off, 1 low, 2 high; off, nothing here runs. The game's own
// Options change it while the game runs: light_settings()). For the stages
// whose room is there (gpu/room_light.h); elsewhere, and wherever something is
// missing, the title's light, whole.
//
// A room's light stands still, but for what the fighters do to it: they stand
// in its way. So how the lamps and what the walls throw back light every part
// of the room is worked out once (the room's tables), with each lamp's share
// kept apart, and a frame only asks what is in the way now:
//
//  1. the title draws its shadow map: its casters become the structure of
//     what moves (ray_shadows.cpp), the map itself is left out; with them the
//     stage's own people, whom that map does not have;
//  2. before its first draw of a fighter, light_moving(): light at the vertices
//     of hair; our own drawing of the rest of what moves, which only says which
//     triangle is at each pixel; rays from there, once a pixel however much
//     lies over another there; and a light filter over what they say. The
//     fighters' shaders have the new light in the old one's place
//     (latte/traced_light.h) and read those numbers;
//  3. at its first draw of the stage, light_room(): our own drawing of the
//     room, which only says which triangle is at each pixel; a few rays from
//     there past what moves; a ray for four pixels where the stone or metal
//     mirrors; a light filter over what they say, no older frame in it; and the
//     light of each pixel, into a buffer;
//  4. the stage's draws read it there in place of their vertex light, light
//     maps, thrown pictures and mirror pictures. Its painted shadows are not
//     drawn. In place of its painted beams, light_beams(): one from each lamp
//     that has one, as far as its light gets.
//
// The stage's fireworks (gpu/stage_fireworks.h) are lights like the others,
// each burst with a share of its own at every point, as bright as it burns now.
//
// The stage turns under the fight as the title's camera circles: the room's
// place in the world is taken from its own draws' matrices.

#include "gpu/vulkan/renderer.h"
#include "gpu/vulkan/memory_watch.h"
#include "gpu/vulkan/room_tracer.h"

#include "gpu/latte.h"
#include "gpu/gpu.h"
#include "gpu/deep_snow.h"
#include "gpu/graphics_can.h"
#include "gpu/light_wait.h"
#include "gpu/picture_time.h"
#include "gpu/room_light.h"
#include "gpu/studio.h"
#include "gpu/tiling.h"
#include "gpu/stage_fireworks.h"
#include "gpu/stage_load.h"
#include "latte/shadow_lookup.h"
#include "latte/traced_light.h"

#include "cafe/runtime.h"
#include "cafe/vfs.h"
#include "host/display_settings.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace cafe::gpu {
namespace {
std::mutex g_can_mutex;
RaysCan g_can;
} // namespace

RaysCan rays_can() {
    std::lock_guard lock(g_can_mutex);
    return g_can;
}
} // namespace cafe::gpu

namespace cafe::gpu::vk {
namespace {

using namespace latte;

constexpr uint32_t kFrames = 8;
constexpr VkDeviceSize kRoomMemory = 768u << 20; // while a room is made; a third of it stays
constexpr VkDeviceSize kRoomSpare = 192u << 20;  // left to the title once it is there

// What a room takes on the card, about.
VkDeviceSize room_bytes(const RoomLight& r) {
    VkDeviceSize n = r.vertices.size() * sizeof(r.vertices[0]) + r.triangles.size() * (sizeof(r.triangles[0]) + 200) + r.rest.size() * 4 + r.seen[0].size() * 4 + r.seen[1].size() * 4 +
                     r.air.size() * 8 + r.air_lamps.size() * 4 + r.air_seen.size() * 4 + r.burst_seen.size() * 4 + r.burst_air.size() * 4;
    for (const RoomLight::Picture& p : r.pictures) n += p.pixels.size() * 4 / 3;
    return n;
}
constexpr uint32_t kCameraBlock = 7, kWorldBlock = 2;
// The times of a pass, each between two stamps.
enum Part : uint32_t { kHairPart, kThingsPart, kThingRaysPart, kThingEvenPart, kFightersPart, kRoomPart, kRaysPart, kMirrorPart, kLightPart, kBeamsPart, kParts };
constexpr VkDeviceSize kSlice = 1024; // of a frame's buffer: the fighters' numbers, then the room's, then the room's again if the title shows
constexpr VkDeviceSize kSlices = 3;   // another place than when the frame began; then the moving things
static_assert(sizeof(TracedFrame) <= kSlice);
constexpr uint32_t kWidePart = 1000; // indices: the title's own lamps and lit blades have up to 600, a wing 16,000
constexpr uint32_t kMostThings = 512;  // (a triangle of the picture of what moves: 9 bits of this, 22 of its own)
constexpr VkDeviceSize kStudioTables = (kSlices * kSlice + kMostThings * sizeof(LightThing) + 255) / 256 * 256; // of a frame's buffer, behind those: an intro's lamps and wall
constexpr uint32_t kThingPictures = 128;
constexpr uint32_t kMostLit = 1u << 21; // vertices with light of their own
constexpr uint32_t kMostAtOnce = 65535 * 4; // those of one draw: four to a group at least, as many groups as every device takes
constexpr uint32_t kDense = 12000;     // more than so many lit vertices: half the rays for each, and seven to a group

// What the passes push.
struct Job {
    TracedFrame::Address frame, list;
    uint32_t first, tested, thing, count;
};

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

constexpr std::string_view kJob = R"(
layout(push_constant) uniform Job { uvec2 frame; uvec2 list; uint first; uint tested; uint thing; uint count; } job;
)";

// The room's triangles (a list of their numbers), as the title's camera sees them.
constexpr std::string_view kDrawVertex = R"(
layout(location = 0) flat out uint number;
layout(location = 1) out vec3 at;
void main() {
    TlFrame f = TlFrame(job.frame);
    number = min(TlWords(job.list).w[job.first + uint(gl_VertexIndex) / 3u], f.counts.x - 1u);
    uint c = TlNumbers(f.triangles).v[number * 3u][gl_VertexIndex % 3];
    TlRows v = TlRows(f.vertices);
    vec4 p = v.v[c * 5u];
    at = vec3(p.w, v.v[c * 5u + 1u].w, v.v[c * 5u + 4u].w);
    vec3 d = tl_world_point(f, p.xyz + tl_ride(f, p.xyz)) - f.eye.xyz;
    float z = dot(d, f.back.xyz);
    gl_Position = vec4(dot(d, f.right.xyz) / f.lens.x, dot(d, f.up.xyz) / f.lens.y, z * f.lens.z + f.lens.w, -z);
    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;
}
)";

constexpr std::string_view kPicturesText = R"(
layout(set = 0, binding = 0) uniform texture2D pictures[PICTURES];
layout(set = 0, binding = 1) uniform sampler samplers[9];
vec4 picture(int i, int wrap, vec2 uv, vec2 dx, vec2 dy) {
    if (i < 0) return vec4(1.0);
    return textureGrad(sampler2D(pictures[nonuniformEXT(clamp(i, 0, PICTURES - 1))], samplers[nonuniformEXT(clamp(wrap, 0, 8))]), uv, dx, dy);
}
)";

// The colours of what a mirror's ray meets, `wide` where it does (gpu/vulkan's own passes: the pictures themselves).
constexpr std::string_view kColours = R"(
layout(set = 1, binding = 0) uniform texture2D thing_pictures[THINGS];
vec3 tl_room_colour(TlFrame f, uint t, vec2 b, float wide) {
    uvec4 c = TlNumbers(f.triangles).v[min(t, f.counts.x - 1u) * 3u];
    uvec4 m = TlNumbers(f.meshes).v[min(c.w, f.counts.z - 1u) * 4u + 1u];
    TlRows v = TlRows(f.vertices);
    vec4 a0 = v.v[c.x * 5u], b0 = v.v[c.y * 5u], c0 = v.v[c.z * 5u];
    vec2 u0 = vec2(a0.w, v.v[c.x * 5u + 1u].w), u1 = vec2(b0.w, v.v[c.y * 5u + 1u].w) - u0, u2 = vec2(c0.w, v.v[c.z * 5u + 1u].w) - u0;
    float k = sqrt(abs(u1.x * u2.y - u1.y * u2.x) / max(length(cross(b0.xyz - a0.xyz, c0.xyz - a0.xyz)), 1e-3)) * wide;
    return picture(int(m.y), int(m.z), u0 + u1 * b.x + u2 * b.y, vec2(k, 0.0), vec2(0.0, k)).xyz;
}
vec3 tl_thing_colour(TlFrame f, uint g, uint k, vec2 b, float wide) {
    int i = int(tl_thing(f, g, 3u).x);
    if (i < 0) return tl_thing(f, g, 3u).y != 0u ? tl_unpack(tl_thing(f, g, 3u).y) : vec3(0.25);
    vec3 p[3], n;
    vec2 u[3];
    for (uint j = 0u; j < 3u; ++j) {
        uint v = tl_thing_vertex(f, g, k, j);
        tl_thing_place(f, g, v, p[j], n);
        u[j] = tl_thing_corner(f, g, v);
    }
    vec2 u1 = u[1] - u[0], u2 = u[2] - u[0];
    float s = sqrt(abs(u1.x * u2.y - u1.y * u2.x) / max(length(cross(p[1] - p[0], p[2] - p[0])), 1e-3)) * wide;
    return textureGrad(sampler2D(thing_pictures[nonuniformEXT(clamp(i, 0, THINGS - 1))], samplers[0]), u[0] + u1 * b.x + u2 * b.y, vec2(s, 0.0), vec2(0.0, s)).xyz;
}
)";

// (For what water mirrors: whether a triangle of the room is there, by its picture's holes.)
constexpr std::string_view kHoles = R"(
bool tl_holes = false;
bool tl_room_there(TlFrame f, uint t, vec2 b) {
    uvec4 c = TlNumbers(f.triangles).v[min(t, f.counts.x - 1u) * 3u];
    uint k = min(c.w, f.counts.z - 1u) * 4u;
    uvec4 m = TlNumbers(f.meshes).v[k], look = TlNumbers(f.meshes).v[k + 1u];
    if (m.y == 7u && (m.x & 0x300u) == 0u) return true;
    TlRows v = TlRows(f.vertices);
    vec3 w = vec3(1.0 - b.x - b.y, b);
    vec2 uv = vec2(v.v[c.x * 5u].w, v.v[c.x * 5u + 1u].w) * w.x + vec2(v.v[c.y * 5u].w, v.v[c.y * 5u + 1u].w) * w.y + vec2(v.v[c.z * 5u].w, v.v[c.z * 5u + 1u].w) * w.z;
    float a = (v.v[c.x * 5u + 4u].w * w.x + v.v[c.y * 5u + 4u].w * w.y + v.v[c.z * 5u + 4u].w * w.z) * picture(int(look.y), int(look.z), uv, vec2(1.0 / 256.0, 0.0), vec2(0.0, 1.0 / 256.0)).w;
    float limit = uintBitsToFloat(m.z), more = uintBitsToFloat(m.w);
    if (more > 0.0) a *= more;
    // (A hole in the sky has soft edges: by chance, the pixels of each square of four by four in turn.)
    if ((m.x & 0x300u) != 0u && a <= ((m.x & 0x300u) == 0x200u ? (float(tl_cell(ivec2(gl_GlobalInvocationID.xy))) + 0.5) / 16.0 : 0.5)) return false;
    return m.y == 4u ? a > limit : m.y == 6u ? a >= limit : m.y == 1u ? a < limit : m.y == 3u ? a <= limit : true;
}
)";

// ------------------------------------------------------------ what moves

// The bursts put into the light of the air; and what they throw straight there,
// as one light, by which the brightest of them count most (for its shadow and
// its shine): rows 1 to 3 have its way, as long as it is bright, rows 4 to 6 its
// colour, each in its fourth number.
constexpr std::string_view kAir = R"(
layout(local_size_x = 64) in;
void main() {
    TlFrame f = TlFrame(job.frame);
    uint i = gl_GlobalInvocationID.x + job.first;
    if (gl_GlobalInvocationID.x >= job.count || i >= f.more.y) return;
    TlRows still = TlRows(f.air_still);
    TlWords bursts = TlWords(f.air_bursts), now = TlWords(f.air);
    vec4 first[8];
    vec3 way = vec3(0.0), colour = vec3(0.0);
    for (uint j = 0u; j < 4u; ++j) {
        vec2 y[4];
        for (uint k = 0u; k < 4u; ++k) y[k] = unpackHalf2x16(bursts.w[(i * 9u + k) * 4u + j]);
        first[2u * j] = vec4(y[3].x, y[1].x, y[2].x, y[0].x);
        first[2u * j + 1u] = vec4(y[3].y, y[1].y, y[2].y, y[0].y);
    }
    float all = 0.0;
    for (uint j = 0u; j < 8u; ++j) {
        float one = length(first[j].xyz) / 0.488603, bright = tl_bright(f.burst[j].xyz) * one;
        if (!(bright > 1e-5)) continue;
        // (Light from one side alone: the two numbers are the same. From all round the first is nothing.)
        float w = smoothstep(0.5, 0.85, one / max(first[j].w / 0.282095, 1e-6)), much = bright * bright;
        way += first[j].xyz / (one * 0.488603) * (much * bright * w);
        colour += f.burst[j].xyz * (one / 3.14159 * w * much);
        all += much;
    }
    way /= max(all, 1e-12);
    colour /= max(all, 1e-12);
    float extra[9] = float[9](0.0, way.x, way.y, way.z, colour.x, colour.y, colour.z, 0.0, 0.0);
    for (uint k = 0u; k < 9u; ++k) {
        vec4 c = still.v[i * 9u + k];
        if (k != 0u) c.w = extra[k];
        for (uint j = 0u; j < 4u; ++j) {
            vec2 two = unpackHalf2x16(bursts.w[(i * 9u + k) * 4u + j]);
            c.xyz += two.x * f.burst[2u * j].xyz + two.y * f.burst[2u * j + 1u].xyz;
        }
        uvec4 w = floatBitsToUint(c);
        uint at = (i * 9u + k) * 4u;
        now.w[at] = w.x; now.w[at + 1u] = w.y; now.w[at + 2u] = w.z; now.w[at + 3u] = w.w;
    }
}
)";

// The light at the vertices of hair (and lace): how much of the first lamp
// arrives (eight rays, to every other bulb), of the two brightest others (one
// each), and how open the place is (six). The same ways at every vertex and in
// every frame: no grain, nothing that flickers. A ray is a thread of its own:
// a long chain of them in one leaves the rest of the card idle. Where hair has
// very many vertices (Tekken 8's), they lie close together: every other one
// takes the other half of the ways, and seven of them share a group of threads
// (nine rays each) in place of four, so that none stands idle.
constexpr std::string_view kVertexLight = R"(
layout(local_size_x = 64) in;
shared uint sums[7][3];
void main() {
    TlFrame f = TlFrame(job.frame);
    bool dense = f.many.w > DENSE;
    uint each = dense ? 9u : 16u, at_once = dense ? 7u : 4u;
    uint g = min(gl_LocalInvocationIndex / each, 6u), j = gl_LocalInvocationIndex % each, i = gl_WorkGroupID.x * at_once + g;
    bool first_ray = j == 0u;
    if (j < 3u) sums[g][j] = 0u;
    barrier();
    uvec4 row = tl_thing(f, job.thing, 2u);
    uint to = row.w + job.first + i;
    bool wanted = gl_LocalInvocationIndex < each * at_once && i < job.count && row.w != ~0u && to < f.many.w;
    if (wanted) {
        vec3 p, n;
        tl_thing_place(f, job.thing, job.first + i, p, n);
        n = tl_unit(n);
        vec3 from = p + 2.0 * n, q = tl_room_point(f, p);
        TlAir a = tl_cell_lamps(f, q);
        uint half_of = dense ? 2u : 1u;
        if (dense) { // (the even ways or the odd ones, its neighbour has the others)
            uint odd = (job.first + i) & 1u;
            j = j < 4u ? 2u * j + odd : j < 6u ? j + 4u : 2u * j - 2u + odd;
        }
        if (j < 8u) {
            uint bulb = (j * 2u) % max(f.more.x, 1u);
            vec3 way = tl_world_point(f, TlRows(f.bulbs).v[bulb].xyz) - p;
            float far = max(length(way), 1e-3);
            way /= far;
            atomicAdd(sums[g][0], half_of * uint(tl_free(f, from + 15.0 * way, way, far - 150.0, true) * 4096.0 + 0.5));
        } else if (j < 10u) {
            float first = 0.0, second = 0.0;
            uint l0 = 255u, l1 = 255u;
            for (int k = 0; k < 8; ++k) {
                uint l = tl_lamp_number(a.lamps, k);
                if (l == 255u) break;
                if (l == 0u) continue;
                vec3 d;
                float far, e = tl_bright(tl_lamp(f, l, q, d, far));
                if (e > first) { second = first; l1 = l0; first = e; l0 = l; }
                else if (e > second) { second = e; l1 = l; }
            }
            float burst = tl_bright(a.burst); // (one of them: 254)
            if (burst > first) { second = first; l1 = l0; first = burst; l0 = 254u; }
            else if (burst > second) { second = burst; l1 = 254u; }
            uint l = j == 8u ? l0 : l1;
            float s = 1.0, share = (j == 8u ? first : second) / max(first + second, 1e-9);
            if (l == 254u) {
                vec3 way = tl_world_way(f, a.burst_way);
                s = tl_free(f, from + 15.0 * way, way, 3e4, true);
            } else if (l != 255u) {
                vec3 way = tl_world_point(f, TlRows(f.lamps).v[min(l, f.counts.w - 1u) * 10u].xyz) - p;
                float far = max(length(way), 1e-3);
                way /= far;
                s = tl_free(f, from + 15.0 * way, way, far - 150.0, true);
            } else share = j == 8u ? 1.0 : 0.0;
            atomicAdd(sums[g][1], uint(s * share * 32768.0 + 0.5));
        } else {
            float k = float(j - 10u);
            vec3 way = tl_scatter(n, fract(0.31 + k * 0.7548777), (k + 0.5) / 6.0);
            atomicAdd(sums[g][2], half_of * uint(tl_free(f, p + 12.0 * n, way, 700.0, true) * 4096.0 + 0.5));
        }
    }
    barrier();
    if (first_ray && wanted) {
        TlWords(f.vertex_lit).w[to] = packUnorm4x8(clamp(vec4(float(sums[g][0]) / 32768.0, float(sums[g][1]) / 32768.0, float(sums[g][2]) / 24576.0, 1.0), 0.0, 1.0));
    }
}
)";

// Which triangle of what moves is at each pixel (all but hair).
constexpr std::string_view kThingVertex = R"(
layout(location = 0) flat out uint number;
layout(location = 1) out vec2 b;
void main() {
    TlFrame f = TlFrame(job.frame);
    uint t = uint(gl_VertexIndex) / 3u, k = uint(gl_VertexIndex) % 3u;
    number = t;
    b = vec2(k == 1u ? 1.0 : 0.0, k == 2u ? 1.0 : 0.0);
    vec3 p, n;
    tl_thing_place(f, job.thing, tl_thing_vertex(f, job.thing, t, k), p, n);
    vec3 d = p - f.eye.xyz;
    float z = dot(d, f.back.xyz);
    gl_Position = vec4(dot(d, f.right.xyz) / f.lens.x, dot(d, f.up.xyz) / f.lens.y, z * f.lens.z + f.lens.w, -z);
    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;
}
)";
constexpr std::string_view kThingFragment = R"(
layout(location = 0) flat in uint number;
layout(location = 1) in vec2 b;
layout(location = 0) out uint triangle;
void main() {
    TlFrame f = TlFrame(job.frame);
    if (job.tested != 0u && !ray_blocked(RayCasters(f.casters), job.thing, number, b)) discard;
    triangle = ((job.thing << 22u) | min(number, 0x3FFFFEu)) + 1u;
}
)";

constexpr std::string_view kTile = R"(
uint small_normal(vec3 n, uint kind) {
    n /= max(abs(n.x) + abs(n.y) + abs(n.z), 1e-6);
    vec2 e = n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    uvec2 q = uvec2(clamp(e * 0.5 + 0.5, vec2(0.0), vec2(1.0)) * 4095.0 + 0.5);
    return q.x | q.y << 12 | kind << 24;
}
vec3 from_small(uint p) {
    vec2 e = vec2(p & 4095u, (p >> 12) & 4095u) / 4095.0 * 2.0 - 1.0;
    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    return normalize(n);
}
shared uint in_tile;
)";

// What of the lamps' light still arrives at what moves, and how open it lies:
// the first lamp's, by as many rays as asked for, to bulbs spread over the
// picture; the others', by one to a lamp drawn by its strength; two short rays
// for folds and for where it stands on the floor.
//
// A ray that starts on a flat triangle of a round body meets its neighbours:
// the shadow's line would show them. It starts on the round body the normals
// tell of (Hanika 2021), at most 6 cm off.
constexpr std::string_view kThingRays = R"(
layout(set = 0, binding = 2) uniform utexture2D triangles_seen;
layout(local_size_x = 8, local_size_y = 8) in;
void one(TlFrame f, ivec2 pixel) {
    uint i = uint(pixel.y) * f.size.x + uint(pixel.x), t = texelFetch(triangles_seen, pixel, 0).x;
    TlWords shadow = TlWords(f.shadow), normal = TlWords(f.normal), depth = TlWords(f.open_depth);
    if (t == 0u) {
        shadow.w[i] = ~0u;
        normal.w[i] = 0u;
        depth.w[i] = floatBitsToUint(1e9);
        return;
    }
    uint g = (t - 1u) >> 22u, k = (t - 1u) & 0x3FFFFFu;
    vec3 p[3], n[3];
    for (uint c = 0u; c < 3u; ++c) tl_thing_place(f, g, tl_thing_vertex(f, g, k, c), p[c], n[c]);
    vec3 e1 = p[1] - p[0], e2 = p[2] - p[0], across = cross(e1, e2), view = tl_view(f, vec2(pixel) + 0.5), r = f.eye.xyz - p[0];
    float d0 = dot(across, view);
    if (abs(d0) < 1e-9) d0 = 1e-9;
    float deep = clamp(-dot(across, r) / d0, 1.0, 1e6), area = 1.0 / max(dot(across, across), 1e-20);
    vec3 off = r + view * deep;
    vec2 b = clamp(vec2(dot(cross(off, e2), across), dot(cross(e1, off), across)) * area, vec2(0.0), vec2(1.0));
    vec3 w = vec3(max(0.0, 1.0 - b.x - b.y), b), at = f.eye.xyz + view * deep, flat_one = tl_unit(across);
    if (dot(flat_one, view) > 0.0) flat_one = -flat_one;
    vec3 m = n[0] * w.x + n[1] * w.y + n[2] * w.z;
    m = dot(m, m) < 1e-6 ? flat_one : tl_unit(m);
    float side = dot(m, flat_one) < 0.0 ? -1.0 : 1.0;
    m *= side;
    depth.w[i] = floatBitsToUint(deep);
    normal.w[i] = small_normal(m, 1u);
    vec3 lifted = vec3(0.0);
    for (int c = 0; c < 3; ++c) {
        vec3 up = tl_unit(n[c]) * side, from = at - p[c];
        lifted += w[c] * (p[c] + from - min(0.0, dot(from, up)) * up);
    }
    vec3 lift = lifted - at;
    float high = length(lift);
    if (!(high < 1e4)) lift = vec3(0.0);
    else if (high > 60.0) lift *= 60.0 / high;
    vec3 start = at + lift + 2.0 * m, q = tl_room_point(f, at);
    int cell = tl_cell(pixel);
    tl_seed = tl_mix(uint(pixel.x) + uint(pixel.y) * 4099u);
    vec4 open = vec4(1.0);
    TlAir a = tl_cell_lamps(f, q);
    float others = 0.0, each[8];
    vec3 facing = tl_room_way(f, m);
    for (int l = 0; l < 8; ++l) {
        each[l] = 0.0;
        uint lamp = tl_lamp_number(a.lamps, l);
        if (lamp == 255u) break;
        if (lamp == 0u) continue;
        vec3 d;
        float far;
        float bright = tl_bright(tl_lamp(f, lamp, q, d, far));
        others += each[l] = bright * max(0.0, dot(facing, d)) * tl_air_seen(f, a, l);
    }
    float burst = tl_bright(a.burst) * max(0.0, dot(facing, a.burst_way));
    others += burst;
    bool person = (tl_thing(f, g, 1u).w & 12u) != 0u || (f.size.w & 16u) != 0u; // (the stage's: far off, one ray each; so has its ground; and kLightFew)
    bool thin = (tl_thing(f, g, 1u).w & 16u) != 0u;
    uint rays = min(f.size.z, person ? 1u : 4u);
    if (rays != 0u) {
        open.x = 0.0;
        for (uint j = 0u; j < rays; ++j) {
            vec3 way = tl_world_point(f, tl_lamp_part(f, 0u, (uint(cell) + j * 16u / rays) & 15u)) - at;
            float far = max(length(way), 1e-3);
            way /= far;
            if (thin && dot(m, way) < 0.0) { // (what comes through from behind)
                open.x += tl_free(f, at - 2.0 * m + 12.0 * way, way, far - 150.0, true) / float(rays);
                continue;
            }
            if (dot(m, way) > -0.25) open.x += tl_free(f, start + way * (dot(m, way) < 0.15 ? 12.0 : 2.0), way, far - 150.0, true) / float(rays);
        }
    }
    if ((f.size.w & 2u) != 0u && others > 1e-4) {
        // (Each by its share of four by four pixels, not by chance alone: less grain.)
        float pick = (float((cell * 7 + 3) & 15) + tl_random()) / 16.0 * others - burst;
        if (pick <= 0.0) {
            vec3 way = tl_world_way(f, tl_burst_part(a.burst_way));
            open.y = tl_free(f, start + 2.0 * way, way, 3e4, true);
        }
        else for (int l = 0; l < 8; ++l) {
            pick -= each[l];
            if (!(each[l] > 0.0) || pick > 0.0) continue;
            vec3 way = tl_world_point(f, tl_lamp_part(f, tl_lamp_number(a.lamps, l), uint(cell))) - at;
            float far = max(length(way), 1e-3);
            way /= far;
            open.y = dot(m, way) > 0.0 ? tl_free(f, start + 2.0 * way, way, far - 150.0, true) : 0.0;
            break;
        }
    }
    if ((f.size.w & 1u) != 0u) {
        open.zw = vec2(0.0);
        for (int j = 0; j < (person ? 1 : 2); ++j) {
            int c = (cell + j * 8) & 15;
            vec3 way = tl_scatter(m, (float(c) + tl_random()) / 16.0, fract(float(kTlOrder[c]) / 16.0 + tl_random() / 16.0));
            if (dot(way, flat_one) <= 0.0) way -= flat_one * (2.0 * dot(way, flat_one));
            open.zw += (person ? 1.0 : 0.5) * tl_close(f, at + 2.0 * flat_one, way);
        }
    }
    shadow.w[i] = packUnorm4x8(clamp(open, 0.0, 1.0));
    if (min(open.x, min(open.y, open.z)) < 0.998) atomicOr(in_tile, 1u);
}
void main() {
    TlFrame f = TlFrame(job.frame);
    if (gl_LocalInvocationIndex == 0u) in_tile = 0u;
    barrier();
    if (gl_GlobalInvocationID.x < f.size.x && gl_GlobalInvocationID.y < f.size.y) one(f, ivec2(gl_GlobalInvocationID.xy));
    barrier();
    if (gl_LocalInvocationIndex == 0u) TlWords(f.tiles).w[gl_WorkGroupID.y * ((f.size.x + 7u) / 8u) + gl_WorkGroupID.x] = in_tile;
}
)";

// The filter: the numbers of one flat piece evened out, five pixels wide, where there is a shadow at all.
constexpr std::string_view kEven = R"(
bool tl_shaded(TlFrame f, ivec2 pixel) { // (any within its reach)
    uint across = (f.size.x + 7u) / 8u;
    uvec2 a = uvec2(max(pixel - 2, ivec2(0))) >> 3u, b = min(uvec2(pixel + 2), f.size.xy - 1u) >> 3u;
    TlWords t = TlWords(f.tiles);
    return (t.w[a.y * across + a.x] | t.w[a.y * across + b.x] | t.w[b.y * across + a.x] | t.w[b.y * across + b.x]) != 0u;
}
vec4 tl_even(TlFrame f, TlWords depth, ivec2 pixel, vec4 own, vec3 n, vec3 way, float deep, float sharp) { // (way: the normal in the world)
    if (!tl_shaded(f, pixel)) return own;
    TlWords shadow = TlWords(f.shadow), normal = TlWords(f.normal);
    vec3 p = tl_view(f, vec2(pixel) + 0.5) * deep;
    vec4 sum = vec4(0.0);
    float all = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            ivec2 at = pixel + ivec2(x, y);
            if (at.x < 0 || at.y < 0 || at.x >= int(f.size.x) || at.y >= int(f.size.y)) continue;
            uint k = uint(at.y) * f.size.x + uint(at.x), m = normal.w[k];
            if (m >> 24 != 1u) continue;
            vec3 away = tl_view(f, vec2(at) + 0.5) * uintBitsToFloat(depth.w[k]) - p;
            float w = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0) * exp(-abs(dot(away, way)) / (0.0012 * deep + 1e-3)) *
                      pow(max(0.0, dot(n, from_small(m))), sharp);
            sum += unpackUnorm4x8(shadow.w[k]) * w;
            all += w;
        }
    }
    return all > 1e-4 ? sum / all : own;
}
)";
constexpr std::string_view kThingEven = R"(
layout(set = 0, binding = 2) uniform utexture2D triangles_seen;
layout(local_size_x = 8, local_size_y = 8) in;
void main() {
    TlFrame f = TlFrame(job.frame);
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    if (uint(pixel.x) >= f.size.x || uint(pixel.y) >= f.size.y) return;
    uint i = uint(pixel.y) * f.size.x + uint(pixel.x), m = TlWords(f.normal).w[i], own = TlWords(f.shadow).w[i];
    if (m >> 24 == 1u) {
        vec3 n = from_small(m);
        TlWords depth = TlWords(f.open_depth);
        own = packUnorm4x8(tl_even(f, depth, pixel, unpackUnorm4x8(own), n, n, uintBitsToFloat(depth.w[i]), 16.0));
    }
    TlWords(f.open).w[i] = own;
    if (f.field == uvec2(0u)) return;
    // (Ground that repeats: the light on it, whole, for the title's shader.)
    uint t = texelFetch(triangles_seen, pixel, 0).x, ground = 0u;
    if (t != 0u && m >> 24 == 1u && (tl_thing(f, (t - 1u) >> 22u, 1u).w & 8u) != 0u) {
        vec4 open = unpackUnorm4x8(own);
        vec3 q = tl_room_point(f, f.eye.xyz + tl_view(f, vec2(pixel) + 0.5) * uintBitsToFloat(TlWords(f.open_depth).w[i])), n = tl_room_way(f, from_small(m));
        TlAir a = tl_air(f, q);
        float through = (tl_thing(f, (t - 1u) >> 22u, 1u).w & 16u) != 0u ? kTlThrough : 0.0;
        vec3 e = (tl_around(a, n) + through * tl_around(a, -n)) * (open.z + 0.3 * max(0.0, open.w - open.z));
        for (int k = 0; k < 8; ++k) {
            uint l = tl_lamp_number(a.lamps, k);
            if (l == 255u) break;
            vec3 d;
            float far;
            vec3 c = tl_lamp(f, l, q, d, far);
            e += c * ((max(0.0, dot(n, d)) + through * max(0.0, -dot(n, d))) * tl_air_seen(f, a, k) * (l == 0u ? open.x : open.y));
        }
        ground = max(tl_pack(e * f.strength.x), 1u);
    }
    TlWords(f.field).w[i] = ground;
}
)";

// -------------------------------------------------------------- the room


constexpr std::string_view kDrawFragment = R"(
layout(location = 0) flat in uint number;
layout(location = 1) in vec3 at;
layout(location = 0) out uint triangle;
void main() {
    vec2 dx = dFdx(at.xy), dy = dFdy(at.xy);
    if (job.tested != 0u) {
        TlFrame f = TlFrame(job.frame);
        TlNumbers m = TlNumbers(f.meshes);
        uint k = min(TlNumbers(f.triangles).v[number * 3u].w, f.counts.z - 1u) * 4u;
        uvec4 a = m.v[k], b = m.v[k + 1u];
        float alpha = picture(int(b.y), int(b.z), at.xy, dx, dy).a * at.z, limit = uintBitsToFloat(a.z), more = uintBitsToFloat(a.w);
        if (more > 0.0) alpha *= more;
        bool stays = a.y == 4u ? alpha > limit : a.y == 6u ? alpha >= limit : a.y == 1u ? alpha < limit : a.y == 3u ? alpha <= limit : true;
        if (!stays) discard;
    }
    triangle = number + 1u;
}
)";

// The surface at a pixel, from its triangle's number.
constexpr std::string_view kSurface = R"(
layout(set = 0, binding = 2) uniform utexture2D triangles_seen;
struct Surface {
    uint t;
    uvec4 mesh[4];
    uvec4 grid;
    uvec2 lamps;
    vec2 b;
    vec3 p, n, flat_one; // in the room
    vec3 rode;           // from there to where it is now
    vec4 colour;
    vec2 uv, along_x, along_y; // its place in its pictures, and a pixel's steps
    float deep;
    bool behind;
};
vec2 parts(vec3 r, vec3 e1, vec3 e2, vec3 g, float i) { return vec2(dot(cross(r, e2), g), dot(cross(e1, r), g)) * i; }
Surface surface(TlFrame f, ivec2 pixel, uint t) {
    Surface s;
    s.t = min(t, f.counts.x - 1u);
    TlNumbers all = TlNumbers(f.triangles), meshes = TlNumbers(f.meshes);
    TlRows v = TlRows(f.vertices);
    uvec4 c = all.v[s.t * 3u];
    s.grid = all.v[s.t * 3u + 1u];
    s.lamps = uvec2(s.grid.w, all.v[s.t * 3u + 2u].x);
    uint k = min(c.w, f.counts.z - 1u) * 4u;
    for (int i = 0; i < 4; ++i) s.mesh[i] = meshes.v[k + uint(i)];
    uvec3 at = c.xyz * 5u;
    vec4 a0 = v.v[at.x], b0 = v.v[at.y], c0 = v.v[at.z], a1 = v.v[at.x + 1u], b1 = v.v[at.y + 1u], c1 = v.v[at.z + 1u];
    vec3 e1 = b0.xyz - a0.xyz, e2 = c0.xyz - a0.xyz, g = cross(e1, e2);
    s.rode = tl_ride(f, a0.xyz);
    vec3 r = tl_room_point(f, f.eye.xyz) - s.rode - a0.xyz;
    vec3 way = tl_room_way(f, tl_view(f, vec2(pixel) + 0.5));
    vec3 way_x = tl_room_way(f, tl_view(f, vec2(pixel) + vec2(1.5, 0.5))), way_y = tl_room_way(f, tl_view(f, vec2(pixel) + vec2(0.5, 1.5)));
    float i = 1.0 / max(dot(g, g), 1e-20), over = dot(g, r);
    float d = dot(g, way), dx = dot(g, way_x), dy = dot(g, way_y);
    if (abs(d) < 1e-12) d = 1e-12;
    if (abs(dx) < 1e-12) dx = 1e-12;
    if (abs(dy) < 1e-12) dy = 1e-12;
    s.deep = clamp(-over / d, 0.0, 1e7);
    s.b = clamp(parts(r + way * s.deep, e1, e2, g, i), vec2(0.0), vec2(1.0));
    vec2 bx = parts(r - way_x * (over / dx), e1, e2, g, i), by = parts(r - way_y * (over / dy), e1, e2, g, i);
    vec3 w = vec3(1.0 - s.b.x - s.b.y, s.b);
    s.p = tl_room_point(f, f.eye.xyz) - s.rode + way * s.deep;
    s.colour = v.v[at.x + 4u] * w.x + v.v[at.y + 4u] * w.y + v.v[at.z + 4u] * w.z;
    vec3 n = a1.xyz * w.x + b1.xyz * w.y + c1.xyz * w.z;
    s.flat_one = tl_unit(g);
    s.n = dot(n, n) < 1e-6 ? s.flat_one : tl_unit(n);
    if (dot(s.flat_one, s.n) < 0.0) s.flat_one = -s.flat_one;
    s.behind = dot(s.flat_one, way) > 0.0;
    if (s.behind) {
        s.flat_one = -s.flat_one;
        s.n = -s.n;
    }
    vec2 u0 = vec2(a0.w, a1.w), u1 = vec2(b0.w, b1.w) - u0, u2 = vec2(c0.w, c1.w) - u0;
    s.uv = u0 + u1 * s.b.x + u2 * s.b.y;
    s.along_x = u1 * (bx.x - s.b.x) + u2 * (bx.y - s.b.y);
    s.along_y = u1 * (by.x - s.b.x) + u2 * (by.y - s.b.y);
    int bumps = int(s.mesh[1].w);
    if (bumps >= 0) {
        vec4 q = picture(bumps, int(s.mesh[2].x), s.uv, s.along_x, s.along_y);
        vec3 along = v.v[at.x + 2u].xyz * w.x + v.v[at.y + 2u].xyz * w.y + v.v[at.z + 2u].xyz * w.z;
        vec3 across = v.v[at.x + 3u].xyz * w.x + v.v[at.y + 3u].xyz * w.y + v.v[at.z + 3u].xyz * w.z;
        float scale = uintBitsToFloat(s.mesh[2].y);
        s.n = tl_unit(s.n + tl_unit(along + 1e-9) * ((q.y * 2.0 - 1.0) * scale) + tl_unit(across + 1e-9) * ((q.w * 2.0 - 1.0) * scale));
    }
    return s;
}
)";

// How much of the first lamp, of the others and of what is around still
// arrives past what moves: three numbers a pixel, a ray each where it matters.
constexpr std::string_view kRays = R"(
layout(local_size_x = 8, local_size_y = 8) in;
void one(TlFrame f, ivec2 pixel) {
    uint i = uint(pixel.y) * f.size.x + uint(pixel.x), t = texelFetch(triangles_seen, pixel, 0).x;
    TlWords shadow = TlWords(f.shadow), normal = TlWords(f.normal), depth = TlWords(f.depth);
    if (t == 0u) {
        shadow.w[i] = ~0u;
        normal.w[i] = 0u;
        depth.w[i] = floatBitsToUint(1e9);
        return;
    }
    Surface s = surface(f, pixel, t - 1u);
    depth.w[i] = floatBitsToUint(s.deep);
    if ((s.mesh[0].x & 11u) != 0u || s.grid.y == 0u) { // (the sky, a thing that shines: nothing falls on it)
        shadow.w[i] = ~0u;
        normal.w[i] = 0u;
        return;
    }
    normal.w[i] = small_normal(s.n, 1u);
    if (f.ride.w != 0.0 && s.p.y < f.ride.w) { // (it rides past: none of what moves with the fight comes near it)
        shadow.w[i] = ~0u;
        return;
    }
    int cell = tl_cell(pixel);
    tl_seed = tl_mix(i * 7u + 3u);
    vec4 open = vec4(1.0);
    vec3 from = tl_world_point(f, s.p + 2.0 * s.flat_one);
    TlPoints q = tl_points(f, s.grid, s.b, s.behind);
    vec4 seen[2];
    tl_seen(f, q, seen[0], seen[1]);
    float each[8], others = 0.0, all = tl_bright(tl_rest(f, q)), first = 0.0;
    for (int k = 0; k < 8; ++k) {
        each[k] = 0.0;
        uint l = tl_lamp_number(s.lamps, k);
        if (l == 255u) break;
        vec3 d;
        float far, e = tl_bright(tl_lamp(f, l, s.p, d, far)) * max(0.0, dot(d, s.n)) * seen[k >> 2][k & 3];
        all += e;
        if (l == 0u) first = e;
        else others += each[k] = e;
    }
    if (first > 0.02 * all || tl_through(s.mesh[0].x) > 0.0) {
        vec3 d = tl_lamp_part(f, 0u, uint(cell)) - s.p;
        float far = length(d);
        open.x = tl_free(f, from, tl_world_way(f, d / max(far, 1e-3)), far - 150.0);
    }
    if ((f.size.w & 2u) != 0u && others > 0.03 * all) {
        float r = (float((cell * 7 + 3) & 15) + tl_random()) / 16.0 * others; // (each by its share of four by four pixels: less grain)
        for (int k = 0; k < 8; ++k) {
            r -= each[k];
            if (!(each[k] > 0.0) || r > 0.0) continue;
            vec3 d = tl_lamp_part(f, tl_lamp_number(s.lamps, k), uint(cell)) - s.p;
            float far = length(d);
            open.y = tl_free(f, from, tl_world_way(f, d / max(far, 1e-3)), far - 150.0);
            break;
        }
    }
    if ((f.size.w & 1u) != 0u) {
        vec3 d = tl_scatter(s.n, (float(cell) + tl_random()) / 16.0, fract(float(kTlOrder[cell]) / 16.0 + tl_random() / 16.0));
        if (dot(d, s.flat_one) > 0.0) open.z = tl_free(f, from, tl_world_way(f, d), 700.0);
    }
    shadow.w[i] = packUnorm4x8(open);
    if (min(open.x, min(open.y, open.z)) < 0.998) atomicOr(in_tile, 1u);
}
void main() {
    TlFrame f = TlFrame(job.frame);
    if (gl_LocalInvocationIndex == 0u) in_tile = 0u;
    barrier();
    if (gl_GlobalInvocationID.x < f.size.x && gl_GlobalInvocationID.y < f.size.y) one(f, ivec2(gl_GlobalInvocationID.xy));
    barrier();
    if (gl_LocalInvocationIndex == 0u) TlWords(f.tiles).w[gl_WorkGroupID.y * ((f.size.x + 7u) / 8u) + gl_WorkGroupID.x] = in_tile;
}
)";

// What stone and metal mirror: one ray for each two by two pixels, from the
// first of them that mirrors (another each turn), and their mean over the same
// plane; the light's pass spreads it over the pixels.
constexpr std::string_view kMirroring = R"(
// How strongly it mirrors, as the title's shader takes it (its mask, less where it is looked at from above), and the extra gloss.
float mirroring(TlFrame f, Surface s, vec3 way, out float gloss) {
    int mask = int(s.mesh[2].z);
    float turn = 1.0 - abs(dot(s.n, way) * uintBitsToFloat(s.mesh[3].y));
    float w = clamp((mask >= 0 ? picture(mask, int(s.mesh[2].w), s.uv, s.along_x, s.along_y).y : uintBitsToFloat(s.mesh[3].x)) * turn, 0.0, 1.0);
    gloss = 0.0;
    if (w > 0.0 && s.flat_one.y > 0.9 && all(greaterThan(s.p, f.gloss[0].xyz)) && all(lessThan(s.p, f.gloss[1].xyz))) {
        gloss = f.gloss[0].w * (0.04 + 0.96 * pow(1.0 - abs(dot(s.flat_one, way)), 5.0));
    }
    return w;
}
)";
constexpr std::string_view kMirror = R"(
layout(local_size_x = 8, local_size_y = 8) in;
void main() {
    TlFrame f = TlFrame(job.frame);
    uvec2 half_size = (f.size.xy + 1u) / 2u;
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (uint(p.x) >= half_size.x || uint(p.y) >= half_size.y) return;
    uint to = (uint(p.y) * half_size.x + uint(p.x)) * 4u;
    TlWords words = TlWords(f.half_);
    words.w[to] = 0u;
    words.w[to + 1u] = 0u;
    for (int j = 0; j < 4; ++j) {
        int k = (p.x + p.y * 2 + j) & 3;
        ivec2 pixel = min(p * 2 + ivec2(k & 1, k >> 1), ivec2(f.size.xy) - 1);
        uint i = uint(pixel.y) * f.size.x + uint(pixel.x), t = texelFetch(triangles_seen, pixel, 0).x;
        if (t == 0u || TlWords(f.normal).w[i] >> 24 != 1u) continue;
        uint mesh = min(TlNumbers(f.triangles).v[min(t - 1u, f.counts.x - 1u) * 3u].w, f.counts.z - 1u) * 4u;
        if (int(TlNumbers(f.meshes).v[mesh + 2u].z) < 0 && uintBitsToFloat(TlNumbers(f.meshes).v[mesh + 3u].x) <= 0.0) continue;
        Surface s = surface(f, pixel, t - 1u);
        vec3 way = tl_unit(tl_room_way(f, tl_view(f, vec2(pixel) + 0.5)));
        float gloss, w = mirroring(f, s, way, gloss);
        words.w[to + 1u] = floatBitsToUint(s.deep);
        if (w <= 0.02) return;
        // (Four by four such rays fill the soft mirror's cone, each its own
        // sixteenth of it, the same in every such square: the mean over them
        // has next to no grain.)
        int cell = tl_cell(p);
        float a = 2.3999632 * float(cell), r = 0.013 * sqrt((float(cell) + 0.5) / 16.0);
        vec3 d = normalize(tl_basis(tl_unit(reflect(way, s.n))) * vec3(r * cos(a), r * sin(a), 1.0));
        if (dot(d, s.flat_one) < 0.0) d = tl_unit(d - s.flat_one * (1.02 * dot(d, s.flat_one)));
        tl_holes = (s.mesh[0].x & 4096u) != 0u;
        vec3 c = tl_look(f, tl_world_point(f, s.p + s.rode + 2.0 * s.flat_one), tl_world_way(f, d), 0.011);
        if (tl_holes && tl_lamp_number(s.lamps, 0) == 0u) { // (water: the sun in its small waves, a soft glint as wide as they are steep)
            vec3 to_sun;
            float far;
            vec4 seen[2];
            tl_seen(f, tl_points(f, s.grid, s.b, s.behind), seen[0], seen[1]);
            vec3 sun = tl_lamp(f, 0u, s.p, to_sun, far);
            c += sun * (f.strength.x * 5.0 * seen[0].x * unpackUnorm4x8(TlWords(f.shadow).w[i]).x * pow(max(dot(reflect(way, s.n), to_sun), 0.0), 300.0));
        }
        words.w[to] = tl_pack(c);
        return;
    }
}
)";
constexpr std::string_view kMirrorEven = R"(
layout(local_size_x = 8, local_size_y = 8) in;
void main() {
    TlFrame f = TlFrame(job.frame);
    ivec2 size = ivec2((f.size.xy + 1u) / 2u), p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= size.x || p.y >= size.y) return;
    TlWords words = TlWords(f.half_);
    uint to = uint(p.y * size.x + p.x) * 4u;
    float deep = uintBitsToFloat(words.w[to + 1u]);
    words.w[to + 3u] = words.w[to + 1u];
    vec4 sum = vec4(0.0);
    if (deep > 0.0) {
        for (int y = -2; y <= 2; ++y) {
            for (int x = -2; x <= 2; ++x) {
                ivec2 at = p + ivec2(x, y);
                if (at.x < 0 || at.y < 0 || at.x >= size.x || at.y >= size.y) continue;
                uint k = uint(at.y * size.x + at.x) * 4u;
                float there = uintBitsToFloat(words.w[k + 1u]);
                if (there <= 0.0 || abs(there - deep) > 0.03 * deep) continue;
                vec3 c = tl_unpack(words.w[k]);
                float w = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0) / (1.0 + tl_top(c)); // (each of the sixteen counts once)
                sum += vec4(c * w, w);
            }
        }
    }
    words.w[to + 2u] = tl_pack(sum.xyz / max(sum.w, 1e-6));
}
)";

// Those numbers evened out over the same flat piece of the room, five pixels
// wide, and the light: what the title's shaders find in their vertex light's place.
constexpr std::string_view kLight = R"(
layout(local_size_x = 8, local_size_y = 8) in;
void main() {
    TlFrame f = TlFrame(job.frame);
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy), size = ivec2(f.size.xy);
    if (pixel.x >= size.x || pixel.y >= size.y) return;
    uint i = uint(pixel.y * size.x + pixel.x), t = texelFetch(triangles_seen, pixel, 0).x;
    TlWords light = TlWords(f.light);
    TlWords(f.mirror).w[i] = 0u;
    if (t == 0u) {
        light.w[i] = 0u;
        return;
    }
    Surface s = surface(f, pixel, t - 1u);
    uint what = s.mesh[0].x;
    if ((what & 11u) != 0u || s.grid.y == 0u) { // (its own: the title's)
        light.w[i] = tl_pack(s.colour.xyz);
        return;
    }
    TlWords shadow = TlWords(f.shadow), normal = TlWords(f.normal), depth = TlWords(f.depth);
    vec4 open = unpackUnorm4x8(shadow.w[i]);
    vec3 view = tl_view(f, vec2(pixel) + 0.5), g = tl_world_way(f, s.flat_one);
    open = tl_even(f, depth, pixel, open, s.n, g, s.deep, 32.0);
    TlPoints q = tl_points(f, s.grid, s.b, s.behind);
    vec4 seen[2];
    tl_seen(f, q, seen[0], seen[1]);
    vec3 e = tl_rest(f, q) * mix(0.45, 1.0, open.z);
    for (int k = 0; k < 8; ++k) {
        uint l = tl_lamp_number(s.lamps, k);
        if (l == 255u) break;
        float part = seen[k >> 2][k & 3];
        if (part < 0.004) continue;
        vec3 d;
        float far;
        vec3 c = tl_lamp(f, l, s.p, d, far);
        e += c * (max(0.0, dot(s.n, d)) * part * (l == 0u ? open.x : open.y));
    }
    float through = tl_through(what);
    if (through > 0.0) e += through * open.x * tl_stored(f, s.t, s.b, !s.behind, s.p, -s.n);
    if ((s.grid.z & 16u) != 0u) e = tl_in_air(f, s.p + s.rode, s.n) * mix(0.45, 1.0, open.z);
    e *= f.strength.x;
    if ((what & 4u) != 0u) { // (a lamp's own parts glow where the title's light on them is above 1)
        float glow = clamp((tl_top(s.colour.xyz) - 0.9) / 0.5, 0.0, 1.0);
        e = mix(e, s.colour.xyz * uintBitsToFloat(s.mesh[1].x), glow * glow * (3.0 - 2.0 * glow));
    }
    // The title's shader takes from a polished stone what its mirror gives
    // back, by the mask's own detail: unpolished joints between tiles, which
    // give up nothing, stand out as bright lines. It is given back here, and
    // taken by the mask's mean over a sixteenth of its picture.
    int mask = int(s.mesh[2].z);
    if (mask >= 0 && s.flat_one.y > 0.9) {
        float turn = 1.0 - abs(dot(s.n, normalize(tl_room_way(f, view))) * uintBitsToFloat(s.mesh[3].y));
        float own = clamp(picture(mask, int(s.mesh[2].w), s.uv, s.along_x, s.along_y).y * turn, 0.0, 1.0);
        float mean = clamp(picture(mask, int(s.mesh[2].w), s.uv, vec2(1.0 / 16.0, 0.0), vec2(0.0, 1.0 / 16.0)).y * turn, 0.0, 1.0);
        e *= (1.0 - mean) / max(1.0 - own, 0.25);
    }
    if (mask >= 0 || uintBitsToFloat(s.mesh[3].x) > 0.0) { // the mirror: the four rays nearest on the same plane
        float gloss, w = mirroring(f, s, tl_unit(tl_room_way(f, view)), gloss);
        if (w > 0.002) {
            ivec2 half_size = (size + 1) / 2;
            vec2 at = (vec2(pixel) - 0.5) * 0.5;
            ivec2 base = ivec2(floor(at));
            at -= vec2(base);
            TlWords words = TlWords(f.half_);
            vec4 sum = vec4(0.0);
            for (int k = 0; k < 4; ++k) {
                ivec2 o = base + ivec2(k & 1, k >> 1);
                if (o.x < 0 || o.y < 0 || o.x >= half_size.x || o.y >= half_size.y) continue;
                uint from = uint(o.y * half_size.x + o.x) * 4u;
                float there = uintBitsToFloat(words.w[from + 3u]);
                if (there <= 0.0 || abs(there - s.deep) > 0.04 * s.deep) continue;
                float part = ((k & 1) != 0 ? at.x : 1.0 - at.x) * ((k >> 1) != 0 ? at.y : 1.0 - at.y) + 0.001;
                sum += vec4(tl_unpack(words.w[from + 2u]) * part, part);
            }
            // (The extra gloss goes through the title's own mirror: so much more in it.)
            vec3 seen_there = sum.xyz / max(sum.w, 1e-6) * (1.0 + gloss / (max(w, 0.05) * max(uintBitsToFloat(s.mesh[3].z), 0.5)));
            // (So that the title's gain and power over it give that colour again.)
            float gain = uintBitsToFloat(s.mesh[3].z), power = uintBitsToFloat(s.mesh[3].w);
            if (f.sky.w != 0.0 && gain > 0.1 && power > 0.25) seen_there = pow(max(seen_there / gain, vec3(1e-5)), vec3(1.0 / power));
            TlWords(f.mirror).w[i] = tl_pack(seen_there);
            e *= 1.0 - 0.4 * gloss;
        }
    }
    light.w[i] = tl_pack(e);
}
)";

// ------------------------------------------------------------- the beams

// How far the light of each lamp with a beam gets, 64 x 64 ways round its axis.
constexpr std::string_view kReach = R"(
layout(local_size_x = 64) in;
void main() {
    TlFrame f = TlFrame(job.frame);
    uint i = gl_GlobalInvocationID.x;
    if (i >= min(f.many.y, 8u) * 4096u) return;
    TlRows l = TlRows(f.lamps);
    uint lamp = min(f.beam_lamps[i >> 14][(i >> 12) & 3u], f.counts.w - 1u) * 10u;
    vec2 g = (vec2(i & 63u, (i >> 6) & 63u) + 0.5) / 32.0 - 1.0;
    vec3 way = normalize(tl_basis(tl_unit(l.v[lamp + 1u].xyz)) * vec3(g * 0.56, 1.0)), from = l.v[lamp].xyz + 250.0 * way;
    uint t, k;
    vec2 b;
    float shows = l.v[lamp + 2u].w > 0.0 ? l.v[lamp + 2u].w : 3300.0, most = shows - 100.0, far = most, near;
    bool met = tl_room_nearest(f, from, way, most, t, b, far);
    vec3 at = tl_world_point(f, from), d = tl_world_way(f, way);
    if (tl_nearest(f, at, d, met ? far : most, t, k, b, near)) {
        met = true;
        far = near;
    }
    TlWords(f.reach).w[i] = floatBitsToUint(met ? far + 250.0 : 1e5);
}
)";
// How far a beam shows at a pixel: to the room, to what moves, and to whatever
// else the title has drawn there. Hair above all: it is in none of our own
// pictures (kThingVertex), and with the wall behind it for an end the haze
// before that wall lay over the hair, as if one saw through it.
constexpr std::string_view kBeamsEnd = R"(
layout(set = 0, binding = 0) uniform sampler2D scene_depth;
float beam_end(TlFrame f, ivec2 pixel) {
    uint i = uint(pixel.y) * f.size.x + uint(pixel.x);
    float deep = min(uintBitsToFloat(TlWords(f.depth).w[i]), uintBitsToFloat(TlWords(f.open_depth).w[i]));
    if (job.tested != 0u) {
        vec2 lens = uintBitsToFloat(job.list); // (of the title's camera, for its depth as it is kept)
        float d = texelFetch(scene_depth, pixel, 0).x + lens.y;
        if (d * lens.x > 0.0) deep = min(deep, lens.x / d);
    }
    return deep;
}
)";
// Their light in the haze, at half the picture's size: twelve steps through each cone.
constexpr std::string_view kBeams = R"(
layout(local_size_x = 8, local_size_y = 8) in;
float speck(ivec3 v) {
    uint h = uint(v.x) * 374761393u + uint(v.y) * 668265263u + uint(v.z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 65535u) / 65535.0;
}
float cloud(vec3 p) {
    ivec3 v = ivec3(floor(p));
    vec3 a = p - vec3(v);
    a = a * a * (3.0 - 2.0 * a);
    float o = 0.0;
    for (int i = 0; i < 8; ++i) {
        ivec3 k = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        vec3 w = mix(1.0 - a, a, vec3(k));
        o += speck(v + k) * w.x * w.y * w.z;
    }
    return o;
}
void main() {
    TlFrame f = TlFrame(job.frame);
    ivec2 p = ivec2(gl_GlobalInvocationID.xy), half_size = ivec2((f.size.xy + 1u) / 2u);
    if (p.x >= half_size.x || p.y >= half_size.y) return;
    ivec2 pixel = min(p * 2, ivec2(f.size.xy) - 1);
    float deep = beam_end(f, pixel);
    vec3 view = tl_room_way(f, tl_view(f, vec2(pixel) + 0.5)), o = tl_room_point(f, f.eye.xyz), sum = vec3(0.0);
    float longer = length(view), end = min(deep * longer, 1e6);
    vec3 d = view / max(longer, 1e-6);
    const float kWide = 0.55;
    float start = fract(52.9829189 * fract(dot(vec2(p), vec2(0.06711056, 0.00583715))));
    TlRows lamps = TlRows(f.lamps);
    for (uint c = 0u; c < min(f.many.y, 8u); ++c) {
        uint lamp = min(f.beam_lamps[c >> 2][c & 3u], f.counts.w - 1u) * 10u;
        vec3 place = lamps.v[lamp].xyz, axis = tl_unit(lamps.v[lamp + 1u].xyz);
        int cones = clamp(int(lamps.v[lamp + 1u].w), 0, 4);
        float shows = lamps.v[lamp + 2u].w, strong = shows > 0.0 ? lamps.v[lamp + 3u].w : abs(place.x) > 3000.0 ? 0.7 : 1.0;
        float kLong = shows > 0.0 ? shows : 3300.0;
        vec3 to = place - o;
        float middle = dot(to, d);
        vec3 off = to - d * middle;
        float inside = kLong * kLong - dot(off, off);
        if (inside <= 0.0) continue;
        inside = sqrt(inside);
        float t0 = max(1.0, middle - inside), t1 = min(end, middle + inside);
        if (t1 <= t0) continue;
        // The part of the way inside its cone.
        float c2 = 1.0 / (1.0 + kWide * kWide), dv = dot(d, axis), cv = dot(-to, axis);
        float A = dv * dv - c2, B = 2.0 * (dv * cv - dot(d, -to) * c2), C = cv * cv - dot(to, to) * c2, D = B * B - 4.0 * A * C;
        if (D <= 0.0) {
            if (A < 0.0) continue;
        } else if (abs(A) > 1e-6) {
            float root = sqrt(D), x0 = (-B - root) / (2.0 * A), x1 = (-B + root) / (2.0 * A);
            if (x0 > x1) { float z = x0; x0 = x1; x1 = z; }
            if (A < 0.0) {
                if (cv + dv * x0 <= 0.0 && cv + dv * x1 <= 0.0) continue;
                t0 = max(t0, x0);
                t1 = min(t1, x1);
            } else if (dv > 0.0) t0 = max(t0, x1);
            else t1 = min(t1, x0);
        }
        if (t1 <= t0) continue;
        mat3 turned = tl_basis(axis);
        float each = (t1 - t0) / 12.0;
        for (int k = 0; k < 12; ++k) {
            vec3 x = o + d * (t0 + (float(k) + start) * each), v = x - place;
            float far = max(length(v), 1.0);
            vec3 u = v / far;
            float a = dot(u, axis), fades = 1.0 - far / kLong;
            if (fades <= 0.0 || a <= 0.01) continue;
            vec3 e = vec3(0.0);
            for (int j = 0; j < cones; ++j) {
                vec4 cone = lamps.v[lamp + 2u + uint(j)];
                if (cone.x <= 0.92 || a <= cone.y) continue;
                float w = clamp((a - cone.y) / max(1e-4, cone.x - cone.y), 0.0, 1.0);
                e += lamps.v[lamp + 6u + uint(j)].xyz * (w * w * (3.0 - 2.0 * w));
            }
            if (tl_top(e) <= 0.0) continue;
            float seen = 1.0;
            if (far >= 260.0) {
                vec2 g = vec2(dot(u, turned[0]), dot(u, turned[1])) / (a * 0.56) * 32.0 + 31.5;
                ivec2 g0 = ivec2(floor(g));
                g -= vec2(g0);
                seen = 0.0;
                for (int j = 0; j < 4; ++j) {
                    ivec2 z = clamp(g0 + ivec2(j & 1, j >> 1), ivec2(0), ivec2(63));
                    float gets = uintBitsToFloat(TlWords(f.reach).w[c * 4096u + uint(z.y * 64 + z.x)]);
                    seen += (gets > far ? 1.0 : 0.0) * ((j & 1) != 0 ? g.x : 1.0 - g.x) * ((j >> 1) != 0 ? g.y : 1.0 - g.y);
                }
            }
            float soft = far < 450.0 ? far * far / (450.0 * 450.0) : pow(far / 450.0, 0.9);
            float haze = 0.55 + 0.9 * (0.65 * cloud(x / 520.0) + 0.35 * cloud(x / 190.0));
            sum += e * (strong * seen * 1e6 / max(far * far, 1e5) / 3.14159 * soft * fades * haze * each * 1e-3);
        }
    }
    uint out_at = uint(p.y * half_size.x + p.x) * 2u;
    TlWords words = TlWords(f.beams);
    words.w[out_at] = tl_pack(sum * (f.strength.y * f.strength.x));
    words.w[out_at + 1u] = floatBitsToUint(min(deep, 1e6));
}
)";
constexpr std::string_view kWholeVertex = R"(
void main() {
    gl_Position = vec4(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0, 0.5, 1.0);
}
)";
constexpr std::string_view kBeamsFragment = R"(
layout(location = 0) out vec4 colour;
void main() {
    TlFrame f = TlFrame(job.frame);
    ivec2 pixel = ivec2(gl_FragCoord.xy), half_size = ivec2((f.size.xy + 1u) / 2u);
    if (uint(pixel.x) >= f.size.x || uint(pixel.y) >= f.size.y) discard;
    float deep = min(beam_end(f, pixel), 3e4);
    vec2 at = (vec2(pixel) - 0.5) * 0.5;
    ivec2 base = ivec2(floor(at));
    at -= vec2(base);
    TlWords words = TlWords(f.beams);
    vec4 sum = vec4(0.0);
    for (int k = 0; k < 4; ++k) {
        ivec2 o = clamp(base + ivec2(k & 1, k >> 1), ivec2(0), half_size - 1);
        uint from = uint(o.y * half_size.x + o.x) * 2u;
        float there = min(uintBitsToFloat(words.w[from + 1u]), 3e4);
        float w = (((k & 1) != 0 ? at.x : 1.0 - at.x) * ((k >> 1) != 0 ? at.y : 1.0 - at.y) + 0.001) / (1.0 + 20.0 * abs(there - deep) / max(deep, 1.0));
        sum += vec4(tl_unpack(words.w[from]) * w, w);
    }
    colour = vec4(sum.xyz / max(sum.w, 1e-6), 0.0);
}
)";

bool finite(const float* m, int n) {
    for (int i = 0; i < n; ++i) {
        if (!std::isfinite(m[i])) return false;
    }
    return true;
}

// p x a x b; and the inverse of one that only turns and moves.
void multiply(const float* a, const float* b, float* out) {
    float m[16];
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) m[4 * r + c] = a[4 * r] * b[c] + a[4 * r + 1] * b[4 + c] + a[4 * r + 2] * b[8 + c] + a[4 * r + 3] * b[12 + c];
    }
    std::memcpy(out, m, sizeof(m));
}
bool rigid(const float* m) {
    if (!finite(m, 16) || m[3] != 0 || m[7] != 0 || m[11] != 0 || m[15] != 1) return false;
    for (int a = 0; a < 3; ++a) {
        for (int b = a; b < 3; ++b) {
            const float d = m[4 * a] * m[4 * b] + m[4 * a + 1] * m[4 * b + 1] + m[4 * a + 2] * m[4 * b + 2];
            if (std::fabs(d - (a == b ? 1.0f : 0.0f)) > 1e-3f) return false;
        }
    }
    return true;
}
void turned_back(const float* m, float* out) {
    float o[16] = {m[0], m[4], m[8], 0, m[1], m[5], m[9], 0, m[2], m[6], m[10], 0, 0, 0, 0, 1};
    for (int c = 0; c < 3; ++c) o[12 + c] = -(m[12] * o[c] + m[13] * o[4 + c] + m[14] * o[8 + c]);
    std::memcpy(out, o, sizeof(o));
}

TracedFrame::Address words(VkDeviceAddress a) { return {static_cast<uint32_t>(a), static_cast<uint32_t>(a >> 32)}; }

void no_light(const std::string& why) {
    std::fprintf(stderr, "ttt2: GPU: no traced light: %s: the game's own light\n", why.c_str());
}

// Work for the drawing queue from another thread than the renderer's: each run() is recorded, submitted and waited for.
class Errands {
public:
    Errands(Context& context, std::mutex& queue) : context_(context), queue_(queue) {
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = context.queue_family;
        VK_CHECK(vkCreateCommandPool(context.device, &pci, nullptr, &pool_));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = pool_;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(context.device, &ai, &commands_));
        const VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(vkCreateFence(context.device, &fci, nullptr, &fence_));
    }
    Errands(const Errands&) = delete;
    Errands& operator=(const Errands&) = delete;
    ~Errands() {
        vkDestroyFence(context_.device, fence_, nullptr);
        vkDestroyCommandPool(context_.device, pool_, nullptr);
    }
    template <typename Record>
    void run(const Record& record) {
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        VK_CHECK(vkBeginCommandBuffer(commands_, &begin));
        record(commands_);
        between(); // (for whatever is submitted later, the renderer's drawing too)
        VK_CHECK(vkEndCommandBuffer(commands_));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &commands_;
        {
            std::lock_guard lock(queue_);
            VK_CHECK(vkQueueSubmit(context_.queue, 1, &si, fence_));
        }
        VK_CHECK(vkWaitForFences(context_.device, 1, &fence_, VK_TRUE, UINT64_MAX));
        VK_CHECK(vkResetFences(context_.device, 1, &fence_));
    }
    void between() {
        VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &b;
        vkCmdPipelineBarrier2(commands_, &d);
    }

private:
    Context& context_;
    std::mutex& queue_;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    VkCommandBuffer commands_ = VK_NULL_HANDLE;
    VkFence fence_ = VK_NULL_HANDLE;
};

} // namespace

// The stage in one of its states (whole; after something of it broke),
// each worked out for itself, with all of it that is there then.
struct Renderer::LightPlace {
    std::vector<RoomLight::Mark> marks;
    float settings = 0;
    std::vector<RoomLight::Added> added;
    std::vector<RoomLight::OwnLook> own_looks;
    std::vector<RoomLight::Loose> loose;

    // On the GPU: one buffer of all its tables, its structure, its pictures.
    Buffer tables, structures;
    VkDeviceAddress vertices = 0, triangles = 0, meshes = 0, lamps = 0, bulbs = 0, rest = 0, seen[2] = {}, air = 0, air_lamps = 0, air_seen = 0, lists = 0;
    uint32_t counts[4] = {}, bulb_count = 0, air_count = 0;
    int32_t grid[4] = {};
    float grid_at[4] = {};
    VkAccelerationStructureKHR bottom = VK_NULL_HANDLE, top = VK_NULL_HANDLE;
    VkDeviceAddress top_address = 0;
    std::vector<Image> images;                              // its own; those the other place has too are only there
    std::vector<VkImageView> pictures;                      // all it shows, in its numbers' order
    std::unordered_map<uint32_t, VkImageView> known_images; // by the title's number
    VkDescriptorSet set = VK_NULL_HANDLE;
    // Our drawing of it: its triangles' numbers by how they are culled, solid and tested.
    struct List {
        uint32_t first, count;
        VkCullModeFlags cull;
        bool tested;
    };
    std::vector<List> draws;
    std::vector<RoomLight::OwnLook> painted, plain;
    std::vector<RoomLight::Loose> shades, under_water, water, small_looks, small_painted, as_is;
    RoomLight::Ride ride;
    std::vector<RoomLight::Flare> flares;
    std::vector<RoomLight::Pulse> pulses;
    std::vector<RoomLight::Passing> passings;
    bool outdoors = false;
    float sky[4] = {}; // (the fourth: 0, or with plain_mirrors sky_colour)
    float thrown = 0;
    bool bright_mirrors = false, lamps_in_water = false;
    float sight = 9e5f, hair = 0;
    RoomLight::Eye eye;
    bool backs = false;
    // Its field, if it has one: each tile with a structure of its own.
    struct GroundPart {
        VkDeviceAddress vertices = 0, indices = 0;
        uint32_t triangles = 0, last = 0;
        uint8_t cull = 0;
        bool tested = false, thin = false;
        int32_t picture = 0;
        latte::RayCaster row{};
        uint32_t first_draw = 0, draws = 0;
    };
    struct GroundDraw { // one of the title's
        RoomLight::Field::Draw of;
        uint32_t tile;
        uint64_t seen_frame = 0;
        bool faded = false; // the last time: the title shows what is behind it (tulips close to the camera)
    };
    std::vector<GroundDraw> ground_draws;
    struct Ground {
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        VkDeviceAddress structure = 0;
        uint32_t first = 0, parts = 0;
        float world[16] = {}; // as the file has it
        // As the title draws it: a tile in the world. What moves by itself, in the stage: the stage turns with the fight,
        // and what stands a long way off in it goes metres a picture without moving there.
        Followed<16> seen;
        uint64_t seen_frame = 0;
        bool moves = false;
        float drawn[16] = {}; // (then: in the world, in the picture `seen_frame`: until where the stage stands is known too)
        float given[3] = {};  // (then: where this pass's light has it, for the statistics)
        uint64_t given_pass = 0;
    };
    std::vector<GroundPart> ground_parts;
    std::vector<Ground> ground;
    float ground_step = 0;
    Buffer ground_structures;
    struct Run { // of one mesh, in those
        uint32_t first, count, mesh;
    };
    std::vector<Run> runs;
    ShownMeshes meshes_shown;
    uint32_t beam_lamps[8] = {}, beams = 0, bursts = 0;
    float gloss[2][4] = {};
    RoomLight::Look look;
    float grid_step[4] = {};
    VkDeviceAddress burst_seen = 0, burst_air = 0;
    Buffer air_now;
    VkDeviceSize memory = 0;
    bool strongest_leads = false, deep_snow = false, plain_maps = false, ground_mirrors = false;
};

struct Renderer::RayLight {
    const stage::Hand* hand = nullptr; // which stage's it is (none: a test's file)
    bool studio = false;               // the intros': fighters alone, no room is drawn
    VkBuffer no_room = VK_NULL_HANDLE; // (then: `size.pixels` as far as it says that at every pixel)
    uint64_t studio_at = 0;            // (then: what had been submitted when this pass's tables were written)
    RoomLight::Seeing seeing;
    float strength = 1.0f, haze = 0.012f; // (haze: what the air throws back of a beam, for each metre of it)

    static constexpr size_t kPlaces = 2;
    LightPlace* places[kPlaces] = {}; // whole, broken; the second comes a little later
    size_t here = 0;                  // which of them the title shows
    uint64_t snow_seen = 0;           // the last frame with deep snow in it
    float exposure = 0.5f;            // the scene's, as its last draw had it (for the deep snow, whose shader has none)
    LightPlace& place() const { return *places[here]; }
    uint32_t many = 0;                // pictures: as many as the passes know, no place has more
    VkSampler samplers[9] = {};

    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE, things_layout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE, things_pool = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline draw = VK_NULL_HANDLE, rays = VK_NULL_HANDLE, light = VK_NULL_HANDLE;
    VkPipeline bursts_in_air = VK_NULL_HANDLE, vertex_light = VK_NULL_HANDLE, draw_things = VK_NULL_HANDLE, thing_rays = VK_NULL_HANDLE, thing_even = VK_NULL_HANDLE;
    VkPipeline mirror = VK_NULL_HANDLE, mirror_even = VK_NULL_HANDLE, reach = VK_NULL_HANDLE, beam = VK_NULL_HANDLE;
    std::string head; // (of every pass's text)
    std::unordered_map<uint32_t, VkPipeline> lay_beams; // by the scene's format
    // (The two of the beams: no pictures of the room, the scene's depth in their place.)
    VkDescriptorSetLayout beam_set = VK_NULL_HANDLE;
    VkPipelineLayout beam_layout = VK_NULL_HANDLE;
    VkSampler beam_sampler = VK_NULL_HANDLE;

    // For the picture: which triangle, its depth, and a buffer of four words a
    // pixel. As large as the largest so far: the title changes its scene's
    // width while it runs, and takes the left part then.
    struct Size {
        uint32_t width = 0, height = 0;
        Image numbers, depth;
        Buffer pixels;
        bool field = false; // with a plane for ground that repeats
    } size;

    struct Frame {
        Buffer buffer;
        uint64_t value = 0;
        VkDescriptorSet pictures = VK_NULL_HANDLE; // the moving things'
    } frames[kFrames];

    // What moves: this pass's, and what the scene's draws of each showed of it
    // the last time (its culling, its picture, whether it is hair).
    std::vector<MovingThing> things;
    struct Shown {
        uint64_t frame = 0;
        uint8_t cull = 0;
        bool clockwise = false;
    };
    std::unordered_map<uint64_t, Shown> shown_things;
    Buffer vertex_lit;
    struct Lit {
        VkDeviceAddress buffer;
        uint32_t first, count;
    };
    std::vector<Lit> lit;
    uint32_t pictures_given = 0; // of this pass's things
    std::vector<VkImageView> given; // which, by their number
    struct Corner {
        uint32_t buffer = UINT32_MAX, offset = 0;
    };
    std::unordered_map<const ShaderModule*, Corner> corners;
    std::unordered_map<const ShaderModule*, bool> hair_shaders;
    static uint64_t draw_key(uint32_t address, uint32_t count) { return uint64_t{address} << 32 | count; }

    // The stage's fireworks: read beside the loading.
    std::future<std::optional<fireworks::Show>> reading;
    std::optional<fireworks::Show> show;
    fireworks::StageFrames stage_frames;
    StageClock clock;
    double frames_now = 0; // (the title's last picture's)
    uint64_t clocked = 0;
    float burst_strength = 90.0f;
    std::vector<fireworks::Light> burning;
    // A fire on a sheet of its moments (RoomLight::Flare): which one its last draw showed, and when by the stage's clock.
    // It burns on by that clock while the camera looks away and the title does not draw it.
    float flare_moment = -1;
    double flare_seen = 0;
    std::vector<std::array<float, 3>> pulse_seen; // the material's colour in the last draw of each of the place's `pulses`
    std::vector<PassedBy> passed; // one for each of the place's `passings`
    // The matrix of the picture the title throws over the place, as a lit draw of its pictures had it; and this pass's.
    Followed<16> thrown;
    float thrown_now[4][4] = {};
    uint64_t thrown_pass = 0;
    uint64_t thrown_passes = 0, passing_passes = 0; // (for the statistics: with that light in them; how much of it, where the train is)
    float passing_most = 0, gone_by = 0;
    // Another fight begins: what the last one left moving, and nothing of this one has shown yet, is not there.
    void begins() {
        passed.clear();
        flare_moment = -1;
        pulse_seen.clear();
        thrown.forget();
        ridden.place.forget();
    }

    Buffer reached;
    uint64_t beams_done = 0;
    const Target* scene = nullptr; // what the last pass that drew the room drew it into
    const Target* scene_depth = nullptr; // and its depth; what makes that a distance (kBeamsEnd)
    float scene_lens[2] = {};
    uint32_t frame = 0;

    // The pass being drawn (a frame's, or an extra frame's).
    uint64_t pass = 1, prepared = 0, room_done = 0;
    size_t prepared_place = 0, room_place = 0; // what they were done for
    VkDeviceSize room_at = kSlice;             // the slice of the last
    uint64_t changed = 0;                      // the pass in which the title showed the other place first
    uint64_t lit_frame = 0;    // the last whose draws had the new light
    bool failed = false;       // no structures this time: the title's light for the pass
    uint64_t marked_frame = 0; // the last that drew the stage's mark
    float stage[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // room -> world, as last seen
    Followed<16> stood_at;                                              // the same, as the title's pictures had it
    struct Part {
        const ShaderModule* vs;
        uint32_t count;
        float world[16];
    };
    std::vector<Part> parts, last_parts; // the stage's draws with a place, this pass's and the last one's
    struct Drew {
        uint32_t indices;
        float start[3], at[3]; // its first vertex: in the model, in the world
    };
    std::vector<Drew> drew; // the scene's draws of this pass
    ShownMeshes::View view{}; // its camera, in the world
    float marked[16] = {};
    bool marked_alone = false; // (that mark is this state's alone)
    // What only the state after a break has, known before its light is there. Seen without that light: the title shows
    // it in its own from the next picture on (`away`), though some marks of the state before are still drawn.
    std::vector<RoomLight::Mark> later;
    bool broke = false, away = false;
    // A wall that only goes (RoomLight::Loose::torn): its pieces were seen to fly while the light of the state without it
    // was not there yet, or nobody saw them, but the wall was missed in so many pictures running.
    static constexpr uint32_t kMissed = 8;
    bool torn = false, tears = false; // (tears: the stage has such a wall)
    uint32_t missed = 0;
    uint64_t stood = 0; // the last pass that drew it
    RoomLight::Told told;
    // Where the body that rides stands in the stage: as its last mark drawn said
    // (in the title's shadow map if it is drawn there), else a step further.
    struct {
        float world[16] = {}, file[3] = {}; // the mark's, as one of the title's pictures drew it, until where the stage stands is known too
        uint64_t drawn = 0;
        Followed<3> place;
    } ridden;
    bool marked_now = false, stage_now = false; // (stage_now: `stage` is this pass's)

    std::unordered_map<const ShaderModule*, VertexLight> vertex_lights;
    std::unordered_map<const ShaderModule*, LitBy> pixel_lights;

    uint32_t shown[2] = {}; // the last pass's size
    VkQueryPool queries = VK_NULL_HANDLE;
    bool query_written[kFrames] = {};
    uint32_t stamped = 0; // this pass's, a bit each: what is done twice (the room, when something broke in the middle) is timed once
    static_assert(2 * kParts <= 32);
    double window = 0, sum[kParts] = {}, whole = 0, most = 0;
    uint64_t times[kParts] = {}, timed = 0, lit_draws = 0, plain_draws = 0, left_out = 0, passes = 0;
    // How far what moves was drawn from where it was taken to be for the light (mm): in the title's pictures, in extra frames.
    struct {
        float most = 0;
        uint64_t draws = 0;
    } off_by[2];
    uint64_t rode = 0; // (the pass of an extra frame in which what rides was looked at)
    void drawn_at(const PictureTime& time, const float* taken, const float* drawn) {
        auto& o = off_by[time.extra];
        for (int c = 0; c < 3; ++c) o.most = std::max(o.most, std::fabs(taken[c] - drawn[c]));
        ++o.draws;
    }
    uint64_t own_draws = 0, own_skinned = 0; // (what stays the title's: RoomLight::as_is)
};

bool ray_light_forced() {
    static const bool forced = [] {
        const char* v = std::getenv("TTT2_RT_LIGHT");
        return v != nullptr && *v != '\0';
    }();
    return forced;
}

// The level in use: the start's, then what light_settings() sets (the gpu thread, between two frames).
static std::atomic<int>& level_in_use() {
    static std::atomic<int> level{[] {
        if (!ray_light_forced()) return static_cast<int>(host::display::chosen().ray_tracing);
        const char* v = std::getenv("TTT2_RT_LIGHT");
        return std::strcmp(v, "1") == 0 ? 1 : std::strcmp(v, "2") == 0 ? 2 : 0;
    }()};
    return level;
}
int ray_light_level() { return level_in_use(); }

bool ray_light_asked() { return ray_light_level() != 0; }

// ------------------------------------------------------------------ start

void Renderer::light_start() {
    {
        // What the game's Options say of it (gpu/graphics_can.h).
        std::string lacks = ray_light_lacks(ctx_.physical);
        if (lacks.empty() && ctx_.rays_refused) lacks = VK_KHR_RAY_QUERY_EXTENSION_NAME;
        if (lacks.empty() && caches_.on()) lacks = "host-coherent memory the processor caches"; // (Renderer's constructor)
        const bool now = lacks.empty() && ctx_.ray_query && ctx_.many_pictures && (rays_ != nullptr || !ray_light_asked());
        std::lock_guard lock(g_can_mutex);
        g_can = {now, std::move(lacks), ray_light_forced(), ctx_.properties.deviceName};
    }
    if (!ray_light_asked()) return;
    if (rays_ == nullptr || !ctx_.many_pictures) return no_light("the device has no ray queries, or cannot choose among many pictures");
    if (!ray_share()) return no_light("the device has no quad operations in pixel shaders");
    if (const char* panel = std::getenv("TTT2_NR_PANEL"); panel != nullptr && std::strcmp(panel, "1") == 0) nr_panel::start_rays();
    const char* path = std::getenv("TTT2_RT_LIGHT_ROOM");
    if (path == nullptr || *path == '\0') return light_make();
    // (A room from a file, for tests.)
    RoomLight room;
    std::string why;
    if (!read_room_light(path, room, why)) return no_light("the stage's room: " + why);
    light_ = light_load(room, why);
    if (light_ == nullptr) return no_light(why);
    if (room.bursts != 0) {
        light_->reading = std::async(std::launch::async, []() -> std::optional<fireworks::Show> {
            std::string why;
            auto stage = stage::load(stage::bar(), why);
            if (!stage) {
                std::fprintf(stderr, "ttt2: GPU: traced light: no fireworks: the stage: %s\n", why.c_str());
                return std::nullopt;
            }
            return std::move(stage->fireworks);
        });
    }
}

// The room of a stage with numbers of its own (gpu/stages/), made when the
// title reads the stage's files; that of the stage before is let go first.
// It is read from them, its light traced (room_tracer.h), all of it brought to the card.
// All that on a thread of its own, the work for the card in small pieces:
// no frame waits. Until it is there, the stage has the title's light.
struct Renderer::LightMaking {
    // What the reader of the title's files says (it may outlive this).
    struct Wanted {
        std::mutex mutex;
        std::condition_variable changed;
        const stage::Hand* wanted = nullptr; // the last whose files were read; what is there or being made: `making`
        const stage::Hand* making = nullptr;
        bool over = false, stopped = false; // (stopped: in the middle of making one, for another)
        double since = 0;
        RoomTracer* tracer = nullptr;
        std::atomic<const stage::Hand*> twin{nullptr}; // one was read that looks like this stage and is not

        void want(const stage::Hand* hand) {
            std::lock_guard lock(mutex);
            wanted = hand;
            if (making == hand) return;
            since = now_ms();
            if (tracer != nullptr) tracer->stop(), stopped = true; // (another stage's: nobody waits for it any more)
            changed.notify_all();
        }
    };
    std::shared_ptr<Wanted> state = std::make_shared<Wanted>();
    bool given = false;              // (the thread's own) the last it made was
    std::atomic<bool> settled{false}; // the thread is through with the last stage it took up, whatever became of it
    std::atomic<bool> let_go{false}; // asked of the renderer: whatever it has of a stage
    std::atomic<RayLight*> made{nullptr};
    std::atomic<LightPlace*> made_broken{nullptr};
    // The scene that is on, by its frames: so many without one end it, so many of it are its beginning.
    static constexpr uint64_t kGap = 5, kBegun = 60;
    uint64_t scene_first = 0, scene_last = 0;
    std::atomic<double> scene_at = 0; // (when, for the tracing thread)
    // Its camera, while a second place waits.
    float view[16] = {};
    uint64_t viewed = 0;
    CameraStep step;
    bool jumped = false;
    bool late = false; // (said once a fight)
    std::thread thread;
    std::atomic<bool> ended{false}; // (it is through: joining it takes no time)

    // It is to end: at once between two stages, else as soon as it can.
    void end() {
        {
            std::lock_guard lock(state->mutex);
            state->over = true;
            if (state->tracer != nullptr) state->tracer->stop();
        }
        state->changed.notify_all();
    }

    // The fighters' intros.
    struct {
        std::atomic<RayLight*> made{nullptr};
        RayLight* light = nullptr; // (in light_ while one is on)
        RayLight* stage = nullptr; // (then: what was there)
        bool on = false;
        bool select = false; // (then: not for an intro but for the select screen's fighters)
        studio::Light wall;
        // The wall as one of the title's pictures draws it, a half after the other; and its sheet of moments.
        uint64_t drawn = 0; // which picture
        uint32_t halves = 0;
        studio::Half half[2];
        studio::HalfLight half_light[2] = {};
        float power[2][3] = {}, times[2][3] = {};
        uint64_t of_sheet[2] = {};
        studio::Sheet sheet;
        uint64_t sheet_hash = 0;
        uint32_t sheet_at = 0;
    } studio;
    // The stage's light, wherever it is.
    RayLight*& stage(RayLight*& shown) { return studio.on ? studio.stage : shown; }
};

// A graphics chip beside the processor: a stage's light takes it many seconds. (TTT2_RT_LIGHT_SLOW=1: as if it were one.)
static bool slow_chip(const Context& ctx) {
    static const bool asked = std::getenv("TTT2_RT_LIGHT_SLOW") != nullptr;
    return asked || ctx.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
}

void Renderer::light_make() {
    light_making_ = new LightMaking;
    // (A reader of the title's files stays for good: one for every maker there is going to be, told whose turn it is.)
    static std::mutex told;
    static std::weak_ptr<LightMaking::Wanted> now_making;
    {
        std::lock_guard lock(told);
        now_making = light_making_->state;
    }
    static std::once_flag watched;
    std::call_once(watched, [] {
        vfs::watch_entry_reads([](uint32_t entry) {
            std::shared_ptr<LightMaking::Wanted> state;
            {
                std::lock_guard lock(told);
                state = now_making.lock();
            }
            if (state == nullptr) return;
            for (const stage::Hand* const hand : stage::all_hands()) {
                if (std::find(hand->twins.begin(), hand->twins.end(), entry) != hand->twins.end()) state->twin = hand;
                if (entry != hand->first_entry) continue;
                state->twin = nullptr;
                state->want(hand);
            }
        });
    });
    light_wait().serve(true, slow_chip(ctx_) ? LightWait::kLongestSlow : LightWait::kLongest);
    light_making_->thread = std::thread([this, &making = *light_making_] {
        struct Ended {
            std::atomic<bool>& ended;
            ~Ended() { ended = true; }
        } ended{making.ended};
        LightMaking::Wanted& state = *making.state;
        light_studio_make();
        for (;;) {
            const stage::Hand* hand = nullptr;
            {
                std::unique_lock lock(state.mutex);
                state.changed.wait(lock, [&] { return state.wanted != state.making || state.over; });
                if (state.over) return;
                hand = state.making = state.wanted;
                state.stopped = false;
                making.settled = false;
                making.let_go = true;
                state.changed.wait(lock, [&] { return !making.let_go || state.over; });
                if (state.over) return;
                if (state.wanted != hand) continue;
            }
            making.given = false;
            light_make_one(*hand);
            making.settled = true;
            if (making.given) continue;
            std::lock_guard lock(state.mutex); // (tried again the next time its files are read, or at once if only another came between)
            state.making = nullptr;
            if (!state.stopped && state.wanted == hand) state.wanted = nullptr;
        }
    });
}

// The title has decided on a stage, before it reads the first of its files.
void Renderer::light_want(const stage::Hand& hand) { light_making_->state->want(&hand); }

// All of the light of the stage wanted last is in use, or it never will be.
bool Renderer::light_settled() const {
    const LightMaking& m = *light_making_;
    std::lock_guard lock(m.state->mutex);
    if (m.state->wanted == nullptr || rays_ == nullptr) return true; // (it failed)
    return m.state->wanted == m.state->making && m.settled && !m.let_go && m.made == nullptr && m.made_broken == nullptr;
}

void Renderer::light_make_one(const stage::Hand& hand) {
    LightMaking& making = *light_making_;
    LightMaking::Wanted& state = *making.state;
    const auto over = [&] { // (the program ends, or another stage comes)
        std::lock_guard lock(state.mutex);
        return state.over || state.wanted != &hand;
    };
    const auto fail = [&](const std::string& why) {
        if (!over()) no_light(why);
    };
    const bool own_queue = ctx_.trace_queue != VK_NULL_HANDLE;
    RoomTracer tracer({ctx_.physical, ctx_.device, own_queue ? ctx_.present_family : ctx_.queue_family, [&](VkCommandBuffer commands, VkFence fence) {
                           VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                           si.commandBufferCount = 1;
                           si.pCommandBuffers = &commands;
                           if (own_queue) return vkQueueSubmit(ctx_.trace_queue, 1, &si, fence);
                           std::lock_guard lock(queue_mutex_);
                           return vkQueueSubmit(ctx_.queue, 1, &si, fence);
                       }});
    {
        std::lock_guard lock(state.mutex);
        state.tracer = &tracer;
    }
    const auto done = [&] { // (light_stop() may be about to stop it)
        std::lock_guard lock(state.mutex);
        state.tracer = nullptr;
    };
    // (Its passes are compiled while the files are read.)
    auto passes = std::async(std::launch::async, [&] {
        std::string why;
        tracer.prepare(why);
        return why;
    });
    const double start = now_ms();
    std::string why;
    auto loaded = stage::load(hand, why);
    const std::string refused = passes.get();
    const double read = now_ms();
    const bool two = loaded && loaded->broken;
    if (ctx_.video_memory_left() < kRoomMemory) { // (the title's own things would have to make way)
        done();
        return fail("not enough video memory is left for a stage's room");
    }
    RoomLight room;
    TracerSettings settings;
    std::copy(hand.fight.begin(), hand.fight.end(), settings.burst_middle); // (the show's place, for both)
    const auto points = [&](const stage::Hand& h) {
        std::copy(h.points.middle.begin(), h.points.middle.end(), settings.points.middle);
        std::copy(h.points.low.begin(), h.points.low.end(), settings.points.low);
        std::copy(h.points.high.begin(), h.points.high.end(), settings.points.high);
        settings.points.near = h.points.near;
        settings.points.corners = h.points.corners;
        if (std::getenv("TTT2_RT_LIGHT_QUICK") == nullptr) settings.points.far_step = h.points.out_of_it * settings.coarser, settings.points.step = h.points.step * settings.coarser;
    };
    points(hand);
    settings.pause = own_queue ? 0.0f : 0.25f;
    settings.say_times = std::getenv("TTT2_RT_STATS") != nullptr;
    if (std::getenv("TTT2_RT_LIGHT_QUICK") != nullptr) { // (a rough one, for tests on a processor's driver)
        settings.points.step = 1000;
        settings.points.far_step = 6000;
        settings.points.finer = 1.5f;
        settings.rays = 0.1f;
        settings.piece_ms = 100;
        settings.pause = 0;
        if (std::atoi(std::getenv("TTT2_RT_LIGHT_QUICK")) == 2) { // (rougher still: there before a fight begins, for tests of what comes after it)
            settings.points.step = 3000;
            settings.points.far_step = 20000;
            settings.rays = 0.02f;
        }
    }
    // A graphics chip beside the processor, a phone's or a small computer's, is far slower at this than the card it was
    // made on (an Adreno 750: 96 s for a stage that takes that card 1 to 2): points further apart, fewer rays, longer
    // pieces, and the same stage is there in 10 s.
    if (std::getenv("TTT2_RT_LIGHT_QUICK") == nullptr && slow_chip(ctx_)) {
        settings.coarser = 2.5f;
        settings.rays = 0.4f;
        settings.usual_points = 900'000; // (10 s of an Adreno 750; the largest stages have two million of corners alone, 24 s)
        settings.piece_ms = 12;
        settings.pause = 0.1f;
        points(hand);
    }
    RayLight* light = nullptr;
    bool good = loaded && refused.empty() && !over();
    if (good) {
        light = new RayLight;
        auto drawing = std::async(std::launch::async, [&, many = static_cast<uint32_t>(std::max(loaded->scene.pictures.size(), two ? loaded->broken->pictures.size() : 0)), bursts = !loaded->scene.bursts.empty() || (two && !loaded->broken->bursts.empty()),
                                                       beams = !loaded->scene.beams.empty() || (two && !loaded->broken->beams.empty())] { light_passes(*light, many, bursts, beams); });
        good = tracer.trace(loaded->scene, settings, room, why);
        drawing.get();
    }
    if (!good) {
        done();
        light_free(light);
    }
    if (!loaded) return fail("the stage's files: " + why);
    if (!refused.empty()) return fail(refused);
    if (!good) return fail("the stage's room: " + why);
    const double traced = now_ms();
    if (ctx_.video_memory_left() < room_bytes(room) + kRoomSpare) { // (the title took some of it meanwhile)
        done();
        light_free(light);
        return fail("not enough video memory is left for the stage's room");
    }
    light = light_load(room, why, light);
    if (light == nullptr) {
        done();
        return fail(why);
    }
    light->show = std::move(loaded->fireworks);
    light->hand = &hand;
    if (two) std::copy_if(loaded->broken->marks.begin(), loaded->broken->marks.end(), std::back_inserter(light->later), [](const RoomLight::Mark& m) { return m.alone; });
    const LightPlace& first = *light->places[0];
    RayLight& whole = *light;
    making.given = true;
    making.made = light; // (the renderer's from here on; the first place's pictures stay as they are)
    std::fprintf(stderr, "ttt2: GPU: traced light: a room made from the stage's files in %.0f ms: read %.0f, traced %.0f, brought to the card %.0f\n",
                 now_ms() - state.since, read - start, traced - read, now_ms() - traced);

    // What a break opens, right after it.
    const auto without = [&](const std::string& reason) {
        done();
        if (!over()) std::fprintf(stderr, "ttt2: GPU: traced light: only until something of the stage breaks: %s\n", reason.c_str());
    };
    if (hand.broken == nullptr) return done();
    if (!two) return without("the stage's files: " + loaded->why_broken);
    // (Tests: TTT2_RT_LIGHT_LATER=<ms>: a slower card's; TTT2_RT_LIGHT_REFUSE=<n>: its n-th memory is not given, 0: that for what stays.)
    if (const char* s = std::getenv("TTT2_RT_LIGHT_LATER")) {
        std::unique_lock lock(state.mutex);
        state.changed.wait_for(lock, std::chrono::milliseconds(std::max(0, std::atoi(s))), [&] { return state.over; });
    }
    const char* const refuse = std::getenv("TTT2_RT_LIGHT_REFUSE");
    if (refuse != nullptr) settings.refuse = static_cast<uint32_t>(std::max(0, std::atoi(refuse)));
    if (ctx_.video_memory_left() < kRoomMemory) return without("not enough video memory is left");
    const double next = now_ms();
    points(*hand.broken);
    if (settings.piece_ms < 50) settings.beside_play = [&making] { return now_ms() - making.scene_at < 200; }; // (the first is waited for, this one hardly ever)
    if (const char* s = std::getenv("TTT2_RT_LIGHT_NIGHT")) { // (the sky's light there, to choose it by)
        for (float& n : loaded->broken->night) n *= std::clamp(static_cast<float>(std::atof(s)), 0.0f, 4.0f);
    }
    room = {};
    loaded->scene = {};
    if (!tracer.trace(*loaded->broken, settings, room, why)) return without(why);
    const double next_traced = now_ms();
    if (ctx_.video_memory_left() < room_bytes(room) + kRoomSpare) return without("not enough video memory is left for what was traced");
    LightPlace* const broken = light_fill(whole, room, &first, refuse != nullptr && settings.refuse == 0);
    done();
    if (broken == nullptr) return without("no memory");
    if (over()) return light_free(broken);
    making.made_broken = broken;
    std::fprintf(stderr, "ttt2: GPU: traced light: the place behind the break: %u triangles, %u points, %u lamps, %.0f MiB; traced %.0f ms, brought to the card %.0f; ready %.0f ms after the stage's first file\n",
                 broken->counts[0], broken->counts[1], broken->counts[3], static_cast<double>(broken->memory) / 1048576, next_traced - next, now_ms() - next_traced, now_ms() - state.since);
}

// (A draw into the title's shadow map: a scene with fighters is on.)
void Renderer::light_scene() {
    // (The select screen's: no fight's scene. Took it for one, the making of the coming fight's shaders would end here, and
    // the stage's light, which comes while one picks, would be late for the fight.)
    if (select_screen()) return;
    LightMaking& m = *light_making_;
    const PictureTime now = picture_time();
    if (!now.within(m.scene_last, LightMaking::kGap)) {
        m.scene_first = now.picture;
        // (The time a frame has to get ready was learnt in the menus, which need next to none.)
        constexpr double kLead = 0.010;
        if (light_ != nullptr && present_lead_.load() < kLead) present_lead_.store(kLead);
    }
    m.scene_last = now.picture;
    m.scene_at = now_ms();
    if (!replaying_) scene_picture_ = frame_number_;
}

// (A draw of the scene, its second place there but not in use yet.)
void Renderer::light_watch(const ShaderModule* vs, const abi::DrawConstants& dc) {
    LightMaking& m = *light_making_;
    if (m.viewed == frame_number_ || replaying_ || ((vs->info.constant_bank_mask >> kCameraBlock) & 1) == 0) return;
    const abi::Buffer& b = dc.vs_cb[kCameraBlock];
    DeviceBytes at;
    float view[16];
    if (b.size < 128 || !locate_bytes(b.address_lo | uint64_t{b.address_hi} << 32, 64, at) || at.host == nullptr) return;
    std::memcpy(view, at.host, 64);
    if (!rigid(view)) return;
    CameraStep step;
    if (m.viewed + 1 == frame_number_) {
        double turned = 0; // (the trace of the turn between the two)
        for (int c = 0; c < 3; ++c) {
            double moved = 0;
            for (int i = 0; i < 3; ++i) moved += double{view[12 + i]} * view[4 * c + i] - double{m.view[12 + i]} * m.view[4 * c + i];
            step.move[c] = moved;
            for (int i = 0; i < 3; ++i) turned += double{view[4 * c + i]} * m.view[4 * c + i];
        }
        step.turn = std::acos(std::clamp((turned - 1) / 2, -1.0, 1.0)) * 57.29577951;
        step.known = true;
        if (camera_cut(m.step, step)) m.jumped = true;
    }
    m.step = step;
    m.viewed = frame_number_;
    std::memcpy(m.view, view, sizeof(view));
}

void Renderer::light_made() {
    if (light_making_ == nullptr || light_leaving_) return;
    const bool studio = light_making_->studio.on; // (a fighter's intro: no stage is shown, whatever is ready may change)
    RayLight*& light = light_making_->stage(light_);
    if (light_making_->let_go && (studio || !light_on()) && !replaying_) { // (another stage is on its way, and this one no longer shown)
        light_free(light);
        light = nullptr;
        light_free(light_making_->made.exchange(nullptr));
        light_free(light_making_->made_broken.exchange(nullptr));
        {
            std::lock_guard lock(light_making_->state->mutex);
            light_making_->let_go = false;
        }
        light_making_->state->changed.notify_all();
        return;
    }
    if (light != nullptr) {
        if (studio) { // (its second place; both get their pictures as the stage is shown: light_hand_on. The load screen waits for it, and its fighters stand in the studio)
            if (light->places[1] == nullptr) light->places[1] = light_making_->made_broken.exchange(nullptr);
            return;
        }
        // (Its second place. Something may have broken before it was there: the title shows it in its own light
        // then, and goes on so until the scene ends or its camera jumps, so that nobody sees the light change.)
        LightMaking& making = *light_making_;
        if (making.made_broken == nullptr || light_->places[1] != nullptr) return;
        if (!light_on() && making.scene_last + LightMaking::kGap >= frame_number_ && !std::exchange(making.jumped, false)) return;
        light_->places[1] = light_making_->made_broken.exchange(nullptr);
        light_set(*light_->places[1]);
        light_size(render_w_, render_h_);
        return;
    }
    if (light_making_->made == nullptr) return;
    // (Late, on a slow card: a fight that has begun in the title's light keeps it to its end.)
    const LightMaking& m = *light_making_;
    if (!studio && m.scene_last + LightMaking::kGap >= frame_number_ && m.scene_first + LightMaking::kBegun < frame_number_) {
        if (!light_making_->late) std::fprintf(stderr, "ttt2: GPU: traced light: the stage's room came after the fight had begun: the game's own light to its end\n");
        light_making_->late = true;
        return;
    }
    light_making_->late = false;
    light = light_making_->made.exchange(nullptr);
    if (!studio) light_size(render_w_, render_h_); // (what it draws into: now, not in the scene's first picture)
}

// ------------------------------------------------------- the fighters' intros

// Once, before the first stage's room.
void Renderer::light_studio_make() {
    RayLight* light = new RayLight;
    light->studio = true;
    const RoomLight room = studio::room();
    std::string why;
    if (!room.sound(why)) {
        light_free(light);
        light = nullptr;
    } else {
        light_passes(*light, static_cast<uint32_t>(room.pictures.size()), false, false);
        light = light_load(room, why, light);
    }
    if (light == nullptr) std::fprintf(stderr, "ttt2: GPU: traced light: none in the fighters' intros: %s\n", why.c_str());
    light_making_->studio.made = light;
}

// The title's own word for it: an intro is a stage of its own (its "entry" stage), and that is the one that runs. True
// two pictures before the first is drawn, false in the last one.
static bool entry_stage_runs() {
    const auto word = [](uint32_t at) -> uint32_t {
        uint32_t v;
        if (at < 0x10000000 || at >= 0x50000000 || (at & 3) != 0 || !guest_memory_committed(at, 4)) return 0;
        std::memcpy(&v, guest_pointer(at), 4);
        return __builtin_bswap32(v);
    };
    const uint32_t entry = word(word(0x107F6274) + 1064), now = word(word(0x107F60AC) + 32);
    return entry != 0 && entry == now;
}

// One of the title's pictures is over: whether the next is an intro's.
void Renderer::light_studio() {
    if (light_making_ == nullptr) return;
    LightMaking& making = *light_making_;
    auto& s = making.studio;
    if (s.light == nullptr) s.light = s.made.exchange(nullptr);
    if (s.light == nullptr) return;
    const bool drawn = s.drawn == frame_number_ && s.halves == 2, intro = drawn || entry_stage_runs(), select = !intro && select_screen();
    const bool on = rays_ != nullptr && !replaying_ && (intro || select);
    const bool selected = std::exchange(s.select, select);
    if (selected != select) s.wall.stand(select), s.wall.forget();
    if (on != s.on) {
        if (on) {
            s.stage = light_;
            light_ = s.light;
            s.wall.forget();
            light_hand_on(s.stage, light_);
        } else {
            light_ = std::exchange(s.stage, nullptr);
            light_hand_on(s.light, light_);
            making.scene_first = frame_number_; // (what comes next is another scene)
        }
        s.on = on;
        if (std::getenv("TTT2_RT_STATS") != nullptr) std::fprintf(stderr, "ttt2: GPU: traced light: %s %s after picture %llu\n", select || selected ? "the select screen" : "a fighter's intro", on ? "begins" : "is over", static_cast<unsigned long long>(frame_number_));
    }
    if (!on) return;
    s.wall.step();
    RayLight& x = *light_;
    s.wall.place(x.stage + 12);
    x.marked_frame = frame_number_;
}

void Renderer::light_studio_tables() {
    studio::Light::Tables tables;
    light_making_->studio.wall.tables(light_->stage + 12, tables);
    std::memcpy(light_->frames[light_->frame].buffer.mapped + kStudioTables, &tables, sizeof(tables));
}

// The pictures as large as the scene: one set of them, for the light that is shown. (`to`: it is in light_ now, or none.)
void Renderer::light_hand_on(RayLight* from, RayLight* to) {
    if (from == nullptr || from->size.width == 0) return;
    submit(true); // (waits: what was sent reads them)
    const auto unbound = [&](RayLight& x) {
        VK_CHECK(vkResetDescriptorPool(ctx_.device, x.pool, 0));
        for (LightPlace* const p : x.places) {
            if (p != nullptr) p->set = VK_NULL_HANDLE;
        }
    };
    unbound(*from);
    const auto let_go = [&](RayLight::Size& size) {
        destroy_image(size.numbers);
        destroy_image(size.depth);
        ctx_.destroy_buffer(size.pixels);
        size = {};
    };
    if (to == nullptr) return let_go(from->size);
    unbound(*to);
    let_go(to->size);
    to->size = std::exchange(from->size, {});
    to->no_room = VK_NULL_HANDLE; // (the other's room is in it)
    for (LightPlace* const p : to->places) {
        if (p != nullptr) light_set(*p);
    }
}

// A draw of six corners (`indices`: as they go to the card): the wall's, if it is a half of it. (Solid, writes its
// depth, one picture and no light: the only such square of that size the title has. The grid of its LEDs and their glow
// are laid over it.)
void Renderer::light_wall(const Registers& regs, const uint32_t* indices, const ShaderModule* ps, const abi::DrawConstants& dc, const uint32_t* vb_address,
                          const Target* color, const Target* depth) {
    auto& s = light_making_->studio;
    constexpr uint32_t kStride = 56, kRows = 7 * 16;
    const uint32_t stride = (regs[kResourceBase + resource::kVsAttrib * resource::kWords * 4 + 8] >> 8) & 0x7FF;
    if (s.light == nullptr || color == nullptr || depth == nullptr || color->height != 720 || stride != kStride) return;
    if (((regs[reg::CB_COLOR_CONTROL] >> 8) & 1) != 0 || ((regs[reg::DB_DEPTH_CONTROL] >> 2) & 1) == 0 || ps->info.texture_mask != 1 || ((ps->info.constant_bank_mask >> 8) & 1) == 0) return;
    if (vb_address[0] == 0) return;
    studio::Corner six[6];
    for (uint32_t i = 0; i < 6; ++i) {
        const uint64_t at = (uint64_t{indices[i]} + dc.base_vertex) * kStride;
        if (at + kStride > dc.vb[0].size || !guest_memory_committed(vb_address[0] + static_cast<uint32_t>(at), kStride)) return;
        float row[kStride / 4];
        for (uint32_t k = 0; k < kStride / 4; ++k) {
            uint32_t w;
            std::memcpy(&w, guest_pointer(vb_address[0] + static_cast<uint32_t>(at)) + 4 * k, 4);
            row[k] = std::bit_cast<float>(__builtin_bswap32(w));
        }
        std::copy(row, row + 3, six[i].place);
        std::copy(row + 8, row + 11, six[i].colour);
        std::copy(row + 12, row + 14, six[i].uv);
    }
    studio::Half half;
    float material[kRows / 4]; // (its colour is multiplied by the rows 0 and 2, and raised to the row 6)
    DeviceBytes there;
    const abi::Buffer& b = dc.ps_cb[8];
    if (!studio::half_of(six, half) || b.size < kRows || !locate_bytes(b.address_lo | uint64_t{b.address_hi} << 32, kRows, there) || there.host == nullptr) return;
    std::memcpy(material, there.host, sizeof(material));
    if (!finite(material, 28)) return;
    // Its sheet, once.
    uint32_t words[7];
    for (uint32_t i = 0; i < 7; ++i) words[i] = regs[kResourceBase + (resource::kPsTexture * resource::kWords + i) * 4];
    const uint32_t format = words[1] >> 26, width = (words[0] >> 19) + 1, height = (words[1] & 0x1FFF) + 1;
    const Texture* const t = (words[6] >> 30) == (resource::kTypeValidTexture >> 30) && format == 0x31 ? texture(words) : nullptr; // (BC1)
    if (t == nullptr) return;
    if (s.sheet_hash != t->hash || s.sheet_at != words[2] || s.sheet.blocks.empty()) {
        const uint32_t across = (width + 3) / 4, down = (height + 3) / 4, pitch = (((words[0] >> 8) & 0x7FF) + 1) * 8 / 4, tall = (down + 7) & ~7u, mode = (words[0] >> 3) & 15;
        const uint32_t at = (words[2] << 8) & (gx2::is_macro_tiled(mode) ? ~0x700u : ~0u); // (those bits say how its tiles are laid, not where)
        if (pitch < across || !guest_memory_committed(at, pitch * tall * 8)) return;
        s.sheet = {width, height, std::vector<uint8_t>(size_t{across} * down * 8)};
        gpu::detile({guest_pointer(at), words[2], mode, 64, pitch, tall, 1, 1, false}, across, down, 0, 1, s.sheet.blocks.data());
        s.sheet_hash = t->hash;
        s.sheet_at = words[2];
    }
    if (s.drawn != frame_number_) s.drawn = frame_number_, s.halves = 0;
    if (s.halves >= 2) return;
    const uint32_t n = s.halves++;
    float times[3], power[3];
    for (int c = 0; c < 3; ++c) times[c] = material[c] * material[8 + c], power[c] = material[24 + c];
    const uint64_t of = s.sheet_hash ^ s.sheet_at;
    const auto same = [](const auto& a, const auto& b) { return std::equal(std::begin(a), std::end(a), std::begin(b)); };
    if (of != s.of_sheet[n] || !same(half.u, s.half[n].u) || !same(half.v, s.half[n].v) || !same(half.colour, s.half[n].colour) || !same(times, s.times[n]) || !same(power, s.power[n])) {
        studio::half_light(s.sheet, half, times, power, s.half_light[n]);
        s.of_sheet[n] = of;
        std::copy(times, times + 3, s.times[n]);
        std::copy(power, power + 3, s.power[n]);
    }
    s.half[n] = half;
    studio::Wall wall;
    if (s.halves != 2 || !studio::wall_of(s.half, s.half_light, wall)) return;
    s.wall.see(wall);
    // (It is drawn behind the fighter, after him: what he is lit by is this very picture's all the same, as long as nothing
    // of it is on its way to the card.)
    if (s.on && light_->prepared == light_->pass && light_->studio_at == submitted_) light_studio_tables();
}

// (On any thread, and with nothing of the renderer's that changes: a fresh
// one, given out whole. Its commands go to the queue in pieces of their own.)
Renderer::RayLight* Renderer::light_load(const RoomLight& room, std::string& why, RayLight* with_passes) {
    const double start = now_ms();
    std::unique_ptr<RayLight> fresh(with_passes != nullptr ? with_passes : new RayLight);
    RayLight& x = *fresh;
    if (with_passes == nullptr) light_passes(x, static_cast<uint32_t>(room.pictures.size()), room.bursts != 0, !room.beams.empty());
    if (const char* s = std::getenv("TTT2_RT_LIGHT_BURSTS")) x.burst_strength = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 1000.0f);
    if (const char* s = std::getenv("TTT2_RT_LIGHT_STRENGTH")) x.strength = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 10.0f);
    if (const char* s = std::getenv("TTT2_RT_LIGHT_HAZE")) x.haze = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 0.1f);
    x.places[0] = light_fill(x, room, nullptr, false);
    x.tears = std::any_of(room.loose.begin(), room.loose.end(), [](const RoomLight::Loose& l) { return l.torn; });
    if (x.places[0] == nullptr || !light_frames(x)) {
        light_free(fresh.release());
        why = "no memory for the stage's room";
        return nullptr;
    }
    std::fprintf(stderr, "ttt2: GPU: traced light (%s): a room of %u triangles, %u points, %u lamps, %.0f MiB, there in %.0f ms\n",
                 ray_light_level() == 2 ? "high" : "low", x.places[0]->counts[0], x.places[0]->counts[1], x.places[0]->counts[3], static_cast<double>(x.places[0]->memory) / 1048576, now_ms() - start);
    return fresh.release();
}

// The passes for a room of so many pictures, with fireworks and beams or not.
// (The compiler's work: beside the tracing of the room.)
void Renderer::light_passes(RayLight& x, uint32_t many, bool bursts, bool beams) {
    for (int i = 0; i < 9; ++i) {
        constexpr VkSamplerAddressMode modes[3] = {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
        VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        ci.magFilter = ci.minFilter = VK_FILTER_LINEAR;
        ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        ci.addressModeU = modes[i % 3];
        ci.addressModeV = modes[i / 3];
        ci.maxLod = 20;
        VK_CHECK(vkCreateSampler(ctx_.device, &ci, nullptr, &x.samplers[i]));
    }

    // The passes.
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorSetLayoutBinding bindings[3] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, many, stages, nullptr},
                                                      {1, VK_DESCRIPTOR_TYPE_SAMPLER, 9, stages, x.samplers},
                                                      {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, stages, nullptr}};
    VkDescriptorSetLayoutCreateInfo sci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sci.bindingCount = 3;
    sci.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &sci, nullptr, &x.set_layout));
    const VkDescriptorSetLayoutBinding thing_pictures{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kThingPictures, stages, nullptr};
    sci.bindingCount = 1;
    sci.pBindings = &thing_pictures;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &sci, nullptr, &x.things_layout));
    const VkPushConstantRange push{stages, 0, sizeof(Job)};
    const VkDescriptorSetLayout both[2] = {x.set_layout, x.things_layout};
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lci.setLayoutCount = 2;
    lci.pSetLayouts = both;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(ctx_.device, &lci, nullptr, &x.layout));
    x.many = many;
    constexpr uint32_t kSets = RayLight::kPlaces;
    const VkDescriptorPoolSize kinds[2] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, (many + 1) * kSets}, {VK_DESCRIPTOR_TYPE_SAMPLER, 9 * kSets}};
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.maxSets = kSets;
    pci.poolSizeCount = 2;
    pci.pPoolSizes = kinds;
    VK_CHECK(vkCreateDescriptorPool(ctx_.device, &pci, nullptr, &x.pool));

    const VkDescriptorPoolSize thing_kinds{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kThingPictures * kFrames};
    pci.maxSets = kFrames;
    pci.poolSizeCount = 1;
    pci.pPoolSizes = &thing_kinds;
    VK_CHECK(vkCreateDescriptorPool(ctx_.device, &pci, nullptr, &x.things_pool));

    x.head = "#version 460\n" + std::string(traced_light_extensions()) + "#extension GL_EXT_nonuniform_qualifier : require\n" +
             "#extension GL_EXT_samplerless_texture_functions : require\n#define PICTURES " + std::to_string(many) + "\n#define THINGS " + std::to_string(kThingPictures) + "\n#define DENSE " + std::to_string(kDense) + "u\n" +
             std::string(ray_tables_text()) + std::string(traced_light_library()) + std::string(kJob);
    const std::string& head = x.head;
    const std::string looks(kPicturesText), tile(kTile), even(kEven), surface(kSurface), mirroring(kMirroring);
    const std::string seen = std::string(kColours) + std::string(kHoles) + std::string(traced_light_look());
    const auto pass = [&](const std::string& text) { return ray_compute((head + text).c_str(), x.layout); };
    if (!x.studio) {
        x.rays = pass(looks + surface + tile + std::string(kRays));
        x.light = pass(looks + surface + tile + even + mirroring + std::string(kLight));
        x.mirror = pass(looks + seen + surface + mirroring + std::string(kMirror));
        x.mirror_even = pass(std::string(kMirrorEven));
    }
    x.vertex_light = pass(std::string(kVertexLight));
    x.thing_rays = pass(tile + std::string(kThingRays));
    x.thing_even = pass(tile + even + std::string(kThingEven));
    if (bursts) x.bursts_in_air = pass(std::string(kAir));
    if (beams) {
        x.reach = pass(std::string(kReach));
        const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stages, nullptr};
        VkDescriptorSetLayoutCreateInfo dci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dci.flags = set_layout_flags();
        dci.bindingCount = 1;
        dci.pBindings = &binding;
        VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dci, nullptr, &x.beam_set));
        lci.setLayoutCount = 1;
        lci.pSetLayouts = &x.beam_set;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &lci, nullptr, &x.beam_layout));
        note_set_layout(x.beam_layout, x.beam_set);
        VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; // (a texel is a texel)
        VK_CHECK(vkCreateSampler(ctx_.device, &ci, nullptr, &x.beam_sampler));
        x.beam = ray_compute((head + std::string(kBeamsEnd) + std::string(kBeams)).c_str(), x.beam_layout);
        constexpr VkFormat kScene = VK_FORMAT_R8G8B8A8_UNORM; // (the scene's, as far as anybody has seen: light_beams() makes any other)
        x.lay_beams.emplace(static_cast<uint32_t>(kScene), light_draw_pipeline(x.beam_layout, head + std::string(kWholeVertex), head + std::string(kBeamsEnd) + std::string(kBeamsFragment), true, kScene));
    }
    if (!x.studio) x.draw = light_draw_pipeline(x.layout, head + std::string(kDrawVertex), head + looks + std::string(kDrawFragment));
    x.draw_things = light_draw_pipeline(x.layout, head + std::string(kThingVertex), head + std::string(kThingFragment));
}

// A place brought to the card, on any thread; what the `other` one, which
// stays, has of its pictures is taken from there. None: no memory.
Renderer::LightPlace* Renderer::light_fill(const RayLight& whole, const RoomLight& room, const LightPlace* other, bool refuse) {
    LightPlace* const fresh = new LightPlace;
    LightPlace& x = *fresh;
    const auto no = [&]() -> LightPlace* {
        light_free(fresh);
        return nullptr;
    };
    // (Of one tile: as many parts as its casters' numbers have room for, RayShadows::kGroundParts.)
    if (std::any_of(room.field.tiles.begin(), room.field.tiles.end(), [](const auto& tile) { return tile.pieces > 64; })) return no();
    if (room.pictures.empty() || room.pictures.size() > whole.many) return no();
    Errands errands(ctx_, queue_mutex_);
    x.marks = room.marks;
    x.settings = room.settings;
    x.ride = room.ride;
    x.added = room.added;
    x.own_looks = room.own_looks;
    x.loose = room.loose;
    x.strongest_leads = room.strongest_leads;
    x.painted = room.painted;
    x.plain = room.plain;
    x.water = room.water;
    x.flares = room.flares;
    x.pulses = room.pulses;
    x.passings = room.passings;
    x.small_looks = room.small_looks;
    x.shades = room.shades;
    x.under_water = room.under_water;
    x.as_is = room.as_is;
    x.small_painted = room.small_painted;
    x.outdoors = room.outdoors;
    std::copy(room.sky, room.sky + 3, x.sky);
    x.sight = room.sight;
    x.hair = room.hair;
    x.thrown = room.thrown;
    x.deep_snow = room.deep_snow;
    x.plain_maps = room.plain_maps;
    x.eye = room.eye;
    x.backs = room.backs;
    x.sky[3] = room.plain_mirrors ? std::clamp(room.sky_colour, 0.01f, 1.0f) : 0.0f;
    x.bright_mirrors = room.bright_mirrors;
    x.lamps_in_water = room.lamps_in_water;
    x.meshes_shown = ShownMeshes(room);
    x.counts[0] = static_cast<uint32_t>(room.triangles.size());
    x.counts[1] = static_cast<uint32_t>(room.rest.size());
    x.counts[2] = static_cast<uint32_t>(room.meshes.size());
    x.counts[3] = static_cast<uint32_t>(room.lamps.size());
    x.bulb_count = static_cast<uint32_t>(room.bulbs.size() / 4);
    x.air_count = static_cast<uint32_t>(room.air_lamps.size() / 2);
    for (int i = 0; i < 3; ++i) x.grid[i] = static_cast<int32_t>(room.grid[i]);
    std::memcpy(x.grid_at, room.grid_at, sizeof(x.grid_at));
    std::memcpy(x.grid_step, room.grid_step, sizeof(x.grid_step));
    x.bursts = room.bursts;
    x.beams = static_cast<uint32_t>(room.beams.size());
    std::copy(room.beams.begin(), room.beams.end(), x.beam_lamps);
    for (int i = 0; i < 3; ++i) {
        x.gloss[0][i] = room.gloss[i];
        x.gloss[1][i] = room.gloss[3 + i];
    }
    x.gloss[0][3] = room.gloss[6];
    x.gloss[1][3] = room.shown;
    x.look = room.look;

    // The lists for our drawing: what is solid in the picture, by culling.
    std::vector<uint32_t> list;
    for (uint32_t cull = 0; cull < 3; ++cull) {
        for (const bool tested : {false, true}) {
            const uint32_t first = static_cast<uint32_t>(list.size());
            for (uint32_t t = 0; t < x.counts[0]; ++t) {
                const RoomLight::Mesh& m = room.meshes[room.triangles[t].mesh];
                if ((m.flags & RoomLight::kUnseen) != 0 || ((m.flags >> RoomLight::kLayerShift & 3) != 0 && (m.flags & (RoomLight::kWater | RoomLight::kOwnLook)) != RoomLight::kWater) || (m.flags >> RoomLight::kCullShift & 3) != cull || (m.test != 7) != tested) continue;
                list.push_back(t);
            }
            const VkCullModeFlags modes[3] = {VK_CULL_MODE_NONE, VK_CULL_MODE_FRONT_BIT, VK_CULL_MODE_BACK_BIT};
            if (list.size() != first) x.draws.push_back({first, static_cast<uint32_t>(list.size()) - first, modes[cull], tested});
            for (uint32_t i = first; i < list.size(); ++i) {
                const uint32_t mesh = room.triangles[list[i]].mesh;
                if (i == first || x.runs.back().mesh != mesh) x.runs.push_back({i, 0, mesh});
                ++x.runs.back().count;
            }
        }
    }
    std::vector<uint32_t> corners;
    corners.reserve(room.triangles.size() * 3);
    for (const RoomLight::Triangle& t : room.triangles) corners.insert(corners.end(), t.corner, t.corner + 3);

    struct Part {
        const void* data;
        size_t bytes;
        VkDeviceAddress* at;
    };
    VkDeviceAddress corners_at = 0;
    // The field's: its triangles' corners in their pictures, and those pictures' alpha, for the rays.
    const RoomLight::Field& field = room.field;
    VkDeviceAddress field_vertices = 0, field_indices = 0, field_corners = 0, field_alphas = 0;
    std::vector<uint32_t> tile_corners(field.indices.size());
    std::vector<uint8_t> alphas;
    std::unordered_map<int32_t, size_t> alpha_at;
    for (const RoomLight::Field::Tile& tile : field.tiles) {
        for (uint32_t k = tile.first_piece; k < tile.first_piece + tile.pieces; ++k) {
            const RoomLight::Field::Piece& p = field.pieces[k];
            for (size_t i = p.first * size_t{3}; i < (p.first + size_t{p.count}) * 3; ++i) tile_corners[i] = field.vertices[tile.first_vertex + field.indices[i]].corner;
            if (p.test == 7 || !alpha_at.emplace(p.picture, alphas.size()).second) continue;
            const RoomLight::Picture& picture = room.pictures[static_cast<size_t>(p.picture)];
            const size_t row = (picture.width + 3) & ~3u, from = alphas.size();
            alphas.resize(from + (row * picture.height + 15) / 16 * 16);
            for (size_t y = 0; y < picture.height; ++y) {
                for (size_t c = 0; c < picture.width; ++c) alphas[from + y * row + c] = picture.pixels[(y * picture.width + c) * 4 + 3];
            }
        }
    }
    const Part parts[] = {{room.vertices.data(), room.vertices.size() * sizeof(room.vertices[0]), &x.vertices},
                          {room.triangles.data(), room.triangles.size() * sizeof(room.triangles[0]), &x.triangles},
                          {room.meshes.data(), room.meshes.size() * sizeof(room.meshes[0]), &x.meshes},
                          {room.lamps.data(), room.lamps.size() * sizeof(room.lamps[0]), &x.lamps},
                          {room.bulbs.data(), room.bulbs.size() * 4, &x.bulbs},
                          {room.rest.data(), room.rest.size() * 4, &x.rest},
                          {room.seen[0].data(), room.seen[0].size() * 4, &x.seen[0]},
                          {room.seen[1].data(), room.seen[1].size() * 4, &x.seen[1]},
                          {room.air.data(), room.air.size() * 4, &x.air},
                          {room.air_lamps.data(), room.air_lamps.size() * 4, &x.air_lamps},
                          {room.air_seen.data(), room.air_seen.size() * 4, &x.air_seen},
                          {room.burst_seen.data(), room.burst_seen.size() * 4, &x.burst_seen},
                          {room.burst_air.data(), room.burst_air.size() * 4, &x.burst_air},
                          {list.data(), list.size() * 4, &x.lists},
                          {corners.data(), corners.size() * 4, &corners_at},
                          {field.vertices.data(), field.vertices.size() * sizeof(RoomLight::Field::Vertex), &field_vertices},
                          {field.indices.data(), field.indices.size() * 4, &field_indices},
                          {tile_corners.data(), tile_corners.size() * 4, &field_corners},
                          {alphas.data(), alphas.size(), &field_alphas}};
    static_assert(sizeof(RoomLight::Field::Vertex) == 32);
    static_assert(sizeof(RoomLight::Vertex) == 80 && sizeof(RoomLight::Triangle) == 48 && sizeof(RoomLight::Mesh) == 64 && sizeof(RoomLight::Lamp) == 160);
    VkDeviceSize total = 0;
    for (const Part& p : parts) total += (p.bytes + 255) / 256 * 256;
    const auto device = [&](VkDeviceSize size, VkBufferUsageFlags usage) {
        return ctx_.try_create_buffer(size, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    };
    const auto host = [&](VkDeviceSize size) {
        return ctx_.try_create_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | ctx_.build_input(),
                                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    };
    x.tables = device(total, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | ctx_.build_input());
    constexpr VkDeviceSize kPiece = 16u << 20;
    Buffer staging = host(std::min(total, kPiece));
    if (x.tables.buffer == VK_NULL_HANDLE || staging.mapped == nullptr) {
        ctx_.destroy_buffer(staging);
        return no();
    }
    VkDeviceSize at = 0;
    for (const Part& p : parts) {
        *p.at = x.tables.address + at;
        for (VkDeviceSize done = 0; done < p.bytes; done += kPiece) {
            const VkBufferCopy piece{0, at + done, std::min(kPiece, p.bytes - done)};
            std::memcpy(staging.mapped, static_cast<const uint8_t*>(p.data) + done, piece.size);
            errands.run([&](VkCommandBuffer c) { vkCmdCopyBuffer(c, staging.buffer, x.tables.buffer, 1, &piece); });
        }
        at += (p.bytes + 255) / 256 * 256;
    }
    ctx_.destroy_buffer(staging);

    // Its structure: all its triangles in one, so that a hit's number is the triangle's.
    const auto sizes = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(vkGetDeviceProcAddr(ctx_.device, "vkGetAccelerationStructureBuildSizesKHR"));
    const auto create = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(vkGetDeviceProcAddr(ctx_.device, "vkCreateAccelerationStructureKHR"));
    const auto address = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(vkGetDeviceProcAddr(ctx_.device, "vkGetAccelerationStructureDeviceAddressKHR"));
    const auto build = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(vkGetDeviceProcAddr(ctx_.device, "vkCmdBuildAccelerationStructuresKHR"));
    VkAccelerationStructureGeometryKHR g[2]{};
    g[0].sType = g[1].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    g[0].geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    g[0].flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    auto& t = g[0].geometry.triangles;
    t = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
    t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    t.vertexData.deviceAddress = x.vertices;
    t.vertexStride = sizeof(RoomLight::Vertex);
    t.maxVertex = static_cast<uint32_t>(room.vertices.size()) - 1;
    t.indexType = VK_INDEX_TYPE_UINT32;
    t.indexData.deviceAddress = corners_at;
    g[1].geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    g[1].geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    Buffer instance = host(256);
    VkAccelerationStructureBuildGeometryInfoKHR info[2]{};
    VkAccelerationStructureBuildSizesInfoKHR need[2]{};
    const uint32_t numbers[2] = {x.counts[0], 1};
    for (int i = 0; i < 2; ++i) {
        info[i].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
        info[i].type = i == 0 ? VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        info[i].flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info[i].geometryCount = 1;
        info[i].pGeometries = &g[i];
        need[i].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        sizes(ctx_.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info[i], &numbers[i], &need[i]);
    }
    const VkDeviceSize second = (need[0].accelerationStructureSize + 255) / 256 * 256;
    x.structures = device(second + need[1].accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer scratch = device(std::max(need[0].buildScratchSize, need[1].buildScratchSize) + 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    const auto let_go = [&] {
        ctx_.destroy_buffer(scratch);
        ctx_.destroy_buffer(instance);
    };
    if (refuse || x.structures.buffer == VK_NULL_HANDLE || scratch.buffer == VK_NULL_HANDLE || instance.mapped == nullptr) {
        let_go();
        return no();
    }
    VkAccelerationStructureKHR* const made[2] = {&x.bottom, &x.top};
    VkDeviceAddress where[2] = {};
    for (int i = 0; i < 2; ++i) {
        VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        ci.buffer = x.structures.buffer;
        ci.offset = i == 0 ? 0 : second;
        ci.size = need[i].accelerationStructureSize;
        ci.type = info[i].type;
        if (create(ctx_.device, &ci, nullptr, made[i]) != VK_SUCCESS) {
            let_go();
            return no();
        }
        VkAccelerationStructureDeviceAddressInfoKHR ai{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        ai.accelerationStructure = *made[i];
        where[i] = address(ctx_.device, &ai);
        if (memory_watched() != 0) living_memory().structure_born(where[i]);
        info[i].dstAccelerationStructure = *made[i];
        info[i].scratchData.deviceAddress = (scratch.address + 1023) / 1024 * 1024;
    }
    x.top_address = where[1];
    VkAccelerationStructureInstanceKHR one{};
    one.transform.matrix[0][0] = one.transform.matrix[1][1] = one.transform.matrix[2][2] = 1;
    one.mask = 0xFF;
    one.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    one.accelerationStructureReference = where[0];
    std::memcpy(instance.mapped, &one, sizeof(one));
    g[1].geometry.instances.data.deviceAddress = instance.address;
    for (int i = 0; i < 2; ++i) {
        const VkAccelerationStructureBuildRangeInfoKHR range{numbers[i], 0, 0, 0};
        const VkAccelerationStructureBuildRangeInfoKHR* const ranges = &range;
        errands.run([&](VkCommandBuffer c) { build(c, 1, &info[i], &ranges); });
    }
    let_go();

    // The field's tiles, each a structure of its own.
    x.ground_step = field.period;
    x.ground_mirrors = field.mirrors;
    const auto solid = [&](const RoomLight::Field::Piece& p) { // (tested, but its picture has no hole)
        const std::vector<uint8_t>& all = room.pictures[static_cast<size_t>(p.picture)].pixels;
        for (size_t i = 3; i < all.size(); i += 4) {
            if (static_cast<float>(all[i]) < std::max(p.limit * 255, 1.0f)) return false;
        }
        return true;
    };
    for (const RoomLight::Field::Tile& tile : field.tiles) {
        LightPlace::Ground& g_ = x.ground.emplace_back();
        g_.first = static_cast<uint32_t>(x.ground_parts.size());
        g_.parts = tile.pieces;
        g_.moves = tile.moves;
        if (tile.moves) g_.seen.note(0, &tile.world[0][0]);
        std::memcpy(g_.world, tile.world, sizeof(g_.world));
        for (uint32_t k = tile.first_piece; k < tile.first_piece + tile.pieces; ++k) {
            const RoomLight::Field::Piece& p = field.pieces[k];
            LightPlace::GroundPart& o = x.ground_parts.emplace_back();
            o.vertices = field_vertices + VkDeviceSize{tile.first_vertex} * 32;
            o.indices = field_indices + VkDeviceSize{p.first} * 12;
            o.triangles = p.count;
            o.last = tile.vertices - 1;
            o.cull = static_cast<uint8_t>(p.cull);
            o.thin = p.thin;
            o.first_draw = static_cast<uint32_t>(x.ground_draws.size());
            o.draws = p.draws;
            for (uint32_t d = p.first_draw; d < p.first_draw + p.draws; ++d) x.ground_draws.push_back({field.draws[d], static_cast<uint32_t>(x.ground.size() - 1)});
            o.tested = p.test != 7 && !solid(p);
            o.picture = p.picture;
            if (!o.tested) continue;
            const RoomLight::Picture& picture = room.pictures[static_cast<size_t>(p.picture)];
            const VkDeviceAddress corner = field_corners + VkDeviceSize{p.first} * 12, alpha = field_alphas + alpha_at.at(p.picture);
            o.row.corners[0] = static_cast<uint32_t>(corner), o.row.corners[1] = static_cast<uint32_t>(corner >> 32);
            o.row.alpha[0] = static_cast<uint32_t>(alpha), o.row.alpha[1] = static_cast<uint32_t>(alpha >> 32);
            o.row.size = picture.width | picture.height << 16;
            o.row.wrap = static_cast<uint32_t>(p.wrap % 3) | static_cast<uint32_t>(p.wrap / 3) << 4;
            o.row.limit = std::clamp(p.limit, 0.004f, 0.996f); // (above nothing: the first step there is)
        }
    }
    if (!light_ground_build(x, [&](const std::function<void(VkCommandBuffer)>& record) { errands.run(record); })) return no();

    // Its pictures, with all their smaller levels.
    for (const RoomLight::Picture& p : room.pictures) {
        uint32_t levels = 1;
        while (std::max(p.width, p.height) >> levels) ++levels;
        VkImageMemoryBarrier2 ready;
        if (other != nullptr && p.id != 0) {
            if (const auto there = other->known_images.find(p.id); there != other->known_images.end()) {
                x.pictures.push_back(there->second);
                continue;
            }
        }
        const Image image = make_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, p.width, p.height, 1, levels,
                                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D, false, ready);
        x.images.push_back(image);
        x.pictures.push_back(image.view);
        if (p.id != 0) x.known_images.emplace(p.id, image.view);
        x.memory += p.pixels.size() * 4 / 3;
        Buffer pixels = host(p.pixels.size());
        if (pixels.mapped == nullptr) return no();
        std::memcpy(pixels.mapped, p.pixels.data(), p.pixels.size());
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {p.width, p.height, 1};
        errands.run([&](VkCommandBuffer c) {
            VkDependencyInfo turn{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            turn.imageMemoryBarrierCount = 1;
            turn.pImageMemoryBarriers = &ready;
            vkCmdPipelineBarrier2(c, &turn);
            vkCmdCopyBufferToImage(c, pixels.buffer, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            for (uint32_t level = 1; level < levels; ++level) {
                errands.between();
                VkImageBlit blit{};
                blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
                blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
                const auto part = [](uint32_t n, uint32_t l) { return static_cast<int32_t>(std::max(1u, n >> l)); };
                blit.srcOffsets[1] = {part(p.width, level - 1), part(p.height, level - 1), 1};
                blit.dstOffsets[1] = {part(p.width, level), part(p.height, level), 1};
                vkCmdBlitImage(c, image.image, VK_IMAGE_LAYOUT_GENERAL, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
            }
        });
        ctx_.destroy_buffer(pixels);
    }
    if (x.bursts != 0) {
        x.air_now = device(room.air.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        if (x.air_now.buffer == VK_NULL_HANDLE) return no();
    }
    x.memory += x.tables.size + x.structures.size + x.air_now.size + x.ground_structures.size;
    return fresh;
}

// What the frames need, whatever the place.
bool Renderer::light_frames(RayLight& x) {
    for (RayLight::Frame& f : x.frames) {
        const VkDeviceSize bytes = kStudioTables + (x.studio ? sizeof(studio::Light::Tables) : 0);
        f.buffer = ctx_.try_create_buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (f.buffer.mapped == nullptr) {
            ctx_.destroy_buffer(f.buffer);
            f.buffer = ctx_.try_create_buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        }
        if (f.buffer.mapped == nullptr) return false;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = x.things_pool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &x.things_layout;
        VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &ai, &f.pictures));
    }
    if (x.beam != VK_NULL_HANDLE) {
        x.reached = ctx_.try_create_buffer(8 * 4096 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (x.reached.buffer == VK_NULL_HANDLE) return false;
    }
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * kParts * kFrames;
    VK_CHECK(vkCreateQueryPool(ctx_.device, &qci, nullptr, &x.queries));
    return true;
}

// (`lay_on`: added to a picture of the scene, no depth.)
VkPipeline Renderer::light_draw_pipeline(VkPipelineLayout layout, const std::string& vertex, const std::string& fragment, bool lay_on, VkFormat format) {
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compile_options_set_optimization_level(options, shaderc_optimization_level_performance);
    const auto module = [&](const std::string& text, shaderc_shader_kind kind) {
        shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler_, text.data(), text.size(), kind, "light", "main", options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: a shader of the traced light does not compile: %s", shaderc_result_get_error_message(result));
        }
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = shaderc_result_get_length(result);
        mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        VkShaderModule m;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &m));
        shaderc_result_release(result);
        return m;
    };
    const VkShaderModule vs = module(vertex, shaderc_vertex_shader), fs = module(fragment, shaderc_fragment_shader);
    shaderc_compile_options_release(options);
    const VkPipelineShaderStageCreateInfo stages[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = ds.depthWriteEnable = lay_on ? VK_FALSE : VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    if (lay_on) {
        blend.colorWriteMask |= VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 4;
    dyn.pDynamicStates = dynamic;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &format;
    ri.depthAttachmentFormat = lay_on ? VK_FORMAT_UNDEFINED : VK_FORMAT_D32_SFLOAT;
    VkGraphicsPipelineCreateInfo gpi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpi.pNext = &ri;
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &vi;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vp;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pDepthStencilState = &ds;
    gpi.pColorBlendState = &cb;
    gpi.pDynamicState = &dyn;
    gpi.layout = layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, VK_NULL_HANDLE, 1, &gpi, nullptr, &pipeline));
    vkDestroyShaderModule(ctx_.device, vs, nullptr);
    vkDestroyShaderModule(ctx_.device, fs, nullptr);
    return pipeline;
}

void Renderer::light_stop() {
    if (light_making_ != nullptr) {
        LightMaking& making = *light_making_;
        making.end();
        making.thread.join();
        light_free(making.made.exchange(nullptr));
        light_free(making.made_broken.exchange(nullptr));
        if (making.studio.on) light_ = making.studio.stage;
        light_free(making.studio.light);
        light_free(making.studio.made.exchange(nullptr));
        delete light_making_;
        light_making_ = nullptr;
    }
    light_free(light_);
    light_ = nullptr;
}

// The player's setting, asked between any two frames. Low and high are the same light but for two numbers of a pass
// (light_give()): the next picture has them. On, all of it is made as at the game's start: the light is there from the
// next match on, whose load screen waits for its stage's room. Off, the next picture has the title's own light; what the
// traced one had goes when nobody is at it any more, some pictures later, so that none of them waits for a thread. On
// again before that: once it is gone.
void Renderer::light_settings(int want) {
    if (light_leaving_) {
        // (ahead_swap() takes what was being made ahead into use, each frame.)
        if (ahead_ != nullptr || (light_making_ != nullptr && !light_making_->ended)) return;
        submit(true); // (what is recorded may read what goes)
        light_stop();
        if (!ray_shadows_asked()) ray_stop();
        light_leaving_ = false;
    }
    const int is = ray_light_level();
    if (want == is || ray_light_forced()) return;
    level_in_use() = want;
    std::fprintf(stderr, "ttt2: GPU: traced light: %s from here on\n", want == 0 ? "off" : want == 1 ? "low" : "high");
    if (want != 0 && is != 0) return;
    if (want == 0) {
        light_leaving_ = true;
        light_wait().serve(false);
        ahead_end();
        if (light_making_ != nullptr) light_making_->end();
        return;
    }
    submit(true);
    ray_start();
    light_start(); // (says why there is none, where the card cannot: the level stays as it is chosen, and nothing is tried again)
    if (light_making_ != nullptr) ahead_ready();
}

// (Nothing on the card uses it any more.)
void Renderer::light_free(LightPlace* place) {
    if (place == nullptr) return;
    LightPlace& x = *place;
    const auto destroy = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(vkGetDeviceProcAddr(ctx_.device, "vkDestroyAccelerationStructureKHR"));
    if (memory_watched() != 0) {
        if (x.top_address != 0) living_memory().structure_dead(x.top_address);
        for (const LightPlace::Ground& g : x.ground) living_memory().structure_dead(g.structure);
    }
    for (const VkAccelerationStructureKHR s : {x.top, x.bottom}) {
        if (s != VK_NULL_HANDLE) destroy(ctx_.device, s, nullptr);
    }
    for (const LightPlace::Ground& g : x.ground) {
        if (g.handle != VK_NULL_HANDLE) destroy(ctx_.device, g.handle, nullptr);
    }
    for (Image& i : x.images) destroy_image(i);
    ctx_.destroy_buffer(x.ground_structures);
    ctx_.destroy_buffer(x.structures);
    ctx_.destroy_buffer(x.tables);
    ctx_.destroy_buffer(x.air_now);
    delete place;
}
void Renderer::light_free(RayLight* light) {
    if (light == nullptr) return;
    RayLight& x = *light;
    // The rule for all of it, whoever lets it go: each submission that reads
    // any of a room, of its passes or their pictures reads one of its frames'
    // tables too, and is noted there. But a field's tiles: the structure of
    // what moves names them as soon as the shadow map is drawn, and the light
    // of that pass may still fail for want of memory; the rays' frames have
    // those noted. (A room never shown, no mark of it ever seen, has none of
    // either, and may go on any thread; the tracing's own memory never leaves
    // its thread.)
    uint64_t last = 0;
    for (const RayLight::Frame& f : x.frames) last = std::max(last, f.value);
    if (x.marked_frame != 0 && rays_ != nullptr) last = std::max(last, ray_last_use());
    if (last != 0) {
        if (last > submitted_) submit(false);
        wait_value(std::min(last, submitted_));
    }
    for (LightPlace* const p : x.places) light_free(p);
    for (const VkPipeline p : {x.draw, x.rays, x.light, x.bursts_in_air, x.vertex_light, x.draw_things, x.thing_rays, x.thing_even, x.mirror, x.mirror_even, x.reach, x.beam}) {
        vkDestroyPipeline(ctx_.device, p, nullptr);
    }
    for (const auto& [format, p] : x.lay_beams) vkDestroyPipeline(ctx_.device, p, nullptr);
    vkDestroyPipelineLayout(ctx_.device, x.layout, nullptr);
    vkDestroyPipelineLayout(ctx_.device, x.beam_layout, nullptr);
    vkDestroyDescriptorSetLayout(ctx_.device, x.beam_set, nullptr);
    vkDestroySampler(ctx_.device, x.beam_sampler, nullptr);
    vkDestroyDescriptorPool(ctx_.device, x.pool, nullptr);
    vkDestroyDescriptorPool(ctx_.device, x.things_pool, nullptr);
    vkDestroyDescriptorSetLayout(ctx_.device, x.set_layout, nullptr);
    vkDestroyDescriptorSetLayout(ctx_.device, x.things_layout, nullptr);
    vkDestroyQueryPool(ctx_.device, x.queries, nullptr);
    for (const VkSampler s : x.samplers) vkDestroySampler(ctx_.device, s, nullptr);
    destroy_image(x.size.numbers);
    destroy_image(x.size.depth);
    ctx_.destroy_buffer(x.size.pixels);
    for (RayLight::Frame& f : x.frames) ctx_.destroy_buffer(f.buffer);
    ctx_.destroy_buffer(x.vertex_lit);
    ctx_.destroy_buffer(x.reached);
    delete light;
}

// ------------------------------------------------------------ which draws

// The stage's room was drawn in the last frame, or this one: this pass has the new light.
bool Renderer::light_on() const {
    if (light_leaving_) return false; // (light_settings(): turned off)
    if (nr_set_[nr_panel::kRays] == 0) return false; // (the test panel's switch; the room stays, and its marks are still looked for)
    if (light_ != nullptr && light_making_ != nullptr && light_making_->state->twin == light_->hand && light_->hand != nullptr) return false; // (the same place in another dress)
    return light_ != nullptr && rays_ != nullptr && !light_->failed && !light_->away && light_->marked_frame != 0 && picture_time().within(light_->marked_frame, 1);
}

void Renderer::light_failed() {
    if (light_ != nullptr) light_->failed = true;
}

// A pass begins. `over`: one of the title's pictures just ended (the swap): what it showed of the stage goes on into the
// next one. An extra frame's leaves nothing of that kind, and has what its picture left.
void Renderer::light_pass(bool over) {
    ray_pass();
    if (over) light_studio();
    if (over) light_made();
    if (light_ == nullptr) return;
    RayLight& x = *light_;
    ++x.pass;
    x.failed = false;
    x.clock.begin();
    if (!over) {
        x.drew.clear();
        x.parts.clear();
        x.marked_now = false;
        return;
    }
    // Where the stage stood, and what moves by itself stood in it.
    if (x.marked_now) x.stood_at.note(frame_number_, x.marked);
    for (LightPlace::Ground& g : x.place().ground) {
        float in_stage[16];
        if (g.moves && g.seen_frame == frame_number_ && light_from_stage(g.drawn, in_stage)) g.seen.note(frame_number_, in_stage);
    }
    // What of the room the title left out of the last picture, though it was in view.
    if (x.place().ride.period > 0) light_ride_known();
    if (x.marked_now && x.prepared + 1 == x.pass && x.prepared_place == x.here && !x.drew.empty()) {
        float back[16];
        turned_back(x.marked, back);
        const auto turned = [&](const float* v, float w, float* out) {
            for (int c = 0; c < 3; ++c) out[c] = v[0] * back[c] + v[1] * back[4 + c] + v[2] * back[8 + c] + w * back[12 + c];
        };
        ShownMeshes& shown = x.place().meshes_shown;
        if (x.place().ride.period > 0) {
            float by[3];
            std::copy(x.ridden.place.last(), x.ridden.place.last() + 3, by); // (as it was last seen)
            by[1] -= RoomLight::Ride::kParked;
            shown.rode(by);
        }
        for (const RayLight::Drew& d : x.drew) {
            float at[3];
            turned(d.at, 1, at);
            shown.drew(d.indices, d.start, at);
        }
        ShownMeshes::View v = x.view;
        turned(x.view.eye, 1, v.eye);
        turned(x.view.right, 0, v.right);
        turned(x.view.up, 0, v.up);
        turned(x.view.back, 0, v.back);
        shown.next(v);
        for (size_t i = 0; i < x.place().passings.size() && i < x.passed.size(); ++i) {
            const RoomLight::Passing& p = x.place().passings[i];
            const auto drawn = [&](const RoomLight::Passing::Car& c) { return c.tile < x.place().ground.size() && x.place().ground[c.tile].seen_frame == frame_number_; };
            if (std::none_of(p.cars.begin(), p.cars.end(), drawn)) x.passed[i].missed(p, v, x.clock.last());
        }
        x.missed = x.tears && x.here == 0 && x.stood + 1 != x.pass && x.hand != nullptr && shown.gone(v, x.hand->fight.data()) ? x.missed + 1 : 0;
        if (x.missed >= RayLight::kMissed) x.torn = true;
    } else {
        x.place().meshes_shown.forget();
        x.missed = 0;
    }
    if (x.torn && x.here == 0 && x.places[1] != nullptr) { // (the light changes in sight, once: the other one is wrong)
        x.torn = false;
        x.here = 1;
        x.place().meshes_shown.forget();
    }
    x.drew.clear();
    // (The room's place comes from its mark; the parts' step from that pass
    // carries it into the next one, before the mark is drawn.)
    if (x.marked_now) {
        std::memcpy(x.stage, x.marked, sizeof(x.stage));
        std::swap(x.last_parts, x.parts);
    }
    x.parts.clear();
    x.marked_now = false;
    x.away = x.broke && x.places[1] == nullptr;
}

// Where the title's picture that is drawn, or just ended, has what rides past.
void Renderer::light_ride_known() const {
    RayLight& x = *light_;
    float now[16];
    if (picture_time().extra || x.ridden.drawn != frame_number_ || !light_from_stage(x.ridden.world, now)) return;
    for (int c = 0; c < 3; ++c) now[c] = now[12 + c] - x.ridden.file[c];
    if (x.ridden.place.known() && x.ridden.place.picture() + 1 == x.ridden.drawn) {
        float taken[3];
        x.ridden.place.at(picture_time(), taken);
        x.drawn_at(picture_time(), taken, now);
    }
    static const bool say = std::getenv("TTT2_RT_STATS") != nullptr;
    if (say && x.ridden.place.known() && std::fabs(now[1] - x.ridden.place.last()[1]) > 10000) {
        std::fprintf(stderr, "ttt2: GPU: traced light: the ride begins again: from %.2f to %.2f m, battle frame %u\n", static_cast<double>(x.ridden.place.last()[1]) / 1000, static_cast<double>(now[1]) / 1000, shown_fight_frame());
    }
    x.ridden.place.note(x.ridden.drawn, now);
}

// How far it is from where it is parked in the room, at the moment that is drawn.
void Renderer::light_ride(float out[3]) const {
    light_ride_known();
    light_->ridden.place.at(picture_time(), out);
    out[1] -= RoomLight::Ride::kParked;
}

// Where the stage stands: by this pass's mark, or as last seen.
void Renderer::light_stage(float out[16]) const { std::memcpy(out, light_->marked_now ? light_->marked : light_->stage, 64); }

// Which of its places the title shows.
size_t Renderer::light_shows() const { return light_->here; }

// A place in the world as one in the stage.
bool Renderer::light_from_stage(const float world[16], float out[16]) const {
    if (!rigid(world)) return false;
    float back[16];
    turned_back(light_->marked_now ? light_->marked : light_->stage, back);
    multiply(world, back, out);
    return true;
}

// What the title lays over the picture as shadow: painted ones (nothing of
// their own, what is there times their alpha) and the discs under people (what
// is there times theirs).
static bool darkens(uint32_t blend) {
    const uint32_t from = blend & 31, there = (blend >> 8) & 31;
    return (from == 0 && there >= 2) || (from == 8 && there == 0);
}

// Whether a draw is one of those: by its indices, then its strip's start.
static bool among(const std::vector<RoomLight::OwnLook>& list, const Draw& d) {
    if (d.source != Draw::kIndexBuffer || d.host_indices != nullptr) return false;
    if (std::none_of(list.begin(), list.end(), [&](const RoomLight::OwnLook& o) { return o.indices == d.count; })) return false;
    if (!guest_memory_committed(d.index_address, 2 * std::min(d.count, RoomLight::kStripStart))) return false;
    const uint32_t strip = RoomLight::strip_hash(guest_pointer(d.index_address), d.count);
    return std::any_of(list.begin(), list.end(), [&](const RoomLight::OwnLook& o) { return o.indices == d.count && o.strip == strip; });
}

// Light or shadow that is painted on a layer of its own, water, what stays the title's: known by its strip and, as many
// are but a square or two, its first vertex; a skinned one by its first rows. Which of the list the draw is; none: 0.
static const RoomLight::Loose* is_layer(const std::vector<RoomLight::Loose>& list, const Registers& regs, const Draw& d) {
    if (d.source != Draw::kIndexBuffer || d.host_indices != nullptr) return nullptr;
    if (std::none_of(list.begin(), list.end(), [&](const RoomLight::Loose& o) { return o.indices == d.count; })) return nullptr;
    if (!guest_memory_committed(d.index_address, 2 * std::min(d.count, RoomLight::kStripStart))) return nullptr;
    const uint32_t strip = RoomLight::strip_hash(guest_pointer(d.index_address), d.count), type = regs[reg::VGT_DMA_INDEX_TYPE];
    constexpr uint32_t kFirst = kResourceBase + resource::kVsAttrib * resource::kWords * 4;
    const uint32_t vertices = regs[kFirst], stride = (regs[kFirst + 8] >> 8) & 0x7FF;
    const uint64_t size = uint64_t{regs[kFirst + 4]} + 1, base = uint64_t{regs[reg::SQ_VTX_BASE_VTX_LOC]} * stride;
    if ((type & 1) != 0 || vertices == 0 || (regs[kFirst + 24] >> 30) != (resource::kTypeValidBuffer >> 30)) return nullptr;
    const auto there = [&](uint64_t end) { return end <= size && guest_memory_committed(vertices, static_cast<uint32_t>(end)); };
    uint16_t index;
    std::memcpy(&index, guest_pointer(d.index_address), 2);
    if (((type >> 2) & 3) != 0) index = __builtin_bswap16(index);
    const uint64_t first = base + uint64_t{index} * stride;
    uint32_t raw[3];
    const bool placed = stride >= 12 && there(first + 12);
    if (placed) std::memcpy(raw, guest_pointer(vertices) + first, 12);
    const auto it = std::find_if(list.begin(), list.end(), [&](const RoomLight::Loose& o) {
        if (o.indices != d.count || o.strip != strip) return false;
        if (o.rows != 0) {
            const size_t bytes = size_t{o.rows} * stride;
            return o.stride == stride && there(base + bytes) && RoomLight::bytes_hash(guest_pointer(vertices) + base, bytes) == o.look;
        }
        for (int c = 0; c < 3; ++c) {
            if (!placed || !(std::fabs(std::bit_cast<float>(__builtin_bswap32(raw[c])) - o.place[c]) < 0.01f)) return false;
        }
        return true;
    });
    return it != list.end() ? &*it : nullptr;
}

// What the draw's pixel shader is to be: false, the title's (no part of the
// scene). `skip`: nothing is to be drawn at all.
bool Renderer::light_wanted(const Registers& regs, const Draw& d, const ShaderModule* vs, const Target* color, const Target* depth, LightDraw& draw,
                            bool& skip, bool unseen) {
    RayLight& x = *light_;
    skip = false;
    if (color == nullptr || depth == nullptr || color->height != 720 || depth->height != 720 || color->address == tv_address_) return false;
    if (x.place().deep_snow && d.source == Draw::kAuto && !((regs[reg::CB_COLOR_CONTROL] >> 8) & 1) && vs->info.constant_bank_mask == 1u << kWorldBlock &&
        deep_snow::strip(d.count, (regs[kResourceBase + resource::kVsAttrib * resource::kWords * 4 + 8] >> 8) & 0x7FF)) {
        if (x.prepared != x.pass && !together_left_ && !unseen) return false; // (no camera: as below)
        draw.vertex = {1u, 0u};       // (its first output is the colour, of four whole floats)
        draw.snow = draw.laid = true; // (laid: where our picture of it is a step behind, the ground's light)
        return true;
    }
    if (((vs->info.constant_bank_mask >> kCameraBlock) & 1) == 0 && ((vs->info.constant_bank_mask >> 3) & 1) == 0) return false;
    if (const RoomLight::Loose* own = is_layer(x.place().as_is, regs, d)) {
        ++(own->rows != 0 ? x.own_skinned : x.own_draws);
        return false;
    }
    const bool blends = (regs[reg::CB_COLOR_CONTROL] >> 8) & 1;
    const uint32_t blend = regs[reg::CB_BLEND0_CONTROL];
    auto known = x.vertex_lights.find(vs);
    if (known == x.vertex_lights.end()) known = x.vertex_lights.emplace(vs, vertex_light(vs->info.glsl)).first;
    draw.vertex = known->second;
    draw.light_map = -1;
    draw.in_the_air = false;
    draw.glass = blends && ray_see_through(d);
    draw.wide = !blends && draw.vertex.skinned && d.count >= kWidePart;
    if (blends && (darkens(blend) || is_layer(x.place().shades, regs, d))) {
        skip = true;
        return false;
    }
    // (Added to the picture: a glow, a beam, haze. Its colour is its strength.)
    if (blends && ((blend >> 8) & 31) == 1) {
        const auto layer = std::find_if(x.place().added.begin(), x.place().added.end(), [&](const RoomLight::Added& a) { return a.indices == d.count; });
        const uint32_t what = layer != x.place().added.end() ? layer->what : 0;
        skip = what == RoomLight::kPaintedBeam;
        if (skip) {
            if (!unseen) light_beams(color);
            return false;
        }
        const bool caustics = is_layer(x.place().under_water, regs, d) != nullptr;
        draw.in_the_air = caustics || what == RoomLight::kInTheAir;
        draw.plain = draw.lamps_under = caustics;
        if (!draw.in_the_air || caustics) draw.vertex.colours = 0; // (these: by their picture)
    }
    else {
        const auto stays = [&](uint32_t slot) {
            const uint32_t s = regs[kSamplerBase + (sampler::kPs + slot) * sampler::kWords * 4];
            return (s & 7) >= 2 && ((s >> 3) & 7) >= 2;
        };
        draw.light_map = stays(1) ? 1 : stays(0) ? 0 : -1;
        draw.plain_maps = x.place().plain_maps && draw.light_map == 1;
        if (light_own_look(d) || is_layer(x.place().small_looks, regs, d)) {
            draw.vertex.colours = 0;
            draw.light_map = -1;
            draw.plain_maps = false;
            draw.own_look = x.place().outdoors;
        }
    }
    draw.laid = blends && x.place().outdoors && !draw.vertex.skinned;
    draw.bright = x.place().bright_mirrors;
    if (draw.vertex.colours != 0) draw.painted = light_painted(d) || is_layer(x.place().small_painted, regs, d);
    else if (!draw.own_look && !draw.lamps_under) draw.plain = among(x.place().plain, d);
    draw.water = is_layer(x.place().water, regs, d);
    if (x.place().lamps_in_water && !draw.in_the_air) draw.lamps_under = draw.water || is_layer(x.place().under_water, regs, d);
    draw.stands = x.place().outdoors && !draw.vertex.skinned;
    draw.studio = x.studio && !draw.vertex.skinned;
    // (Under the deep snow nobody sees it: no rays for that.)
    draw.tile = x.place().ground_mirrors && !blends && d.source == Draw::kIndexBuffer && d.count <= 6 && !draw.vertex.skinned && (x.snow_seen == 0 || !picture_time().within(x.snow_seen, 2));
    // The first draw with the light says where the camera is. One whose shader does not know that (hung from bones, or the
    // deep snow) and that comes before any other has the title's look: in the picture in which the stage is first seen. (Not where
    // that one was left out, and this picture is not shown: its shaders are made with the others'.)
    if (x.prepared != x.pass && !together_left_ && !unseen && ((vs->info.constant_bank_mask >> kCameraBlock) & 1) == 0 && (draw.vertex.colours != 0 || draw.vertex.ambient != 0 || draw.plain)) return false;
    return true;
}

bool Renderer::light_wanted_then(const Registers& regs, const Draw& d, const ShaderModule* vs, const Target* color, const Target* depth, bool fight, bool broken,
                                 LightDraw& draw, bool& skip) {
    skip = false;
    if (light_making_ == nullptr || rays_ == nullptr) return false; // (the test panel's switch does not matter: it may be turned on in the fight)
    const auto& studio = light_making_->studio;
    RayLight* const then = !fight ? studio.light : studio.on ? studio.stage : light_;
    if (then == nullptr || (fight && (then->hand == nullptr || then->hand != light_wait().asked().hand)) || (broken && then->places[1] == nullptr)) return false;
    RayLight* const now = std::exchange(light_, then);
    const size_t here = std::exchange(then->here, broken ? 1 : 0);
    const bool lit = light_wanted(regs, d, vs, color, depth, draw, skip, true);
    then->here = here;
    light_ = now;
    return lit;
}

bool Renderer::light_in_studio() const { return light_ != nullptr && light_->studio; }

// The sky and what is far off: the title's own picture of it, its light too.
bool Renderer::light_own_look(const Draw& d) const {
    if (d.source != Draw::kIndexBuffer || d.host_indices != nullptr) return false;
    for (const RoomLight::OwnLook& o : light_->place().own_looks) {
        if (o.indices != d.count) continue;
        const uint32_t bytes = 2 * std::min(d.count, RoomLight::kStripStart);
        if (guest_memory_committed(d.index_address, bytes) && RoomLight::strip_hash(guest_pointer(d.index_address), d.count) == o.strip) return true;
    }
    return false;
}

// A part of the stage whose vertex colours are paint.
bool Renderer::light_painted(const Draw& d) const { return among(light_->place().painted, d); }

// ------------------------------------------------------- ground that repeats

// Where a tile stands: at its place in the file and as many steps on as bring it nearest to the stage's middle.
static void nearest_step(const float* file, const float* middle, float step, float* out) {
    std::memcpy(out, file, 64);
    for (const int c : {12, 14}) out[c] += step * std::round((middle[c] - file[c]) / step);
}

void Renderer::light_ground(std::vector<GroundTile>& out) const {
    LightPlace& p = light_->place();
    if (p.ground.empty()) return;
    float stage[16];
    light_stage(stage);
    const PictureTime now = picture_time();
    float stands[16]; // (at this moment, before its mark says so)
    if (light_->marked_now || !light_->stood_at.known()) std::memcpy(stands, stage, sizeof(stands));
    else light_->stood_at.at(now, stands);
    for (LightPlace::Ground& g : p.ground) {
        if (g.moves && !now.within(g.seen_frame, 2)) continue;
        GroundTile& t = out.emplace_back();
        t.place = &p;
        t.structure = g.structure;
        t.first = g.first;
        t.parts = g.parts;
        if (g.moves) {
            float in_stage[16];
            g.seen.at(now, in_stage);
            multiply(in_stage, stands, t.world);
            std::copy(t.world + 12, t.world + 15, g.given);
            g.given_pass = light_->pass;
            continue;
        }
        nearest_step(g.world, stage, p.ground_step, t.world);
        // (Tulips sway a little: as they were drawn a moment ago, if that was here.)
        if (now.within(g.seen_frame, 2) && std::fabs(g.seen.last()[12] - t.world[12]) < 500 && std::fabs(g.seen.last()[14] - t.world[14]) < 500) g.seen.at(now, t.world);
    }
}

const latte::RayCaster& Renderer::light_ground_part(const LightPlace& place, uint32_t part, MovingThing& t) const {
    const LightPlace::GroundPart& p = place.ground_parts[part];
    t.ground = true;
    t.vertices = p.vertices;
    t.indices = p.indices;
    t.stride = 32;
    t.triangles = p.triangles;
    t.first = 0;
    t.last = p.last;
    t.cull = p.cull;
    t.tested = p.tested;
    t.thin = p.thin;
    t.ground_part = part;
    t.place = &place;
    t.picture = place.pictures[static_cast<size_t>(p.picture)];
    t.corners = p.vertices + 12;
    t.corner_stride = 32;
    return p.row;
}

// A draw of the scene that is a tile's: where the title has it. False: none. (An extra frame's says nothing new: its
// picture's draw of it was noted, and the next picture's is still to come.)
bool Renderer::light_ground_note(const Draw& d, const float* world, bool faded, const std::function<const float*()>& start) {
    LightPlace& p = light_->place();
    const PictureTime now = picture_time();
    if (p.ground.empty() || d.source != Draw::kIndexBuffer || d.host_indices != nullptr) return false;
    LightPlace::Ground* best = nullptr;
    LightPlace::GroundDraw* drawn = nullptr;
    float least = 500;
    uint32_t strip = 0;
    bool read = false, placed = false;
    float in_stage[16];
    for (LightPlace::GroundDraw& one : p.ground_draws) {
        if (one.of.known.indices != d.count) continue;
        LightPlace::Ground& g = p.ground[one.tile];
        if (!read) {
            if (!guest_memory_committed(d.index_address, 2 * std::min(d.count, RoomLight::kStripStart))) return false;
            strip = RoomLight::strip_hash(guest_pointer(d.index_address), d.count);
            read = true;
        }
        if (one.of.known.strip != strip) continue;
        const float* const at = start();
        if (at == nullptr || std::fabs(at[0] - one.of.start[0]) > 0.01f || std::fabs(at[1] - one.of.start[1]) > 0.01f || std::fabs(at[2] - one.of.start[2]) > 0.01f) continue;
        float off = 0;
        if (g.moves && now.extra) {
            for (int c = 0; c < 3; ++c) off += std::fabs(world[12 + c] - g.given[c]);
            if (best == nullptr || off < least) least = off, best = &g, drawn = &one;
            continue;
        }
        if (g.moves) { // (the one of those alike that was nearest to here)
            if (!placed && !light_from_stage(world, in_stage)) return false;
            placed = true;
            if (one.seen_frame == now.picture) continue;
            for (int c = 0; c < 3; ++c) off += std::fabs(in_stage[12 + c] - g.seen.last()[12 + c]);
            if (best == nullptr || off < least) least = off, best = &g, drawn = &one;
            continue;
        }
        for (const int c : {12, 14}) {
            const float steps = (world[c] - g.world[c]) / p.ground_step;
            off = std::max(off, std::fabs(steps - std::round(steps)) * p.ground_step);
        }
        if (off < least) least = off, best = &g, drawn = &one;
    }
    if (best == nullptr) return false;
    if (best->moves && best->given_pass == light_->pass) light_->drawn_at(now, best->given, world + 12);
    if (now.extra) return true;
    if (best->moves) std::memcpy(best->drawn, world, sizeof(best->drawn)); // (noted once the picture is over)
    else best->seen.note(now.picture, world);
    best->seen_frame = now.picture;
    drawn->seen_frame = now.picture;
    drawn->faded = faded;
    return true;
}

// The tiles' structures. False: no memory.
bool Renderer::light_ground_build(LightPlace& x, const std::function<void(const std::function<void(VkCommandBuffer)>&)>& run) {
    if (x.ground.empty()) return true;
    const auto sizes = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(vkGetDeviceProcAddr(ctx_.device, "vkGetAccelerationStructureBuildSizesKHR"));
    const auto create = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(vkGetDeviceProcAddr(ctx_.device, "vkCreateAccelerationStructureKHR"));
    const auto address = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(vkGetDeviceProcAddr(ctx_.device, "vkGetAccelerationStructureDeviceAddressKHR"));
    const auto build = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(vkGetDeviceProcAddr(ctx_.device, "vkCmdBuildAccelerationStructuresKHR"));
    const size_t n = x.ground.size();
    std::vector<std::vector<VkAccelerationStructureGeometryKHR>> geometries(n);
    std::vector<std::vector<VkAccelerationStructureBuildRangeInfoKHR>> ranges(n);
    std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos(n);
    std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> all_ranges(n);
    std::vector<VkDeviceSize> at(n), size(n), work(n);
    VkDeviceSize total = 0, scratch_size = 1024;
    for (size_t i = 0; i < n; ++i) {
        std::vector<uint32_t> counts;
        for (uint32_t k = x.ground[i].first; k < x.ground[i].first + x.ground[i].parts; ++k) {
            const LightPlace::GroundPart& p = x.ground_parts[k];
            VkAccelerationStructureGeometryKHR& g = geometries[i].emplace_back(VkAccelerationStructureGeometryKHR{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR});
            g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            g.flags = p.tested ? VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR : VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& t = g.geometry.triangles;
            t = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
            t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            t.vertexData.deviceAddress = p.vertices;
            t.vertexStride = 32;
            t.maxVertex = p.last;
            t.indexType = VK_INDEX_TYPE_UINT32;
            t.indexData.deviceAddress = p.indices;
            ranges[i].push_back({p.triangles, 0, 0, 0});
            counts.push_back(p.triangles);
        }
        VkAccelerationStructureBuildGeometryInfoKHR& info = infos[i];
        info = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.geometryCount = static_cast<uint32_t>(geometries[i].size());
        info.pGeometries = geometries[i].data();
        all_ranges[i] = ranges[i].data();
        VkAccelerationStructureBuildSizesInfoKHR need{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        sizes(ctx_.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, counts.data(), &need);
        at[i] = total;
        size[i] = need.accelerationStructureSize;
        total += (need.accelerationStructureSize + 255) / 256 * 256;
        work[i] = scratch_size;
        scratch_size += (need.buildScratchSize + 1023) / 1024 * 1024;
    }
    x.ground_structures = ctx_.try_create_buffer(total, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    Buffer scratch = ctx_.try_create_buffer(scratch_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    bool good = x.ground_structures.buffer != VK_NULL_HANDLE && scratch.buffer != VK_NULL_HANDLE;
    for (size_t i = 0; good && i < n; ++i) {
        VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        ci.buffer = x.ground_structures.buffer;
        ci.offset = at[i];
        ci.size = size[i];
        ci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        good = create(ctx_.device, &ci, nullptr, &x.ground[i].handle) == VK_SUCCESS;
        if (!good) break;
        VkAccelerationStructureDeviceAddressInfoKHR ai{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        ai.accelerationStructure = x.ground[i].handle;
        x.ground[i].structure = address(ctx_.device, &ai);
        if (memory_watched() != 0) living_memory().structure_born(x.ground[i].structure);
        infos[i].dstAccelerationStructure = x.ground[i].handle;
        infos[i].scratchData.deviceAddress = (scratch.address + 1023) / 1024 * 1024 + work[i] - 1024;
    }
    if (good) run([&](VkCommandBuffer c) { build(c, static_cast<uint32_t>(n), infos.data(), all_ranges.data()); });
    ctx_.destroy_buffer(scratch);
    return good;
}

// A draw of the scene, its constants known: where the stage's marks and parts stand.
void Renderer::light_note(const Registers& regs, const Draw& d, const ShaderModule* vs, const abi::DrawConstants& dc, const uint32_t* vb_address,
                          const Target* color, const Target* depth) {
    RayLight& x = *light_;
    if (rays_ == nullptr) return; // (given up, no memory: the title's light from here on)
    // (The title's shadow map comes first in a frame, and some of the stage is
    // drawn into it: so the place is known before the first fighter.)
    const bool map = color == nullptr && ray_map(depth);
    if (!map && color != nullptr && !x.place().flares.empty()) light_flare(regs, d, dc);
    if (!map && color != nullptr && !x.place().pulses.empty()) light_pulse(regs, d, dc);
    if (depth == nullptr || (!map && (color == nullptr || color->height != 720)) || ((vs->info.constant_bank_mask >> kWorldBlock) & 1) == 0) return;
    if (!map && light_making_ != nullptr && light_making_->made_broken != nullptr && x.places[1] == nullptr && !light_on()) light_watch(vs, dc);
    float world[16];
    DeviceBytes at;
    const abi::Buffer& b = dc.vs_cb[kWorldBlock];
    if (b.size < 64 || !locate_bytes(b.address_lo | uint64_t{b.address_hi} << 32, 64, at) || at.host == nullptr) return;
    std::memcpy(world, at.host, 64);
    // (What stands before the camera fades away first: blended, by the fourth
    // number of its pixel block 8's row 10. What is behind it is seen then.)
    const auto faded = [&] {
        constexpr uint32_t kRow = 160;
        const abi::Buffer& p = dc.ps_cb[8];
        float row[4];
        DeviceBytes there;
        if (!((regs[reg::CB_COLOR_CONTROL] >> 8) & 1) || p.size < kRow + 16 || !locate_bytes((p.address_lo | uint64_t{p.address_hi} << 32) + kRow, 16, there) || there.host == nullptr) return false;
        std::memcpy(row, there.host, sizeof(row));
        return row[3] < 0.999f;
    };
    if (!map && x.place().deep_snow) {
        if (d.source == Draw::kAuto && deep_snow::block(d.count, dc.vb[0].stride, world)) {
            x.snow_seen = picture_time().picture;
            if (light_on()) ray_loose(d, dc, vb_address, world);
            return;
        }
        constexpr uint32_t kRow = 160;
        const abi::Buffer& p = dc.ps_cb[8];
        DeviceBytes there;
        float now;
        if (p.size >= kRow + 16 && locate_bytes((p.address_lo | uint64_t{p.address_hi} << 32) + kRow, 4, there) && there.host != nullptr) {
            std::memcpy(&now, there.host, 4);
            if (now > 0 && now < 16 && !replaying_) x.exposure = now;
        }
    }
    if (map && !replaying_ && x.places[1] != nullptr && x.places[0]->settings != 0) { // (its settings: bound for the picture's draws, whether this one reads them or not)
        constexpr uint32_t kSettings = 6, kRow = 15 * 16;
        const abi::Buffer& s = dc.vs_cb[kSettings];
        DeviceBytes there;
        float now;
        if (s.size >= kRow + 4 && locate_bytes((s.address_lo | uint64_t{s.address_hi} << 32) + kRow, 4, there) && there.host != nullptr) {
            std::memcpy(&now, there.host, 4);
            if (x.told.changed(now, x.place().settings, x.places[1 - x.here]->settings) && x.changed != x.pass) {
                x.changed = x.pass;
                x.here = 1 - x.here;
            }
        }
    }
    bool read = false, there = false;
    float place[3] = {};
    const auto first_vertex = [&] {
        if (read) return there;
        read = true;
        const uint32_t type = regs[reg::VGT_DMA_INDEX_TYPE];
        if ((type & 1) != 0 || !guest_memory_committed(d.index_address, 2)) return false;
        uint16_t index;
        std::memcpy(&index, guest_pointer(d.index_address), 2);
        if (((type >> 2) & 3) != 0) index = __builtin_bswap16(index);
        const uint64_t offset = (uint64_t{index} + dc.base_vertex) * dc.vb[0].stride;
        if (vb_address[0] == 0 || dc.vb[0].stride < 12 || offset + 12 > dc.vb[0].size || !guest_memory_committed(vb_address[0], static_cast<uint32_t>(offset) + 12)) return false;
        uint32_t raw[3];
        std::memcpy(raw, guest_pointer(vb_address[0]) + offset, 12);
        for (int c = 0; c < 3; ++c) place[c] = std::bit_cast<float>(__builtin_bswap32(raw[c]));
        return there = true;
    };
    // (Before the next line: a tile may be smaller there than in its file.)
    if (!map && !x.place().ground.empty() && finite(world, 16) && light_ground_note(d, world, faded(), [&]() -> const float* { return first_vertex() ? place : nullptr; })) return;
    const auto drawn = [&] { // (for what the title leaves out; a flat square may be larger there than in its file)
        if (map || x.drew.size() >= 4096 || faded() || !first_vertex()) return;
        RayLight::Drew& o = x.drew.emplace_back();
        o.indices = d.count;
        std::memcpy(o.start, place, sizeof(place));
        for (int c = 0; c < 3; ++c) o.at[c] = place[0] * world[c] + place[1] * world[4 + c] + place[2] * world[8 + c] + world[12 + c];
    };
    if (!rigid(world)) {
        if (d.source == Draw::kIndexBuffer && d.host_indices == nullptr && finite(world, 16) && !(dc.vb[1].size != 0 && ray_skinned(vs, dc))) drawn();
        return;
    }
    if (dc.vb[1].size != 0 && ray_skinned(vs, dc)) return;
    if (!map && x.parts.size() < 1024 && d.count >= 64) {
        RayLight::Part& p = x.parts.emplace_back();
        p.vs = vs;
        p.count = d.count;
        std::memcpy(p.world, world, 64);
    }
    // The marks: so many indices, the first one's vertex at its place. They say
    // which place the title shows, and where it stands.
    if (d.source != Draw::kIndexBuffer || d.host_indices != nullptr) return;
    const auto starts_at = [&](const float* at) {
        return first_vertex() && !(std::fabs(place[0] - at[0]) > 0.01f || std::fabs(place[1] - at[1]) > 0.01f || std::fabs(place[2] - at[2]) > 0.01f);
    };
    if (!map && !((regs[reg::CB_COLOR_CONTROL] >> 8) & 1)) { // (a broken piece)
        for (const RoomLight::Loose& l : x.place().loose) {
            if (l.indices != d.count || !starts_at(l.place) || !guest_memory_committed(d.index_address, d.count * 2) ||
                RoomLight::strip_hash(guest_pointer(d.index_address), d.count) != l.strip) {
                continue;
            }
            if (world[13] <= -50000) return; // (those not in use yet stand far below)
            if (l.torn && x.here == 0 && x.changed != x.pass) { // (what it came from is gone, and nothing new says so)
                x.torn = x.places[1] == nullptr; // (its light comes later: light_pass)
                if (!x.torn) {
                    x.changed = x.pass;
                    x.here = 1;
                }
            }
            if (light_on()) ray_loose(d, dc, vb_address, world);
            return;
        }
    }
    drawn();
    // What rides past: how far it is now.
    if (x.place().ride.period > 0 && (replaying_ ? !map && x.marked_now && x.rode != x.pass : x.ridden.drawn != frame_number_)) {
        for (const RoomLight::Mark& m : x.place().ride.marks) {
            if (m.indices != d.count || !starts_at(m.place)) continue;
            if (replaying_) { // (an extra frame says nothing new: only how far off it was)
                float now[16], taken[3];
                x.rode = x.pass;
                if (!light_from_stage(world, now)) break;
                for (int c = 0; c < 3; ++c) now[c] = now[12 + c] - m.at[c] + (c == 1 ? RoomLight::Ride::kParked : 0);
                x.ridden.place.at(picture_time(), taken);
                x.drawn_at(picture_time(), taken, now);
                break;
            }
            std::memcpy(x.ridden.world, world, sizeof(world));
            for (int c = 0; c < 3; ++c) x.ridden.file[c] = m.at[c] - (c == 1 ? RoomLight::Ride::kParked : 0);
            x.ridden.drawn = frame_number_;
            break;
        }
    }
    if (x.tears && x.here == 0) { // (it stands: drawn, be it half faded before the camera or into the shadow map alone)
        for (const RoomLight::Mark& m : x.places[0]->marks) {
            if (!m.alone || m.indices != d.count || !starts_at(m.place)) continue;
            x.torn = false;
            x.stood = x.pass;
        }
    }
    if (x.places[1] == nullptr && !x.broke) {
        x.broke = std::any_of(x.later.begin(), x.later.end(), [&](const RoomLight::Mark& m) { return m.indices == d.count && starts_at(m.place); });
        if (x.broke) return;
    }
    // (Once a mark was seen, the place is known; but it may have been one that
    // both states show. Then what only the other one has still counts.)
    if (x.marked_now && (x.changed == x.pass || x.marked_alone)) return;
    for (size_t i = x.marked_now ? 1 : 0; i < RayLight::kPlaces; ++i) {
        const size_t which = (x.here + i) % RayLight::kPlaces;
        if (x.places[which] == nullptr) continue;
        for (const RoomLight::Mark& m : x.places[which]->marks) {
            if (m.indices != d.count || ((which != x.here || (x.broke && x.places[1] == nullptr)) && !m.alone)) continue;
            if (!starts_at(m.place)) continue;
            float model[16] = {}, back[16];
            for (int row = 0; row < 3; ++row) {
                for (int c = 0; c < 3; ++c) model[4 * row + c] = m.turned[row][c];
                model[12 + row] = m.at[row];
            }
            model[15] = 1;
            if (!rigid(model)) continue;
            float stage[16];
            turned_back(model, back);
            multiply(back, world, stage);
            if (!m.here(stage + 12, x.view.eye)) continue;
            if (!picture_time().within(x.marked_frame, LightMaking::kGap)) x.begins();
            x.marked_frame = picture_time().picture;
            if (m.alone) x.broke = false; // (whole again, or its light is there)
            if (which != x.here) {
                if (x.changed == x.pass) return; // (once a picture)
                x.changed = x.pass;
                x.here = which;
            }
            std::copy(stage, stage + 16, x.marked);
            x.marked_now = true;
            x.marked_alone = m.alone;
            return;
        }
    }
}

// ------------------------------------------------------------- the passes

// What a draw's new shader reads, made at the pass's first; at the first of the
// stage's, the room's light as well (outside a rendering pass).
bool Renderer::light_give(const Registers& regs, const Draw& d, const ShaderModule* vs, const ShaderModule* ps, abi::DrawConstants& dc, const Target* color,
                          const Target* depth, Scale scale, const float jitter[2]) {
    RayLight& x = *light_;
    if (rays_ == nullptr) return false; // (given up by this very draw, a broken piece: this pass's structures went with it)
    ++x.lit_draws;
    if (x.place().thrown > 0 && x.thrown_pass != x.pass) light_thrown_note(vs, dc);
    if (!ps->reads_light) return true; // (it only lost the old light)
    const bool stage = ps->lit_by == LitBy::kStage && !x.studio;
    RayLight::Frame* f = &x.frames[x.frame];
    if (x.prepared != x.pass) {
        // The camera.
        const auto constants = [&](uint32_t bank, uint32_t bytes, float* out) {
            const abi::Buffer& b = dc.vs_cb[bank];
            DeviceBytes at;
            if (b.size < bytes || !locate_bytes(b.address_lo | uint64_t{b.address_hi} << 32, bytes, at) || at.host == nullptr) return false;
            std::memcpy(out, at.host, bytes);
            return true;
        };
        float camera[32];
        if (((vs->info.constant_bank_mask >> kCameraBlock) & 1) == 0 || !constants(kCameraBlock, 128, camera) || !finite(camera, 32)) return false;
        if (rendering_) end_rendering(); // (its queries are reset outside a pass)
        const float* view = camera;
        const float* lens = camera + 16;
        if (!rigid(view) || !(lens[0] > 0) || !(lens[5] > 0) || lens[11] != -1 || lens[15] != 0) return false;
        const uint32_t next = (x.frame + 1) % kFrames;
        // (What this draw put into the upload ring is still to be read: noted again after a submission.)
        const uint32_t touched = chunks_touched_, video_touched = video_chunks_touched_;
        if (x.frames[next].value > submitted_) submit(false);
        wait_value(x.frames[next].value);
        x.frame = next;
        f = &x.frames[next];
        TracedFrame t{};
        VkDeviceAddress movers = 0, casters = 0;
        ray_structure(movers, casters);
        t.movers = words(movers);
        t.casters = words(casters);
        t.reach = words(x.reached.address);
        // The bursts that burn now, by the stage's clock (the fourth row's third number of the vertex block 8).
        light_clock(vs, dc);
        light_thrown(t);
        x.thrown_passes += t.thrown_place[3] > 0;
        for (const fireworks::Light& b : x.burning) {
            if (b.burst >= std::size(t.burst)) continue;
            for (int c = 0; c < 3; ++c) t.burst[b.burst][c] = b.colour[static_cast<size_t>(c)] / 3.14159265f;
        }
        for (const RoomLight::Flare& f : x.place().flares) {
            if (f.burst >= std::size(t.burst) || x.flare_moment < 0) continue;
            const float now = f.at(x.flare_moment + static_cast<float>(std::max(x.clock.shown() - x.flare_seen, picture_time().extra ? -1 / 30.0 : 0.0) * 60));
            for (int c = 0; c < 3; ++c) t.burst[f.burst][c] = f.colour[c] * now / 3.14159265f;
        }
        for (size_t i = 0; i < x.place().pulses.size(); ++i) {
            const RoomLight::Pulse& p = x.place().pulses[i];
            if (p.burst < std::size(t.burst)) p.light(i < x.pulse_seen.size() && x.pulse_seen[i][0] >= 0 ? x.pulse_seen[i].data() : p.start, t.burst[p.burst]);
        }
        x.passed.resize(x.place().passings.size());
        for (size_t i = 0; i < x.passed.size(); ++i) {
            const RoomLight::Passing& p = x.place().passings[i];
            const PictureTime time = picture_time();
            float gone = x.passed[i].at(p, x.clock.shown()); // (by the clock while the camera looks away and the title does not draw it)
            for (const RoomLight::Passing::Car& car : p.cars) {
                if (car.tile >= x.place().ground.size() || !time.within(x.place().ground[car.tile].seen_frame, 1)) continue;
                float at[16];
                x.place().ground[car.tile].seen.at(time, at);
                gone = 0;
                for (int c = 0; c < 3; ++c) gone += (at[12 + c] - car.start[c]) * p.way[c];
                if (!time.extra) x.passed[i].seen(gone, x.clock.last());
                break;
            }
            float shares = 0;
            for (uint32_t k = 0; k < p.bursts && p.burst + k < std::size(t.burst); ++k) {
                for (int c = 0; c < 3; ++c) t.burst[p.burst + k][c] = p.colour[c] * p.share(k, gone) / 3.14159265f;
                shares += p.share(k, gone);
            }
            x.gone_by = gone;
            x.passing_passes += shares > 0;
            x.passing_most = std::max(x.passing_most, shares);
        }
        t.more_counts[3] = static_cast<uint32_t>(frame_number_);
        // (TTT2_RT_LIGHT_RAYS and _OPTIONS: others, to see what each part takes.)
        static const auto number_of = [](const char* name) {
            const char* v = std::getenv(name);
            return v != nullptr && *v != '\0' ? std::optional(static_cast<uint32_t>(std::atoi(v))) : std::nullopt;
        };
        static const std::optional<uint32_t> rays = number_of("TTT2_RT_LIGHT_RAYS"), options = number_of("TTT2_RT_LIGHT_OPTIONS");
        const bool high = ray_light_level() == 2;
        t.size[2] = std::min(rays.value_or(high ? 2 : 1), 4u);
        t.size[3] = options.value_or(high ? kLightContact | kLightOthers : 0);
        light_place(t, x.place(), true);
        if (x.studio) { // (all of it is this picture's own)
            using Tables = studio::Light::Tables;
            light_studio_tables();
            x.studio_at = submitted_;
            const VkDeviceAddress at = f->buffer.address + kStudioTables;
            t.lamps = words(at + offsetof(Tables, lamps));
            t.bulbs = words(at + offsetof(Tables, bulbs));
            t.triangles = words(at + offsetof(Tables, triangles));
            t.air = t.air_still = words(at + offsetof(Tables, air));
            t.more_tables = words(at + offsetof(Tables, rim));
            if (light_making_->studio.select) { // (each side has its own)
                t.size[3] |= kLightFew;
                t.air_seen = words(at + offsetof(Tables, seen));
                t.grid_at[0] = -studio::Light::kBetween;
                t.grid_step[0] = 2 * studio::Light::kBetween;
                t.grid_at[2] = studio::Light::kBehind - x.stage[14]; // (in the room, whose place that is)
                t.grid_step[2] = -studio::Light::kBehind;
                t.look[0] = studio::Light::kPale;
            }
        }
        x.prepared_place = x.here;
        for (int i = 0; i < 3; ++i) {
            t.right[i] = view[4 * i];
            t.up[i] = view[4 * i + 1];
            t.back[i] = view[4 * i + 2];
            t.eye[i] = -(view[12] * view[4 * i] + view[13] * view[4 * i + 1] + view[14] * view[4 * i + 2]);
        }
        std::copy(t.eye, t.eye + 3, x.view.eye);
        std::copy(t.right, t.right + 3, x.view.right);
        std::copy(t.up, t.up + 3, x.view.up);
        std::copy(t.back, t.back + 3, x.view.back);
        x.view.wide = 1 / lens[0];
        x.view.high = 1 / lens[5];
        x.view.near = std::max(0.0f, lens[14] / (lens[10] - 1));
        t.lens[0] = 1 / lens[0];
        t.lens[1] = 1 / lens[5];
        t.lens[2] = lens[10];
        t.lens[3] = lens[14];
        const auto number = [&](uint32_t at) { return std::bit_cast<float>(regs[reg::PA_CL_VPORT_XSCALE_0 + at]); };
        t.viewport[0] = (number(4) - number(0)) * scale.x + dc.pixel_offset_x + jitter[0];
        t.viewport[1] = (number(12) - number(8)) * scale.y + dc.pixel_offset_y + jitter[1];
        t.viewport[2] = light_width(t.viewport[0] - jitter[0], 2 * number(0) * scale.x, static_cast<float>(color->image.width));
        t.viewport[3] = 2 * number(8) * scale.y;
        if (!(t.viewport[2] > 0) || !(std::fabs(t.viewport[3]) > 0) || !finite(t.viewport, 4)) return false;
        float stands[16]; // (as last seen, before its mark. Not kept here: an extra frame's is no title's picture's)
        light_stage(stands);
        x.stage_now = x.marked_now;
        std::memcpy(t.to_world, stands, 64);
        turned_back(stands, &t.to_room[0][0]);
        light_eye(t, x.place());
        t.strength[1] = x.haze;
        if (!light_size(color->image.width, color->image.height) || !light_things(t, f->buffer)) { // (no memory: this pass's other draws have the title's light)
            light_failed();
            return false;
        }
        chunks_touched_ |= touched;
        video_chunks_touched_ |= video_touched;
        const VkDeviceSize plane = VkDeviceSize{x.size.width} * x.size.height * 4;
        t.size[0] = color->image.width;
        t.size[1] = color->image.height;
        t.light = words(x.size.pixels.address);
        t.depth = words(x.size.pixels.address + plane);
        t.shadow = words(x.size.pixels.address + 2 * plane);
        t.normal = words(x.size.pixels.address + 3 * plane);
        t.open = words(x.size.pixels.address + 4 * plane);
        t.open_depth = words(x.size.pixels.address + 5 * plane);
        t.mirror = words(x.size.pixels.address + 6 * plane);
        t.half = words(x.size.pixels.address + 7 * plane);
        const VkDeviceSize halves = VkDeviceSize{(x.size.width + 1) / 2} * ((x.size.height + 1) / 2);
        if (x.studio && x.no_room != x.size.pixels.buffer) { // (nothing of a room is anywhere)
            x.no_room = x.size.pixels.buffer;
            vkCmdFillBuffer(cmd(), x.size.pixels.buffer, plane, plane, std::bit_cast<uint32_t>(1e30f));
        }
        if (!x.place().ground.empty()) t.field = words(x.size.pixels.address + 7 * plane + 24 * halves + (VkDeviceSize{(x.size.width + 7) / 8} * ((x.size.height + 7) / 8) * 4 + 255) / 256 * 256);
        t.beams = words(x.size.pixels.address + 7 * plane + 16 * halves);
        t.tiles = words(x.size.pixels.address + 7 * plane + 24 * halves);
        for (VkDeviceSize i = 0; i < kSlices; ++i) std::memcpy(f->buffer.mapped + i * kSlice, &t, sizeof(t));
        const uint32_t first = x.frame * 2 * kParts;
        if (x.query_written[x.frame]) {
            uint64_t v[2 * kParts][2] = {};
            const VkResult got = vkGetQueryPoolResults(ctx_.device, x.queries, first, 2 * kParts, sizeof(v), v, 16, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
            if (got == VK_SUCCESS || got == VK_NOT_READY) {
                double all = 0;
                for (uint32_t i = 0; i < kParts; ++i) {
                    if (v[2 * i][1] == 0 || v[2 * i + 1][1] == 0) continue;
                    const double ms = static_cast<double>(v[2 * i + 1][0] - v[2 * i][0]) * ctx_.properties.limits.timestampPeriod / 1e6;
                    x.sum[i] += ms;
                    ++x.times[i];
                    all += ms;
                }
                x.whole += all;
                x.most = std::max(x.most, all);
                ++x.timed;
            }
        }
        vkCmdResetQueryPool(cmd(), x.queries, first, 2 * kParts);
        x.query_written[x.frame] = true;
        x.stamped = 0;
        light_moving(t);
        light_stamp(kFightersPart, false);
        x.prepared = x.pass;
        x.lit_frame = picture_time().picture;
        ++x.passes;
    }
    f->value = submitted_ + 1;
    ray_used(); // (a pass may go in more than one submission)
    // (Something broke, and the title shows it since the fighters' draws: the
    // stage is lit as the place it is now.)
    if (stage && (x.room_done != x.pass || x.room_place != x.here)) {
        x.room_done = x.pass;
        x.room_place = x.here;
        x.scene = color;
        x.room_at = x.here == x.prepared_place ? kSlice : 2 * kSlice;
        // Where the stage stands now: as last seen, and by the step this very part took since.
        TracedFrame t;
        std::memcpy(&t, f->buffer.mapped, sizeof(t));
        x.scene_depth = depth;
        const float low = std::bit_cast<float>(regs[reg::PA_CL_VPORT_XSCALE_0 + 20]), high = std::bit_cast<float>(regs[reg::PA_CL_VPORT_XSCALE_0 + 16]);
        x.scene_lens[0] = t.lens[3] * high; // (depth = low + high x (-lens[2] + lens[3] / distance))
        x.scene_lens[1] = t.lens[2] * high - low;
        if (x.here != x.prepared_place) light_place(t, x.place(), false);
        if (!x.stage_now && !x.parts.empty() && x.parts.back().vs == vs && x.parts.back().count == d.count) {
            const RayLight::Part& now = x.parts.back();
            for (const RayLight::Part& last : x.last_parts) {
                if (last.vs != vs || last.count != d.count) continue;
                float back[16];
                turned_back(last.world, back);
                multiply(back, now.world, back);
                multiply(x.stage, back, &t.to_world[0][0]);
                turned_back(&t.to_world[0][0], &t.to_room[0][0]);
                break;
            }
        }
        if (x.place().ride.period > 0) light_ride(t.ride); // (its mark may have been drawn since)
        light_eye(t, x.place());
        std::memcpy(f->buffer.mapped + x.room_at, &t, sizeof(t));
        light_room(t);
        f->value = submitted_ + 1;
        ray_used();
    }
    const VkDeviceAddress at = f->buffer.address + (stage && x.room_done == x.pass ? x.room_at : 0);
    // (A fighter's vertices: the light at each, if it was worked out.)
    for (const RayLight::Lit& l : x.lit) {
        for (const abi::Buffer& b : dc.vb) {
            if (b.size == 0 || (b.address_lo | VkDeviceAddress{b.address_hi} << 32) != l.buffer) continue;
            const VkDeviceAddress here = x.vertex_lit.address + VkDeviceSize{l.first} * 4;
            dc.vs_buf[kLightBuffer] = {static_cast<uint32_t>(here), static_cast<uint32_t>(here >> 32), l.count, 0};
        }
    }
    dc.ps_buf[kLightBuffer] = {static_cast<uint32_t>(at), static_cast<uint32_t>(at >> 32), sizeof(TracedFrame), std::bit_cast<uint32_t>(x.exposure)};
    return true;
}

// What of a frame's numbers is the place's.
void Renderer::light_place(TracedFrame& t, const LightPlace& p, bool bursts_in_air) const {
    t.vertices = words(p.vertices);
    t.triangles = words(p.triangles);
    t.meshes = words(p.meshes);
    t.lamps = words(p.lamps);
    t.bulbs = words(p.bulbs);
    t.rest = words(p.rest);
    t.seen[0] = words(p.seen[0]);
    t.seen[1] = words(p.seen[1]);
    t.air = t.air_still = words(p.air);
    t.air_lamps = words(p.air_lamps);
    t.air_seen = words(p.air_seen);
    t.room = words(p.top_address);
    t.bursts = words(p.burst_seen);
    t.air_bursts = words(p.burst_air);
    const auto burns = [](const float (&b)[4]) { return b[0] > 0 || b[1] > 0 || b[2] > 0; };
    t.many[2] = std::any_of(std::begin(t.burst), std::end(t.burst), burns) ? p.bursts : 0;
    if (t.many[2] != 0 && bursts_in_air) t.air = words(p.air_now.address);
    t.many[1] = p.beams;
    t.strength[2] = p.sight;
    t.strength[3] = p.hair;
    std::copy(p.sky, p.sky + 4, t.sky);
    if (p.ride.period > 0) {
        light_ride(t.ride);
        t.ride[3] = RoomLight::Ride::kParked / 2;
    }
    t.size[3] = (t.size[3] & ~(latte::kLightLeads | latte::kLightBacks)) | (p.strongest_leads ? latte::kLightLeads : 0) | (p.backs ? latte::kLightBacks : 0);
    std::copy(p.beam_lamps, p.beam_lamps + 8, &t.beam_lamps[0][0]);
    std::memcpy(t.gloss, p.gloss, sizeof(t.gloss));
    t.look[0] = p.look.hue, t.look[1] = p.look.dark;
    std::copy(p.look.tint, p.look.tint + 3, t.tint);
    std::memcpy(t.counts, p.counts, sizeof(t.counts));
    t.more_counts[0] = p.bulb_count;
    t.more_counts[1] = p.air_count;
    t.more_counts[2] = static_cast<uint32_t>(p.pictures.size());
    std::memcpy(t.grid, p.grid, sizeof(t.grid));
    std::memcpy(t.grid_at, p.grid_at, sizeof(t.grid_at));
    std::memcpy(t.grid_step, p.grid_step, sizeof(t.grid_step));
}

// How bright all of it is, by where the camera stands in the place and stood before.
void Renderer::light_eye(TracedFrame& t, const LightPlace& p) const {
    t.strength[0] = light_->strength * light_->seeing.now(p.eye.at(t.eye[0] * t.to_room[0][1] + t.eye[1] * t.to_room[1][1] + t.eye[2] * t.to_room[2][1] + t.to_room[3][1]), frame_number_, p.eye.slow);
}

// A draw of the scene that may be a fire on a sheet of its moments: which one it shows (where its cell begins: the first
// two numbers of the fourth row of the title's vertex block 8).
void Renderer::light_flare(const Registers& regs, const Draw& d, const abi::DrawConstants& dc) {
    RayLight& x = *light_;
    if (picture_time().extra) return; // (its number is blended from two moments')
    for (const RoomLight::Flare& f : x.place().flares) {
        if (d.count != f.known.indices || !is_layer({f.known}, regs, d)) continue;
        const abi::Buffer& b = dc.vs_cb[8];
        DeviceBytes at;
        float from[2];
        if (b.size < 72 || !locate_bytes((b.address_lo | uint64_t{b.address_hi} << 32) + 64, 8, at) || at.host == nullptr) return;
        std::memcpy(from, at.host, sizeof(from));
        if (!finite(from, 2)) return;
        const float column = std::round((from[0] - std::floor(from[0])) * static_cast<float>(f.across)), row = std::round((from[1] - std::floor(from[1])) * static_cast<float>(f.down));
        x.flare_moment = row * static_cast<float>(f.across) + column;
        x.flare_seen = x.clock.last();
        return;
    }
}

// A draw of the scene that may shine in a colour which changes: its material's (the title's pixel block 8, row 10).
void Renderer::light_pulse(const Registers& regs, const Draw& d, const abi::DrawConstants& dc) {
    RayLight& x = *light_;
    if (picture_time().extra) return;
    const std::vector<RoomLight::Pulse>& pulses = x.place().pulses;
    for (size_t i = 0; i < pulses.size(); ++i) {
        if (d.count != pulses[i].known.indices || !is_layer({pulses[i].known}, regs, d)) continue;
        const abi::Buffer& b = dc.ps_cb[8];
        DeviceBytes at;
        std::array<float, 3> now;
        if (b.size < 176 || !locate_bytes((b.address_lo | uint64_t{b.address_hi} << 32) + 160, 12, at) || at.host == nullptr) continue;
        std::memcpy(now.data(), at.host, sizeof(now));
        if (!finite(now.data(), 3)) continue;
        x.pulse_seen.resize(pulses.size(), {-1, -1, -1});
        x.pulse_seen[i] = now;
    }
}

// The stage's clock, and what burns.
void Renderer::light_clock(const ShaderModule* vs, const abi::DrawConstants& dc) {
    RayLight& x = *light_;
    const PictureTime time = picture_time();
    if (x.reading.valid() && x.reading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) x.show = x.reading.get();
    x.burning.clear();
    if (!x.show && x.place().flares.empty() && x.place().passings.empty()) return;
    float now[4];
    DeviceBytes at;
    const abi::Buffer& b = dc.vs_cb[8];
    if (((vs->info.constant_bank_mask >> 8) & 1) != 0 && b.size >= 80 && locate_bytes((b.address_lo | uint64_t{b.address_hi} << 32) + 64, 16, at) && at.host != nullptr) {
        std::memcpy(now, at.host, 16);
        if (std::isfinite(now[2]) && now[2] > 0 && now[2] < 1e6f) {
            double by = 0;
            if (x.clock.read(time, now[2], by)) { // (a new round, a replay)
                x.flare_seen -= by;
                for (PassedBy& p : x.passed) p.set_back(by);
            }
        }
    }
    if (!x.show) return;
    if (!time.extra && x.clocked != time.picture) {
        x.clocked = time.picture;
        x.frames_now = x.stage_frames.step(x.clock.last(), shown_fight_frame());
    }
    x.show->at(x.clock.shown(), std::max(x.frames_now - (1 - time.part), 0.0), x.burst_strength, x.burning);
}

// The lamp whose picture the title throws over the place: by the first four rows of the vertex block 8 of any draw with the
// new light. Not each of them has that block: the pass takes the first that has. If that comes after its first draw, which
// makes the light ready, that has it from the pictures before.
void Renderer::light_thrown_note(const ShaderModule* vs, const abi::DrawConstants& dc) {
    RayLight& x = *light_;
    DeviceBytes at;
    const abi::Buffer& b = dc.vs_cb[8];
    float matrix[4][4], place[3];
    if (((vs->info.constant_bank_mask >> 8) & 1) == 0 || b.size < 64 || !locate_bytes(b.address_lo | uint64_t{b.address_hi} << 32, 64, at) || at.host == nullptr) return;
    std::memcpy(matrix, at.host, sizeof(matrix));
    if (!RoomLight::thrown_from(matrix, place)) return;
    std::memcpy(x.thrown_now, matrix, sizeof(matrix));
    x.thrown_pass = x.pass;
    if (!replaying_) x.thrown.note(frame_number_, &matrix[0][0]);
}

void Renderer::light_thrown(TracedFrame& t) const {
    const RayLight& x = *light_;
    const float strength = x.place().thrown;
    if (!(strength > 0)) return;
    const PictureTime time = picture_time();
    if (x.thrown_pass == x.pass) std::memcpy(t.thrown, x.thrown_now, sizeof(t.thrown));
    else if (x.thrown.known() && time.within(x.thrown.picture(), 2)) x.thrown.at(time, &t.thrown[0][0]);
    else return;
    if (RoomLight::thrown_from(t.thrown, t.thrown_place)) t.thrown_place[3] = strength * 1e6f / 3.14159265f;
}

// What moves, this pass: its table, and where the light at its vertices goes.
bool Renderer::light_things(TracedFrame& t, const Buffer& tables) {
    RayLight& x = *light_;
    if (t.movers != TracedFrame::Address{}) ray_things(x.things);
    else x.things.clear();
    x.lit.clear();
    x.pictures_given = 0;
    x.given.assign(kThingPictures, VK_NULL_HANDLE);
    // (More than there are numbers for; or, in the pass in which the stage is
    // first seen, its own casters among them, which are in the room already:
    // then nothing is in the light's way this once.)
    if (x.things.size() > kMostThings || std::any_of(x.things.begin(), x.things.end(), [](const MovingThing& m) { return m.triangles == 0 || m.indices == 0 || m.vertices == 0 || m.stride < 12; })) {
        x.things.clear();
        t.movers = {};
    }
    if (x.things.empty()) t.movers = {}; // (a ray that met one of them would look for its row)
    uint32_t words_lit = 0;
    for (const MovingThing& m : x.things) {
        if (!m.strands || m.triangles == 0 || m.stride == 0) continue;
        const uint64_t count = uint64_t{m.base_vertex} + m.last + 1; // (its buffer goes on, with what else the frame wrote)
        const auto same = std::find_if(x.lit.begin(), x.lit.end(), [&](const RayLight::Lit& l) { return l.buffer == m.buffer; });
        if (count > kMostLit || m.last - m.first >= kMostAtOnce) continue;
        if (same == x.lit.end()) x.lit.push_back({m.buffer, 0, static_cast<uint32_t>(count)});
        else same->count = std::max(same->count, static_cast<uint32_t>(count));
    }
    for (RayLight::Lit& l : x.lit) {
        l.first = words_lit;
        if (l.count > kMostLit - words_lit) l.count = 0;
        words_lit += l.count;
    }
    if (words_lit != 0 && x.vertex_lit.size < VkDeviceSize{words_lit} * 4) {
        if (x.vertex_lit.buffer != VK_NULL_HANDLE) {
            submit(true); // (waits; not for the whole device: another thread's queue may be at work, a room's)
            ctx_.destroy_buffer(x.vertex_lit);
        }
        x.vertex_lit = ctx_.try_create_buffer((VkDeviceSize{words_lit} * 6 + 259) / 4 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (x.vertex_lit.buffer == VK_NULL_HANDLE) return false;
    }
    t.many[0] = static_cast<uint32_t>(x.things.size());
    t.many[3] = words_lit;
    t.vertex_lit = words(x.vertex_lit.address);
    t.things = words(tables.address + kSlices * kSlice);
    LightThing* const table = reinterpret_cast<LightThing*>(tables.mapped + kSlices * kSlice);
    for (size_t i = 0; i < x.things.size(); ++i) {
        const MovingThing& m = x.things[i];
        LightThing row{};
        const auto put = [](VkDeviceAddress a, uint32_t* to) {
            to[0] = static_cast<uint32_t>(a);
            to[1] = static_cast<uint32_t>(a >> 32);
        };
        put(m.vertices, row.vertices);
        put(m.indices, row.indices);
        row.stride = m.stride / 4;
        row.count = m.triangles;
        row.last = m.last;
        row.flags = (m.strands ? kThingHair : 0) | (m.person ? kThingPerson : 0) | (m.ground || m.snow ? kThingGround : 0) | (m.thin ? kThingThin : 0);
        row.lit = ~0u;
        row.picture = -1;
        row.pad[0] = m.snow ? deep_snow::kColour : 0;
        for (const RayLight::Lit& l : x.lit) {
            if (l.buffer == m.buffer && uint64_t{m.base_vertex} + m.last < l.count) row.lit = l.first + m.base_vertex;
        }
        std::memcpy(row.world, m.world, sizeof(row.world));
        std::memcpy(&table[i], &row, sizeof(row));
    }
    return true;
}

// A scene's draw of something that moves: what it shows of it, for the mirrors and for the next pass.
void Renderer::light_fighter(const ShaderModule* vs, const ShaderModule* ps, const Registers& regs, const Draw& d, const abi::DrawConstants& dc, VkImageView picture) {
    RayLight& x = *light_;
    if (ps->lit_by != LitBy::kFighter || d.source != Draw::kIndexBuffer) return;
    auto hair = x.hair_shaders.find(ps);
    if (hair == x.hair_shaders.end()) hair = x.hair_shaders.emplace(ps, ps->info.glsl.find("kTlHair = true") != std::string::npos).first;
    if (hair->second) ray_hair(d);
    else ray_drawn(d, ((regs[reg::CB_COLOR_CONTROL] >> 8) & 1) != 0);
    const uint32_t mode = regs[reg::PA_SU_SC_MODE_CNTL];
    x.shown_things[RayLight::draw_key(d.index_address, d.count)] = {picture_time().picture, static_cast<uint8_t>(mode & 3), ((mode >> 2) & 1) != 0};
    if (x.prepared != x.pass || x.room_done == x.pass || picture == VK_NULL_HANDLE) return; // (the mirrors have looked already)
    auto corner = x.corners.find(vs);
    if (corner == x.corners.end()) { // (two half floats: the first such it reads)
        RayLight::Corner c;
        uint64_t hash = 0;
        if (const Program* fetch = program(regs[reg::SQ_PGM_START_FS] << 8, regs[reg::SQ_PGM_START_FS + 4] << 3, hash)) {
            for (const auto& clause : fetch->vtx_clauses) {
                for (const VtxInstruction& v : clause) {
                    const uint32_t buffer = v.buffer_id - 160;
                    if (buffer >= 16 || v.data_format != 0x10 || v.endian != 1 || c.buffer != UINT32_MAX) continue;
                    c = {buffer, v.offset};
                }
            }
        }
        corner = x.corners.emplace(vs, c).first;
    }
    if (corner->second.buffer == UINT32_MAX) return;
    const abi::Buffer& b = dc.vb[corner->second.buffer];
    if (b.size == 0 || b.stride == 0) return;
    RayLight::Frame& f = x.frames[x.frame];
    int32_t given = -1;
    for (size_t i = 0; i < x.things.size(); ++i) {
        const MovingThing& m = x.things[i];
        if (m.index_address != d.index_address || m.index_count != d.count || m.triangles == 0) continue;
        if ((uint64_t{m.last} + m.base_vertex + 1) * b.stride + corner->second.offset > b.size) continue;
        LightThing row;
        const VkDeviceSize at = kSlices * kSlice + i * sizeof(row);
        if (given < 0) {
            if (x.pictures_given >= kThingPictures) return;
            given = static_cast<int32_t>(x.pictures_given++);
            x.given[static_cast<size_t>(given)] = picture;
            const VkDescriptorImageInfo image{VK_NULL_HANDLE, picture, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = f.pictures;
            w.dstArrayElement = static_cast<uint32_t>(given);
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            w.pImageInfo = &image;
            vkUpdateDescriptorSets(ctx_.device, 1, &w, 0, nullptr);
        }
        const VkDeviceAddress from = (b.address_lo | VkDeviceAddress{b.address_hi} << 32) + uint64_t{m.base_vertex} * b.stride + corner->second.offset;
        const uint32_t corners[4] = {static_cast<uint32_t>(from), static_cast<uint32_t>(from >> 32), b.stride, 0};
        std::memcpy(f.buffer.mapped + at + offsetof(LightThing, corners), corners, 12);
        std::memcpy(f.buffer.mapped + at + offsetof(LightThing, picture), &given, 4);
        const uint32_t flags = (m.strands ? kThingHair : 0) | kThingSwapped;
        std::memcpy(f.buffer.mapped + at + offsetof(LightThing, flags), &flags, 4);
    }
}

// A picture of the title's goes (nothing sent reads it): the mirrors of this
// pass, still to be drawn, have a plain one in its place.
void Renderer::picture_gone(VkImageView view) {
    if (view == VK_NULL_HANDLE) return;
    if (rays_ != nullptr) ray_picture_gone(view);
    if (light_ == nullptr) return;
    RayLight& x = *light_;
    if (x.prepared != x.pass) return;
    for (size_t i = 0; i < x.given.size(); ++i) {
        if (x.given[i] != view) continue;
        x.given[i] = VK_NULL_HANDLE;
        const VkDescriptorImageInfo none{VK_NULL_HANDLE, null_texture().view, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = x.frames[x.frame].pictures;
        w.dstArrayElement = static_cast<uint32_t>(i);
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        w.pImageInfo = &none;
        vkUpdateDescriptorSets(ctx_.device, 1, &w, 0, nullptr);
    }
}

void Renderer::light_stamp(uint32_t part, bool end) {
    const uint32_t bit = 1u << (part * 2 + end);
    if ((std::exchange(light_->stamped, light_->stamped | bit) & bit) != 0) return;
    vkCmdWriteTimestamp2(cmd(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, light_->queries, (light_->frame * kParts + part) * 2 + end);
}

// Before the first fighter: how much of the light arrives at what moves.
void Renderer::light_moving(const TracedFrame& t) {
    RayLight& x = *light_;
    const PictureTime now = picture_time();
    if (rendering_) end_rendering();
    else barrier();
    // (No picture of this pass's things yet: each has a plain one until its draw comes.)
    {
        const VkDescriptorImageInfo none{VK_NULL_HANDLE, null_texture().view, VK_IMAGE_LAYOUT_GENERAL};
        const std::vector<VkDescriptorImageInfo> all(kThingPictures, none);
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = x.frames[x.frame].pictures;
        w.descriptorCount = kThingPictures;
        w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        w.pImageInfo = all.data();
        vkUpdateDescriptorSets(ctx_.device, 1, &w, 0, nullptr);
        // (But the stage's people: their draws come after the mirrors have looked.)
        const Buffer& tables = x.frames[x.frame].buffer;
        uint8_t* const table = tables.mapped + ((VkDeviceAddress{t.things[1]} << 32 | t.things[0]) - tables.address);
        std::vector<std::pair<VkImageView, int32_t>> ground; // (many tiles, few pictures)
        for (size_t i = 0; i < x.things.size(); ++i) {
            const MovingThing& m = x.things[i];
            if (!m.ground) continue;
            auto known = std::find_if(ground.begin(), ground.end(), [&](const auto& g) { return g.first == m.picture; });
            if (known == ground.end()) {
                if (x.pictures_given >= kThingPictures) break;
                const VkDescriptorImageInfo image{VK_NULL_HANDLE, m.picture, VK_IMAGE_LAYOUT_GENERAL};
                w.dstArrayElement = x.pictures_given;
                w.descriptorCount = 1;
                w.pImageInfo = &image;
                vkUpdateDescriptorSets(ctx_.device, 1, &w, 0, nullptr);
                x.given[x.pictures_given] = m.picture;
                known = ground.insert(ground.end(), {m.picture, static_cast<int32_t>(x.pictures_given++)});
            }
            const uint32_t corners[3] = {static_cast<uint32_t>(m.corners), static_cast<uint32_t>(m.corners >> 32), m.corner_stride};
            std::memcpy(table + i * sizeof(LightThing) + offsetof(LightThing, corners), corners, 12);
            std::memcpy(table + i * sizeof(LightThing) + offsetof(LightThing, picture), &known->second, 4);
        }
        for (size_t i = 0; i < x.things.size() && x.pictures_given < kThingPictures; ++i) {
            const MovingThing& m = x.things[i];
            if (!m.person || m.picture == VK_NULL_HANDLE || m.corners == 0) continue;
            const VkDescriptorImageInfo image{VK_NULL_HANDLE, m.picture, VK_IMAGE_LAYOUT_GENERAL};
            w.dstArrayElement = x.pictures_given;
            w.descriptorCount = 1;
            w.pImageInfo = &image;
            vkUpdateDescriptorSets(ctx_.device, 1, &w, 0, nullptr);
            const int32_t given = static_cast<int32_t>(x.pictures_given++);
            x.given[static_cast<size_t>(given)] = m.picture;
            const uint32_t corners[3] = {static_cast<uint32_t>(m.corners), static_cast<uint32_t>(m.corners >> 32), m.corner_stride}, flags = kThingPerson | kThingSwapped;
            std::memcpy(table + i * sizeof(LightThing) + offsetof(LightThing, corners), corners, 12);
            std::memcpy(table + i * sizeof(LightThing) + offsetof(LightThing, picture), &given, 4);
            std::memcpy(table + i * sizeof(LightThing) + offsetof(LightThing, flags), &flags, 4);
        }
    }
    VkCommandBuffer c = cmd();
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    Job job{};
    job.frame = words(x.frames[x.frame].buffer.address);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.layout, 0, 1, &x.place().set, 0, nullptr);
    // (Here, whatever follows: with no burst and nothing that moves none of the
    // passes below pushes it, and the last two write where it points.)
    vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
    light_stamp(kHairPart, false);
    if (t.many[2] != 0) {
        job.count = x.place().air_count;
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.bursts_in_air);
        vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
        vkCmdDispatch(c, (x.place().air_count + 63) / 64, 1, 1);
    }
    if (t.many[3] != 0) { // (what nobody works out this time is 0: hair that the title's shadow map does not have, or not yet as hair)
        vkCmdFillBuffer(c, x.vertex_lit.buffer, 0, VkDeviceSize{t.many[3]} * 4, 0);
        barrier();
    }
    bool any = false;
    for (size_t i = 0; i < x.things.size(); ++i) {
        const MovingThing& m = x.things[i];
        if (!m.strands || m.triangles == 0 || m.last - m.first >= kMostAtOnce) continue;
        // (Its solid and its tested triangles share their vertices.)
        if (i != 0 && x.things[i - 1].vertices == m.vertices && x.things[i - 1].last == m.last && x.things[i - 1].index_address == m.index_address) continue;
        if (!any) vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.vertex_light);
        any = true;
        job.thing = static_cast<uint32_t>(i);
        job.first = m.first;
        job.count = m.last - m.first + 1;
        vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
        const uint32_t at_once = t.many[3] > kDense ? 7 : 4;
        vkCmdDispatch(c, (job.count + at_once - 1) / at_once, 1, 1);
    }
    barrier();
    light_stamp(kHairPart, true);
    light_stamp(kThingsPart, false);
    light_begin_draw(t, x.draw_things);
    for (size_t i = 0; i < x.things.size(); ++i) {
        const MovingThing& m = x.things[i];
        if (m.strands || (m.loose && !m.snow) || m.triangles == 0) continue;
        // As the scene draws it, once that was seen; something it no longer draws casts its shadow and is not shown.
        const auto shown = m.ground || m.snow ? x.shown_things.end() : x.shown_things.find(RayLight::draw_key(m.index_address, m.index_count));
        if (shown != x.shown_things.end() && !now.within(shown->second.frame, 3)) continue;
        const uint8_t cull = shown != x.shown_things.end() ? shown->second.cull : m.ground ? m.cull : 0;
        if (cull == 3) continue;
        job.thing = static_cast<uint32_t>(i);
        job.tested = m.tested;
        job.first = 0;
        job.count = m.triangles;
        vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
        vkCmdSetCullMode(c, cull == 2 ? VK_CULL_MODE_BACK_BIT : cull == 1 ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE);
        vkCmdSetFrontFace(c, shown != x.shown_things.end() && shown->second.clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
        if (m.ground) { // (all of it but what the title shows faded, with the ground behind it)
            const LightPlace::GroundPart& part = m.place->ground_parts[m.ground_part];
            for (uint32_t d = part.first_draw; d < part.first_draw + part.draws; ++d) {
                const LightPlace::GroundDraw& one = m.place->ground_draws[d];
                // (Tulips right before the camera are not drawn at all: what was not in the last picture is not in this. A draw too small to be known again always is.)
                const bool here = now.within(one.seen_frame, 2);
                if (one.of.count != 0 && (one.of.known.indices == 0 || (here && !one.faded))) vkCmdDraw(c, one.of.count * 3, 1, one.of.first * 3, 0);
            }
            continue;
        }
        vkCmdDraw(c, m.triangles * 3, 1, 0, 0);
    }
    vkCmdEndRendering(c);
    barrier();
    light_stamp(kThingsPart, true);
    for (const auto& [pipeline, part] : {std::pair{x.thing_rays, kThingRaysPart}, std::pair{x.thing_even, kThingEvenPart}}) {
        light_stamp(part, false);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdDispatch(c, (t.size[0] + 7) / 8, (t.size[1] + 7) / 8, 1);
        barrier();
        light_stamp(part, true);
    }
    std::erase_if(x.shown_things, [&](const auto& e) { return !now.within(e.second.frame, 1800); });
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
}

// A drawing of our own into the picture of triangles.
void Renderer::light_begin_draw(const TracedFrame& t, VkPipeline pipeline) {
    RayLight& x = *light_;
    VkCommandBuffer c = cmd();
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = x.size.numbers.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    da = ca;
    da.imageView = x.size.depth.view;
    da.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    da.clearValue.depthStencil.depth = 1.0f;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {t.size[0], t.size[1]}};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &ca;
    info.pDepthAttachment = &da;
    vkCmdBeginRendering(c, &info);
    const VkViewport viewport{t.viewport[0], t.viewport[1], t.viewport[2], t.viewport[3], 0.0f, 1.0f};
    vkCmdSetViewport(c, 0, 1, &viewport);
    vkCmdSetScissor(c, 0, 1, &info.renderArea);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, x.layout, 0, 1, &x.place().set, 0, nullptr);
}

// In place of the title's painted beams: the first of them in a pass brings ours; if none is drawn, or they are not known as
// such (among `shades`), the first draw that reads the finished scene does (light_scene_read).
void Renderer::light_beams(const Target* color) {
    RayLight& x = *light_;
    if (x.place().beams == 0 || x.beams_done == x.pass || x.room_done != x.pass || color->image.width != x.shown[0] || color->image.height != x.shown[1]) return;
    x.beams_done = x.pass;
    const uint32_t format = static_cast<uint32_t>(color->image.format);
    auto lay = x.lay_beams.find(format);
    if (lay == x.lay_beams.end()) {
        lay = x.lay_beams.emplace(format, light_draw_pipeline(x.beam_layout, x.head + std::string(kWholeVertex), x.head + std::string(kBeamsEnd) + std::string(kBeamsFragment), true, color->image.format)).first;
    }
    if (rendering_) end_rendering();
    else barrier();
    x.frames[x.frame].value = submitted_ + 1;
    ray_used();
    VkCommandBuffer c = cmd();
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    Job job{};
    job.frame = words(x.frames[x.frame].buffer.address + x.room_at);
    light_stamp(kBeamsPart, false);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.layout, 0, 1, &x.place().set, 0, nullptr);
    vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.reach);
    vkCmdDispatch(c, x.place().beams * 64, 1, 1);
    barrier();
    // The scene's depth, as its draws have left it up to here; a view of it, kept with the target.
    Target* const depth = const_cast<Target*>(x.scene_depth);
    VkDescriptorImageInfo picture{x.beam_sampler, null_texture().view, VK_IMAGE_LAYOUT_GENERAL};
    if (depth != nullptr && (depth->clear_aspect & VK_IMAGE_ASPECT_DEPTH_BIT) == 0 && depth->image.width >= x.shown[0] && depth->image.height >= x.shown[1]) {
        const auto known = std::find_if(depth->views.begin(), depth->views.end(), [](const auto& v) { return v.first == kDepthViewKey; });
        if (known != depth->views.end()) picture.imageView = known->second;
        else {
            VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vci.image = depth->image.image;
            vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vci.format = depth->image.format;
            vci.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
            VK_CHECK(vkCreateImageView(ctx_.device, &vci, nullptr, &picture.imageView));
            depth->views.emplace_back(kDepthViewKey, picture.imageView);
        }
        job.tested = 1;
        job.list = {std::bit_cast<uint32_t>(x.scene_lens[0]), std::bit_cast<uint32_t>(x.scene_lens[1])};
    }
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &picture;
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.beam);
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.beam_layout, 1, &write);
    vkCmdPushConstants(c, x.beam_layout, stages, 0, sizeof(job), &job);
    vkCmdDispatch(c, ((x.shown[0] + 1) / 2 + 7) / 8, ((x.shown[1] + 1) / 2 + 7) / 8, 1);
    barrier();
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = color->image.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {x.shown[0], x.shown[1]}};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &ca;
    vkCmdBeginRendering(c, &info);
    const VkViewport viewport{0, 0, static_cast<float>(x.shown[0]), static_cast<float>(x.shown[1]), 0.0f, 1.0f};
    vkCmdSetViewport(c, 0, 1, &viewport);
    vkCmdSetScissor(c, 0, 1, &info.renderArea);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, lay->second);
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_GRAPHICS, x.beam_layout, 1, &write);
    vkCmdPushConstants(c, x.beam_layout, stages, 0, sizeof(job), &job);
    vkCmdSetCullMode(c, VK_CULL_MODE_NONE);
    vkCmdSetFrontFace(c, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    vkCmdDraw(c, 3, 1, 0, 0);
    vkCmdEndRendering(c);
    barrier();
    light_stamp(kBeamsPart, true);
    const_cast<Target*>(color)->written = stamp(); // (who has a copy of it needs a new one)
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
}

// The scene's picture, while this pass still owes it something before another draw reads it.
const Target* Renderer::light_scene_owes() const {
    if (light_ == nullptr) return nullptr;
    const RayLight& x = *light_;
    return x.room_done == x.pass && x.beams_done != x.pass && x.place().beams != 0 ? x.scene : nullptr;
}

// The pictures and buffers for the scene's size.
bool Renderer::light_size(uint32_t width, uint32_t height) {
    RayLight& x = *light_;
    const bool field = std::any_of(std::begin(x.places), std::end(x.places), [](const LightPlace* p) { return p != nullptr && !p->ground.empty(); });
    if (x.size.width >= width && x.size.height >= height && (x.size.field || !field)) return true;
    width = std::max({width, x.size.width, render_w_});
    height = std::max({height, x.size.height, render_h_});
    submit(true);
    x.no_room = VK_NULL_HANDLE;
    destroy_image(x.size.numbers);
    destroy_image(x.size.depth);
    ctx_.destroy_buffer(x.size.pixels);
    x.size.width = x.size.height = 0;
    x.size.pixels = ctx_.try_create_buffer(VkDeviceSize{width} * height * 28 + VkDeviceSize{(width + 1) / 2} * ((height + 1) / 2) * 24 + VkDeviceSize{(width + 7) / 8} * ((height + 7) / 8) * 4 +
                                              (field ? VkDeviceSize{width} * height * 4 + 256 : 0), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (x.size.pixels.buffer == VK_NULL_HANDLE) return false;
    x.size.numbers = create_image(VK_FORMAT_R32_UINT, VK_IMAGE_ASPECT_COLOR_BIT, width, height, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_VIEW_TYPE_2D);
    x.size.depth = create_image(VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT, width, height, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_VIEW_TYPE_2D);
    x.size.width = width;
    x.size.height = height;
    x.size.field = field;
    VK_CHECK(vkResetDescriptorPool(ctx_.device, x.pool, 0));
    for (LightPlace* const p : x.places) {
        if (p == nullptr) continue;
        p->set = VK_NULL_HANDLE;
        light_set(*p);
    }
    return true;
}

// A place's pictures and the picture of triangles, once there is one (light_size()).
void Renderer::light_set(LightPlace& p) {
    RayLight& x = *light_;
    if (x.size.width == 0 || p.set != VK_NULL_HANDLE) return;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = x.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &x.set_layout;
    VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &ai, &p.set));
    std::vector<VkDescriptorImageInfo> all; // (those it has no use for: its first)
    for (uint32_t i = 0; i < x.many; ++i) all.push_back({VK_NULL_HANDLE, p.pictures[i < p.pictures.size() ? i : 0], VK_IMAGE_LAYOUT_GENERAL});
    const VkDescriptorImageInfo numbers{VK_NULL_HANDLE, x.size.numbers.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w[2]{}; // (the samplers are the layout's own)
    for (uint32_t i = 0; i < 2; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = p.set;
        w[i].dstBinding = 2 * i;
        w[i].descriptorCount = i == 0 ? x.many : 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        w[i].pImageInfo = i == 0 ? all.data() : &numbers;
    }
    vkUpdateDescriptorSets(ctx_.device, 2, w, 0, nullptr);
}

void Renderer::light_room(const TracedFrame& t) {
    RayLight& x = *light_;
    if (rendering_) end_rendering();
    else barrier();
    x.shown[0] = t.size[0];
    x.shown[1] = t.size[1];
    VkCommandBuffer c = cmd();
    light_stamp(kFightersPart, true);
    light_stamp(kRoomPart, false);
    Job job{};
    job.frame = words(x.frames[x.frame].buffer.address + x.room_at);
    job.list = words(x.place().lists);
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    light_begin_draw(t, x.draw);
    vkCmdSetFrontFace(c, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    for (const LightPlace::List& l : x.place().draws) {
        job.first = l.first;
        job.tested = l.tested;
        vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
        vkCmdSetCullMode(c, l.cull);
        const ShownMeshes& shown = x.place().meshes_shown;
        if (shown.left_out() == 0) {
            vkCmdDraw(c, l.count * 3, 1, 0, 0);
            continue;
        }
        uint32_t from = l.first; // (all but what the title leaves out)
        const auto draw = [&](uint32_t to) {
            if (to != from) vkCmdDraw(c, (to - from) * 3, 1, (from - l.first) * 3, 0);
        };
        for (const LightPlace::Run& r : x.place().runs) {
            if (r.first < l.first || r.first >= l.first + l.count || !shown.left_out(r.mesh)) continue;
            draw(r.first);
            from = r.first + r.count;
        }
        draw(l.first + l.count);
    }
    vkCmdEndRendering(c);
    barrier();
    light_stamp(kRoomPart, true);
    const VkDescriptorSet sets[2] = {x.place().set, x.frames[x.frame].pictures};
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.layout, 0, 2, sets, 0, nullptr);
    vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
    const auto pass = [&](VkPipeline p, uint32_t cell) {
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p);
        vkCmdDispatch(c, (t.size[0] + cell - 1) / cell, (t.size[1] + cell - 1) / cell, 1);
        barrier();
    };
    light_stamp(kRaysPart, false);
    pass(x.rays, 8);
    light_stamp(kRaysPart, true);
    light_stamp(kMirrorPart, false);
    pass(x.mirror, 16);
    pass(x.mirror_even, 16);
    light_stamp(kMirrorPart, true);
    light_stamp(kLightPart, false);
    pass(x.light, 8);
    light_stamp(kLightPart, true);
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
}

// What this submission's passes and lit draws read (memory_watch.h).
void Renderer::light_check() {
    const RayLight& x = *light_;
    for (const RayLight::Frame& f : x.frames) {
        if (f.value != submitted_ + 1 || f.buffer.mapped == nullptr) continue;
        for (VkDeviceSize slice = 0; slice < kSlices; ++slice) {
            TracedFrame t;
            std::memcpy(&t, f.buffer.mapped + slice * kSlice, sizeof(t));
            const auto address = [](const auto& w) { return w[0] | VkDeviceAddress{w[1]} << 32; };
            const auto table = [&](const char* what, const TracedFrame::Address& a, VkDeviceSize bytes) { check_bytes(what, address(a), bytes); };
            const VkDeviceSize pixels = VkDeviceSize{t.size[0]} * t.size[1] * 4, halves = VkDeviceSize{(t.size[0] + 1) / 2} * ((t.size[1] + 1) / 2);
            table("the room's vertices", t.vertices, sizeof(RoomLight::Vertex));
            table("the room's triangles", t.triangles, VkDeviceSize{t.counts[0]} * sizeof(RoomLight::Triangle));
            table("the room's points", t.rest, VkDeviceSize{t.counts[1]} * 4);
            table("the room's meshes", t.meshes, VkDeviceSize{t.counts[2]} * sizeof(RoomLight::Mesh));
            table("the room's lamps", t.lamps, VkDeviceSize{t.counts[3]} * sizeof(RoomLight::Lamp));
            table("the room's bulbs", t.bulbs, VkDeviceSize{t.more_counts[0]} * 16);
            table("the air", t.air, VkDeviceSize{t.more_counts[1]} * 144);
            table("the still air", t.air_still, VkDeviceSize{t.more_counts[1]} * 144);
            table("the air's lamps", t.air_lamps, VkDeviceSize{t.more_counts[1]} * 8);
            table("what the air sees of its lamps", t.air_seen, VkDeviceSize{t.more_counts[1]} * 64);
            for (const auto& seen : t.seen) table("what the points see of their lamps", seen, VkDeviceSize{t.counts[1]} * 4);
            if (t.many[2] != 0) { // (a place without fireworks or a gas flare has none of these)
                table("the bursts' shares", t.bursts, VkDeviceSize{t.counts[1]} * 8);
                table("the bursts in the air", t.air_bursts, VkDeviceSize{t.more_counts[1]} * 144);
            }
            check_structure("the room", address(t.room));
            table("light on the room", t.light, pixels);
            table("depth", t.depth, pixels);
            table("shadow", t.shadow, pixels);
            table("normals", t.normal, pixels);
            table("light on what moves", t.open, pixels);
            table("depth of what moves", t.open_depth, pixels);
            table("mirrors", t.mirror, pixels);
            table("half the size", t.half, halves * 16);
            table("beams", t.beams, halves * 8);
            table("tiles", t.tiles, VkDeviceSize{(t.size[0] + 7) / 8} * ((t.size[1] + 7) / 8) * 4);
            if (address(t.field) != 0) table("the field's light", t.field, pixels);
            if (t.many[1] != 0) table("the beams' reach", t.reach, VkDeviceSize{t.many[1]} * 4096 * 4);
            table("light at vertices", t.vertex_lit, VkDeviceSize{t.many[3]} * 4);
            if (address(t.movers) != 0) check_structure("what moves (light)", address(t.movers));
            table("things", t.things, VkDeviceSize{t.many[0]} * sizeof(LightThing));
            for (uint32_t i = 0; slice == 0 && i < t.many[0]; ++i) {
                LightThing one;
                std::memcpy(&one, f.buffer.mapped + kSlices * kSlice + i * sizeof(one), sizeof(one));
                const std::string name = "thing " + std::to_string(i) + " of " + std::to_string(t.many[0]);
                check_bytes((name + "'s vertices").c_str(), address(one.vertices), VkDeviceSize{one.last} * one.stride * 4 + (one.pad[0] != 0 ? 28 : 12)); // (the deep snow's: with their normals)
                check_bytes((name + "'s indices").c_str(), address(one.indices), VkDeviceSize{one.count} * 12);
                if (one.picture >= 0) check_bytes((name + "'s corners").c_str(), address(one.corners), VkDeviceSize{one.last} * one.corner_stride + 4);
            }
        }
    }
}

void Renderer::light_left_out() { ++light_->left_out; }

void Renderer::light_statistics() {
    RayLight& x = *light_;
    if (std::getenv("TTT2_RT_STATS") == nullptr) return;
    const double now = now_ms();
    if (x.window == 0) x.window = now;
    if (now - x.window < 5000) return;
    x.window = now;
    if (x.passes != 0 && x.timed != 0) {
        const double m = static_cast<double>(x.passes);
        const auto ms = [&](uint32_t part) { return x.times[part] != 0 ? x.sum[part] / static_cast<double>(x.times[part]) : 0.0; };
        size_t tiles = 0, moving = 0, faded = 0, never = 0;
        for (const LightPlace::Ground& g : x.place().ground) {
            if (g.seen_frame + 2 < frame_number_) continue;
            ++(g.moves ? moving : tiles);
        }
        for (const LightPlace::GroundDraw& d : x.place().ground_draws) faded += d.faded && d.seen_frame + 2 >= frame_number_, never += d.seen_frame == 0;
        if (!x.place().ground.empty()) std::fprintf(stderr, "ttt2: GPU: traced light: of %zu tiles and moving parts %zu tiles seen (%zu draws of them faded), %zu parts; %zu of %zu draws never seen\n", x.place().ground.size(), tiles, faded, moving, never, x.place().ground_draws.size());
        if (x.off_by[0].draws + x.off_by[1].draws != 0) std::fprintf(stderr, "ttt2: GPU: traced light: what moves was drawn %.1f mm at most from where its light had it (%llu draws), in extra frames %.1f mm (%llu)\n", x.off_by[0].most,
                                                                     static_cast<unsigned long long>(x.off_by[0].draws), x.off_by[1].most, static_cast<unsigned long long>(x.off_by[1].draws));
        if (x.place().thrown > 0) std::fprintf(stderr, "ttt2: GPU: traced light: thrown spots in %llu of %llu passes\n", static_cast<unsigned long long>(x.thrown_passes), static_cast<unsigned long long>(x.passes));
        if (!x.place().passings.empty()) std::fprintf(stderr, "ttt2: GPU: traced light: what goes by is %.1f m on its way, lit in %llu of %llu passes, %.2f of it at most\n", static_cast<double>(x.gone_by) / 1000,
                                                      static_cast<unsigned long long>(x.passing_passes), static_cast<unsigned long long>(x.passes), static_cast<double>(x.passing_most));
        if (x.place().ride.period > 0) std::fprintf(stderr, "ttt2: GPU: traced light: what rides past stands %.2f m from its file's place\n", static_cast<double>(x.ridden.place.last()[1]) / 1000);
        if (!x.place().as_is.empty()) std::fprintf(stderr, "ttt2: GPU: traced light: %.1f draws stay the title's, and %.1f skinned ones\n", static_cast<double>(x.own_draws) / m, static_cast<double>(x.own_skinned) / m);
        std::fprintf(stderr, "ttt2: GPU: traced light: %llu passes at %ux%u, on the GPU: air and hair %.3f ms, what moves drawn %.3f, rays %.3f, filter %.3f, the fighters' draws %.3f; "
                             "the room drawn %.3f, rays %.3f, mirror %.3f, filter and light %.3f, beams %.3f; all %.3f (%.3f the most); "
                             "%.1f draws with the new light, %.1f painted shadows left out; %zu things (%zu of the stage's people), %u lit vertices, %zu bursts at %.2f s%s\n",
                     static_cast<unsigned long long>(x.passes), x.shown[0], x.shown[1], ms(kHairPart), ms(kThingsPart), ms(kThingRaysPart), ms(kThingEvenPart), ms(kFightersPart),
                     ms(kRoomPart), ms(kRaysPart), ms(kMirrorPart), ms(kLightPart), ms(kBeamsPart), x.whole / static_cast<double>(x.timed), x.most,
                     static_cast<double>(x.lit_draws) / m, static_cast<double>(x.left_out) / m, x.things.size(), static_cast<size_t>(std::count_if(x.things.begin(), x.things.end(), [](const MovingThing& t) { return t.person; })), x.lit.empty() ? 0 : x.lit.back().first + x.lit.back().count, x.burning.size(), x.clock.last(), x.here != 0 ? "; after its break" : "");
    }
    std::fill(std::begin(x.sum), std::end(x.sum), 0.0);
    std::fill(std::begin(x.times), std::end(x.times), 0);
    x.most = x.whole = 0;
    x.off_by[0] = x.off_by[1] = {};
    x.thrown_passes = x.passing_passes = 0;
    x.passing_most = 0;
    x.timed = x.passes = x.lit_draws = x.left_out = x.plain_draws = x.own_draws = x.own_skinned = 0;
}

} // namespace cafe::gpu::vk
