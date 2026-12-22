// The built-in FSR 3.1's shaders without a GPU (runtime/src/gpu/vulkan/fsr3/shader_blobs.cpp): every permutation
// the game can ask for compiles with shaderc and reads back as AMD's Vulkan backend needs it (bindings by name,
// half precision only when asked and allowed), frame generation's passes too, and the disk cache gives the same SPIR-V on the next start.
//
//   fsr3_shader_test <cache dir> fresh    empties the folder, compiles everything (and stores it)
//   fsr3_shader_test <cache dir> cached   everything from the folder, nothing compiled
#include "gpu/vulkan/fsr3/shader_blobs.h"
#include "gpu/vulkan/fsr3/spirv_reflect.h"

#include <FidelityFX/host/ffx_frameinterpolation.h>
#include <FidelityFX/host/ffx_fsr3upscaler.h>
#include <FidelityFX/host/ffx_opticalflow.h>
#include <ffx_shader_blobs.h>
#include <frameinterpolation/ffx_frameinterpolation_private.h>
#include <fsr3upscaler/ffx_fsr3upscaler_private.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace cafe::gpu::vk::fsr3;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        failures++;
    }
}

bool starts_with(const char* s, const char* prefix) {
    return s != nullptr && std::strncmp(s, prefix, std::strlen(prefix)) == 0;
}

bool has(const std::vector<uint32_t>& list, uint32_t value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

// Group operations (OpGroupNonUniform..., the quad swaps) on anything but 32-bit numbers: these need the device's
// shaderSubgroupExtendedTypes (VUID-RuntimeSpirv-None-06275), which the game does not enable.
bool small_group_operation(const std::vector<uint32_t>& code) {
    std::vector<uint32_t> width(code.size() > 3 ? code[3] : 0); // by id: the numbers' bits (0: not numbers)
    for (size_t at = 5; at < code.size();) {
        const uint32_t op = code[at] & 0xFFFF, words = code[at] >> 16;
        if (words == 0 || at + words > code.size()) return true; // (not readable)
        if ((op == 21 || op == 22) && words >= 3) width[code[at + 1]] = code[at + 2];      // OpTypeInt, OpTypeFloat
        else if (op == 23 && words >= 4) width[code[at + 1]] = width[code[at + 2]];        // OpTypeVector
        else if (op >= 333 && op <= 366 && words >= 3 && width[code[at + 1]] != 0 && width[code[at + 1]] != 32) return true;
        at += words;
    }
    return false;
}

struct PassInfo {
    FfxFsr3UpscalerPass pass;
    const char* name;
    bool half;  // has a half-precision build on Vulkan
};
constexpr PassInfo kPasses[] = {
    {FFX_FSR3UPSCALER_PASS_PREPARE_INPUTS, "prepare inputs", false},
    {FFX_FSR3UPSCALER_PASS_LUMA_PYRAMID, "luma pyramid", false},
    {FFX_FSR3UPSCALER_PASS_SHADING_CHANGE_PYRAMID, "shading change pyramid", false},
    {FFX_FSR3UPSCALER_PASS_SHADING_CHANGE, "shading change", true},
    {FFX_FSR3UPSCALER_PASS_PREPARE_REACTIVITY, "prepare reactivity", true},
    {FFX_FSR3UPSCALER_PASS_LUMA_INSTABILITY, "luma instability", false},
    {FFX_FSR3UPSCALER_PASS_ACCUMULATE, "accumulate", true},
    {FFX_FSR3UPSCALER_PASS_ACCUMULATE_SHARPEN, "accumulate + sharpen", true},
    {FFX_FSR3UPSCALER_PASS_RCAS, "rcas", false},
    {FFX_FSR3UPSCALER_PASS_DEBUG_VIEW, "debug view", false},
    {FFX_FSR3UPSCALER_PASS_GENERATE_REACTIVE, "generate reactive", true},
};
// (FFX_FSR3UPSCALER_PASS_TCR_AUTOGENERATE, the last before the count, is no longer supported by AMD.)
static_assert(sizeof kPasses / sizeof kPasses[0] == FFX_FSR3UPSCALER_PASS_COUNT - 1);

// The options AMD's host code (ffx_fsr3upscaler.cpp getPipelinePermutationFlags) gives a pass for the game's
// context: motion vectors at render size and without jitter, depth not inverted, LDR colour; the Lanczos table on
// GPUs with 32- and 64-wide waves (AMD's), the formula on others; half precision where the GPU has it.
uint32_t options_for(FfxFsr3UpscalerPass pass, bool lut, bool fp16) {
    uint32_t flags = FSR3UPSCALER_SHADER_PERMUTATION_LOW_RES_MOTION_VECTORS;
    if (pass == FFX_FSR3UPSCALER_PASS_ACCUMULATE_SHARPEN) flags |= FSR3UPSCALER_SHADER_PERMUTATION_ENABLE_SHARPENING;
    if (lut) flags |= FSR3UPSCALER_SHADER_PERMUTATION_USE_LANCZOS_TYPE;
    if (fp16 && pass != FFX_FSR3UPSCALER_PASS_RCAS) flags |= FSR3UPSCALER_SHADER_PERMUTATION_ALLOW_FP16;
    return flags;
}

void check_names(const char* const* names, uint32_t count, const char* prefix, const std::string& where) {
    for (uint32_t i = 0; i < count; ++i)
        check(starts_with(names[i], prefix), where + ": binding " + std::to_string(i) + " is \"" +
                                                 (names[i] ? names[i] : "(null)") + "\", not " + prefix + "...");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3 || (std::strcmp(argv[2], "fresh") != 0 && std::strcmp(argv[2], "cached") != 0)) {
        std::fprintf(stderr, "usage: fsr3_shader_test <cache dir> fresh|cached\n");
        return 2;
    }
    const std::filesystem::path cache = argv[1];
    const bool fresh = std::strcmp(argv[2], "fresh") == 0;
    if (fresh) {
        std::error_code ec;
        std::filesystem::remove_all(cache, ec);
    }
    set_cache_directory(cache);

    unsigned asked = 0;
    std::vector<std::string> distinct;
    for (const bool fp16 : {false, true}) {
        // What the game's VkDevice has: half precision on or off; never wave64 (FSR 3.1.4 does not force it on
        // Vulkan, whose backend reports shader model 5.1).
        set_device_features({fp16, false});
        for (const bool lut : {false, true}) {
            for (const PassInfo& p : kPasses) {
                const uint32_t options = options_for(p.pass, lut, fp16);
                const std::string where = std::string(p.name) + (lut ? ", table" : ", formula") +
                                          (fp16 ? ", fp16" : ", fp32");
                Permutation perm;
                check(permutation(FFX_EFFECT_FSR3UPSCALER, p.pass, options, perm), where + ": no permutation");
                check(perm.half == (fp16 && p.half), where + ": half precision " + (perm.half ? "on" : "off"));
                const std::string key = std::string(perm.file) + "\n" + perm.defines;
                if (std::find(distinct.begin(), distinct.end(), key) == distinct.end()) distinct.push_back(key);

                std::string why;
                const std::vector<uint32_t>& code = spirv(FFX_EFFECT_FSR3UPSCALER, p.pass, options, &why);
                asked++;
                check(!code.empty(), where + ": does not compile: " + why);
                if (code.empty()) continue;

                SpirvReflection r;
                check(reflect_spirv(code.data(), code.size(), r, why), where + ": not readable: " + why);
                check(r.entry_point == "main", where + ": entry point " + r.entry_point);
                check(r.local_size[0] > 0 && r.local_size[1] > 0 && r.local_size[2] > 0, where + ": no local size");
                // Half precision never without fp16; with it, where the pass keeps any after optimisation (the
                // upscaling pass does).
                check(!has(r.capabilities, kSpirvFloat16) || perm.half, where + ": Float16 used without fp16");
                if (perm.half && (p.pass == FFX_FSR3UPSCALER_PASS_ACCUMULATE ||
                                  p.pass == FFX_FSR3UPSCALER_PASS_ACCUMULATE_SHARPEN))
                    check(has(r.capabilities, kSpirvFloat16), where + ": no Float16 with fp16");
                check(!has(r.capabilities, kSpirvInt16) || perm.half, where + ": Int16 used without fp16");
                check(!has(r.capabilities, kSpirvStorageBuffer16BitAccess) &&
                          !has(r.capabilities, kSpirvUniformAndStorageBuffer16BitAccess),
                      where + ": 16-bit buffer access");
                check(!small_group_operation(code), where + ": a group operation on other than 32-bit numbers");

                FfxShaderBlob blob{};
                check(ffxGetPermutationBlobByIndex(FFX_EFFECT_FSR3UPSCALER, p.pass, FFX_BIND_COMPUTE_SHADER_STAGE,
                                                   options, &blob) == FFX_OK,
                      where + ": no blob");
                check(blob.data == reinterpret_cast<const uint8_t*>(code.data()) && blob.size == code.size() * 4,
                      where + ": blob is not the SPIR-V");
                check(blob.cbvCount >= 1, where + ": no constant buffer");
                check(blob.uavTextureCount >= 1, where + ": writes nothing");
                check(blob.srvBufferCount == 0 && blob.uavBufferCount == 0 && blob.rtAccelStructCount == 0,
                      where + ": binds buffers");
                check_names(blob.boundConstantBufferNames, blob.cbvCount, "cb", where);
                check_names(blob.boundSRVTextureNames, blob.srvTextureCount, "r_", where);
                check_names(blob.boundUAVTextureNames, blob.uavTextureCount, "rw_", where);
                check_names(blob.boundSamplerNames, blob.samplerCount, "s_", where);
                // The GLSL callbacks' fixed bindings: samplers at 1000 and 1001 (ffx_fsr3upscaler_callbacks_glsl.h).
                for (uint32_t i = 0; i < blob.samplerCount; ++i)
                    check(blob.boundSamplers[i] == 1000 || blob.boundSamplers[i] == 1001,
                          where + ": sampler at binding " + std::to_string(blob.boundSamplers[i]));
                // The output is written by the upscaling pass, or with sharpening by RCAS after it.
                if (p.pass == FFX_FSR3UPSCALER_PASS_ACCUMULATE || p.pass == FFX_FSR3UPSCALER_PASS_RCAS) {
                    bool output = false;
                    for (uint32_t i = 0; i < blob.uavTextureCount; ++i)
                        output |= std::strcmp(blob.boundUAVTextureNames[i], "rw_upscaled_output") == 0;
                    check(output, where + ": no rw_upscaled_output");
                }
                bool wave64 = true;
                check(ffxIsWave64(FFX_EFFECT_FSR3UPSCALER, options, wave64) == FFX_OK && !wave64,
                      where + ": wave64");
            }
        }
    }
    // Frame generation's: its optical flow and its interpolation, as the game's context asks for them (motion vectors
    // at render size, without jitter, depth not inverted); never in half precision on Vulkan.
    set_device_features({true, false});
    const auto generation = [&](FfxEffect effect, uint32_t count, uint32_t options, const char* name) {
        for (uint32_t pass = 0; pass < count; ++pass) {
            const std::string where = std::string(name) + " pass " + std::to_string(pass);
            Permutation perm;
            check(permutation(effect, pass, options, perm) && !perm.half && !perm.wave64, where + ": no plain permutation");
            distinct.push_back(std::string(perm.file) + "\n" + perm.defines);
            std::string why;
            const std::vector<uint32_t>& code = spirv(effect, pass, options, &why);
            asked++;
            check(!code.empty(), where + ": does not compile: " + why);
            if (code.empty()) continue;
            SpirvReflection r;
            check(reflect_spirv(code.data(), code.size(), r, why), where + ": not readable: " + why);
            check(!has(r.capabilities, kSpirvFloat16) && !has(r.capabilities, kSpirvInt16), where + ": 16-bit numbers");
            FfxShaderBlob blob{};
            check(ffxGetPermutationBlobByIndex(effect, pass, FFX_BIND_COMPUTE_SHADER_STAGE, options, &blob) == FFX_OK,
                  where + ": no blob");
            check(blob.uavTextureCount + blob.uavBufferCount >= 1, where + ": writes nothing");
            check_names(blob.boundConstantBufferNames, blob.cbvCount, "cb", where);
            check_names(blob.boundSRVTextureNames, blob.srvTextureCount, "r_", where);
            check_names(blob.boundUAVTextureNames, blob.uavTextureCount, "rw_", where);
            check_names(blob.boundSRVBufferNames, blob.srvBufferCount, "r_", where);
            check_names(blob.boundUAVBufferNames, blob.uavBufferCount, "rw_", where);
        }
    };
    generation(FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_COUNT, 0, "optical flow");
    generation(FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_COUNT,
               FRAMEINTERPOLATION_SHADER_PERMUTATION_LOW_RES_MOTION_VECTORS, "frame interpolation");
    // Asked for again: from memory.
    set_device_features({true, false});
    std::string why;
    check(!spirv(FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_ACCUMULATE, options_for(FFX_FSR3UPSCALER_PASS_ACCUMULATE, true, true), &why)
               .empty(),
          "accumulate again: " + why);
    // A pass FSR 3.1 does not have.
    FfxShaderBlob none{};
    check(ffxGetPermutationBlobByIndex(FFX_EFFECT_FSR3UPSCALER, 99, FFX_BIND_COMPUTE_SHADER_STAGE, 0, &none) != FFX_OK,
          "pass 99 has a blob");
    check(ffxGetPermutationBlobByIndex(FFX_EFFECT_FSR2, 0, FFX_BIND_COMPUTE_SHADER_STAGE, 0, &none) != FFX_OK,
          "FSR 2 has a blob");

    const BlobStats stats = blob_stats();
    const unsigned made = static_cast<unsigned>(distinct.size());
    unsigned on_disk = 0;
    for (const auto& entry : std::filesystem::directory_iterator(cache))
        on_disk += entry.path().extension() == ".spv";
    std::printf("fsr3_shader_test %s: %u asked, %u permutations: %u compiled (%.0f ms), %u from disk, %u from "
                "memory; %u files in the cache\n",
                argv[2], asked, made, stats.compiled, stats.compile_ms, stats.from_disk, stats.from_memory, on_disk);
    check(on_disk == made, "cache files " + std::to_string(on_disk) + " != " + std::to_string(made));
    if (fresh) {
        check(stats.compiled == made && stats.from_disk == 0, "fresh: not everything compiled once");
    } else {
        check(stats.compiled == 0 && stats.from_disk == made, "cached: not everything from the cache");
    }
    check(stats.from_memory >= asked - made, "asked again but not from memory");
    if (failures) std::fprintf(stderr, "%d failures\n", failures);
    return failures ? 1 : 0;
}
