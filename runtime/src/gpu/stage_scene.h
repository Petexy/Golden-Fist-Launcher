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
        bool flush = false;      // stands for a part of the stage that shines by itself and is seen as that: no spot of its own in a mirror
        float reaches = 0, haze = 1; // its beam: how far it shows (mm; 0: 3.3 m), and how strongly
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
    bool half_mirrored = false;         // parts of which one half is the other's mirror and kept its normals
    std::vector<Parts> dull_lamps = {}; // of the lamp parts: lit ones the title draws no brighter than its brightest wall (their glass at 1)
    std::vector<Parts> unseen = {};  // what is there, and the title leaves out in this state (RoomLight::kUnseen): the lamps of a room behind a window
    // One piece of a lamp part (what hangs together by a place) that burns, though the title draws it dark:
    // the one whose middle is there. `light`: its glass (1.5 and more shines).
    struct Glass {
        Parts part;
        Vec3 place;
        float light;
    };
    std::vector<Glass> lit = {};
    // What a shining part throws, whatever its picture and colour are: a ceiling of light panels, whose whole face
    // is the lamp. (It is met by the rays that gather light: no lamp of the list is needed for that, and one that
    // stands for a share of it, for the shadows' sake, is taken off here.)
    // `pulse`: the number of the one of `pulses` it follows, from 1 on; its light is that of a material's colour of 1 then.
    struct Glow {
        Parts part;
        float light[3];
        uint32_t pulse = 0;
    };
    std::vector<Glow> glows = {};
    // A colour the title changes all the time (RoomLight::Pulse): the part whose draw says which it is now, and the one to begin with.
    struct Pulse {
        Parts known;
        float start[3];
    };
    std::vector<Pulse> pulses = {};
    Parts bulbs;                     // each piece of it is a bulb of the first lamp
    float bulb, high_bulb, high;     // mm: how far its glow goes round one; round those above that height
    std::vector<Kind> kinds;
    std::vector<Lamp> lamps;         // the first lamp first
    float night[3];
    float gloss[7];
    RoomScene::Air air;
    Vec3 fight;                      // its middle, at chest height
    std::vector<float> burst_seen;   // what far houses leave of each burst
    // A fire that the title plays from a sheet of so many moments across and down, from the start again every so many ticks.
    // `colour`: what it throws at its brightest on a surface `from` mm off (times pi).
    struct Flare {
        Parts sheet;
        uint32_t across, down;
        float ticks, from, colour[3];
    };
    std::vector<Flare> flares = {};
    // How bright the picture is that the title throws from slot 11's place (pi times its light a metre off, where it is white): a lamp
    // that moves, there where and as the title moves it. 0: it is painted light (leaves' shade) and goes.
    float thrown = 0;
    // Lit windows that go by, a train's: its cars (of `movers`), the way, where their light begins and ends along it before
    // they go (mm), how fast they are (mm a second), how far they come, the seconds from one start to the next. `place`: the
    // first of so many places, `step` apart along the way, their light comes from; `colour`: what a step of it throws on a
    // surface `from` mm off (times pi).
    struct Passing {
        Models cars;
        Vec3 way;
        float low, high, speed, end, period;
        Vec3 place;
        float step;
        uint32_t places;
        float from, colour[3];
    };
    std::vector<Passing> passings = {};
    std::vector<Models> loose;       // pieces that break off (their files stand by all the time)
    std::vector<Models> torn = {};   // those of them that fly when the state after this one begins: it is known by them where it shows nothing new, a wall that only goes
    std::vector<Models> marks;       // shown in this state alone: it is known by them among a frame's draws
    float repeats = 0;               // mm: a floor without end, of equal tiles; `marks` is the one in the middle (RoomLight::Mark)
    std::vector<Parts> mark_parts = {}; // and single parts, however few their indices: sheets the title draws its shadow picture from, each at a place no other part has
    std::vector<Models> stands = {}; // shown in both states: where the stage stands is known by them as well (needed where nothing of `marks` is in the title's shadow picture)
    float settings = 0;              // RoomLight's: the first number of "IBLParam" in this state's set, where the set changes in the picture of the break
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
    bool overcast = false;            // outdoors without a sun: the clouds' light and the lamps' (its first lamp shines from a ball of its own)
    bool sky_picture = false;
    float sky_colour = 1;             // how much of its colour counts (0: its lightness alone): some skies are painted bluer than air
    float throws = 2.2f;             // RoomScene's
    float shown = 1;                 // RoomLight's
    RoomLight::Look look = {};
    RoomLight::Eye eye = {};
    bool curtains = true;            // RoomScene's: not where a wall is one sheet of rock with the daylight behind it
    bool plain_mirrors = false;      // RoomLight's
    bool bright_mirrors = false;     // RoomLight's
    bool lamps_in_water = false;     // RoomLight's
    std::vector<Parts> cards = {};    // flat pictures of people and such, whose program knows no light: they do not shine for that
    // One sheet of many pictures, of which the title shows one at a time: so many across and down.
    struct Sheet {
        Parts parts;
        uint32_t across, down;
    };
    std::vector<Sheet> sheets = {};
    std::vector<Parts> bodies = {};   // flat pictures that stand for something round (a tree, a person): lit as that
    // Flat things whose file gives some corners the direction of another side of them (a slab's top that of its edge):
    // there a triangle's corner that leans over 60 degrees from its own face takes the face's.
    std::vector<Parts> faces = {};
    std::vector<Parts> beds = {};     // rows of flat pictures of flowers, close together (RoomLight::kBed): their boards may even lean over, the flowers look up
    std::vector<Parts> water = {};    // RoomLight::kWater: it mirrors, and no lamp's ray stops at it
    std::vector<Parts> clear = {};    // RoomLight::kClear, of the water
    std::vector<Parts> under_water = {}; // the bottom of water with lamps in it, and the light the waves throw on it (added: no part of the room)
    std::vector<Parts> shades = {};   // light and shadow painted on layers of their own (by their alpha, or added): not drawn, no part of the room
    // Things of the stage the title goes on drawing with its own light, and that are no part of the room: what glows and
    // flies (its place in the file is not where it is), puppets that move on a lit sheet or darken it.
    std::vector<Parts> as_is = {};
    std::vector<Parts> shining = {};  // by day nothing shines for having no light of the title's, but these
    std::vector<Parts> painted = {};    // vertex colours that are paint: their hue stays (and of water its darkness)
    std::vector<Parts> thin = {};    // leaves, petals (RoomLight::kThin): what is drawn from both sides of those models
    std::vector<Parts> thin_one_sided = {}; // (the same of what is drawn from one side alone)
    std::vector<Parts> cloth = {};   // awnings, parasols (RoomLight::kCloth)
    // Ground under a model that the title hides when it stands before its
    // camera: dark as long as the lid is there. Where the lid is right over it,
    // its light is worked out as if that lid's model was not there (all others are).
    // A part in both lists is a wall that stands against others: where it lies inside
    // another one it is seen when that one is hidden, and lit as if that was gone.
    // (So is an upright face of an under_lids part that is never hidden, inside a thick wall that is.)
    std::vector<Parts> lids = {}, under_lids = {};
    std::vector<Models> field = {};    // tiles of ground that repeat (RoomLight::Field), and after how far
    float field_period = 0;
    bool field_mirrors = false;        // RoomLight::Field's
    std::vector<Models> movers = {};    // what moves by itself (Field::Tile::moves)
    // RoomLight::Ride: models that go past the others for ever, after how far
    // again; their lamps (places as in their files). Marks are taken of them.
    std::vector<Models> rides = {};
    std::vector<Lamp> riding_lamps = {};
    float ride_period = 0;
    float sight = 9e5f, hair = 0;    // RoomLight's
    bool backs = false;
    bool deep_snow = false;          // RoomLight's
    bool plain_maps = false;
    bool fireworks = true;           // the stage's give light
    const Hand* broken = nullptr;    // the state after this one
};
// Every stage with numbers of its own: a file each in gpu/stages/, whose
// function has its name (x.cpp: const Hand& x()). The build finds them
// (runtime/CMakeLists.txt): a new stage is a new file and no other line.
std::span<const Hand* const> all_hands();
// The one of the title's stage of that number (as its mode manager has it); none: a stage without.
const Hand* hand_of(uint32_t number);
// Rosa Flamenco: the room, and the yard below its balcony once the rail broke.
const Hand& bar();
// Tulip Festival: a village and its meadow on a sunny day.
const Hand& tulip();

// (TTT2_RT_LIGHT_SUN=heading,height[,strength]: another sun for whichever stage has one, to choose it by.)
Hand::Sun chosen_sun(const Hand::Sun& sun, const char* asked);

// `files`: the stage's, unpacked, in the archive's order. False (and `why`) if
// something is missing or damaged; then the scene is not to be used.
bool read_scene(std::span<const File> files, const Hand& hand, RoomScene& scene, std::string& why);

// What our list of a stage names in vain, a mark that says nothing sure among it, both its states taken together, a line
// each: none, or there is a slip in it.
std::vector<std::string> slips(const Hand& hand, const RoomScene& whole, const RoomScene* broken);

// The fireworks' points and shares into the scene.
void put_bursts(const fireworks::Show& show, const Hand& hand, RoomScene& scene);

} // namespace cafe::gpu::stage
