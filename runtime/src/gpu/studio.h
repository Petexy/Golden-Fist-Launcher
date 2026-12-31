#pragma once

// The studio of the fighters' intros, for the traced light (gpu/vulkan/ray_light.cpp).
//
// Before a fight each fighter is shown in a stage of its own: a black room, and
// behind him a wall of LEDs, 8 m wide and 4 high, with a moving picture. The
// title lights him by three lamps that do not know of it: two from the front,
// without a shadow, and a white one from behind that stands for the wall,
// whatever the wall shows. Here the wall is the lamp: what its picture shows
// now, where it stands now, both read off the title's own draw of it, since
// which picture comes is drawn by lot. The two in front stay where they are, as
// lamps with a size and a shadow.
//
// There is nothing to trace beforehand: no floor, no other wall. So the room is
// made here, and its lamps, what a mirror sees of the wall and the little that
// comes back from the dark are worked out anew for each picture.

// The select screen's fighters (title/select_models.cpp) stand in the same room, with lamps of their own (kStand) and no wall:
// what is behind them there is a picture.

#include "gpu/room_light.h"

#include <cstdint>
#include <vector>

namespace cafe::gpu::studio {

// The wall is two squares side by side, each a draw of two triangles. One corner of them (world, mm).
struct Corner {
    float place[3], colour[3], uv[2];
};
struct Half {
    float left = 0, right = 0, bottom = 0, top = 0, z = 0;
    float u[2] = {}, v[2] = {}; // its picture's coordinates at the left and right, at the bottom and top
    float colour[3] = {};
};
// False: six corners of something else (no upright square of a wall's size with its picture straight on it).
bool half_of(const Corner* six, Half& half);

// The moments of the picture lie side by side on one sheet, BC1 blocks (row by row).
struct Sheet {
    uint32_t width = 0, height = 0; // texels
    std::vector<uint8_t> blocks;
};
constexpr uint32_t kHalf = 8, kAcross = 2 * kHalf, kUp = 8; // the wall in cells of half a metre
using HalfLight = float[kUp][kHalf][3];                      // from the bottom, from the left
// What a half gives off, as light, by what the screen shows of it: (colour x picture x `times`) to a `power`.
void half_light(const Sheet& sheet, const Half& half, const float times[3], const float power[3], HalfLight& out);

struct Wall {
    float left = 0, right = 0, bottom = 0, top = 0, z = 0;
    float light[kUp][kAcross][3] = {};
};
// Two halves that belong together. False: they do not.
bool wall_of(const Half (&halves)[2], const HalfLight (&light)[2], Wall& wall);

// How strong each is (1: a white surface that faces it is as bright as white is on the screen).
struct Strength {
    float key = 0.55f, fill = 0.3f; // the lamps in front
    float wall = 14, rim = 8;      // the wall as a lamp, as a rim: so many times what it is on the screen
    float around = 0.16f;          // of its light: what comes back from the dark
    float slant = 3, rough = 0.35f; // the rim: how fast it fades towards the middle of a body, how blurred the wall is in it
};

// The select screen's lamps, all in one place (world, mm: the first picked stand at x -+500 to 750, z 0, the second ones at
// x -+1220, z -750 or further back, by the room each takes (title/select_room.h), nobody further back than Light::kBehind, and the
// camera looks along -z from 5.8 m in front). The title's own light
// there (title/select_light.cpp) takes its directions and colours from here too.
struct StandLamp {
    float place[3], at[3]; // (it looks at that)
    float tint[3], gives;  // on a white surface that faces it there: 1 is as bright as white is on the screen
    float radius;
    float left, right;     // how much of it the left team has, the right one
};
enum { kStandKey, kStandFill, kStandRed, kStandBlue, kStandLamps };
constexpr StandLamp kStand[kStandLamps] = {
    {{0, 3400, 1900}, {0, 1300, -200}, {1.02f, 1, 0.95f}, 0.75f, 450, 1, 1},            // the key: top middle, a little in front
    {{0, 900, 4300}, {0, 1200, 0}, {0.97f, 0.98f, 1.05f}, 0.09f, 900, 1, 1},            // from the camera, low and faint: no black
    {{-3600, 1000, -8500}, {-800, 1200, -2500}, {1, 0.36f, 0.42f}, 1, 900, 1, 0},       // the red corner's edge, behind the largest fighter
    {{3600, 1000, -8500}, {800, 1200, -2500}, {0.45f, 0.62f, 1}, 1, 900, 0, 1},         // the blue one's
};

constexpr uint32_t kLamps = 8, kBulbs = 16, kTriangles = 2 * kAcross * kUp;

// Its light from picture to picture.
class Light {
public:
    void forget() { const bool stand = stand_; *this = Light(strength_); stand_ = stand; } // another intro: the wall is dark until it was seen
    Light() = default;
    explicit Light(const Strength& s) : strength_(s) {}
    void see(const Wall& wall); // (the first one at once)
    void stand(bool on) { stand_ = on; } // the select screen's lamps, not a wall's
    void step();                // a picture goes by: a wall that flashes does so softly on the fighter
    // Where the room stands: the wall's middle, 1 m over its lower edge (a larger one before a giant: as much nearer as it
    // is larger, since the mirrors' wall has one size).
    void place(float out[3]) const;

    // What the shaders read of all this (latte/traced_light.cpp).
    struct Tables {
        RoomLight::Lamp lamps[kLamps];
        float bulbs[kBulbs][4];
        RoomLight::Triangle triangles[kTriangles];
        float air[8 * 36];
        float rim[2 + kAcross * kUp][4]; // the wall's lower left corner and width; strength, slant, rough, height; its cells
        uint32_t seen[8][2]; // the select screen's: how much of each lamp there is, far behind and in front, on the left and on the right (as RoomLight::air_seen)
    };
    void tables(const float at[3], Tables& out) const; // (`at`: where the room stands in this picture)
    static constexpr float kBetween = 300;  // the two sides' light goes over into each other between these places, left and right of the middle
    static constexpr float kBehind = -5000; // where the largest fighter stands (z; the others: from 0 on)
    static constexpr float kPale = 0.25f;   // how much of a lamp's colour is left where the dark is lifted (Look::hue): black cloth stays black behind the edges' lamps
    static constexpr float kChest = 1250;   // the height the lamps are for: the picture's middle

private:
    void stand_tables(const float at[3], Tables& out) const;
    Strength strength_;
    bool stand_ = false;
    Wall wall_; // (as last seen; its light: as it is now)
    float wanted_[kUp][kAcross][3] = {};
    bool seen_ = false;
};

// The room those tables go with: the wall for the mirrors, and places for all that changes.
RoomLight room();

} // namespace cafe::gpu::studio
