#pragma once

// A stage read for the traced light from the player's own game files: the
// room as the title draws it (triangles, places, materials, pictures) and its
// lamps. What cannot be read from a file stands in a short list by hand a
// stage (Hand): which of its models the fight shows, which of them are sky or
// part of a lamp, where the dark lamps hang and how strong each kind is.

#include "gpu/room_scene.h"
#include "gpu/stage_files.h"
#include "gpu/stage_fireworks.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cafe::gpu::stage {

// Our own numbers for one stage in one of its states: whole, or after a wall,
// a floor or a rail of it broke and the fight went on in the place behind.
// Models and their parts are named by where they stand in the stage's lists:
// pack, number, part.
struct Hand {
    struct Models {
        uint32_t pack, first, last;
    };
    struct Parts {
        uint32_t pack, model, first, last;
    };
    // Rings of light round the way a lamp shines: whole up to 0.9 x its angle,
    // over at 1.1 x. An angle of 180: to all sides.
    struct Ring {
        float angle, colour[3];
    };
    struct Kind { // of lamps
        float radius;
        bool beam; // shows in the haze
        std::vector<Ring> rings; // at most four
    };
    struct Lamp {
        uint32_t kind;
        Vec3 place, way;
    };

    struct Sun {
        float heading, height; // degrees: from +z towards +x; over the horizon
        float light[3];        // on what faces it
    };

    const char* archive;             // where the stage's files are,
    uint32_t first_entry, entries;   // from the entry of that name hash on
    std::vector<uint32_t> twins = {};   // first entries of the same place in another dress: its marks are theirs too, our numbers not
    std::vector<Models> models;      // the title shows in this state, and what else is still there
    std::vector<Parts> left_out;     // of those
    std::vector<Parts> sky, lamp_parts, far; // (far: RoomLight::kFar)
    Parts bulbs;                     // each piece of it is a bulb of the first lamp
    float bulb, high_bulb, high;     // mm: how far its glow goes round one; round those above that height
    std::vector<Kind> kinds;
    std::vector<Lamp> lamps;         // the first lamp first
    float night[3];
    float gloss[7];
    RoomScene::Air air;
    Vec3 fight;                      // its middle, at chest height
    std::vector<float> burst_seen;   // what far houses leave of each burst
    std::vector<Models> loose;       // pieces that break off (their files stand by all the time)
    std::vector<Models> marks;       // shown in this state alone: it is known by them among a frame's draws
    bool strongest_leads = false;    // RoomLight's
    bool flat_mirror;                // floors mirror as strongly from above as from the side
    uint32_t triangles;              // the room's: another number is another version of the game
    struct Points {                  // where the stored light lies closest (mm): round the place of the fight, and in the box of the place
        Vec3 middle{0, 8000, -1000};
        float near = 13500;
        Vec3 low{-16000, -1e9f, -16000}, high{16000, 16500, 14000};
        float out_of_it = 1500;      // how far apart they lie on what reaches out of the box
        float step = 50;             // near the fight; 2.5 times that in the rest of the box
        float corners = 1e9f;        // from so far off a triangle has its corners alone
    } points;
    // A stage outdoors. The sun is its first lamp (it needs no bulbs then) and
    // the sky gives the light of its own picture, times `night`.
    std::optional<Sun> sun = {};
    bool sky_picture = false;
    float throws = 2.2f;             // RoomScene's
    std::vector<Parts> cards = {};    // flat pictures of people and such, whose program knows no light: they do not shine for that
    std::vector<Parts> painted = {};    // vertex colours that are paint: their hue stays
    std::vector<Parts> thin = {};    // leaves, petals (RoomLight::kThin): what is drawn from both sides of those models
    std::vector<Models> field = {};    // tiles of ground that repeat (RoomLight::Field), and after how far
    float field_period = 0;
    std::vector<Models> movers = {};    // what moves by itself (Field::Tile::moves)
    float sight = 9e5f, hair = 0;    // RoomLight's
    bool backs = false;
    bool fireworks = true;           // the stage's give light
    const Hand* broken = nullptr;    // the state after this one
};
// Every stage with numbers of its own: a file each in gpu/stages/, named as its function here.
std::span<const Hand* const> all_hands();
// Rosa Flamenco: the room, and the yard below its balcony once the rail broke.
const Hand& bar();
// Tulip Festival: a village and its meadow on a sunny day.
const Hand& tulip();

// `files`: the stage's, unpacked, in the archive's order. False (and `why`) if
// something is missing or damaged; then the scene is not to be used.
bool read_scene(std::span<const File> files, const Hand& hand, RoomScene& scene, std::string& why);

// The fireworks' points and shares into the scene.
void put_bursts(const fireworks::Show& show, const Hand& hand, RoomScene& scene);

} // namespace cafe::gpu::stage
