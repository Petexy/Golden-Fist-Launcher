#include "gpu/vulkan/gsr1.h"

#include "ttt2_gsr_shaders.h"

#include <shaderc/shaderc.h>

#include <string_view>

namespace cafe::gpu::vk::gsr1 {
namespace {

// The file with the edge's direction in it: with UseEdgeDirection left out it
// is the plain one, whose text SPIR-V does not take (it gathers a component
// named by a variable).
constexpr std::string_view kFile = "sgsr/v1/include/glsl/sgsr1_shader_mobile_edge_direction.frag";

} // namespace

std::string fragment_source(const Options& options, std::string& why) {
    const ttt2_gsr_shaders::File* file = ttt2_gsr_shaders::find(kFile);
    if (file == nullptr) {
        why = "this build has no " + std::string(kFile);
        return {};
    }
    std::string text(reinterpret_cast<const char*>(file->data), file->size);
    // Each edit's text stands `times` in Qualcomm's file.
    const auto edit = [&](std::string_view from, std::string_view to, int times = 1) {
        int found = 0;
        for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size(), ++found) {
            text.replace(at, from.size(), to);
        }
        if (found != times && why.empty()) {
            why = "\"" + std::string(from) + "\" is in the shader's text " + std::to_string(found) + " times, not " +
                  std::to_string(times);
        }
    };
    why.clear();
    edit("#version 300 es", "#version 320 es"); // (Vulkan's GLSL begins at 310 es)
    edit("// #define UseUniformBlock", "#define UseUniformBlock");
    if (options.edge_direction) edit("// #define UseEdgeDirection", "#define UseEdgeDirection");
    // (A precision before a constructor: OpenGL ES drivers take it, the
    // language has none there; the sum is as precise as its parts.)
    edit("+ highp vec2(", "+ vec2(", 3);
    // Two numbers half floats cannot hold: 10 / (the sum of an edge's
    // differences), squared after it (255 squared is a half float, and from
    // there on the weights no longer change: a difference of 1 / 255 already
    // counts whole), and what keeps 1 / sqrt() from 0 where the edge has no
    // direction (below the smallest normal half float: 0 on some GPUs).
    edit("float sumMean = 1.014185e+01/sum;", "float sumMean = min(1.014185e+01/sum, 255.0);");
    edit("3.075740e-05", "6.2e-05");
    if (!options.half) edit("precision mediump float;", "precision highp float;");
    return why.empty() ? text : std::string();
}

std::vector<uint32_t> fragment_code(const Options& options, std::string& why) {
    const std::string source = fragment_source(options, why);
    if (source.empty()) return {};
    const shaderc_compiler_t compiler = shaderc_compiler_initialize();
    const shaderc_compile_options_t settings = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(settings, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compile_options_set_optimization_level(settings, shaderc_optimization_level_performance);
    const shaderc_compilation_result_t result = shaderc_compile_into_spv(
        compiler, source.data(), source.size(), shaderc_fragment_shader, "snapdragon_gsr1", "main", settings);
    std::vector<uint32_t> code;
    if (shaderc_result_get_compilation_status(result) == shaderc_compilation_status_success) {
        const uint32_t* words = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        code.assign(words, words + shaderc_result_get_length(result) / 4);
    } else {
        why = std::string("the shader does not compile: ") + shaderc_result_get_error_message(result);
    }
    shaderc_result_release(result);
    shaderc_compile_options_release(settings);
    shaderc_compiler_release(compiler);
    return code;
}

} // namespace cafe::gpu::vk::gsr1
