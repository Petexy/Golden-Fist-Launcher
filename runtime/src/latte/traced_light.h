#pragma once

// Traced light in the title's own pixel shaders (gpu/vulkan/ray_light.cpp,
// TTT2_RT_LIGHT), in the place of all light the title has.
//
// The title lights its stage with a colour in every vertex, worked out by its
// makers, some parts with a second picture (a light map) as well, and with a
// picture thrown from the ceiling (texture slot 11). A stage's shader is
// texture x that light x the live shadow (slot 13), mixed with a mirror
// picture (a cube map). Fighters have a key light, two fills, a colour for
// what is in the shadow and an ambient light from the vertex shader, all in
// constants of block 8; the stage's people one key light and the shadow colour.
//
// use_traced_light() takes every one of these out by the shader's form, never
// by its name, and puts the new light where the old one stood. What the title
// makes of light (textures, normal maps, shine, rims, hair, fog, exposure)
// stays as it is. Nothing is there twice, and with a strength of 0 only what
// shines by itself is left.
//
// The shader finds the light through ps_buf[kLightBuffer] of the draw's
// constants: a TlFrame, whose tables it reads by address.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace cafe::latte {

constexpr unsigned kLightBuffer = 15; // (kRayBuffer's: a shader has one or the other)

// How the title lights what a pixel shader draws, by the constants of block 8 it reads.
enum class LitBy : uint8_t {
    kNothing, // no scene shader: menus, effects, copies
    kStage,   // vertex light, light maps
    kPeople,  // one key light and a shadow colour
    kFighter, // key, two fills, shadow colour, ambient
};
LitBy lit_by(const std::string& pixel_glsl);

// What a vertex shader hands on, a bit for each output (its location):
// a colour attribute as it is (the vertex light), and what was made from the
// ambient light's constants.
struct VertexLight {
    uint32_t colours = 0, ambient = 0;
};
VertexLight vertex_light(const std::string& vertex_glsl);

// `light_map`: the texture slot that holds this draw's light map, -1 none. (Of the
// two pictures such a shader multiplies the light map is the one that stays at
// its edge; the renderer sees that from the samplers: multiplied_pictures().)
struct LightDraw {
    VertexLight vertex;
    int light_map = -1;
    bool in_the_air = false; // haze, dust: lit from all sides by the light at its place
    uint64_t key() const { return uint64_t{vertex.colours} | uint64_t{vertex.ambient} << 28 | uint64_t(light_map + 1) << 56 | uint64_t{in_the_air} << 60; }
};

// Whether slot 1's picture, times 2, multiplies slot 0's (a light map or a detail picture).
bool multiplied_pictures(const std::string& pixel_glsl);

// False, with `glsl` as it was and the reason, where the shader is of no known form.
bool use_traced_light(std::string& glsl, const LightDraw& draw, std::string& why);

// The GLSL all of it shares: the tables, the lamps, the stored light, the
// rays; for ray_light.cpp's own passes too.
std::string_view traced_light_library();
// The extensions it needs.
std::string_view traced_light_extensions();

// As TlFrame in the library.
struct TracedFrame {
    using Address = std::array<uint32_t, 2>;
    Address movers, casters;     // what moves: its structure, latte::RayCaster's table
    Address vertices, triangles; // the room (gpu/room_light.h's tables)
    Address meshes, lamps;
    Address bulbs, rest;
    Address seen[2];
    Address air, air_lamps;
    Address light, depth;        // a word a pixel: the light on the room there (RGB9E5), and how far it is (a float)
    Address shadow, normal;      // a word a pixel, between the passes
    Address room, air_seen;      // the room's structure; the shares of the air's lamps
    uint32_t counts[4];          // triangles, points, meshes, lamps
    uint32_t more_counts[4];     // bulbs, the air's points, pictures, frame number
    uint32_t size[4];            // width, height; rays to the first lamp from a fighter's pixel; options (kLight..)
    int32_t grid[4];
    float grid_at[4];
    float eye[4], right[4], up[4], back[4]; // the camera in the world
    float lens[4];       // 1 / the projection's scales; the depth's two numbers
    float viewport[4];   // x, y, width, height in pixels (the height negative: y up)
    float to_room[4][4]; // rows: a world point p is at p x these
    float to_world[4][4];
    float strength[4];   // of all of it: 1 (0: to see what is left)
};
static_assert(sizeof(TracedFrame) == 144 + 48 + 32 + 16 * 6 + 128 + 16);
constexpr uint32_t kLightContact = 1; // rays for the shade where things meet
constexpr uint32_t kLightOthers = 2;  // and to the lamps besides the first

} // namespace cafe::latte
