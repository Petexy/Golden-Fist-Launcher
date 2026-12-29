// Snapdragon GSR 1's shader without a GPU (runtime/src/gpu/vulkan/gsr1.h): Qualcomm's file is the one the edits
// were written for, each way of building it compiles for Vulkan, in half floats (the game's) or in full ones as
// asked, and the two numbers half floats cannot hold are held in their range.
#include "gpu/vulkan/gsr1.h"
#include "gpu/vulkan/gsr2.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace cafe::gpu::vk;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        failures++;
    }
}

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

struct Found {
    int gathers = 0, blocks = 0;
    int relaxed_sums = 0; // multiplications and divisions allowed in half precision
    std::vector<uint32_t> bindings;
};

Found look(const std::vector<uint32_t>& code) {
    Found f;
    std::vector<bool> relaxed(code.size() > 3 ? code[3] : 0);
    for (size_t at = 5; at < code.size();) {
        const uint32_t op = code[at] & 0xFFFF, words = code[at] >> 16;
        if (words == 0 || at + words > code.size()) break;
        if (op == 71 && code[at + 2] == 0) relaxed[code[at + 1]] = true;                  // OpDecorate RelaxedPrecision
        if (op == 71 && code[at + 2] == 2) ++f.blocks;                                    // Block
        if (op == 71 && code[at + 2] == 33) f.bindings.push_back(code[at + 3]);           // Binding
        if (op == 96) ++f.gathers;                                                        // OpImageGather
        if ((op == 133 || op == 136) && relaxed[code[at + 2]]) ++f.relaxed_sums;          // OpFMul, OpFDiv
        at += words;
    }
    return f;
}

} // namespace

int main() {
    for (const bool half : {false, true}) {
        for (const bool direction : {false, true}) {
            const std::string name = std::string(half ? "half" : "full") + (direction ? ", edges' direction" : ", plain");
            std::string why;
            const std::string source = gsr1::fragment_source({half, direction}, why);
            check(!source.empty() && why.empty(), name + ": the shader's text: " + why);
            check(source.starts_with("#version 320 es"), name + ": Vulkan's GLSL");
            check(has(source, "Qualcomm Innovation Center") && has(source, "BSD-3-Clause"), name + ": its notice is kept");
            check(has(source, "\n#define UseUniformBlock") && has(source, "\n#define UseEdgeDirection") == direction,
                  name + ": its settings");
            check(has(source, "min(1.014185e+01/sum, 255.0)") && has(source, "6.2e-05") && !has(source, "3.075740e-05"),
                  name + ": its numbers fit half floats");
            check(has(source, half ? "precision mediump float;" : "precision highp float;"), name + ": its precision");
            const std::vector<uint32_t> code = gsr1::fragment_code({half, direction}, why);
            check(!code.empty() && code[0] == 0x07230203, name + ": compiles: " + why);
            if (code.empty()) continue;
            const Found f = look(code);
            check(f.gathers == 4, name + ": 4 gathers, has " + std::to_string(f.gathers));
            check(f.blocks == 1 && f.bindings.size() == 2, name + ": a uniform block and a picture");
            check((f.relaxed_sums > 0) == half, name + ": " + std::to_string(f.relaxed_sums) + " sums in half precision");
        }
    }
    // GSR 2's two passes (gsr2.h), each way.
    for (int i = 0; i < 4; ++i) {
        const gsr2::Options options{(i & 1) != 0, (i & 2) != 0};
        for (const gsr2::Pass pass : {gsr2::Pass::kConvert, gsr2::Pass::kUpscale}) {
            const std::string name = "GSR 2, " + std::to_string(i) + (pass == gsr2::Pass::kConvert ? ", first pass" : ", second pass");
            std::string why;
            const std::string source = gsr2::fragment_source(pass, options, why);
            check(has(source, "Qualcomm Innovation Center") && has(source, "BSD-3-Clause"), name + ": its notice is kept: " + why);
            const std::vector<uint32_t> code = gsr2::fragment_code(pass, options, why);
            check(!code.empty() && code[0] == 0x07230203, name + ": compiles: " + why);
        }
    }
    if (failures == 0) std::printf("gsr1_shader_test: passed\n");
    return failures == 0 ? 0 : 1;
}
