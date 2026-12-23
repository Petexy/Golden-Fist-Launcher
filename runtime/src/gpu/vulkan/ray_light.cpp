// Traced light in place of all the title's own (TTT2_RT_LIGHT: 0 off, 1 low,
// 2 high; without it nothing here runs and nothing of it is asked of the
// device). For the stages whose room is there (gpu/room_light.h); elsewhere,
// and wherever something is missing, the title's light, whole.
//
// A room's light stands still, but for what the fighters do to it: they stand
// in its way. So how the lamps and what the walls throw back light every part
// of the room is worked out once (the room's tables), with each lamp's share
// kept apart, and a frame only asks what is in the way now:
//
//  1. the title draws its shadow map: its casters become the structure of
//     what moves (ray_shadows.cpp), the map itself is left out;
//  2. it draws the fighters: their shaders have the new light in the old one's
//     place (latte/traced_light.h), by rays of their own;
//  3. at its first draw of the stage, light_room(): our own drawing of the
//     room, which only says which triangle is at each pixel; a few rays from
//     there past what moves; a light filter over what they say, no older frame
//     in it; and the light of each pixel, into a buffer;
//  4. the stage's draws read it there in place of their vertex light, light
//     maps and thrown pictures. Its painted shadows are not drawn.
//
// The stage turns under the fight as the title's camera circles: the room's
// place in the world is taken from its own draws' matrices.

#include "gpu/vulkan/renderer.h"

#include "gpu/latte.h"
#include "gpu/room_light.h"
#include "latte/shadow_lookup.h"
#include "latte/traced_light.h"

#include "cafe/runtime.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cafe::gpu::vk {
namespace {

using namespace latte;

constexpr uint32_t kFrames = 8;
constexpr uint32_t kCameraBlock = 7, kWorldBlock = 2;
constexpr uint32_t kStamps = 5; // of a frame: before the fighters, before and after each of the room's three passes
constexpr VkDeviceSize kSlice = 1024; // of a frame's buffer: the fighters' numbers, then the room's
static_assert(sizeof(TracedFrame) <= kSlice);

// What the room's passes push.
struct Job {
    TracedFrame::Address frame, list;
    uint32_t first, tested;
};

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

constexpr std::string_view kJob = R"(
layout(push_constant) uniform Job { uvec2 frame; uvec2 list; uint first; uint tested; } job;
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
    vec3 d = tl_world_point(f, p.xyz) - f.eye.xyz;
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
    vec3 r = tl_room_point(f, f.eye.xyz) - a0.xyz;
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
    s.p = tl_room_point(f, f.eye.xyz) + way * s.deep;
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
)";

// How much of the first lamp, of the others and of what is around still
// arrives past what moves: three numbers a pixel, a ray each where it matters.
constexpr std::string_view kRays = R"(
layout(local_size_x = 8, local_size_y = 8) in;
void main() {
    TlFrame f = TlFrame(job.frame);
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    if (uint(pixel.x) >= f.size.x || uint(pixel.y) >= f.size.y) return;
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
    if ((s.mesh[0].x & 3u) != 0u || s.grid.y == 0u) { // (the sky, a thing that shines: nothing falls on it)
        shadow.w[i] = ~0u;
        normal.w[i] = 0u;
        return;
    }
    normal.w[i] = small_normal(s.n, 1u);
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
    if (first > 0.02 * all) {
        vec3 d = tl_lamp_part(f, 0u, uint(cell)) - s.p;
        float far = length(d);
        open.x = tl_free(f, from, tl_world_way(f, d / max(far, 1e-3)), far - 150.0);
    }
    if ((f.size.w & 2u) != 0u && others > 0.03 * all) {
        float r = tl_random() * others;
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
    if (t == 0u) {
        light.w[i] = 0u;
        return;
    }
    Surface s = surface(f, pixel, t - 1u);
    uint what = s.mesh[0].x;
    if ((what & 3u) != 0u || s.grid.y == 0u) { // (its own: the title's)
        light.w[i] = tl_pack(s.colour.xyz);
        return;
    }
    TlWords shadow = TlWords(f.shadow), normal = TlWords(f.normal), depth = TlWords(f.depth);
    vec4 open = unpackUnorm4x8(shadow.w[i]);
    vec3 view = tl_view(f, vec2(pixel) + 0.5), p = view * s.deep, n = tl_world_way(f, s.n), g = tl_world_way(f, s.flat_one);
    vec4 sum = vec4(0.0);
    float all = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            ivec2 at = pixel + ivec2(x, y);
            if (at.x < 0 || at.y < 0 || at.x >= size.x || at.y >= size.y) continue;
            uint k = uint(at.y * size.x + at.x), m = normal.w[k];
            if (m >> 24 != 1u) continue;
            vec3 away = tl_view(f, vec2(at) + 0.5) * uintBitsToFloat(depth.w[k]) - p;
            float w = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0) * exp(-abs(dot(away, g)) / (0.0012 * s.deep + 1e-3)) *
                      pow(max(0.0, dot(s.n, from_small(m))), 32.0);
            sum += unpackUnorm4x8(shadow.w[k]) * w;
            all += w;
        }
    }
    if (all > 1e-4) open = sum / all;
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
    light.w[i] = tl_pack(e);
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

} // namespace

struct Renderer::RayLight {
    bool high = false;
    float strength = 1.0f;
    uint32_t mark_indices = 0;
    float mark_place[2] = {};
    std::vector<RoomLight::Added> added;

    // The room on the GPU: one buffer of all its tables, its structure, its pictures.
    Buffer tables, structures;
    VkDeviceAddress vertices = 0, triangles = 0, meshes = 0, lamps = 0, bulbs = 0, rest = 0, seen[2] = {}, air = 0, air_lamps = 0, air_seen = 0, lists = 0;
    uint32_t counts[4] = {}, bulb_count = 0, air_count = 0;
    int32_t grid[4] = {};
    float grid_at[4] = {};
    VkAccelerationStructureKHR bottom = VK_NULL_HANDLE, top = VK_NULL_HANDLE;
    VkDeviceAddress top_address = 0;
    std::vector<Image> pictures;
    VkSampler samplers[9] = {};
    // Our drawing of it: its triangles' numbers by how they are culled, solid and tested.
    struct List {
        uint32_t first, count;
        VkCullModeFlags cull;
        bool tested;
    };
    std::vector<List> draws;

    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline draw = VK_NULL_HANDLE, rays = VK_NULL_HANDLE, light = VK_NULL_HANDLE;

    // For the picture: which triangle, its depth, and a buffer of four words a
    // pixel. As large as the largest so far: the title changes its scene's
    // width while it runs, and takes the left part then.
    struct Size {
        uint32_t width = 0, height = 0;
        Image numbers, depth;
        Buffer pixels;
        VkDescriptorSet set = VK_NULL_HANDLE;
    } size;

    struct Frame {
        Buffer buffer;
        uint64_t value = 0;
    } frames[kFrames];
    uint32_t frame = 0;

    // The pass being drawn (a frame's, or an extra frame's).
    uint64_t pass = 1, prepared = 0, room_done = 0;
    uint64_t lit_frame = 0;    // the last whose draws had the new light
    bool failed = false;       // no structures this time: the title's light for the pass
    uint64_t marked_frame = 0; // the last that drew the stage's mark
    float stage[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // room -> world, as last seen
    struct Part {
        const ShaderModule* vs;
        uint32_t count;
        float world[16];
    };
    std::vector<Part> parts, last_parts; // the stage's draws with a place, this pass's and the last one's
    float marked[16] = {};
    bool marked_now = false;

    std::unordered_map<const ShaderModule*, VertexLight> vertex_lights;
    std::unordered_map<const ShaderModule*, LitBy> pixel_lights;

    uint32_t shown[2] = {}; // the last pass's size
    VkQueryPool queries = VK_NULL_HANDLE;
    bool query_written[kFrames] = {};
    double window = 0, sum[kStamps - 1] = {}, most = 0;
    uint64_t timed = 0, lit_draws = 0, plain_draws = 0, left_out = 0, passes = 0;
};

bool ray_light_asked() {
    const char* v = std::getenv("TTT2_RT_LIGHT");
    return v != nullptr && (std::strcmp(v, "1") == 0 || std::strcmp(v, "2") == 0);
}

// ------------------------------------------------------------------ start

void Renderer::light_start() {
    if (!ray_light_asked()) return;
    const auto off = [](const std::string& why) {
        std::fprintf(stderr, "ttt2: GPU: no traced light: %s: the game's own light\n", why.c_str());
    };
    if (rays_ == nullptr || !ctx_.many_pictures) return off("the device has no ray queries, or cannot choose among many pictures");
    if (!ray_share()) return off("the device has no quad operations in pixel shaders");
    const char* path = std::getenv("TTT2_RT_LIGHT_ROOM");
    if (path == nullptr || *path == '\0') return off("no stage's room is there (TTT2_RT_LIGHT_ROOM)");
    RoomLight room;
    std::string why;
    if (!read_room_light(path, room, why)) return off("the stage's room: " + why);
    const double start = now_ms();
    light_ = new RayLight;
    light_->high = std::strcmp(std::getenv("TTT2_RT_LIGHT"), "2") == 0;
    if (const char* s = std::getenv("TTT2_RT_LIGHT_STRENGTH")) light_->strength = std::clamp(static_cast<float>(std::atof(s)), 0.0f, 10.0f);
    if (!light_load(room)) {
        light_stop();
        return off("no memory for the stage's room");
    }
    std::fprintf(stderr, "ttt2: GPU: traced light (%s): a room of %u triangles, %u points, %u lamps, %.0f MiB, there in %.0f ms\n",
                 light_->high ? "high" : "low", light_->counts[0], light_->counts[1], light_->counts[3],
                 static_cast<double>(light_->tables.size + light_->structures.size) / 1048576, now_ms() - start);
}

bool Renderer::light_load(const RoomLight& room) {
    RayLight& x = *light_;
    x.mark_indices = room.mark_indices;
    std::memcpy(x.mark_place, room.mark_place, sizeof(x.mark_place));
    x.added = room.added;
    x.counts[0] = static_cast<uint32_t>(room.triangles.size());
    x.counts[1] = static_cast<uint32_t>(room.rest.size());
    x.counts[2] = static_cast<uint32_t>(room.meshes.size());
    x.counts[3] = static_cast<uint32_t>(room.lamps.size());
    x.bulb_count = static_cast<uint32_t>(room.bulbs.size() / 4);
    x.air_count = static_cast<uint32_t>(room.air_lamps.size() / 2);
    for (int i = 0; i < 3; ++i) x.grid[i] = static_cast<int32_t>(room.grid[i]);
    std::memcpy(x.grid_at, room.grid_at, sizeof(x.grid_at));

    // The lists for our drawing: what is solid in the picture, by culling.
    std::vector<uint32_t> list;
    for (uint32_t cull = 0; cull < 3; ++cull) {
        for (const bool tested : {false, true}) {
            const uint32_t first = static_cast<uint32_t>(list.size());
            for (uint32_t t = 0; t < x.counts[0]; ++t) {
                const RoomLight::Mesh& m = room.meshes[room.triangles[t].mesh];
                if ((m.flags >> RoomLight::kLayerShift & 3) != 0 || (m.flags >> RoomLight::kCullShift & 3) != cull || (m.test != 7) != tested) continue;
                list.push_back(t);
            }
            const VkCullModeFlags modes[3] = {VK_CULL_MODE_NONE, VK_CULL_MODE_FRONT_BIT, VK_CULL_MODE_BACK_BIT};
            if (list.size() != first) x.draws.push_back({first, static_cast<uint32_t>(list.size()) - first, modes[cull], tested});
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
                          {list.data(), list.size() * 4, &x.lists},
                          {corners.data(), corners.size() * 4, &corners_at}};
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
    Buffer staging = host(total);
    if (x.tables.buffer == VK_NULL_HANDLE || staging.mapped == nullptr) {
        ctx_.destroy_buffer(staging);
        return false;
    }
    VkDeviceSize at = 0;
    for (const Part& p : parts) {
        std::memcpy(staging.mapped + at, p.data, p.bytes);
        *p.at = x.tables.address + at;
        at += (p.bytes + 255) / 256 * 256;
    }
    end_rendering();
    const VkBufferCopy whole{0, 0, total};
    vkCmdCopyBuffer(cmd(), staging.buffer, x.tables.buffer, 1, &whole);
    barrier();
    submit(true);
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
    if (x.structures.buffer == VK_NULL_HANDLE || scratch.buffer == VK_NULL_HANDLE || instance.mapped == nullptr) {
        let_go();
        return false;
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
            return false;
        }
        VkAccelerationStructureDeviceAddressInfoKHR ai{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        ai.accelerationStructure = *made[i];
        where[i] = address(ctx_.device, &ai);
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
        build(cmd(), 1, &info[i], &ranges);
        barrier();
    }
    submit(true);
    let_go();

    // Its pictures, with all their smaller levels.
    for (const RoomLight::Picture& p : room.pictures) {
        uint32_t levels = 1;
        while (std::max(p.width, p.height) >> levels) ++levels;
        Image image = create_image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, p.width, p.height, 1, levels,
                                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D);
        x.pictures.push_back(image);
        Buffer pixels = host(p.pixels.size());
        if (pixels.mapped == nullptr) return false;
        std::memcpy(pixels.mapped, p.pixels.data(), p.pixels.size());
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {p.width, p.height, 1};
        vkCmdCopyBufferToImage(cmd(), pixels.buffer, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        for (uint32_t level = 1; level < levels; ++level) {
            barrier();
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1};
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
            const auto part = [](uint32_t n, uint32_t l) { return static_cast<int32_t>(std::max(1u, n >> l)); };
            blit.srcOffsets[1] = {part(p.width, level - 1), part(p.height, level - 1), 1};
            blit.dstOffsets[1] = {part(p.width, level), part(p.height, level), 1};
            vkCmdBlitImage(cmd(), image.image, VK_IMAGE_LAYOUT_GENERAL, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
        }
        barrier();
        submit(true);
        ctx_.destroy_buffer(pixels);
    }
    if (x.pictures.empty()) return false;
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
    const uint32_t many = static_cast<uint32_t>(x.pictures.size());
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorSetLayoutBinding bindings[3] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, many, stages, nullptr},
                                                      {1, VK_DESCRIPTOR_TYPE_SAMPLER, 9, stages, x.samplers},
                                                      {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, stages, nullptr}};
    VkDescriptorSetLayoutCreateInfo sci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sci.bindingCount = 3;
    sci.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &sci, nullptr, &x.set_layout));
    const VkPushConstantRange push{stages, 0, sizeof(Job)};
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &x.set_layout;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(ctx_.device, &lci, nullptr, &x.layout));
    const VkDescriptorPoolSize kinds[2] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, many + 1}, {VK_DESCRIPTOR_TYPE_SAMPLER, 9}};
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.maxSets = 1;
    pci.poolSizeCount = 2;
    pci.pPoolSizes = kinds;
    VK_CHECK(vkCreateDescriptorPool(ctx_.device, &pci, nullptr, &x.pool));

    const std::string head = "#version 460\n" + std::string(traced_light_extensions()) + "#extension GL_EXT_nonuniform_qualifier : require\n" +
                             "#extension GL_EXT_samplerless_texture_functions : require\n#define PICTURES " + std::to_string(many) + "\n" +
                             std::string(ray_tables_text()) + std::string(traced_light_library()) + std::string(kJob);
    const std::string looks(kPicturesText);
    x.rays = ray_compute((head + looks + std::string(kSurface) + std::string(kRays)).c_str(), x.layout);
    x.light = ray_compute((head + looks + std::string(kSurface) + std::string(kLight)).c_str(), x.layout);
    x.draw = light_draw_pipeline(head + std::string(kDrawVertex), head + looks + std::string(kDrawFragment));

    for (RayLight::Frame& f : x.frames) {
        f.buffer = ctx_.try_create_buffer(2 * kSlice, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (f.buffer.mapped == nullptr) return false;
    }
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = kStamps * kFrames;
    VK_CHECK(vkCreateQueryPool(ctx_.device, &qci, nullptr, &x.queries));
    return true;
}

VkPipeline Renderer::light_draw_pipeline(const std::string& vertex, const std::string& fragment) {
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
    ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 3;
    dyn.pDynamicStates = dynamic;
    const VkFormat number = VK_FORMAT_R32_UINT;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &number;
    ri.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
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
    gpi.layout = light_->layout;
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, VK_NULL_HANDLE, 1, &gpi, nullptr, &pipeline));
    vkDestroyShaderModule(ctx_.device, vs, nullptr);
    vkDestroyShaderModule(ctx_.device, fs, nullptr);
    return pipeline;
}

void Renderer::light_stop() {
    if (light_ == nullptr) return;
    RayLight& x = *light_;
    vkDeviceWaitIdle(ctx_.device);
    const auto destroy = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(vkGetDeviceProcAddr(ctx_.device, "vkDestroyAccelerationStructureKHR"));
    for (const VkAccelerationStructureKHR s : {x.top, x.bottom}) {
        if (s != VK_NULL_HANDLE) destroy(ctx_.device, s, nullptr);
    }
    for (const VkPipeline p : {x.draw, x.rays, x.light}) vkDestroyPipeline(ctx_.device, p, nullptr);
    vkDestroyPipelineLayout(ctx_.device, x.layout, nullptr);
    vkDestroyDescriptorPool(ctx_.device, x.pool, nullptr);
    vkDestroyDescriptorSetLayout(ctx_.device, x.set_layout, nullptr);
    vkDestroyQueryPool(ctx_.device, x.queries, nullptr);
    for (const VkSampler s : x.samplers) vkDestroySampler(ctx_.device, s, nullptr);
    for (Image& i : x.pictures) destroy_image(i);
    destroy_image(x.size.numbers);
    destroy_image(x.size.depth);
    ctx_.destroy_buffer(x.size.pixels);
    for (RayLight::Frame& f : x.frames) ctx_.destroy_buffer(f.buffer);
    ctx_.destroy_buffer(x.structures);
    ctx_.destroy_buffer(x.tables);
    delete light_;
    light_ = nullptr;
}

// ------------------------------------------------------------ which draws

// The stage's room was drawn in the last frame, or this one: this pass has the new light.
bool Renderer::light_on() const {
    return light_ != nullptr && rays_ != nullptr && !light_->failed && light_->marked_frame != 0 && light_->marked_frame + 1 >= frame_number_;
}

void Renderer::light_failed() {
    if (light_ != nullptr) light_->failed = true;
}

void Renderer::light_pass() {
    if (light_ == nullptr) return;
    RayLight& x = *light_;
    ++x.pass;
    x.failed = false;
    // (The room's place comes from its mark; the parts' step from that pass
    // carries it into the next one, before the mark is drawn.)
    if (x.marked_now) {
        std::memcpy(x.stage, x.marked, sizeof(x.stage));
        std::swap(x.last_parts, x.parts);
    }
    x.parts.clear();
    x.marked_now = false;
}

// What the title lays over the picture as shadow: painted ones (nothing of
// their own, what is there times their alpha) and the discs under people (what
// is there times theirs).
static bool darkens(uint32_t blend) {
    const uint32_t from = blend & 31, there = (blend >> 8) & 31;
    return (from == 0 && there >= 2) || (from == 8 && there == 0);
}

// What the draw's pixel shader is to be: false, the title's (no part of the
// scene). `skip`: nothing is to be drawn at all.
bool Renderer::light_wanted(const Registers& regs, const Draw& d, const ShaderModule* vs, const Target* color, const Target* depth, LightDraw& draw,
                            bool& skip) {
    RayLight& x = *light_;
    skip = false;
    if (color == nullptr || depth == nullptr || color->height != 720 || depth->height != 720 || color->address == tv_address_) return false;
    if (((vs->info.constant_bank_mask >> kCameraBlock) & 1) == 0 && ((vs->info.constant_bank_mask >> 3) & 1) == 0) return false;
    const bool blends = (regs[reg::CB_COLOR_CONTROL] >> 8) & 1;
    const uint32_t blend = regs[reg::CB_BLEND0_CONTROL];
    auto known = x.vertex_lights.find(vs);
    if (known == x.vertex_lights.end()) known = x.vertex_lights.emplace(vs, vertex_light(vs->info.glsl)).first;
    draw.vertex = known->second;
    draw.light_map = -1;
    draw.in_the_air = false;
    if (blends && darkens(blend)) {
        skip = true;
        return false;
    }
    // (Added to the picture: a glow, a beam, haze. Its colour is its strength.)
    if (blends && ((blend >> 8) & 31) == 1) {
        const auto layer = std::find_if(x.added.begin(), x.added.end(), [&](const RoomLight::Added& a) { return a.indices == d.count; });
        const uint32_t what = layer != x.added.end() ? layer->what : 0;
        skip = what == RoomLight::kPaintedBeam;
        if (skip) return false;
        draw.in_the_air = what == RoomLight::kInTheAir;
        if (!draw.in_the_air) draw.vertex.colours = 0;
    }
    else {
        const auto stays = [&](uint32_t slot) {
            const uint32_t s = regs[kSamplerBase + (sampler::kPs + slot) * sampler::kWords * 4];
            return (s & 7) >= 2 && ((s >> 3) & 7) >= 2;
        };
        draw.light_map = stays(1) ? 1 : stays(0) ? 0 : -1;
    }
    return true;
}

// A draw of the scene, its constants known: where the room's mark and parts stand.
void Renderer::light_note(const Registers& regs, const Draw& d, const ShaderModule* vs, const abi::DrawConstants& dc, const uint32_t* vb_address,
                          const Target* color, const Target* depth) {
    RayLight& x = *light_;
    if (color == nullptr || depth == nullptr || color->height != 720 || ((vs->info.constant_bank_mask >> kWorldBlock) & 1) == 0) return;
    float world[16];
    DeviceBytes at;
    const abi::Buffer& b = dc.vs_cb[kWorldBlock];
    if (b.size < 64 || !locate_bytes(b.address_lo | uint64_t{b.address_hi} << 32, 64, at) || at.host == nullptr) return;
    std::memcpy(world, at.host, 64);
    if (!rigid(world)) return;
    if (dc.vb[1].size != 0 && ray_skinned(vs, dc)) return;
    if (x.parts.size() < 1024 && d.count >= 64) {
        RayLight::Part& p = x.parts.emplace_back();
        p.vs = vs;
        p.count = d.count;
        std::memcpy(p.world, world, 64);
    }
    if (d.count != x.mark_indices || d.source != Draw::kIndexBuffer || d.host_indices != nullptr) return;
    // The mark: so many indices, the first one's vertex at its place.
    const uint32_t type = regs[reg::VGT_DMA_INDEX_TYPE];
    if ((type & 1) != 0 || !guest_memory_committed(d.index_address, 2)) return;
    uint16_t index;
    std::memcpy(&index, guest_pointer(d.index_address), 2);
    if (((type >> 2) & 3) != 0) index = __builtin_bswap16(index);
    const uint64_t offset = (uint64_t{index} + dc.base_vertex) * dc.vb[0].stride;
    if (vb_address[0] == 0 || dc.vb[0].stride < 12 || offset + 12 > dc.vb[0].size || !guest_memory_committed(vb_address[0], static_cast<uint32_t>(offset) + 12)) return;
    uint32_t place[3];
    std::memcpy(place, guest_pointer(vb_address[0]) + offset, 12);
    if (std::fabs(std::bit_cast<float>(__builtin_bswap32(place[0])) - x.mark_place[0]) > 0.01f ||
        std::fabs(std::bit_cast<float>(__builtin_bswap32(place[2])) - x.mark_place[1]) > 0.01f) {
        return;
    }
    x.marked_frame = frame_number_;
    std::memcpy(x.marked, world, 64);
    x.marked_now = true;
}

// ------------------------------------------------------------- the passes

// What a draw's new shader reads, made at the pass's first; at the first of the
// stage's, the room's light as well (outside a rendering pass).
bool Renderer::light_give(const Registers& regs, const Draw& d, const ShaderModule* vs, const ShaderModule* ps, abi::DrawConstants& dc, const Target* color,
                          Scale scale, const float jitter[2]) {
    RayLight& x = *light_;
    ++x.lit_draws;
    if (ps->info.glsl.find("tl_begin();") == std::string::npos) return true; // (it only lost the old light: reads nothing)
    const bool stage = ps->lit_by == LitBy::kStage;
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
        t.vertices = words(x.vertices);
        t.triangles = words(x.triangles);
        t.meshes = words(x.meshes);
        t.lamps = words(x.lamps);
        t.bulbs = words(x.bulbs);
        t.rest = words(x.rest);
        t.seen[0] = words(x.seen[0]);
        t.seen[1] = words(x.seen[1]);
        t.air = words(x.air);
        t.air_lamps = words(x.air_lamps);
        t.room = words(x.top_address);
        t.air_seen = words(x.air_seen);
        std::memcpy(t.counts, x.counts, sizeof(t.counts));
        t.more_counts[0] = x.bulb_count;
        t.more_counts[1] = x.air_count;
        t.more_counts[2] = static_cast<uint32_t>(x.pictures.size());
        t.more_counts[3] = static_cast<uint32_t>(frame_number_);
        // (TTT2_RT_LIGHT_RAYS and _OPTIONS: others, to see what each part takes.)
        static const auto number_of = [](const char* name, uint32_t standard) {
            const char* v = std::getenv(name);
            return v != nullptr && *v != '\0' ? static_cast<uint32_t>(std::atoi(v)) : standard;
        };
        static const uint32_t rays = number_of("TTT2_RT_LIGHT_RAYS", x.high ? 2 : 1);
        static const uint32_t options = number_of("TTT2_RT_LIGHT_OPTIONS", x.high ? kLightContact | kLightOthers : 0);
        t.size[2] = std::min(rays, 4u);
        t.size[3] = options;
        std::memcpy(t.grid, x.grid, sizeof(t.grid));
        std::memcpy(t.grid_at, x.grid_at, sizeof(t.grid_at));
        for (int i = 0; i < 3; ++i) {
            t.right[i] = view[4 * i];
            t.up[i] = view[4 * i + 1];
            t.back[i] = view[4 * i + 2];
            t.eye[i] = -(view[12] * view[4 * i] + view[13] * view[4 * i + 1] + view[14] * view[4 * i + 2]);
        }
        t.lens[0] = 1 / lens[0];
        t.lens[1] = 1 / lens[5];
        t.lens[2] = lens[10];
        t.lens[3] = lens[14];
        const auto number = [&](uint32_t at) { return std::bit_cast<float>(regs[reg::PA_CL_VPORT_XSCALE_0 + at]); };
        t.viewport[0] = (number(4) - number(0)) * scale.x + dc.pixel_offset_x + jitter[0];
        t.viewport[1] = (number(12) - number(8)) * scale.y + dc.pixel_offset_y + jitter[1];
        t.viewport[2] = 2 * number(0) * scale.x;
        t.viewport[3] = 2 * number(8) * scale.y;
        if (!(t.viewport[2] > 0) || !(std::fabs(t.viewport[3]) > 0) || !finite(t.viewport, 4)) return false;
        std::memcpy(t.to_world, x.stage, 64);
        turned_back(x.stage, &t.to_room[0][0]);
        t.strength[0] = x.strength;
        if (!light_size(color->image.width, color->image.height)) return false;
        chunks_touched_ |= touched;
        video_chunks_touched_ |= video_touched;
        const VkDeviceSize plane = VkDeviceSize{x.size.width} * x.size.height * 4;
        t.size[0] = color->image.width;
        t.size[1] = color->image.height;
        t.light = words(x.size.pixels.address);
        t.depth = words(x.size.pixels.address + plane);
        t.shadow = words(x.size.pixels.address + 2 * plane);
        t.normal = words(x.size.pixels.address + 3 * plane);
        std::memcpy(f->buffer.mapped, &t, sizeof(t));
        std::memcpy(f->buffer.mapped + kSlice, &t, sizeof(t));
        const uint32_t first = x.frame * kStamps;
        if (x.query_written[x.frame]) {
            uint64_t v[kStamps] = {};
            if (vkGetQueryPoolResults(ctx_.device, x.queries, first, kStamps, sizeof(v), v, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                const auto ms = [&](uint32_t a, uint32_t b) { return static_cast<double>(v[b] - v[a]) * ctx_.properties.limits.timestampPeriod / 1e6; };
                for (uint32_t i = 0; i + 1 < kStamps; ++i) x.sum[i] += ms(i, i + 1);
                x.most = std::max(x.most, ms(0, kStamps - 1));
                ++x.timed;
            }
        }
        x.query_written[x.frame] = false;
        vkCmdResetQueryPool(cmd(), x.queries, first, kStamps);
        vkCmdWriteTimestamp2(cmd(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x.queries, first);
        x.prepared = x.pass;
        x.lit_frame = frame_number_;
        ++x.passes;
    }
    f->value = submitted_ + 1;
    if (stage && x.room_done != x.pass) {
        x.room_done = x.pass;
        // Where the stage stands now: as last seen, and by the step this very part took since.
        TracedFrame t;
        std::memcpy(&t, f->buffer.mapped + kSlice, sizeof(t));
        if (!x.parts.empty() && x.parts.back().vs == vs && x.parts.back().count == d.count) {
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
        std::memcpy(f->buffer.mapped + kSlice, &t, sizeof(t));
        light_room(t);
        f->value = submitted_ + 1;
    }
    const VkDeviceAddress at = f->buffer.address + (stage && x.room_done == x.pass ? kSlice : 0);
    dc.ps_buf[kLightBuffer] = {static_cast<uint32_t>(at), static_cast<uint32_t>(at >> 32), sizeof(TracedFrame), 0};
    return true;
}

// The pictures and buffers for the scene's size.
bool Renderer::light_size(uint32_t width, uint32_t height) {
    RayLight& x = *light_;
    if (x.size.width >= width && x.size.height >= height) return true;
    width = std::max({width, x.size.width, render_w_});
    height = std::max({height, x.size.height, render_h_});
    submit(true);
    vkDeviceWaitIdle(ctx_.device);
    destroy_image(x.size.numbers);
    destroy_image(x.size.depth);
    ctx_.destroy_buffer(x.size.pixels);
    x.size.width = x.size.height = 0;
    x.size.pixels = ctx_.try_create_buffer(VkDeviceSize{width} * height * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (x.size.pixels.buffer == VK_NULL_HANDLE) return false;
    x.size.numbers = create_image(VK_FORMAT_R32_UINT, VK_IMAGE_ASPECT_COLOR_BIT, width, height, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_VIEW_TYPE_2D);
    x.size.depth = create_image(VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT, width, height, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_VIEW_TYPE_2D);
    x.size.width = width;
    x.size.height = height;
    VK_CHECK(vkResetDescriptorPool(ctx_.device, x.pool, 0));
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = x.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &x.set_layout;
    VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &ai, &x.size.set));
    std::vector<VkDescriptorImageInfo> all;
    for (const Image& i : x.pictures) all.push_back({VK_NULL_HANDLE, i.view, VK_IMAGE_LAYOUT_GENERAL});
    const VkDescriptorImageInfo numbers{VK_NULL_HANDLE, x.size.numbers.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w[2]{}; // (the samplers are the layout's own)
    for (uint32_t i = 0; i < 2; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = x.size.set;
        w[i].dstBinding = 2 * i;
        w[i].descriptorCount = i == 0 ? static_cast<uint32_t>(all.size()) : 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        w[i].pImageInfo = i == 0 ? all.data() : &numbers;
    }
    vkUpdateDescriptorSets(ctx_.device, 2, w, 0, nullptr);
    return true;
}

void Renderer::light_room(const TracedFrame& t) {
    RayLight& x = *light_;
    if (rendering_) end_rendering();
    else barrier();
    x.shown[0] = t.size[0];
    x.shown[1] = t.size[1];
    x.query_written[x.frame] = true;
    VkCommandBuffer c = cmd();
    uint32_t stamp_at = x.frame * kStamps + 1;
    const auto time = [&] { vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, x.queries, stamp_at++); };
    time();
    Job job{};
    job.frame = words(x.frames[x.frame].buffer.address + kSlice);
    job.list = words(x.lists);
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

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
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, x.draw);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, x.layout, 0, 1, &x.size.set, 0, nullptr);
    for (const RayLight::List& l : x.draws) {
        job.first = l.first;
        job.tested = l.tested;
        vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
        vkCmdSetCullMode(c, l.cull);
        vkCmdDraw(c, l.count * 3, 1, 0, 0);
    }
    vkCmdEndRendering(c);
    barrier();
    time();
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, x.layout, 0, 1, &x.size.set, 0, nullptr);
    vkCmdPushConstants(c, x.layout, stages, 0, sizeof(job), &job);
    for (const VkPipeline p : {x.rays, x.light}) {
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p);
        vkCmdDispatch(c, (t.size[0] + 7) / 8, (t.size[1] + 7) / 8, 1);
        barrier();
        time();
    }
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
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
        const double n = static_cast<double>(x.timed), m = static_cast<double>(x.passes);
        std::fprintf(stderr, "ttt2: GPU: traced light: %llu passes at %ux%u, on the GPU: the room drawn %.3f ms, rays %.3f, filter and light %.3f (all %.3f), the fighters' draws before them %.3f (with those %.3f the most); "
                             "%.1f draws with the new light, %.1f painted shadows left out\n",
                     static_cast<unsigned long long>(x.passes), x.shown[0], x.shown[1], x.sum[1] / n, x.sum[2] / n, x.sum[3] / n,
                     (x.sum[1] + x.sum[2] + x.sum[3]) / n, x.sum[0] / n, x.most, static_cast<double>(x.lit_draws) / m, static_cast<double>(x.left_out) / m);
    }
    std::fill(std::begin(x.sum), std::end(x.sum), 0.0);
    x.most = 0;
    x.timed = x.passes = x.lit_draws = x.left_out = x.plain_draws = 0;
}

} // namespace cafe::gpu::vk
