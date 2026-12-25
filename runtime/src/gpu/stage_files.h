#pragma once

// The files a stage is made of, as the title's archive holds them unpacked:
// packs of models (NDP3), of textures (NTP3) and of placements (OELA), and
// the list of its models. Read for the traced light (gpu/stage_scene.h) and
// for the stage's fireworks (gpu/stage_fireworks.h). Everything in a file is
// checked before use: a damaged one gives nothing, never a wrong read.

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cafe::gpu::stage {

using Vec3 = std::array<float, 3>;
using File = std::vector<uint8_t>;

// Big-endian reads that stay inside the file: past its end they give 0 and
// set `bad`, as a number does that is none.
struct Reader {
    std::span<const uint8_t> data;
    mutable bool bad = false;

    bool holds(uint64_t at, uint64_t size) const {
        if (at <= data.size() && size <= data.size() - at) return true;
        bad = true;
        return false;
    }
    uint32_t u8(uint64_t at) const { return holds(at, 1) ? data[at] : 0; }
    uint32_t u16(uint64_t at) const { return holds(at, 2) ? uint32_t{data[at]} << 8 | data[at + 1] : 0; }
    uint32_t u32(uint64_t at) const {
        return holds(at, 4) ? uint32_t{data[at]} << 24 | uint32_t{data[at + 1]} << 16 | uint32_t{data[at + 2]} << 8 | data[at + 3] : 0;
    }
    float f32(uint64_t at) const;
    float f16(uint64_t at) const;
    bool tag(uint64_t at, std::string_view t) const;
    std::string text(uint64_t at) const; // up to its zero, 200 letters at most
    size_t find(std::string_view t, size_t from) const;
};

// ---------------------------------------------------------------- textures

struct Texture { // where one lies in its file
    const File* file = nullptr;
    uint64_t at = 0; // of its first level
    uint32_t format = 0, width = 0, height = 0;
};
// Every texture of the stage by its number; the first of a number counts.
std::map<uint32_t, Texture> find_textures(std::span<const File> files);

// The colours of 4 x 4 texels, 0 to 1, of a block of BC1, 2 or 3 (formats 0
// to 2: 8 or 16 bytes).
using Block = std::array<std::array<float, 4>, 16>;
void decode_block(const uint8_t* block, uint32_t format, Block& out);
constexpr uint32_t block_size(uint32_t format) { return format == 0 ? 8 : 16; }
// Pictures that are no blocks: rows of texels, four bytes each, alpha red green blue (a sky's smooth colours).
constexpr bool plain(uint32_t format) { return format == 14 || format == 17; }
// Whether `t` has one of those formats and lies whole in its file.
bool readable(const Texture& t);

// ------------------------------------------------------------------- models

struct Vertex {
    Vec3 place{}, normal{}, across{}, tangent{};
    std::array<float, 4> colour{1, 1, 1, 1};
    std::array<float, 2> uv[2]{};
};
struct Material {
    // What its pixel program does (`bits`).
    enum Bits : uint32_t {
        kBumps = 0x8,           // a normal map
        kMask = 0x10,           // the last texture: how strongly it mirrors
        kLightPicture = 0x200,  // a texture of its light, by the second coordinates
        kVertexLight = 0x500,   // the vertex colour is its light: 0x400 in half floats, 0x100 in bytes (1 at most; the same programs)
        kMirrors = 0x200000,
    };
    uint32_t bits = 0;
    uint32_t source = 0, target = 0; // blending: 0 0 none, 1 1 by alpha, 1 2 added
    uint32_t test = 7;               // alpha test: 4 above, 6 from `limit` on; 7 none
    float limit = 0;
    uint32_t cull = 0;               // 0 none, 1 front faces, 2 back faces
    struct Picture {
        uint32_t id = 0;
        uint32_t wrap = 0; // across + 3 x down: 0 repeats, 1 mirrors, 2 stays
    };
    std::vector<Picture> pictures;   // at most 8
    std::array<float, 4> mirror{};   // gloss, gain, -, strength
    std::array<float, 4> shape{};    // of the normal map; how the mirror goes with the angle
    std::array<float, 2> scroll{};   // slides with the clock, picture widths a second
};
struct Part { // one draw
    Material material;
    std::vector<Vertex> vertices;
    std::vector<std::array<uint32_t, 3>> triangles;
    uint32_t indices = 0; // as the title draws it: a strip with cuts
    uint32_t first = 0;   // the vertex of the first
    uint64_t strip = 0;   // where they lie in the file
};
// A model's draws in the file's order. None if the model is damaged or of a kind no stage
// has (skinned, or without half-float normals).
std::optional<std::vector<Part>> read_model(const Reader& r, uint64_t at);
// By what each of a model's draws can be known again among the title's, in the file's order, whatever kind it is of.
struct Known {
    uint32_t indices = 0;
    uint64_t strip = 0;     // where they lie in the file
    std::optional<Vec3> place; // the first one's vertex; none: a skinned one, whose places the title works out anew
    // (then: its rows of colour and coordinates, which stay as the file has them)
    uint64_t rows = 0;
    uint32_t stride = 0, count = 0;
    bool good = false;      // (else of an unknown kind)
};
std::vector<Known> read_known(const Reader& r, uint64_t at); // none if the model is damaged
// Only their materials (cheap: to know what a model is).
std::vector<Material> read_materials(const Reader& r, uint64_t at);

// ---------------------------------------------------------------- placement

struct Matrix { // rows: x, y, z, place (row vectors)
    float m[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};
    Vec3 turned(const Vec3& v) const;
    Vec3 placed(const Vec3& v) const;
};

// A scale wave: from `low` up to `high` and back in `period` frames.
struct Wave {
    float low = 1, high = 1, period = 0, offset = 0;
    float at(double frame) const;
};

struct Placement {
    Matrix matrix; // as it stands first
    Wave wave;
};

// ---------------------------------------------------------------- the stage

struct Model {
    uint32_t pack = 0, number = 0; // its place in the stage's lists
    const File* file = nullptr;
    uint64_t at = 0;
    std::optional<Placement> placement;
};
// The models of the stage, in the order of their packs. `files`: those of one
// stage as the archive holds them, in its order. Empty if its lists are not
// there.
std::vector<Model> find_models(std::span<const File> files);

} // namespace cafe::gpu::stage
