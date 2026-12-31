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

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace cafe::gpu {

struct RoomLight {
    // As the shaders read them (latte/traced_light.cpp's Tl types): rows of four.
    struct Vertex {
        float place[3], u, normal[3], v, tangent[3], pad0, across[3], pad1, colour[4];
    };
    // Its three corners and mesh; its grid of points: the first, how many steps
    // along two of its sides (low and high half), which corner they start at
    // (bits 0-1), whether both of its faces have points (bit 2) and whether it
    // lies in a joint (kJoint); the numbers of up to eight lamps, a byte each,
    // 255 none.
    struct Triangle {
        uint32_t corner[3], mesh, first, steps, start, lamps[2], colour, pad[2]; // colour: its picture's mean (RGB9E5)
    };
    enum Flags : uint32_t {
        kSky = 1,        // keeps the title's look, casts nothing
        kShines = 2,     // by itself: no light of the title's on it
        kLampPart = 4,   // where the title's own light on it is above 1
        kFar = 8,        // scenery far off, in the light of lamps of its own: keeps the title's look, and is in the light's way like all else
        kOwnLook = kSky | kShines | kFar,
        kCullShift = 4,  // 2 bits: 1 front faces, 2 back faces not drawn
        kLayerShift = 8, // 2 bits: 0 solid, 1 blended, 2 a sheet of sky the title adds to the sky behind it: a hole in that, as wide open as it is thick
        kUnseen = 1 << 16,  // for the light alone (ground where the title lays its tiles, what a state of the stage leaves out): never drawn from here
        kClear = 1 << 17,   // water one sees the bed through: a ray that gathers light goes on under it
        kThin = 1 << 11,    // leaves, petals: what falls on the other side comes through
        kWater = 1 << 12,   // clear, and yet a surface one sees: it mirrors, waves and the sun's glint in it, and lets the lamps' light through
        kCloth = 1 << 13,   // an awning: some of what falls on the other side comes through, in its own colour (two sheets a hand apart are one)
        kLid = 1 << 14,     // the title may hide it
        kUnderLid = 1 << 15, // ground that is seen then
        kBed = 1 << 18,     // flat pictures of flowers that cover the ground: lit as that ground
        kPainted = 1 << 10, // its vertex colour is paint, not light alone: the hue stays (and of water its darkness)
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
        float cone[4][4];                      // the cosines of where it is whole and where it ends (the first one's third number: no spot of it in a mirror; its fourth: how far its beam shows, 0 for 3.3 m; the second one's fourth: how strongly then)
        float colour[4][4];
    };
    struct Picture {
        uint32_t width = 0, height = 0;
        std::vector<uint8_t> pixels; // RGBA
        uint32_t id = 0;             // the title's number for it; 0: none known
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
    bool strongest_leads = false; // no lamp reaches all of the place: a fighter's key light is the strongest where it stands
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

    // What keeps the title's look (kSky, kFar), by its indices: the title's own
    // light stays in its shader. A hash of its strip's start says which it is.
    struct OwnLook {
        uint32_t indices = 0, strip = 0;
    };
    std::vector<OwnLook> own_looks;
    std::vector<OwnLook> painted; // (the same of what has kPainted)
    std::vector<OwnLook> plain;    // outdoors: those the title draws without any light: their picture is lit as all else
    // The pieces that break off: known so, and by their first vertex.
    struct Loose {
        uint32_t indices = 0, strip = 0;
        float place[3] = {};
        bool torn = false; // (of `loose`: once it flies the other state is there, though nothing new is shown in it)
        // A skinned one has no place in its file that the title keeps. It is known by its first vertices' colours and
        // coordinates, which lie in a buffer of their own as the file has them: so many rows, of so many bytes, and their hash.
        uint32_t rows = 0, stride = 0, look = 0;
    };
    std::vector<Loose> loose;
    std::vector<Loose> as_is;  // things the title draws as they are and that are no part of the room: a paper lantern in the air, the puppets on a lit sheet
    std::vector<Loose> shades; // light and shadow painted on layers of their own (known the same way): not drawn
    std::vector<Loose> water;  // what has kWater (a small pane has too few indices to be known by them alone)
    std::vector<Loose> small_painted; // (`painted`'s that have too few indices to be known by them alone)
    std::vector<Loose> small_looks; // what keeps the title's look (own_looks) and has too few for that as well: a moon, a cloud on four corners

    // A fire the title plays from a sheet of its moments, again and again (a gas flare): known by its draw, which also says
    // which moment it shows. So bright as that is, the light of a burst (below) whose share stands on every point.
    struct Flare {
        Loose known;
        uint32_t across = 1, down = 1, burst = 0;
        float ticks = 0;            // from one start to the next, in sixtieths of a second
        std::vector<float> moments; // each cell's light, the brightest 1
        float colour[3] = {};
        // The light at a moment (in cells, from the start; the title goes on by one a tick): past its last cell it is out.
        float at(float moment) const {
            if (ticks > 0) moment = std::fmod(moment, ticks);
            if (moments.empty() || !(moment >= 0) || moment >= static_cast<float>(moments.size())) return 0;
            const auto cell = static_cast<size_t>(moment);
            const float next = cell + 1 < moments.size() ? moments[cell + 1] : 0.0f;
            return moments[cell] + (next - moments[cell]) * (moment - static_cast<float>(cell));
        }
    };
    std::vector<Flare> flares;
    // What shines in a colour the title changes all the time, its material's: `known`, one draw of it, says which it is now.
    // Its light is a burst's, whose share at a point is what comes there from the shining faces themselves.
    struct Pulse {
        Loose known;
        uint32_t burst = 0;
        float colour[3] = {}; // the light of a face whose share is 1, in a material's colour of 1
        float start[3] = {};  // the material's colour until a draw of it was seen
        // The light in this colour of the material (as shown, as all colours of the title's are).
        void light(const float material[3], float out[3]) const {
            for (int c = 0; c < 3; ++c) out[c] = colour[c] * std::pow(std::clamp(material[c], 0.0f, 4.0f), 2.2f);
        }
    };
    std::vector<Pulse> pulses;
    // The picture the title throws over the place (its texture slot 11) as a lamp's: pi times its light a metre off, 0 none.
    // Where the lamp is and looks is in the title's own numbers, each picture anew: `matrix`, a world point's coordinates in
    // that picture (rows, x and y over the fourth). False if that is no picture thrown from one place.
    float thrown = 0;
    static bool thrown_from(const float matrix[4][4], float place[3]);

    // A stretch of light that goes by on a straight way: a train's lit windows. Its cars are tiles of the field that move;
    // their draws say how far it has come. Its light is that of a row of bursts (below) that stand along the way, each so
    // bright as much of the stretch is before it.
    struct Passing {
        struct Car {
            uint32_t tile;
            float start[3]; // where it stands before it goes
        };
        std::vector<Car> cars;
        float way[3] = {};                    // of length 1
        float low = 0, high = 0;              // the stretch along it, before it goes (mm)
        float speed = 0, end = 0, period = 0; // mm a second; how far it goes until it is gone; seconds from one start to the next
        float first = 0, step = 0;            // the bursts' places along the way
        float beside[3] = {};                 // and what of them is across it: the way's own line
        uint32_t burst = 0, bursts = 0;       // the first of them, how many
        float colour[3] = {};
        // How far it has come, so long after it had come so far.
        float gone(float at, float seconds) const {
            const float far = at + speed * seconds, round = speed * period;
            return round > 0 ? far - round * std::floor(far / round) : far;
        }
        // How much of a burst's step is lit then.
        float share(uint32_t k, float gone) const {
            if (!(gone >= 0) || gone >= end || !(step > 0)) return 0;
            const float from = first + (static_cast<float>(k) - 0.5f) * step;
            return std::clamp((std::min(high + gone, from + step) - std::max(low + gone, from)) / step, 0.0f, 1.0f);
        }
    };
    std::vector<Passing> passings;

    // Ground in tiles that stand in the world and repeat for ever, while the
    // rest of the stage goes and turns with the fight: each is drawn where it
    // is the nearest to the fight's middle. No light is stored for it. (And
    // what moves by itself, which has as little.)
    struct Field {
        struct Vertex {
            float place[3];
            uint32_t corner; // its picture's coordinates: two half floats
            float normal[3];
            uint32_t pad;
        };
        struct Piece { // of a tile: what has one picture
            uint32_t first, count; // triangles
            uint32_t test;         // as Mesh's
            float limit;
            uint32_t cull;         // 0 none, 1 front, 2 back faces
            int32_t picture, wrap;
            bool thin;             // as kThin
            uint32_t first_draw, draws; // the title's
        };
        struct Draw { // one of those: its triangles in the piece
            uint32_t first, count;
            OwnLook known; // (0 indices: too small to be known again)
            float start[3] = {}; // its first index's vertex: two tulips of a tile can have one strip
        };
        struct Tile {
            uint32_t first_piece = 0, pieces = 0, first_vertex = 0, vertices = 0;
            float world[4][4] = {}; // rows; where it stands first
            bool moves = false;     // no ground: a part of the stage that goes its own way (a mill's sails, a train), there where it is drawn
        };
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices; // three a triangle, from its tile's first vertex on
        std::vector<Piece> pieces;
        std::vector<Draw> draws;
        std::vector<Tile> tiles;
        float period = 0;
        bool mirrors = false; // ice, wet ground: with a ray of its own (tiles of one square each)
    } field;

    bool outdoors = false; // under the sky
    float sky[3] = {};     // (then: the sky low down, as one sees it: what a mirror has where the stage has no sky)
    // How far a mirror looks (mm).
    float sight = 9e5f;
    // What a dense lock of hair has at least of the light around it: it goes
    // on from strand to strand. (0: what its picture's lightness says.)
    float hair = 0;
    bool backs = false; // latte::kLightBacks
    // Deep snow of the port's own lies on its ground, where the player has it on (gpu/deep_snow.h).
    bool deep_snow = false;
    // Some of its light maps multiply a picture that is doubled itself, and are not: those give way to the light too.
    // (By a stage's word alone: in others, whose look was chosen with it, such parts keep the title's light.)
    bool plain_maps = false;
    // The title raises what a surface mirrors to a power of its own and
    // multiplies it: made for small painted pictures. A real sky would turn
    // deep blue by that. With this it shows what is there.
    bool plain_mirrors = false;
    // The title adds what a surface mirrors to its colour as the screen shows
    // both. In the dark that is right enough; in a bright room a white floor and
    // a wall under a ceiling of light are washed out by it, a crack in the floor
    // is a pale mirror, and a sheet of glass, which the title gives all of a dark
    // painted picture, hides what lies under it. With this it is added as light,
    // and glass mirrors as much of it as glass does.
    bool bright_mirrors = false;
    // Lamps stand in its water: what one sees in the water is their light, not
    // what falls on it from above; it lies still but for the waves the title
    // moves over it. And what lies under it: the bottom, and the light those
    // waves throw on it, a layer of its own.
    bool lamps_in_water = false;
    std::vector<Loose> under_water;
    // How much of the painted sky's colour counts (RoomScene's), in stone and
    // metal as in the light: only water shows the picture as it stands there.
    float sky_colour = 1;
    // The title multiplies light and picture as the screen shows them. Where
    // much more light falls on one part of a place than on another (daylight at
    // the mouth of a cave) the dim part would be black: there the light is
    // worked out as it is (throws 2.2) and shown to that power (1 / 2.2).
    float shown = 1;
    // What a place's light is like to the eye, where `shown` is not 1. `hue`: how
    // much of a coloured lamp's colour is left (0: every lamp is paler the more
    // the dark is lifted, and all places have the same light; 1: all of it).
    // `dark`: what is dimmer than about this, as shown, stays in the dark.
    // `tint`: what the air of the place, its ice or its night, makes of all of it.
    struct Look {
        float hue = 0, dark = 0;
        float tint[3] = {1, 1, 1};
    };
    Look look = {};
    // And how far the eye is open there: so many times brighter while the
    // camera is lower than that. (Right after a break it can still stand in the
    // sun, over the place that is shown then: `above`.)
    struct Eye {
        float open = 1, below = 0; // mm, in the room
        float above = 1;
        bool slow = false; // it takes its time to open (Seeing)
        float at(float height) const { return height < below ? open : above; }
    } eye;
    // It closes at once. Where the sun gets far down into a dark place it opens
    // slowly, 6 % a picture: what still falls through it is not burnt white.
    // Elsewhere at once too: the camera cuts to such a place, and until the eye
    // was open all of it would be black.
    struct Seeing {
        // How far open in picture `at` (all that is asked in one goes from the picture before; after a pause at once).
        float now(float wanted, uint64_t at, bool slow) {
            if (at != picture_) {
                before_ = now_;
                since_ = at - picture_;
                picture_ = at;
            }
            const bool known = before_ > 0 && since_ <= kPause;
            return now_ = known && slow ? std::fmin(wanted, before_ * std::pow(1.06f, static_cast<float>(since_))) : wanted;
        }

    private:
        static constexpr uint64_t kPause = 30;
        float now_ = 0, before_ = 0;
        uint64_t picture_ = 0, since_ = 0;
    };
    // Each mesh as one of the title's draws: so many indices, the first one's
    // vertex in its model, and where that stands in the room. As many as
    // meshes; none for a room from a file.
    struct Drawn {
        uint32_t indices = 0;
        float start[3] = {}, at[3] = {};
    };
    std::vector<Drawn> drawn;
    static constexpr uint32_t kStripStart = 64;
    // `at`: 16-bit indices, high byte first; `count`: of the whole strip.
    static uint32_t strip_hash(const uint8_t* at, uint32_t count) {
        return bytes_hash(at, 2 * size_t{count < kStripStart ? count : kStripStart});
    }
    static constexpr uint32_t kRows = 32; // (Loose::rows, at most)
    static uint32_t bytes_hash(const uint8_t* at, size_t size) {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < size; ++i) h = (h ^ at[i]) * 16777619u;
        return h;
    }

    // How the stage, and which state of it (before or after something of it
    // broke), is known among a frame's draws: any of these meshes, of so many
    // indices, whose first vertex is at this place of the model.
    struct Mark {
        uint32_t indices = 0;
        float place[3] = {}; // (y no number: any)
        float turned[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, at[3] = {}; // the model in the stage: rows
        bool alone = true; // (else shown in the other state too: it says where the stage stands, not which state it is)
        // The stage is the same again every so many mm along both its axes, and this is one of its equal tiles (0: no such stage):
        // the one the eye stands over says where the stage is.
        float repeats = 0;
        bool here(const float stage[3], const float eye[3]) const {
            return !(repeats > 0) || (std::fabs(stage[0] - eye[0]) <= repeats * 0.5f + 1 && std::fabs(stage[2] - eye[2]) <= repeats * 0.5f + 1);
        }
    };
    std::vector<Mark> marks;
    // The title has two sets of settings for a stage, before and after a break.
    // On some it changes them in the very picture of the break, where the marks
    // come too late for all that is drawn before them: a number of the set that
    // goes with this state (0: not told by it).
    float settings = 0;
    // A second body of the stage that goes past the first one for ever, straight
    // up or down (a hotel round a lift): after `period` it looks the same again.
    // In the room it is parked, far below all else, with its own lamps, so that
    // a place says which of the two it belongs to; its marks tell where it is
    // now. What stands still has the light of all of the ride, evened out.
    struct Ride {
        float period = 0; // mm; 0: none
        std::vector<Mark> marks;
        static constexpr float kParked = -2e6f; // mm: so far below
        static bool parked(float y) { return y < kParked / 2; }
    } ride;
    // Whether they say so now: only in the picture in which they change (on
    // other stages, and on the way back, they can come later than the marks).
    struct Told {
        float last = 0;
        bool changed(float now, float here, float other) {
            const auto same = [](float a, float b) { return a > b - 1e-3f && a < b + 1e-3f; };
            const bool so = here != 0 && other != 0 && same(last, here) && same(now, other) && !same(here, other);
            last = now;
            return so;
        }
    };

    // Whether every index leads into its table and every number is one.
    bool sound(std::string& why) const;
    void mean_colours(); // (Triangle::colour, of a sound one)
    // Which triangles lie in the joint of two pieces of the stage: in one plane
    // with a face of another mesh that looks the other way, and in the dark.
    // Nobody sees them, until the title hides one of the two: then they have
    // the air's light.
    static constexpr uint32_t kJoint = 16; // (of Triangle::start)
    void mark_joints(); // (of a sound one)
};

// Which of a room's meshes the title shows. It leaves out whole models that
// stand between its camera and the fighters (a wall, a flower bed, the front
// of a house when the camera is behind them): what our drawing of the room
// must leave out too, or it gives the light of the thing in the way to all
// that is seen behind it. Known by the title's own draws, a picture late: a
// mesh that was in view and was not drawn is left out of the next picture.
// (Nothing jumps by that: they fade first, and what is half faded counts as
// not drawn.)
class ShownMeshes {
public:
    struct View { // of the picture that was drawn, in the room
        float eye[3], right[3], up[3], back[3];
        float wide, high, near; // the half picture's size one unit deep; the nearest depth it shows
    };
    ShownMeshes() = default;
    explicit ShownMeshes(const RoomLight& room);

    // One of the title's draws of the scene: `start` the place of its first
    // vertex in the model, `at` that in the room.
    void drew(uint32_t indices, const float start[3], const float at[3]);
    // The picture is over.
    void next(const View& view);
    void rode(const float* by) { std::copy(by, by + 3, by_); } // where a parked one stands in that picture, from its place in the room
    void forget(); // nothing is known of the picture before: all of them are drawn
    // Whether what this state alone has (its marks that no other state shows) is gone from the last picture: it was not
    // drawn, though it was in view and not in the way: camera and fight are on the same side of it, a metre off at least.
    bool gone(const View& view, const float fight[3]) const;
    bool left_out(uint32_t mesh) const { return mesh < meshes_.size() && meshes_[mesh].left_out; }
    uint32_t left_out() const { return out_; } // how many

private:
    struct Mesh {
        RoomLight::Drawn as;
        float low[3], high[3];
        bool seen = false, elsewhere = false, left_out = false; // (elsewhere: drawn, but not at its place: one that moves)
        bool own = false, drawn = false;                        // (own: one of those marks; drawn: in the last picture, wherever)
    };
    std::vector<Mesh> meshes_;
    float by_[3] = {};
    std::unordered_multimap<uint32_t, uint32_t> by_indices_;
    uint32_t out_ = 0;
};

// How far what passes by had come when one of its cars was drawn last, and when, by the stage's clock (seconds). It goes
// on by that clock while the camera looks away and the title does not draw it.
class PassedBy {
public:
    void forget() { *this = {}; } // (another fight: nothing says that it is there)
    // One of the title's pictures draws it.
    void seen(float gone, double clock) { gone_ = gone, clock_ = clock, missed_ = 0; }
    // The title set its clock back: it goes on from where it is.
    void set_back(double by) { clock_ -= by; }
    // How far it is; below 0: not known, and nothing of it gives light.
    float at(const RoomLight::Passing& p, double clock) const { return gone_ < 0 ? -1 : p.gone(gone_, static_cast<float>(clock - clock_)); }
    // One of the title's pictures is over, with that camera, and had none of its cars: where it lights the place it would
    // have been in the middle of the picture. In a few pictures running: it is not there.
    void missed(const RoomLight::Passing& p, const ShownMeshes::View& view, double clock) {
        missed_ = gone_ >= 0 && in_sight(p, view, at(p, clock)) ? missed_ + 1 : 0;
        if (missed_ >= 3) forget();
    }
    static bool in_sight(const RoomLight::Passing& p, const ShownMeshes::View& view, float gone) {
        if (!(gone >= 0) || gone >= p.end || p.bursts == 0) return false;
        // (The stretch as far as it goes past the bursts, every two metres.)
        const float from = std::max(p.low + gone, p.first - 0.5f * p.step), to = std::min(p.high + gone, p.first + (static_cast<float>(p.bursts) - 0.5f) * p.step);
        for (float along = from; along <= to; along += 2000) {
            float right = 0, up = 0, deep = 0;
            for (int c = 0; c < 3; ++c) {
                const float off = p.beside[c] + p.way[c] * along - view.eye[c];
                right += off * view.right[c], up += off * view.up[c], deep -= off * view.back[c];
            }
            if (deep > view.near + 1000 && std::fabs(right) < 0.8f * view.wide * deep && std::fabs(up) < 0.8f * view.high * deep) return true;
        }
        return false;
    }

private:
    float gone_ = -1;
    double clock_ = 0;
    uint32_t missed_ = 0;
};

// False (and `why`) if the file is not one, is cut short or not sound.
bool read_room_light(const std::string& path, RoomLight& room, std::string& why);
// The same from memory.
bool parse_room_light(const uint8_t* data, size_t size, RoomLight& room, std::string& why);

} // namespace cafe::gpu
