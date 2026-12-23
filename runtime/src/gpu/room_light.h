#pragma once

// A stage's room for the traced light (gpu/vulkan/ray_light.cpp): its
// triangles as the title draws them, its lamps, and the light that stands
// still, worked out once: at points on every triangle how much of each of its
// lamps arrives and the rest of the light (weaker lamps, what walls and floor
// throw on), and at points in the air the light from all around.
//
// For now it is read from a file made by a test program (TTT2_RT_LIGHT_ROOM);
// later it is made from the player's own stage at its load. What is read is
// checked whole: no index in it leads out of its table (a shader follows them
// by address, where a wrong one is a fault of the graphics card).

#include <cstdint>
#include <string>
#include <vector>

namespace cafe::gpu {

struct RoomLight {
    // As the shaders read them (latte/traced_light.cpp's Tl types): rows of four.
    struct Vertex {
        float place[3], u, normal[3], v, tangent[3], pad0, across[3], pad1, colour[4];
    };
    // Its three corners and mesh; its grid of points: the first, how many steps
    // along two of its sides (low and high half), which corner they start at
    // (bits 0-1) and whether both of its faces have points (bit 2); the numbers
    // of up to eight lamps, a byte each, 255 none.
    struct Triangle {
        uint32_t corner[3], mesh, first, steps, start, lamps[2], colour, pad[2]; // colour: its picture's mean (RGB9E5)
    };
    enum Flags : uint32_t {
        kSky = 1,        // keeps the title's look, casts nothing
        kShines = 2,     // by itself: no light of the title's on it
        kLampPart = 4,   // where the title's own light on it is above 1
        kCullShift = 4,  // 2 bits: 1 front faces, 2 back faces not drawn
        kLayerShift = 8, // 2 bits: 0 solid, else blended
    };
    struct Mesh {
        uint32_t flags, test; // alpha test (SX_ALPHA_TEST_CONTROL's function), 7 none
        float limit, alpha;   // alpha is multiplied by that if it is above 0
        float glow;
        int32_t picture, picture_wrap; // -1 none; the wrap: across + 3 x down, 0 repeats, 1 mirrors, 2 stays
        int32_t bumps, bumps_wrap;     // its normal map
        float bumps_scale;
        int32_t mask, mask_wrap;       // how strongly it mirrors: a picture's green, or that number
        float mirror, mirror_turn, mirror_gain, mirror_power;
    };
    struct Lamp {
        float place[3], radius, way[3], cones; // cones: how many of the four (1 to 4)
        float cone[4][4];                      // the cosines of where it is whole and where it ends
        float colour[4][4];
    };
    struct Picture {
        uint32_t width = 0, height = 0;
        std::vector<uint8_t> pixels; // RGBA
    };

    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<Mesh> meshes;
    std::vector<Lamp> lamps;
    std::vector<float> bulbs; // rows of four: the first lamp shines from these places
    std::vector<uint32_t> rest, seen[2]; // a point each: light as RGB9E5; the lamps' shares, a byte each
    std::vector<float> air;              // a point of the air: nine rows of four
    std::vector<uint32_t> air_lamps;     // a cell's lamps: two words
    std::vector<uint32_t> air_seen;      // and how much of each reaches its eight corners: a byte each, 16 words a cell
    std::vector<Picture> pictures;
    uint32_t grid[3] = {};
    float grid_at[4] = {}, grid_step[4] = {}; // the first point's place, the steps

    // Bursts (fireworks: gpu/stage_fireworks.h) as eight lights more, that come
    // and go: each one's share, for a light of 1 in the middle of the fight. At
    // each point a byte a burst (the root of half of it), two words; at each
    // point of the air nine numbers a burst as half floats, 36 words.
    uint32_t bursts = 0;
    std::vector<uint32_t> burst_seen, burst_air;
    // Lamps whose beam shows in the haze; and polished stone that shines a
    // little more than the title has it: a box, and how much.
    std::vector<uint32_t> beams;
    float gloss[7] = {};

    // What the title adds to the picture for the air in its lamps' light, by its
    // number of indices (a list by hand): cones painted under the lamps, which
    // go; haze and dust, which take the light that is there now. (Other added
    // things glow by themselves.)
    enum Layer : uint32_t { kPaintedBeam = 1, kInTheAir = 2 };
    struct Added {
        uint32_t indices, what;
    };
    std::vector<Added> added;

    // How the stage is known among a frame's draws: a mesh of so many indices
    // that starts at this place.
    uint32_t mark_indices = 0;
    float mark_place[2] = {}; // x and z

    // Whether every index leads into its table and every number is one.
    bool sound(std::string& why) const;
    void mean_colours(); // (Triangle::colour, of a sound one)
};

// False (and `why`) if the file is not one, is cut short or not sound.
bool read_room_light(const std::string& path, RoomLight& room, std::string& why);
// The same from memory.
bool parse_room_light(const uint8_t* data, size_t size, RoomLight& room, std::string& why);

} // namespace cafe::gpu
