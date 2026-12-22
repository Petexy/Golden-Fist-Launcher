#pragma once
// The built-in FSR 3.1's shaders, made at run time (shader_blobs.cpp): AMD's GLSL passes of FidelityFX SDK 1.1.4,
// built into the program, compiled with shaderc for each permutation the upscaler asks for and kept on disk. Takes
// the place of the SDK's precompiled blob tables (ffxGetPermutationBlobByIndex, ffxIsWave64).
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cafe::gpu::vk::fsr3 {

// What the VkDevice given to FSR has enabled. The upscaler picks its shaders by what the GPU supports, which can
// be more than the game enabled: half-precision shaders only with fp16 (shaderFloat16 and shaderInt16, set
// before a context is made), wave64 pipelines only with wave64 (subgroupSizeControl). Both off until set.
struct DeviceFeatures {
    bool fp16 = false;
    bool wave64 = false;
};
void set_device_features(const DeviceFeatures& features);
DeviceFeatures device_features();

// Where compiled shaders are kept: $XDG_CACHE_HOME/ttt2/fsr (~/.cache/ttt2/fsr); on Windows
// %LOCALAPPDATA%\TTT2Ultimate\cache\fsr. An empty path keeps them in memory only.
void set_cache_directory(const std::filesystem::path& directory);
std::filesystem::path cache_directory();

// One pass of an effect (FfxEffect: FFX_EFFECT_FSR3UPSCALER with FfxFsr3UpscalerPass; frame generation's
// FFX_EFFECT_OPTICALFLOW and FFX_EFFECT_FRAMEINTERPOLATION with theirs) with its permutation options
// (FSR3UPSCALER_SHADER_PERMUTATION_* and so on), as AMD's code asks for it; the GLSL file and defines it compiles to.
struct Permutation {
    const char* file = nullptr;  // e.g. "fsr3upscaler/ffx_fsr3upscaler_accumulate_pass.glsl"
    std::string defines;         // "NAME=value" lines
    bool half = false;           // FFX_HALF=1
    bool wave64 = false;
};
bool permutation(uint32_t effect, uint32_t pass, uint32_t options, Permutation& out);

// The SPIR-V of a permutation: from memory, the disk cache or compiled now. Empty, with why, when it fails.
const std::vector<uint32_t>& spirv(uint32_t effect, uint32_t pass, uint32_t options, std::string* why = nullptr);

struct BlobStats {
    unsigned compiled = 0;     // compiled with shaderc
    unsigned from_disk = 0;    // read from the cache directory
    unsigned from_memory = 0;  // asked again
    double compile_ms = 0;     // time spent compiling
};
BlobStats blob_stats();

} // namespace cafe::gpu::vk::fsr3
