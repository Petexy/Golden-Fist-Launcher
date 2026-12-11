// How translated shaders read guest memory (latte/translate.cpp), on a small
// vertex shader made here: a fetch shader with three vertex fetches, a
// constant of a uniform block and a buffer fetch. Checks the reads the GLSL
// is made of and that it compiles (shaderc, as the renderer does).
#include "latte/program.h"
#include "latte/translate.h"

#include <shaderc/shaderc.h>

#include <cstdio>
#include <string>

using namespace cafe::latte;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++failures;
    }
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

CfInstruction normal(uint32_t index, uint32_t inst, int clause = -1) {
    CfInstruction cf;
    cf.index = index;
    cf.kind = CfInstruction::kNormal;
    cf.inst = inst;
    cf.clause = clause;
    return cf;
}

VtxInstruction vertex_fetch(uint32_t buffer_id, uint8_t gpr, uint32_t data_format, uint32_t offset, uint32_t endian) {
    VtxInstruction v;
    v.inst = isa::vtx::kFetch;
    v.fetch_type = isa::vtx::kVertexData;
    v.buffer_id = buffer_id;
    v.semantic_or_gpr = gpr;
    for (uint8_t i = 0; i < 4; ++i) v.dst_sel[i] = i;
    v.data_format = data_format;
    v.offset = offset;
    v.endian = endian;
    return v;
}

} // namespace

int main() {
    // The fetch shader: R1 = 32_32_32_32_FLOAT from vertex buffer 0 at 0
    // (words swapped), R2 = 8_8_8_8 from vertex buffer 1 at byte 2 (not a
    // whole word), R3 from a buffer id outside the tables.
    Program fetch;
    fetch.cf.push_back(normal(0, isa::cf::kVtx, 0));
    fetch.cf.push_back(normal(1, isa::cf::kReturn));
    fetch.vtx_clauses.push_back({vertex_fetch(160, 1, 0x23, 0, 2), vertex_fetch(161, 2, 0x1A, 2, 0),
                                 vertex_fetch(200, 3, 0x23, 0, 0)});

    // The vertex shader: the fetch shader, R4.x = constant 0 of uniform
    // block 0, R5 = the element of buffer 0 (a uniform block bound as a
    // buffer) R1.x says, R1 exported as the position.
    Program vs;
    vs.cf.push_back(normal(0, isa::cf::kCallFs));
    CfInstruction alu;
    alu.index = 1;
    alu.kind = CfInstruction::kAlu;
    alu.inst = isa::cf::kAluClause;
    alu.kcache[0] = {0, 1, 0};
    alu.clause = 0;
    vs.cf.push_back(alu);
    AluInstruction mov;
    mov.opcode = isa::alu::op2_code::kMov;
    mov.info = &isa::alu::op2(mov.opcode);
    mov.src[0].sel = isa::alu::kKcacheBank0;
    mov.dst_gpr = 4;
    AluGroup group;
    group.instructions.push_back(mov);
    vs.alu_clauses.push_back({group});
    vs.cf.push_back(normal(2, isa::cf::kTex, 0));
    TexInstruction buffer;
    buffer.inst = isa::tex::kVtxFetch;
    buffer.vfetch = true;
    buffer.vtx = vertex_fetch(128, 5, 0x22, 0, 0);
    buffer.vtx.src_gpr = 1;
    buffer.vtx.use_const_fields = true;
    vs.tex_clauses.push_back({buffer});
    CfInstruction position;
    position.index = 3;
    position.kind = CfInstruction::kExport;
    position.inst = isa::cf::kExpDone;
    position.exp.type = isa::cf::kPosition;
    position.exp.array_base = 60;
    position.exp.rw_gpr = 1;
    for (uint8_t i = 0; i < 4; ++i) position.exp.sel[i] = i;
    position.end_of_program = true;
    vs.cf.push_back(position);

    ShaderEnvironment env;
    env.stage = Stage::kVertex;
    env.num_gprs = 8;
    TranslatedShader out;
    std::string error;
    const bool translated = translate(vs, &fetch, env, out, error);
    check(translated, "the shader translates");
    if (!translated) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const std::string& glsl = out.glsl;

    // A word is read without a branch, both words of one that is not
    // aligned too, and outside the buffer its first word is read instead.
    check(has(glsl, "uint a = inside ? off + (b.x & 3u) : 0u;"), "gload reads the first word outside the buffer");
    check(has(glsl, "uint lo = p.w[i], hi = p.w[s != 0u ? i + 1u : i];"), "gload reads both words without a branch");
    check(has(glsl, "return inside ? v : 0u;"), "gload is zero outside the buffer");
    check(!has(glsl, "if (off + n > b.z) return 0u;"), "gload has no early return");
    // A constant is one load, its first one outside the block.
    check(has(glsl, ".v[inside ? index : 0u]"), "kc reads the block's first constant outside it");
    check(has(glsl, "return inside ? v : ivec4(0);"), "kc is zero outside the block");
    check(out.constant_bank_mask == 1, "uniform block 0 is read");

    // Vertex buffer 0, at a whole word: its four words at once when the
    // buffer's start and stride are whole words and the element is inside.
    check(has(glsl, "if (((dc.vb[0].x | dc.vb[0].w) & 3u) == 0u && off + 16u <= dc.vb[0].z)"),
          "an aligned fetch tests the buffer's alignment and size");
    check(has(glsl, "w = uvec4(p.w[i], p.w[i + 1u], p.w[i + 2u], p.w[i + 3u]);"), "an aligned fetch reads its words at once");
    check(has(glsl, "w = uvec4(gload(dc.vb[0], off + 0u, 4u), gload(dc.vb[0], off + 4u, 4u), gload(dc.vb[0], off + 8u, 4u), "
                    "gload(dc.vb[0], off + 12u, 4u));"),
          "an aligned fetch reads word by word otherwise");
    check(has(glsl, "w = swap32(w);"), "the words are swapped after either read");
    // Vertex buffer 1, at byte 2: word by word.
    check(!has(glsl, "(dc.vb[1].x | dc.vb[1].w)"), "a fetch at a byte inside a word has no aligned read");
    check(has(glsl, "w = uvec4(gload(dc.vb[1], off + 0u, 4u), 0u, 0u, 0u);"), "a fetch at a byte inside a word uses gload");
    // A buffer id outside the tables reads zeros, without an address.
    check(has(glsl, "w = uvec4(0u);"), "a fetch from no buffer is zero");
    check(!has(glsl, "gload(uvec4(0)"), "a fetch from no buffer reads nothing");
    // The bytes of a vertex the fetches read (vb_extent): unchanged by the
    // aligned read, which stays inside the element.
    check(out.vb_extent[0] == 16, "vertex buffer 0: 16 bytes of each vertex");
    check(out.vb_extent[1] == 10, "vertex buffer 1: the word at byte 2 and the next");
    // The buffer fetch (raw words of a uniform block bound as a buffer).
    check(has(glsl, "if (((dc.vs_buf[0].x | dc.vs_buf[0].w) & 3u) == 0u && off + 16u <= dc.vs_buf[0].z)"),
          "a buffer fetch has the aligned read");
    check(out.buffer_mask == 1, "buffer 0 is read");

    shaderc_compiler_t compiler = shaderc_compiler_initialize();
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compile_options_set_optimization_level(options, shaderc_optimization_level_zero);
    shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler, glsl.data(), glsl.size(), shaderc_vertex_shader,
                                                                   "test.vert", "main", options);
    const bool compiled = shaderc_result_get_compilation_status(result) == shaderc_compilation_status_success;
    check(compiled, "the GLSL compiles");
    if (!compiled) std::fprintf(stderr, "%s\n%s\n", shaderc_result_get_error_message(result), glsl.c_str());
    shaderc_result_release(result);
    shaderc_compile_options_release(options);
    shaderc_compiler_release(compiler);

    if (failures != 0) std::fprintf(stderr, "%s", glsl.c_str());
    return failures == 0 ? 0 : 1;
}
