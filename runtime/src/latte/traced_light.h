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
    kGlowing, // a fighter's part that shines by itself (small lamps, blades of light): only slot 11's picture and a shadow on it
};
LitBy lit_by(const std::string& pixel_glsl);

// What a vertex shader hands on, a bit for each output (its location):
// a colour attribute as it is (the vertex light), and what was made from the
// ambient light's constants.
struct VertexLight {
    uint32_t colours = 0, ambient = 0;
    bool skinned = false; // it reads vertices the GPU wrote: a fighter's
};
VertexLight vertex_light(const std::string& vertex_glsl);
// A fighter's vertex shader that hands on the light worked out at its vertex
// (hair: ray_light.cpp), found through vs_buf[kLightBuffer]. False: as it was.
constexpr unsigned kVertexLit = 28; // its output's location
bool hand_on_light(std::string& vertex_glsl);

// `light_map`: the texture slot that holds this draw's light map, -1 none. (Of the
// two pictures such a shader multiplies the light map is the one that stays at
// its edge; the renderer sees that from the samplers: multiplied_pictures().)
struct LightDraw {
    VertexLight vertex;
    int light_map = -1;
    bool in_the_air = false; // haze, dust: lit from all sides by the light at its place
    bool glass = false;      // a fighter's part one sees through: it has rays of its own
    bool wide = false;       // solid and of many triangles: no small lamp
    bool laid = false;       // the stage's, blended, outdoors: a layer over the ground has the ground's light
    bool painted = false;    // the stage's, and its vertex light has paint in it: the hue stays
    // Of a stage outdoors:
    bool own_look = false;   // the sky, what is far off: the title's own picture of it, the picture it mirrors too
    bool plain = false;      // the title draws it without any light: its picture is lit
    bool water = false;      // what it mirrors moves with its waves
    bool snow = false;       // the port's deep snow: the title's plainest shader, its colour painted light
    bool tile = false;       // ground that repeats and mirrors
    bool bright = false;     // the stage is a bright room: what a surface mirrors is added to it as light, not as the screen shows it
    bool lamps_under = false; // water with lamps in it (RoomLight::lamps_in_water), or what its waves throw on the bottom
    bool studio = false;     // a fighter's intro is on (gpu/studio.h), and this is no fighter's: a stage's draw keeps the title's light
    bool stands = false;     // no fighter and none of its people: what the title gives a key light of its own there is a part of the stage
    bool plain_maps = false; // the stage's light maps are known without the times 2 too (RoomLight::plain_maps)
    uint64_t key() const { return base_key() ^ (uint64_t{own_look} | uint64_t{plain} << 1 | uint64_t{water} << 2 | uint64_t{stands} << 3 | uint64_t{snow} << 4 | uint64_t{tile} << 5 | uint64_t{bright} << 6 | uint64_t{lamps_under} << 7 | uint64_t{studio} << 8 | uint64_t{plain_maps} << 9) * 0x9E3779B97F4A7C15ull; }
    uint64_t base_key() const { return uint64_t{vertex.colours} | uint64_t{vertex.ambient} << 28 | uint64_t(light_map + 1) << 56 | uint64_t{laid} << 58 | uint64_t{painted} << 59 | uint64_t{in_the_air} << 60 | uint64_t{vertex.skinned} << 61 | uint64_t{glass} << 62 | uint64_t{wide} << 63; }
};

// The same for a draw: some of a fighter's parts are told from the stage's only so.
LitBy lit_by(const std::string& pixel_glsl, const LightDraw& draw);

// Whether slot 1's picture, times 2, multiplies slot 0's (a light map or a detail picture).
// (Also three light maps in one picture, mixed by a normal map. With `plain_maps` also slot 1's as it is, times slot 0's
// that is doubled in its place: LightDraw's.)
bool multiplied_pictures(const std::string& pixel_glsl, bool plain_maps = false);

// False, with `glsl` as it was and the reason, where the shader is of no known form.
bool use_traced_light(std::string& glsl, const LightDraw& draw, std::string& why);

// The GLSL all of it shares: the tables, the lamps, the stored light, the
// rays; for ray_light.cpp's own passes too.
std::string_view traced_light_library();
// What is seen along a ray; behind tl_room_colour() and tl_thing_colour() of the shader's own.
std::string_view traced_light_look();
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
    Address things, vertex_lit;  // the moving things (LightThing), a row for each of the casters' table; the light at their vertices
    Address open, open_depth;    // a word a pixel: what still arrives at the nearest moving thing there, and how far it is
    Address tiles, mirror;       // a word for 8 x 8 pixels: whether anything is in the light's way there; a word a pixel: what the room mirrors there
    Address half, beams;         // for 2 x 2 pixels: the mirror's rays and their mean (2 + 2 words); the beams' light and depth (2 words)
    Address reach, air_still;    // how far each beam's lamp shines (64 x 64 ways each); the air's light without the bursts
    Address bursts, air_bursts;  // the bursts' shares: two words a point; nine times eight half floats a point of the air
    Address field, more_tables;  // a word a pixel: the finished light on ground that repeats (RoomLight::Field; 0: something else), none: no such ground; the wall behind a fighter in his intro (studio::Light::Tables::rim), none: no intro
    uint32_t counts[4];          // triangles, points, meshes, lamps
    uint32_t more_counts[4];     // bulbs, the air's points, pictures, frame number
    uint32_t many[4];            // moving things, beams, bursts, words of the vertices' light
    uint32_t size[4];            // width, height; rays to the first lamp from a fighter's pixel; options (kLight..)
    int32_t grid[4];
    float grid_at[4], grid_step[4];
    float eye[4], right[4], up[4], back[4]; // the camera in the world
    float lens[4];       // 1 / the projection's scales; the depth's two numbers
    float viewport[4];   // x, y, width, height in pixels (the height negative: y up)
    float to_room[4][4]; // rows: a world point p is at p x these
    float to_world[4][4];
    float strength[4];   // of all of it: 1 (0: to see what is left); of the beams in the haze; how far a mirror looks; the least a lock of hair has of the light around it
    float burst[8][4];   // what each burst gives now
    float gloss[2][4];   // stone that shines a little more than the title has it: a box, how much
    uint32_t beam_lamps[2][4];
    float sky[4];        // outdoors: what is seen where a way up meets nothing; whether mirrors show it plain
    float thrown[4][4];  // a world point in the picture thrown from slot 11's place: rows
    float thrown_place[4]; // where that lamp is (world); its light (0: none)
    float look[4], tint[4]; // RoomLight::Look: hue, dark; what all of it is multiplied by
    float ride[4];       // RoomLight::Ride: from where its body is parked in the room to where it is now; what lies lower than the fourth is parked (0: no such body)
};
static_assert(sizeof(TracedFrame) == 32 * 8 + 16 * (4 + 3 + 6 + 8 + 1 + 8 + 2 + 2 + 1 + 4 + 1 + 2 + 1));

// A moving thing: what one of the title's draws into its shadow map covers.
struct LightThing {
    uint32_t vertices[2], indices[2]; // (vertex 0's place, a normal 16 bytes on; three words a triangle)
    uint32_t stride, count, last, flags; // words from vertex to vertex; triangles; the last vertex; kThing..
    uint32_t corners[2], corner_stride, lit; // its pictures' coordinates; where the light at its vertices starts (~0: none)
    int32_t picture;                 // (-1: none known)
    uint32_t pad[3];
    float world[4][4];
};
static_assert(sizeof(LightThing) == 128);
constexpr uint32_t kThingHair = 1, kThingSwapped = 2, kThingPerson = 4, kThingGround = 8, kThingThin = 16; // (coordinates: high byte first; one of the stage's people; of a field's; leaves)
constexpr uint32_t kLightContact = 1; // rays for the shade where things meet
constexpr uint32_t kLightOthers = 2;  // and to the lamps besides the first
constexpr uint32_t kLightBacks = 8;   // what is seen from behind (the inside of a frill, a lock's other side) has the light of the side one sees
constexpr uint32_t kLightLeads = 4;   // the strongest lamp is a fighter's key light, not always the first
constexpr uint32_t kLightFew = 16;    // four fighters that fill the picture (the select screen): one ray of each kind a pixel, none for the edges' light

} // namespace cafe::latte
