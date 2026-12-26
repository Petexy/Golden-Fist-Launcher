#pragma once

// The title's live shadow in its pixel shaders, and the ray traced one in
// its place (gpu/vulkan/ray_shadows.cpp, TTT2_RT_SHADOWS).
//
// The title draws its shadow casters into one depth map seen from the light,
// turns it into a picture of the mean depth and the mean squared depth (a
// variance shadow map, two values of 16 bits in RGBA8), and every pixel
// shader that receives the shadow reads that picture once, in texture slot
// 13, and works out how lit the pixel is: the larger of a Chebyshev bound
// and a plain depth test. What it does with that (how strong, which colour,
// what is outside the map) differs from shader to shader and stays the
// title's.
//
// use_ray_shadows() replaces the one read of the picture by rays through the
// same place of the map, which give the same two values. Nothing of the map
// is left in the shader then, so the title's shadow is not there twice.
//
// RayLook::kNatural goes further: the value of those tests itself is replaced
// by the part of a small round light that a ray from the pixel reaches, sharp
// at the contact and softer with the distance. The title's own fill and
// ambient light, and what the shadow does to a surface, stay as they are.

#include <cstdint>
#include <string>
#include <string_view>

namespace cafe::latte {

// Slot 13: the shadow picture's in every shader that receives it.
constexpr unsigned kShadowSlot = 13;

// Whether `glsl` (translate()'s, a pixel shader's) receives the shadow the
// way all known ones do: one read of slot 13 with a plain coordinate, both
// values unpacked from it, and exactly one place where the larger of the two
// tests made from it is taken.
bool receives_shadow(const std::string& glsl);

// The same shader with rays in place of that read; false (and `glsl` as it
// was) when it does not fit. The data for the rays (RayFrame, below) is found
// through ps_buf[kRayBuffer] of the draw's constants, which none of these
// shaders reads. `share`: the four pixels of a quad share their rays, one
// each (subgroup quad operations in fragment shaders), whatever RayFrame::rays,
// with more only where the four differ.
constexpr unsigned kRayBuffer = 15;
enum class RayLook { kTitles, kNatural };
bool use_ray_shadows(std::string& glsl, bool share = false, RayLook look = RayLook::kTitles);

// A compute shader that fills the shadow picture itself by rays, for a shader
// that reads it in a way not known where the map was left out: push constants
// { the RayFrame's address, that of size x size texels of RGBA8, size }.
std::string ray_picture_shader();

// Parts of it for the traced light (traced_light.cpp), which has rays of its
// own: the tables' types and the test of a cut-out caster (GLSL); the function
// ray_normal(vec3), a skinned surface's smooth normal as the title lights it
// (0: not known in this shader); and where the title's two tests of the
// picture meet (empty: not as all known shaders do).
std::string_view ray_tables_text();
std::string smooth_normal_function(const std::string& glsl);
std::string_view shadow_test(const std::string& glsl);

// What the shader reads there. The map's coordinates (u, v, 0 to 1) and depth
// (0 the front plane, 1 the far one) of a world point p are p x M divided by
// w; along the light only the depth changes, linearly.
struct RayFrame {
    float back[3][4];     // (2u - 1) back[0] + (1 - 2v) back[1] + back[2]: that column's point on the front plane
    float light[4];       // the way the light goes, and how far before the front plane the rays start
    float depth_step;     // the map's depth per world unit along the light, times w
    float largest_bias;   // of the casters' depth biases
    float spread[2];      // half the size of the square the rays of a pixel are spread over, in u and v
    uint32_t structure[2]; // the top level acceleration structure's address; 0: nothing casts
    uint32_t casters[2];   // the address of a RayCaster for each geometry
    uint32_t rays;         // per pixel, 1 or 4
    float alike;           // four rays: the difference in depth up to which two are enough
    // What the title draws nearer to the light than it is (a depth bias: the
    // fighters) stands nearer in the structure as well, so that the nearest
    // there is the nearest in the map: by this times its bias.
    float move;
    uint32_t samples;      // RayLook::kNatural: rays of a pixel at a shadow's edge
    // kNatural: how far from the surface a ray starts to count what it meets
    // (from, to: each of a pixel's rays elsewhere between them), for a stage's
    // caster and for a skinned one; on the stage's surfaces, and on skinned ones.
    float start[2][4];
    float light_size;      // the tangent of half the angle the light is wide
    float lift;            // skinned surfaces: how far above them, by their smooth normal, rays start
    float fade;            // and the sine of the angle over the edge of their lit side at which the light is whole
    float strands;         // how much of the light hair takes away
};
static_assert(sizeof(RayFrame) == 160);

struct RayCaster {
    uint32_t corners[2]; // cut out by its texture: the address of its triangles' corners' coordinates (3 x 2 half floats)
    uint32_t alpha[2];   // and of the texture's alpha, a byte a texel, rows a multiple of 4 long
    uint32_t size;       // its width, height << 16
    uint32_t wrap;       // by axis (4 bits each): 0 repeats, 1 mirrors, 2 stays at the edge
    float bias;          // taken from its depth
    float limit;         // alpha below it lets the light through
    float moved[2];      // added to the coordinates
    // Swayed by a second texture (leaves in the wind): that one's alpha and
    // green, 0 to 1, times 2 less 1 move the coordinates back by a tenth, as
    // much as the corner says: its corners are of two words, the second a
    // half float. It is read at the moved coordinates, the first at the plain.
    uint32_t sway_size;  // 0: none
    uint32_t kind;       // bit 0: skinned; bit 1: hair or lace (kRayStrands)
    uint32_t sway[2][2];
};
static_assert(sizeof(RayCaster) == 64);

// The structure's instances by what light does with them (their masks): hair
// and lace let some of it through (kNatural).
constexpr uint32_t kRaySolid = 1, kRayStrands = 2;

} // namespace cafe::latte
