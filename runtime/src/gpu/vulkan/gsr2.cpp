#include "gpu/vulkan/gsr2.h"

#include "ttt2_gsr_shaders.h"

#include <shaderc/shaderc.h>

#include <string_view>

namespace cafe::gpu::vk::gsr2 {
namespace {

constexpr std::string_view kConvertFile = "sgsr/v2/include/glsl_2_pass_fs/sgsr2_convert.fs";
constexpr std::string_view kUpscaleFile = "sgsr/v2/include/glsl_2_pass_fs/sgsr2_upscale.fs";

} // namespace

std::string fragment_source(Pass pass, const Options& options, std::string& why) {
    const std::string_view name = pass == Pass::kConvert ? kConvertFile : kUpscaleFile;
    const ttt2_gsr_shaders::File* file = ttt2_gsr_shaders::find(name);
    if (file == nullptr) {
        why = "this build has no " + std::string(name);
        return {};
    }
    std::string text(reinterpret_cast<const char*>(file->data), file->size);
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
    if (pass == Pass::kConvert) {
        // The depth in full floats (an infinite far: most of it just below
        // 1), its image maybe larger than the picture.
        edit("uniform mediump sampler2D InputDepth;", "uniform highp sampler2D InputDepth;");
        edit("textureGather(InputDepth,", "depths(", 4);
        edit("vec2 decodeVelocityFromTexture(",
             "layout(push_constant) uniform Ours { vec2 depth_scale; } ours;\n"
             "vec4 depths(vec2 at, int part) { return textureGather(InputDepth, at * ours.depth_scale, 0); }\n"
             "vec2 decodeVelocityFromTexture(");
        // Every pixel's vector is in the map, in render pixels: as Qualcomm's
        // (this place minus the last, the picture 2 wide).
        edit("if (EncodedVelocity.x > 0.0)", "if (true)");
        edit("motion = decodeVelocityFromTexture(EncodedVelocity.xy);", "motion = EncodedVelocity.xy * (-2.0 * params.renderSizeRcp);");
        if (options.dilate) {
            // (The gathers' rows go down the picture from the row above the pixel: x left below, y right
            // below, z right above, w left above; the pixel itself is the first's y.)
            edit("vec4 EncodedVelocity = texelFetch(InputVelocity, ivec2(InputPos), 0);",
                 "ivec2 nearest = ivec2(0); float n = btmLeft.y;\n"
                 "    if (btmLeft.x < n) n = btmLeft.x, nearest = ivec2(-1, 0);\n"
                 "    if (btmLeft.z < n) n = btmLeft.z, nearest = ivec2(0, -1);\n"
                 "    if (btmLeft.w < n) n = btmLeft.w, nearest = ivec2(-1, -1);\n"
                 "    if (btmRight.x < n) n = btmRight.x, nearest = ivec2(1, 0);\n"
                 "    if (btmRight.w < n) n = btmRight.w, nearest = ivec2(1, -1);\n"
                 "    if (topLeft.z < n) n = topLeft.z, nearest = ivec2(0, 1);\n"
                 "    if (topLeft.w < n) n = topLeft.w, nearest = ivec2(-1, 1);\n"
                 "    if (topRight.w < n) n = topRight.w, nearest = ivec2(1, 1);\n"
                 "    vec4 EncodedVelocity = texelFetch(InputVelocity, clamp(ivec2(InputPos) + nearest, ivec2(0), "
                 "ivec2(params.renderSize) - 1), 0);");
        }
    } else {
        edit("uniform readonly Params", "uniform Params");
        // The output twice: into the TV image and for the next frame.
        edit("layout(location = 0) out mediump vec4 Output;",
             "layout(location = 0) out mediump vec4 Output;\nlayout(location = 1) out mediump vec4 History;");
        edit("Output = vec4(Upsampledcw.xyz, 0.0);", "Output = vec4(Upsampledcw.xyz, 1.0);\n    History = Output;");
        // (No pixels from outside the picture.)
        edit("texelFetch(InputColor, ", "colours(", 9);
        edit("void main()",
             "vec4 colours(highp ivec2 at, int level) {\n"
             "    return texelFetch(InputColor, clamp(at, ivec2(0), ivec2(params.renderSize) - 1), 0);\n}\nvoid main()");
        if (!options.half) {
            edit("precision mediump float;", "precision highp float;");
            edit("uniform mediump sampler2D", "uniform highp sampler2D", 3);
        }
    }
    return why.empty() ? text : std::string();
}

std::vector<uint32_t> fragment_code(Pass pass, const Options& options, std::string& why) {
    const std::string source = fragment_source(pass, options, why);
    if (source.empty()) return {};
    const shaderc_compiler_t compiler = shaderc_compiler_initialize();
    const shaderc_compile_options_t settings = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(settings, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
    shaderc_compile_options_set_optimization_level(settings, shaderc_optimization_level_performance);
    const shaderc_compilation_result_t result = shaderc_compile_into_spv(
        compiler, source.data(), source.size(), shaderc_fragment_shader, "snapdragon_gsr2", "main", settings);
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

} // namespace cafe::gpu::vk::gsr2
