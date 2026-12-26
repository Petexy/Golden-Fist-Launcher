#pragma once

// Latte shader -> GLSL (Vulkan, 4.60) translation.
//
// Each shader runs per invocation exactly as one thread of the console GPU:
// GPRs are 32-bit integers (ivec4 R[n]) and float instructions bit-cast
// them; an ALU group computes every slot from the registers as they were
// before the group, then writes; PV/PS hold the previous group's results.
// Control flow keeps the hardware's per-thread active state and push/pop
// stack in variables, so every clause is guarded by "this thread is
// active". JUMPs only skip work when no thread is active, so they are not
// needed per thread.
//
// What the microcode alone does not decide comes from ShaderEnvironment,
// built from the register file at draw time and part of the shader key.

#include "latte/program.h"

#include <cstdint>
#include <string>

namespace cafe::latte {

enum class Stage : uint8_t { kVertex, kPixel };

// Texture slot shapes as GLSL needs them.
enum class TextureKind : uint8_t { kFloat, kUint, kSint };

struct ShaderEnvironment {
    Stage stage = Stage::kVertex;
    bool uniform_registers = false; // constants come from C0-C255 (SQ_CONFIG.DX9_CONSTS), not kcache
    // SQ_PGM_RESOURCES_*.NUM_GPRS: the registers the program has, which
    // relative addressing ranges over. A property of the program (so not
    // part of the key).
    uint8_t num_gprs = 0;

    struct Texture {
        uint8_t dim = 1; // SQ_TEX_DIM (gx2::SurfaceDim)
        TextureKind kind = TextureKind::kFloat;
    };
    Texture textures[18];

    // Vertex shader. SQ_VTX_SEMANTIC_n: the semantic id the fetch shader
    // loads into R(n+1); 0xFF unused.
    uint8_t vtx_semantic[32];
    // SPI_VS_OUT_ID: semantic id of parameter export n; 0xFF unused.
    uint8_t vs_out_semantic[32];
    bool clip_space_dx = false;   // PA_CL_CLIP_CNTL.DX_CLIP_SPACE_DEF: z in [0, w]
    bool point_size_export = false; // PA_CL_VS_OUT_CNTL.USE_VTX_POINT_SIZE
    uint8_t stream_out_mask = 0;    // buffers with stream-out writes enabled
    uint16_t stream_out_stride[4] = {}; // bytes per vertex
    // Not from the registers: the renderer's, for a GPU without
    // vertexPipelineStoresAndAtomics: the vertex shader as a compute shader
    // that only writes its stream-out (one invocation per vertex, x, and
    // instance, y; the StreamOutJob push constants: the vertex count and
    // the draw's 32-bit indices, if any, by device address).
    bool compute_stream_out = false;
    // Not from the registers either: every register cleared at the start,
    // also those a shader with relative addressing never names (most of its
    // 128). SwiftShader's compiler (the Android emulator's, 2026) crashes
    // making a pixel shader whose register array is mostly never written.
    bool clear_all_registers = false;

    // Pixel shader inputs (SPI_PS_INPUT_CNTL_n), shared by both stages so
    // vertex outputs land at the locations the pixel shader reads.
    struct PsInput {
        uint8_t semantic = 0xFF;
        uint8_t default_value = 0; // 0: 0000, 1: 0001, 2: 1110, 3: 1111
        bool flat = false;
        bool linear = false;    // no perspective correction
        bool centroid = false;
        bool point_sprite = false; // PT_SPRITE_TEX: receives the point sprite coordinate
    };
    uint8_t ps_input_count = 0;
    PsInput ps_inputs[32];
    int8_t ps_position_input = -1;  // input index replaced by the fragment position
    // Point sprites: PARAM_GEN loads the sprite coordinate into a GPR;
    // PT_SPRITE_TEX inputs get it with SPI_INTERP_CONTROL_0's overrides
    // (0, 1, S, T per component).
    int8_t ps_param_gen_gpr = -1;
    uint8_t point_sprite_override[4] = {2, 3, 0, 1};
    bool point_sprite_top_1 = false; // T is 1 at the top of the sprite
    bool ps_front_face = false;     // SPI_PS_IN_CONTROL_1.FRONT_FACE_ENA
    bool ps_front_face_all_bits = false;
    uint8_t ps_front_face_gpr = 0;
    uint8_t ps_front_face_chan = 0;

    // Pixel shader outputs.
    uint32_t cb_shader_mask = 0;   // CB_SHADER_MASK: 4 bits per render target
    bool multiwrite = false;       // CB_COLOR_CONTROL.MULTIWRITE_ENABLE: export 0 to every target
    TextureKind color_kind[8] = {};
    uint8_t alpha_func = 7;        // SX_ALPHA_TEST_CONTROL function when enabled, 7 (always) otherwise
    // Not from the registers: the renderer's choice for a draw of a fighter
    // with a look (gpu/looks.h), its DrawConstants::look: 1 its colours
    // turned to the look's and its pixels dithered away, 2 only dithered
    // (passes that write no colours of it: the motion blur's velocities).
    uint8_t fighter_look = 0;

    ShaderEnvironment() {
        for (uint8_t& v : vtx_semantic) v = 0xFF;
        for (uint8_t& v : vs_out_semantic) v = 0xFF;
    }
};

struct TranslatedShader {
    std::string glsl;
    uint32_t texture_mask = 0;   // texture slots the shader samples
    uint32_t shadow_mask = 0;    // slots sampled with a depth compare (SAMPLE_C*)
    bool uses_registers = false; // reads the uniform register binding
    uint32_t constant_bank_mask = 0; // uniform blocks (kcache banks) read
    uint32_t constant_bank_extent[16] = {}; // bytes of each read from its start (UINT32_MAX: any, relative index)
    // Uniform blocks read at fixed indices through a copy (abi::kVsBlockBinding):
    // the banks, and the bytes of each from its start.
    uint32_t block_mask = 0;
    uint32_t block_extent[16] = {};
    uint32_t buffer_mask = 0;        // buffer resources fetched from (VTX_FETCH in TEX clauses)
    // Vertex buffer n: the bytes from a vertex's start (index * stride) its
    // fetches can read, when every fetch from it is one of the fetch
    // shader's, called first, indexed by the vertex index (R0.x untouched,
    // plus the base vertex); 0 not read, UINT32_MAX read otherwise.
    uint32_t vb_extent[16] = {};
    // Stream-out buffers every vertex writes in full: each dword of the
    // stride, unconditionally (in the main program, outside loops).
    uint8_t stream_out_complete = 0;
};

// The environment of a draw's `stage` shader from the GPU register file
// (indexed by register byte address / 4).
void build_environment(const uint32_t* regs, Stage stage, ShaderEnvironment& env);

// A hash of the parts of `env` that the translation of its stage depends on.
uint64_t environment_key(const ShaderEnvironment& env);

// `env` without what other draws left in the registers and no translation of its stage looks at: textures in slots its
// program does not sample (`textures`: those it does, TranslatedShader::texture_mask), the kinds of targets it does not
// write, vertex outputs no input of the pixel shader takes. It translates to the same text.
ShaderEnvironment plain_environment(const ShaderEnvironment& env, uint32_t textures);
// A vertex shader's whose draw rasterises nothing (it only writes its vertices out): the pixel shader that is bound, and
// what the two pass to each other, are another draw's.
ShaderEnvironment without_pixels(const ShaderEnvironment& env);

// `fetch` is the fetch shader a vertex shader calls (CALL_FS), or null.
// Returns false with a message for microcode the translator cannot handle.
bool translate(const Program& program, const Program* fetch, const ShaderEnvironment& env, TranslatedShader& out,
               std::string& error);

} // namespace cafe::latte
