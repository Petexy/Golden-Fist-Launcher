// Arctic Dream's deep snow (the Finland stage): the snow on the ground that
// the fighters push down as they move through it, and that fills in again
// behind them.
//
// The Wii U game keeps everything that runs the snow: the update each frame
// (sub_083F8B54, which hands the blocks to its "SnowField360" worker
// threads), the draw (sub_08381DEC) and the stage's SnowfieldSettings. But its
// setup (sub_08381794) has nothing where the snow's blocks would be built:
// after laying out its memory it loops over the grid of blocks and gives up at
// the first one, so the setup fails and the snow stays off, on a Wii U too.
// Here the port builds the blocks itself, in the setup's place, and the
// title's own update and draw take them from there.
//
// The snow is a grid of blocks (*0x109188C8 x *0x109188CC, 6 x 6) that moves
// with the fighters as the stage's endless floor does; a block is
// *0x109188D4 units square (3000), and has *0x109188AC x *0x109188B0 cells
// (14 x 14) with a vertex at each corner. The setup's object (`snow` below)
// holds, per block:
//   +28    48 bytes: the block's mesh (sub_04FA4050 makes it: a mesh object
//          of 3 buffers of vertices and of indices, the update writing one of
//          them while another is drawn)
//   +40    20 bytes: +12 the block's vertex memory, +16 its index memory
//          (+32 / +36 the first block's, +19236 / +19232 a block's size)
//   +19136 a pointer to 304 bytes: +0 the block's lowest corner, +16 its
//          highest, +288 its vertices' snow (32 bytes each, from +19148)
//   +19152 a pool of cells (88 bytes each, sub_083F90B8 takes one for a
//          block, the block's cells in a row): +28 the cell's lowest corner,
//          +40 its highest, +60 its four vertices, +84 its block's list
// A vertex is 64 bytes: position (+0), normal (+16), colour (+32, four
// floats), texture coordinates (+48). Its snow: +0 the frame it was made in,
// +4 frames until the snow fills in again (0: filling), +8 the snow's height
// at rest there, as a part of the settings' (Arctic Dream's: none, its snow
// lies flat), +28 1. The update sets the height and colour of each vertex
// from the fighters' bodies and the settings; the block lies at the snow's
// depth above the floor (120), a vertex as far down as it is pushed.
//
// The title's mesh draws only meshes without indices (sub_04FA3018 draws
// nothing for the others), of 48-byte vertices (the layout its draw has for
// these meshes: position, colour, and texture coordinates twice), and the
// blocks' cells are quads with indices: while a block is drawn its mesh has,
// in place of the buffer drawn, that buffer's vertices as one triangle strip
// over its cells (+208 = 0; 2 would be quads, four vertices a cell), and a
// block at rest (every vertex as high and coloured as the others) as one
// quad. The draw takes room for them in the renderer's buffer for the frame,
// which the game's other draws share: a block of quads took 50 KB, and once
// the camera drew out to show some 20 blocks the buffer was full and the
// game stopped at an assertion (sub_089B8100) in the next draw that asked.
// The vertices drawn are in the default heap: the meshes and the update's
// work come out of the title's graphics heap, which has room for no more.
// Their picture is the stage's own of snow. A mesh without one is drawn with
// whatever the draw before it used: the ground's snow as a rule, but the ice
// of a piece broken off the ground for as long as one lay there whole.
// The update runs on the draw's thread. The snow is drawn a little above
// where it lies: far out the stage's own flat snow lies where the snow does at
// rest, and the two would take turns in front.
//
// The title gives snow at rest the colour white, and the shader of these
// meshes shows a colour as it is: it knows neither the scene's exposure (0.5
// here, which every other shader of the stage multiplies by) nor its light.
// So the snow was a disc of pure white in a village at night. Its colours are
// drawn at 0.37, where it meets the snow round it without an edge. (The traced
// light puts its own in their place.)
//
// display.ini's deep_snow = no (the launcher's Settings > Display > Deep
// snow; phones' default) or TTT2_DEEP_SNOW=0 (which wins, as 1 does) leaves
// the snow off, as the Wii U game has it.
// TTT2_TRACE_SNOW=1 logs the blocks it builds.

#include "cafe/ppc_ops.h"
#include "host/display_settings.h"
#include "os/kernel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>

PPC_FUNC(sub_08381794_orig); // the setup (r3 the object, r5 the stage's special: 5 for the snow)
PPC_FUNC(sub_083F8B14_orig); // in the setup: the grid of blocks (r3 = object + 44)
PPC_FUNC(sub_083F8B34_orig); // in the setup, once it has everything: starts the worker threads
PPC_FUNC(sub_083F8BB4_orig); // in the draw: draws a block's mesh (sub_04FA3018)
PPC_FUNC(sub_08381F28_orig); // frees the setup's memory and the blocks' meshes
PPC_FUNC(sub_04FA4050);      // makes a mesh (see make_mesh)
PPC_FUNC(sub_04FA3414);      // makes a mesh's draw settings
PPC_FUNC(sub_04FA543C_orig); // in there: how its picture is read (r10 between its sizes, f1 / f2 the largest and smallest one)
PPC_FUNC(sub_083F90B8);      // the cell pool: a cell for block r4
PPC_FUNC(sub_08382924);      // the cell pool: block r4's list

namespace {

using cafe::PPCContext;
namespace ppc = cafe::ppc;
using ppc::ld32;
using ppc::st32;

// The setup's calls back, by the return address they leave.
constexpr uint32_t kAfterGridSetup = 0x08381C28;
constexpr uint32_t kAfterThreadStart = 0x08381DCC;

// The snow's sizes, in the title's memory (set by sub_08382038).
constexpr uint32_t kCellsAcross = 0x109188AC;
constexpr uint32_t kCellsDown = 0x109188B0;
constexpr uint32_t kBlockRows = 0x109188CC;
constexpr uint32_t kBlockCount = 0x109188D0;
constexpr uint32_t kBlockSize = 0x109188D4;

// The object's fields (see the top).
constexpr uint32_t kMark = 8; // a vertex's snow starts with it
constexpr uint32_t kMeshes = 28;
constexpr uint32_t kBlockMemory = 40;
constexpr uint32_t kBlocks = 19136;
constexpr uint32_t kVertexSnow = 19148;
constexpr uint32_t kCellPool = 19152;
constexpr uint32_t kIndexBytes = 19232;
constexpr uint32_t kVertexBytes = 19236;
constexpr uint32_t kFirstVertexMemory = 32;
constexpr uint32_t kFirstIndexMemory = 36;
constexpr uint32_t kRoughness = 19272; // each finer layer of the snow's lumps this much as high (0.5)
constexpr uint32_t kLayers = 19276;    // layers of lumps (3)
constexpr uint32_t kLumps = 19280;     // lumps across a block in the first layer (1)

// A mesh (sub_04FA4050's).
constexpr uint32_t kMeshObject = 0;    // (in the 48 bytes) the mesh
constexpr uint32_t kMeshLayout = 4;    // its vertices: 64 bytes, drawn as 48 (see the top)
constexpr uint32_t kMeshIndices = 72;  // + 4 per buffer
constexpr uint32_t kMeshVertices = 84; // + 4 per buffer
constexpr uint32_t kMeshIndexCount = 96;
constexpr uint32_t kMeshVertexCount = 108;
constexpr uint32_t kMeshShown = 128; // the buffer drawn
constexpr uint32_t kMeshPrimitive = 208; // 0 a triangle strip, 2 quads
constexpr uint32_t kSnowPicture = 0x10020148; // the picture of the stage's own snow (by the number its models have for it)

constexpr uint32_t kVertex = 64;
constexpr uint32_t kDrawnVertex = 48;
constexpr float kAbove = 4.0f; // drawn this far above where it lies (see the top)
constexpr float kLight = 0.37f; // of a vertex's colour (see the top)
constexpr uint32_t kSnow = 32;
constexpr uint32_t kBuffers = 3;

bool trace() {
    static const bool on = std::getenv("TTT2_TRACE_SNOW") != nullptr;
    return on;
}

// Asked as the stage is set up: what the player chooses in the game's Options is there the next time it loads.
bool wanted() {
    if (const char* v = std::getenv("TTT2_DEEP_SNOW"); v && *v) return std::strcmp(v, "0") != 0;
    return cafe::host::display::chosen().deep_snow;
}

float ldf(const uint8_t* base, uint32_t ea) { return std::bit_cast<float>(ld32(base, ea)); }
void stf(uint8_t* base, uint32_t ea, float v) { st32(base, ea, std::bit_cast<uint32_t>(v)); }

// --------------------------------------------------------------- the lumps
// The snow at rest is deeper in some places than in others, as much as the
// settings say: lumps of value noise (random heights on a lattice, eased
// between), a layer of lumps per octave, each finer layer twice as many and
// `roughness` times as high. The lattice wraps at the block's edge, so every
// block's snow meets its neighbours'. Our own: the heights differ from the
// Xbox 360 game's.

float lattice(int x, int y, int layer) {
    uint32_t h = static_cast<uint32_t>(x) * 0x8DA6B343u ^ static_cast<uint32_t>(y) * 0xD8163841u ^
                 static_cast<uint32_t>(layer) * 0xCB1AB31Fu;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
    return static_cast<float>(h >> 8) / static_cast<float>(1u << 23) - 1.0f; // -1..1
}

float ease(float t) { return t * t * (3.0f - 2.0f * t); }

// u, v: 0..1 across the block.
float lumps(float u, float v, float roughness, int layers, float across) {
    float sum = 0.0f, height = 1.0f, count = std::max(1.0f, std::round(across));
    for (int layer = 0; layer < layers; ++layer, height *= roughness, count *= 2.0f) {
        const int n = static_cast<int>(count);
        const float x = u * count, y = v * count;
        const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
        const float tx = ease(x - x0), ty = ease(y - y0);
        const auto at = [&](int i, int j) { return lattice(((i % n) + n) % n, ((j % n) + n) % n, layer); };
        const float top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * tx;
        const float bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * tx;
        sum += height * (top + (bottom - top) * ty);
    }
    return sum;
}

// ------------------------------------------------------------- the blocks
// Vertices of the strip over a block's cells: two for each vertex of a row of
// cells, and two more between rows (two triangles of no size).
uint32_t strip_length(uint32_t across, uint32_t down) { return down * 2 * (across + 1) + 2 * (down - 1); }

struct Field {
    uint32_t across = 0, down = 0;                   // cells of a block
    std::vector<uint32_t> drawn;                     // per block: the vertices drawn
    std::unordered_map<uint32_t, uint32_t> block_of; // a block's mesh -> the block
};
std::unordered_map<uint32_t, Field> g_fields; // by the setup's object

uint32_t g_setting_up = 0; // the object the setup runs for, while it does
uint32_t g_saved_rows = 0; // *kBlockRows, while the setup's loop is kept from running
bool g_rows_saved = false;
bool g_built = false;
bool g_making_settings = false; // a block's mesh is getting its draw's settings

void restore_rows(uint8_t* base) {
    if (!g_rows_saved) return;
    st32(base, kBlockRows, g_saved_rows);
    g_rows_saved = false;
}

// Makes a mesh (sub_04FA4050) in the 48 bytes at `holder`: `buffers` of
// `vertices` vertices of 64 bytes at `vertex_memory`, and of `indices` 16-bit
// indices at `index_memory`. -> the mesh, 0 if there was no memory for it.
uint32_t make_mesh(PPCContext& ctx, uint8_t* base, uint32_t holder, uint32_t vertex_memory, uint32_t index_memory,
                   uint32_t buffers, uint32_t vertices, uint32_t indices) {
    const PPCContext saved = ctx;
    ctx.r[1] -= 64;
    st32(base, ctx.r[1] + 8, 0);             // its look: the plain one
    st32(base, ctx.r[1] + 12, kSnowPicture); // (times the vertices' colours)
    ctx.r[3] = holder, ctx.r[4] = vertex_memory, ctx.r[5] = index_memory, ctx.r[6] = buffers;
    ctx.r[7] = vertices, ctx.r[8] = indices, ctx.r[9] = kVertex, ctx.r[10] = kMeshLayout;
    sub_04FA4050(ctx, base);
    ctx = saved;
    return ld32(base, holder + kMeshObject);
}

uint32_t call(PPCContext& ctx, uint8_t* base, void (*f)(PPCContext&, uint8_t*), uint32_t a, uint32_t b) {
    const PPCContext saved = ctx;
    ctx.r[3] = a, ctx.r[4] = b;
    f(ctx, base);
    const uint32_t result = ctx.r[3];
    ctx = saved;
    return result;
}

// The default heap, the caller's registers kept (the title's allocator runs on them).
uint32_t heap_alloc(PPCContext& ctx, uint32_t size) {
    const PPCContext saved = ctx;
    const uint32_t block = cafe::os::default_heap_alloc(ctx, size, 64);
    ctx = saved;
    return block;
}
void heap_free(PPCContext& ctx, uint32_t block) {
    const PPCContext saved = ctx;
    cafe::os::default_heap_free(ctx, block);
    ctx = saved;
}

void free_drawn(PPCContext& ctx, Field& field) {
    for (const uint32_t vertices : field.drawn)
        if (vertices) heap_free(ctx, vertices);
    field.drawn.clear();
}

void put_vertex(uint8_t* base, uint32_t at, float x, float z, float u, float v) {
    const float words[16] = {x, 0.0f, z, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, u, v, 0.0f, 0.0f};
    for (int i = 0; i < 16; ++i) stf(base, at + 4 * i, words[i]);
}

// Builds every block of the snow for the setup's object. -> false if the
// setup's memory does not fit them (what was made is freed with the rest).
bool build(PPCContext& ctx, uint8_t* base, uint32_t snow) {
    const uint32_t across = ld32(base, kCellsAcross), down = ld32(base, kCellsDown);
    const uint32_t blocks = ld32(base, kBlockCount);
    const uint32_t vertices = (across + 1) * (down + 1), indices = 4 * across * down;
    const uint32_t padded = (vertices + 3) & ~3u; // (as sub_04FA4050 lays a buffer out)
    const uint32_t vertex_bytes = ld32(base, snow + kVertexBytes), index_bytes = ld32(base, snow + kIndexBytes);
    if (across == 0 || down == 0 || blocks == 0 || vertices > 0x10000 || vertex_bytes < kBuffers * padded * kVertex ||
        index_bytes < kBuffers * indices * 2) {
        std::fprintf(stderr, "ttt2: snow: the setup's memory does not fit the blocks (%u x %u cells, %u blocks, %u and %u "
                             "bytes a block): the snow stays off\n",
                     across, down, blocks, vertex_bytes, index_bytes);
        return false;
    }
    const float size = ldf(base, kBlockSize), half = size * 0.5f;
    const float roughness = ldf(base, snow + kRoughness), across_lumps = ldf(base, snow + kLumps);
    const int layers = static_cast<int>(ldf(base, snow + kLayers));
    const uint32_t pool = ld32(base, snow + kCellPool), mark = ld32(base, snow + kMark);

    Field& field = g_fields[snow];
    free_drawn(ctx, field);
    field = {};
    field.across = across, field.down = down;
    field.drawn.resize(blocks);

    std::vector<std::array<float, 3>> place(vertices);
    for (uint32_t block = 0; block < blocks; ++block) {
        // Its memory and mesh.
        const uint32_t memory = ld32(base, snow + kBlockMemory) + block * 20;
        const uint32_t vertex_memory = ld32(base, snow + kFirstVertexMemory) + block * vertex_bytes;
        const uint32_t index_memory = ld32(base, snow + kFirstIndexMemory) + block * index_bytes;
        st32(base, memory + 12, vertex_memory);
        st32(base, memory + 16, index_memory);
        const uint32_t holder = ld32(base, snow + kMeshes) + block * 48;
        const uint32_t mesh =
            make_mesh(ctx, base, holder, vertex_memory, index_memory, kBuffers, vertices, indices);
        if (!mesh) return false;
        field.block_of[mesh] = block;
        // (The draw copies the mesh's size of a vertex, 64, for each.)
        field.drawn[block] = heap_alloc(ctx, strip_length(across, down) * kVertex);
        if (!field.drawn[block]) return false;
        // Its draw's settings, made once, as the title's other such mesh has them.
        st32(base, mesh + kMeshPrimitive, 0);
        const PPCContext saved = ctx;
        ctx.r[3] = mesh;
        g_making_settings = true;
        sub_04FA3414(ctx, base);
        g_making_settings = false;
        ctx = saved;

        // Its vertices and their snow.
        const uint32_t entry = ld32(base, ld32(base, snow + kBlocks) + 4 * block);
        const uint32_t snow_at = ld32(base, snow + kVertexSnow) + block * vertices * kSnow;
        st32(base, entry + 288, snow_at);
        for (uint32_t row = 0; row <= down; ++row) {
            for (uint32_t col = 0; col <= across; ++col) {
                const uint32_t k = row * (across + 1) + col;
                const float u = static_cast<float>(col) / across, v = static_cast<float>(row) / down;
                const uint32_t s = snow_at + k * kSnow;
                for (uint32_t i = 0; i < kSnow; i += 4) st32(base, s + i, 0);
                st32(base, s + 0, mark);
                stf(base, s + 8, lumps(u, v, roughness, layers, across_lumps));
                st32(base, s + 28, 1);
                place[k] = {-half + u * size, 0.0f, -half + v * size};
                for (uint32_t b = 0; b < kBuffers; ++b)
                    put_vertex(base, ld32(base, mesh + kMeshVertices + 4 * b) + k * kVertex, place[k][0],
                               place[k][2], u, v);
            }
        }
        stf(base, entry + 0, -half), stf(base, entry + 4, 0.0f), stf(base, entry + 8, -half);
        stf(base, entry + 16, half), stf(base, entry + 20, 0.0f), stf(base, entry + 24, half);

        // Its cells: four corners each, a row at a time.
        for (uint32_t row = 0; row < down; ++row) {
            for (uint32_t col = 0; col < across; ++col) {
                const uint32_t corner[4] = {row * (across + 1) + col, (row + 1) * (across + 1) + col,
                                            (row + 1) * (across + 1) + col + 1, row * (across + 1) + col + 1};
                const uint32_t cell = call(ctx, base, sub_083F90B8, pool, block);
                if (!cell) return false;
                st32(base, cell + 84, call(ctx, base, sub_08382924, pool, block));
                for (int axis = 0; axis < 3; ++axis) {
                    float lo = place[corner[0]][axis], hi = lo;
                    for (const uint32_t c : corner) lo = std::min(lo, place[c][axis]), hi = std::max(hi, place[c][axis]);
                    stf(base, cell + 28 + 4 * axis, lo);
                    stf(base, cell + 40 + 4 * axis, hi);
                }
                for (int i = 0; i < 4; ++i) st32(base, cell + 60 + 4 * i, corner[i]);
                const uint32_t n = row * across + col;
                for (uint32_t b = 0; b < kBuffers; ++b)
                    for (int i = 0; i < 4; ++i)
                        ppc::st16(base, ld32(base, mesh + kMeshIndices + 4 * b) + (4 * n + i) * 2,
                                  static_cast<uint16_t>(corner[i]));
            }
        }
        for (uint32_t b = 0; b < kBuffers; ++b) {
            st32(base, mesh + kMeshIndexCount + 4 * b, indices);
            st32(base, mesh + kMeshVertexCount + 4 * b, vertices);
        }
    }
    if (trace())
        std::fprintf(stderr, "ttt2: snow: built %u blocks of %u x %u cells (%u vertices, %u and %u bytes a block)\n",
                     blocks, across, down, vertices, vertex_bytes, index_bytes);
    return true;
}

// Puts vertex `v` (64 bytes) at `to` as the mesh's draw reads it. -> the next.
uint8_t* put_drawn(uint8_t* base, uint8_t* to, const uint8_t* v) {
    std::memcpy(to, v, 16); // position
    stf(base, static_cast<uint32_t>(to + 4 - base), ldf(base, static_cast<uint32_t>(v + 4 - base)) + kAbove);
    for (uint32_t c = 0; c < 3; ++c) // colour
        stf(base, static_cast<uint32_t>(to + 16 + 4 * c - base), ldf(base, static_cast<uint32_t>(v + 32 + 4 * c - base)) * kLight);
    std::memcpy(to + 28, v + 44, 4);
    std::memcpy(to + 32, v + 48, 8);  // texture coordinates, twice
    std::memcpy(to + 40, v + 48, 8);
    return to + kDrawnVertex;
}

// Fills block `block`'s vertices drawn from the 64-byte vertices at
// `from_at`: down each column of a row of cells in turn (the cells' own corner
// order, so the triangles face as the cells do), the row's last vertex and the
// next row's first once more between rows; a block at rest, only its corners.
// -> how many.
uint32_t fill_drawn(uint8_t* base, const Field& field, uint32_t from_at, uint32_t block) {
    const uint8_t* from = base + from_at;
    uint8_t* to = base + field.drawn[block];
    const uint32_t row = field.across + 1, vertices = row * (field.down + 1);
    bool at_rest = true;
    for (uint32_t k = 1; k < vertices && at_rest; ++k)
        at_rest = std::memcmp(from + k * kVertex + 4, from + 4, 4) == 0 &&     // height
                  std::memcmp(from + k * kVertex + 32, from + 32, 16) == 0; // colour
    if (at_rest) {
        for (const uint32_t k : {0u, field.down * row, field.across, field.down * row + field.across})
            to = put_drawn(base, to, from + k * kVertex);
        return 4;
    }
    for (uint32_t r = 0; r < field.down; ++r) {
        if (r > 0) to = put_drawn(base, to, from + r * row * kVertex); // (r, 0) twice: the join
        for (uint32_t c = 0; c <= field.across; ++c) {
            to = put_drawn(base, to, from + (r * row + c) * kVertex);
            to = put_drawn(base, to, from + ((r + 1) * row + c) * kVertex);
        }
        if (r + 1 < field.down) to = put_drawn(base, to, from + ((r + 1) * row + field.across) * kVertex);
    }
    return strip_length(field.across, field.down);
}

} // namespace

PPC_FUNC(sub_08381794) {
    const uint32_t snow = ctx.r[3];
    g_setting_up = ctx.r[5] == 5 && wanted() ? snow : 0;
    g_built = false;
    sub_08381794_orig(ctx, base);
    restore_rows(base);
    if (g_setting_up && ctx.r[3] != 0 && !g_built) {
        // Not built: undone as the setup's own way out does it, and failed.
        const PPCContext saved = ctx;
        ctx.r[3] = snow;
        sub_08381F28_orig(ctx, base);
        ctx = saved;
        if (auto it = g_fields.find(snow); it != g_fields.end()) {
            free_drawn(ctx, it->second);
            g_fields.erase(it);
        }
        ppc::st8(base, snow, 0);
        ctx.r[3] = 0;
    }
    g_setting_up = 0;
}

PPC_FUNC(sub_083F8B14) {
    const uint32_t from = ctx.lr;
    sub_083F8B14_orig(ctx, base);
    if (g_setting_up && from == kAfterGridSetup) {
        // The setup's next loop stands where the blocks would be built and
        // gives up at the first: no rows, no loop.
        g_saved_rows = ld32(base, kBlockRows);
        g_rows_saved = true;
        st32(base, kBlockRows, 0);
    }
}

PPC_FUNC(sub_083F8B34) {
    if (g_setting_up && ctx.lr == kAfterThreadStart) {
        restore_rows(base);
        g_built = build(ctx, base, g_setting_up);
        if (!g_built) return; // (no threads; sub_08381794 above undoes the rest)
    }
    sub_083F8B34_orig(ctx, base);
}

// The title reads these meshes' pictures at their full size alone, however far
// off: the snow would glitter. All its sizes, as the stage's ground is read.
PPC_FUNC(sub_04FA543C) {
    if (g_making_settings) {
        ctx.r[10] = 2; // (from one to the next evenly)
        ctx.f[2] = {13.0, 13.0};
    }
    sub_04FA543C_orig(ctx, base);
}

PPC_FUNC(sub_083F8BB4) {
    const uint32_t mesh = ctx.r[3];
    for (auto& [snow, field] : g_fields) {
        const auto it = field.block_of.find(mesh);
        if (it == field.block_of.end()) continue;
        // The buffer drawn, as the draw takes it, and back.
        const uint32_t drawn = 4 * ld32(base, mesh + kMeshShown);
        const uint32_t vertices = ld32(base, mesh + kMeshVertices + drawn);
        const uint32_t indices = ld32(base, mesh + kMeshIndexCount + drawn);
        const uint32_t count = ld32(base, mesh + kMeshVertexCount + drawn);
        const uint32_t length = fill_drawn(base, field, vertices, it->second);
        if (trace()) { // (a frame's blocks: the object's frame count, +4, moves on)
            static uint32_t frame = 0, frames = 0, blocks = 0, at_rest = 0, total = 0;
            if (const uint32_t now = ld32(base, snow + 4); now != frame) {
                if (++frames % 300 == 0)
                    std::fprintf(stderr, "ttt2: snow: %u blocks drawn, %u at rest, %u vertices\n", blocks, at_rest, total);
                frame = now, blocks = at_rest = total = 0;
            }
            ++blocks, at_rest += length == 4, total += length;
        }
        st32(base, mesh + kMeshVertexCount + drawn, length);
        st32(base, mesh + kMeshVertices + drawn, field.drawn[it->second]);
        st32(base, mesh + kMeshIndexCount + drawn, 0);
        sub_083F8BB4_orig(ctx, base);
        st32(base, mesh + kMeshVertices + drawn, vertices);
        st32(base, mesh + kMeshIndexCount + drawn, indices);
        st32(base, mesh + kMeshVertexCount + drawn, count);
        return;
    }
    sub_083F8BB4_orig(ctx, base);
}

PPC_FUNC(sub_08381F28) {
    const uint32_t snow = ctx.r[3];
    if (auto it = g_fields.find(snow); it != g_fields.end()) {
        free_drawn(ctx, it->second);
        g_fields.erase(it);
    }
    sub_08381F28_orig(ctx, base);
}

// The title works its matrices out in one place all its code shares, the
// current matrix at 0x10947640: sub_08A00408 puts one there, sub_08A003BC
// takes it out again. The snow's worker thread, looking for the bodies that
// stand in a block (sub_05580234), passes each body's matrix through it only
// to copy it, while the draw's thread uses the same place for the drawing:
// the falling snow, turned to the camera with it (sub_05407B74), got a body's
// matrix instead, and every flake became a line across the picture. The Wii U
// game never runs that worker, its deep snow being off. So the worker has a
// place of its own.
PPC_FUNC(sub_05580234_orig); // the bodies in a block, on the worker thread
PPC_FUNC(sub_08A00408_orig); // the current matrix = the 64 bytes at r3
PPC_FUNC(sub_08A003BC_orig); // the 64 bytes at r3 = the current matrix

namespace {
constexpr uint32_t kMatrix = 64;
thread_local bool t_own_matrix = false; // (this thread is in sub_05580234)
thread_local std::array<uint8_t, kMatrix> t_matrix{};
} // namespace

PPC_FUNC(sub_05580234) {
    const bool before = std::exchange(t_own_matrix, true);
    sub_05580234_orig(ctx, base);
    t_own_matrix = before;
}

PPC_FUNC(sub_08A00408) {
    if (!t_own_matrix) return sub_08A00408_orig(ctx, base);
    std::memcpy(t_matrix.data(), base + ctx.r[3], kMatrix);
}

PPC_FUNC(sub_08A003BC) {
    if (!t_own_matrix) return sub_08A003BC_orig(ctx, base);
    std::memcpy(base + ctx.r[3], t_matrix.data(), kMatrix);
}
