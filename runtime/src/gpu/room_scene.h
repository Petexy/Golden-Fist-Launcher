#pragma once

// A stage as the traced light needs it before anything is worked out: what
// stage_scene.h reads from the player's own game files and what the light of
// a room (gpu/room_light.h) is traced from.
//
// Lengths in millimetres, y up, as the title's stage with no turn. Colours of
// lamps are linear light; pictures and vertex colours are the title's own
// display values.

#include "gpu/room_light.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cafe::gpu {

struct RoomScene {
    struct Vertex {
        float place[3], normal[3], tangent[3], across[3], uv[2], colour[4];
    };
    struct Triangle {
        uint32_t corner[3], material;
    };
    // What the light's room keeps of it (flags, alpha test, glow, pictures,
    // mirror: RoomLight::Mesh; its picture numbers lead into `pictures`). What
    // throws light by itself: kShines its picture x glow, kLampPart picture x
    // vertex colour x glow where that colour is bright, kSky the night's.
    struct Material {
        RoomLight::Mesh mesh{};
        bool cut_out = false; // rays ask its picture's alpha (test or blended)
        bool blended = false; // lets 1 - alpha through
        uint32_t model = 0;   // of which model of the stage it is: those the title hides, it hides whole
        float throws[3] = {}; // what it throws where it shines (none: its picture's light)
        int32_t burst = -1;   // whose light that is (RoomLight::Pulse), its share in `throws`; -1: the room's own
    };
    // A burst of fireworks: at most 8; its points (place, share of its light;
    // all of a burst: 1), and how much of it the far houses leave.
    struct Burst {
        std::vector<float> points; // rows of four
        float seen = 1;
        float from = 0; // mm: how far off its light counts as 1 (0: as far as the middle of the fight is)
    };
    struct Air { // the grid of points in the air
        uint32_t count[3] = {};
        float at[3] = {}, step[3] = {};
    };

    std::vector<Vertex> vertices;
    // In this order: the room's solid ones, its cut-out ones, what glows (sky
    // and lamp parts, rays for lamps leave it out) solid, then cut out.
    std::vector<Triangle> triangles;
    uint32_t room_solid = 0, room_cut = 0, glow_solid = 0, glow_cut = 0;
    std::vector<Material> materials;
    std::vector<RoomLight::Picture> pictures; // RGBA, as large as the title has them
    std::vector<RoomLight::Lamp> lamps;       // the first shines from `bulbs`
    std::vector<float> bulbs;                 // rows of four: place, radius of its glow (0: the usual)
    bool sun = false;                         // the first lamp is the sun, far off; the bulbs, places on its disc
    bool outdoors = false;                    // under the sky, with a sun or without
    std::vector<uint32_t> beams;              // lamps whose beam shows
    bool strongest_leads = false;             // as RoomLight's
    float night[3] = {}; // what a ray brings that meets the sky (kSky)
    float throws = 2.2f;      // what a surface throws on: its colour to that power (1: as the title multiplies, in daylight)
    bool sky_picture = false; // (then `night` times the sky's own colour there)
    float sky_colour = 1;     // how much of that colour counts, above 0; the rest is its lightness
    float sky_low[3] = {};    // the sky's own colour low down: for a way up that meets nothing at all
    std::vector<Burst> bursts;
    Air air;
    float gloss[7] = {};                      // as RoomLight's
    std::vector<RoomLight::Added> added;      // as RoomLight's
    std::vector<RoomLight::Mark> marks;       // as RoomLight's
    float settings = 0;                       // as RoomLight's
    RoomLight::Ride ride;                     // as RoomLight's
    std::vector<RoomLight::OwnLook> own_looks;
    std::vector<RoomLight::OwnLook> painted, plain;
    std::vector<RoomLight::Loose> loose, shades, under_water, water, small_looks, small_painted, as_is;
    std::vector<RoomLight::Passing> passings; // (the same: some of `bursts` each)
    std::vector<RoomLight::Flare> flares;     // (each of a burst of its own among `bursts`)
    std::vector<RoomLight::Pulse> pulses;     // (the same; that burst has no points: Material::burst)
    RoomLight::Field field;                   // (its light is worked out while the game runs)
    float thrown = 0;                         // as RoomLight's
    float sight = 9e5f, hair = 0;             // as RoomLight's
    bool backs = false, plain_mirrors = false, bright_mirrors = false, lamps_in_water = false, deep_snow = false, plain_maps = false;
    std::vector<RoomLight::Drawn> drawn;      // as RoomLight's: one a material
    float shown = 1;                          // as RoomLight's
    RoomLight::Look look;
    RoomLight::Eye eye;
    // What our list of the stage names and its files do not have, or have in a way that the name does nothing: a slip
    // of ours, or a stage changed by a mod. The scene is good without it; whoever loads it says so (stage::slips).
    std::vector<std::string> unfound;
    struct Elsewhere {
        uint32_t pack, model;
        std::string what;
    };
    std::vector<Elsewhere> elsewhere; // (the same of a model this state of the stage does not show: a slip if no state does)
    bool curtains = true;                     // light goes past a sheet of the same mesh less than 40 cm before a one-sided surface
};

} // namespace cafe::gpu
