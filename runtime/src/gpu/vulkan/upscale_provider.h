#pragma once
// Who upscales: the game talks to every FSR implementation only through AMD's public FFX API (FidelityFX SDK 2.4.0's
// headers, runtime/third_party/fidelityfx-api-2.4.0): ffxCreateContext, ffxDestroyContext, ffxConfigure, ffxQuery
// and ffxDispatch, with the Vulkan backend's ffxCreateBackendVKDesc and the structures of ffx_upscale.h. These five
// come from one implementation:
//
// - load_builtin: FSR 3.1 built into the program (AMD's FidelityFX SDK 1.1.4, MIT, runtime/third_party/
//   fidelityfx-sdk-1.1.4, gpu/vulkan/fsr3/), on every desktop platform; its shaders are compiled on first use and
//   kept in the cache folder (gpu/vulkan/fsr3/shader_blobs.h).
// - load_amd: AMD's signed amd_fidelityfx_loader_vk.dll with amd_fidelityfx_upscaler_vk.dll (FSR 4 on the GPUs AMD
//   offers it for, FSR 3.1 on others); the launcher downloads them. Both files must be exactly AMD's of SDK 2.4.0
//   (sizes and SHA-256 below), checked before anything of them is loaded. Windows loads them itself; x86-64 Linux
//   through ffx-vk-linux (github.com/DuIslingr/ffx-vk-linux, MIT, not part of this program), a library that runs
//   AMD's Windows DLLs in a Linux process with AMD's FFX API: the launcher's Get FSR 4 builds it on the player's PC
//   and records its SHA-256 in bridge.ini beside it (tools/characters/ttt2char/fsr4.py), checked before it loads.
#include <cstdint>
#include <filesystem>
#include <string>

// AMD's ffx_api.h marks its declarations __declspec(dllexport), which only Windows compilers know.
#if !defined(_WIN32) && !defined(__declspec)
#define __declspec(x)
#define TTT2_UPSCALE_PROVIDER_DECLSPEC
#endif
#include <ffx_api.h>
#include <ffx_framegeneration.h>
#include <ffx_upscale.h>
#include <vk/ffx_api_vk.h>
#ifdef TTT2_UPSCALE_PROVIDER_DECLSPEC
#undef __declspec
#undef TTT2_UPSCALE_PROVIDER_DECLSPEC
#endif

namespace cafe::gpu::vk::upscale {

struct Api {                     // AMD's five entry points, from one implementation
    PfnFfxCreateContext create = nullptr;
    PfnFfxDestroyContext destroy = nullptr;
    PfnFfxConfigure configure = nullptr;
    PfnFfxQuery query = nullptr;
    PfnFfxDispatch dispatch = nullptr;
    std::string source;          // "built-in FSR 3.1.4", "AMD amd_fidelityfx_loader_vk.dll (<dir>)", ...
};

bool load_builtin(Api& api);                                   // our compiled FSR 3.1 (every desktop platform)
bool load_amd(Api& api, std::string& why);                     // AMD's DLLs (Linux: via ffx-vk-linux); false + why

// Where AMD's DLLs are looked for: env TTT2_FSR4_DIR, else <data dir>/fsr4 (Windows:
// %LOCALAPPDATA%\TTT2Ultimate\fsr4; Linux: $XDG_DATA_HOME/ttt2/fsr4, with ffx-vk-linux and bridge.ini: the launcher
// puts them there). Empty where there is no such folder.
std::filesystem::path amd_directory();
// Whether they are there (not whether they are whole: load_amd); kNone: this build takes none.
enum class AmdFiles { kNone, kMissing, kThere };
AmdFiles amd_files();

// AMD's two files of FidelityFX SDK 2.4.0 (Kits/FidelityFX/signedbin at tag v2.4.0), the only ones load_amd takes.
struct AmdFile {
    const char* name;
    uint64_t size;
    const char* sha256;
};
inline constexpr AmdFile kAmdLoader = {"amd_fidelityfx_loader_vk.dll", 39184,
                                       "38a56a01fb3565c0757d9f5c1e4e69de4b65e5f2e5769b323b200dc1f142bab9"};
inline constexpr AmdFile kAmdUpscaler = {"amd_fidelityfx_upscaler_vk.dll", 36135696,
                                         "4a7e895af6e0b615d40a84d59eb8c2b1054ad91cdd0c739567940270d51bdab7"};

// For the built-in FSR 3.1: what the VkDevice given to ffxCreateContext has enabled. It picks its shaders by what
// the GPU supports, which may be more than the game enabled, so it is told: fp16 = shaderFloat16 and
// shaderInt16 (half-precision shaders), wave64 = subgroupSizeControl (64-wide pipelines where FSR asks). Both off
// until set; set them before creating a context. AMD's DLLs ignore this.
void set_builtin_features(bool fp16, bool wave64);

// For AMD's DLLs on Linux: whether the device has VK_EXT_cooperative_matrix_maintenance1's cooperativeMatrixConversions
// enabled. ffx-vk-linux then rewrites FSR 4's FP8 shaders to that form (RADV has no other); set it before load_amd.
// Elsewhere it does nothing.
void set_amd_features(bool coopmat_conversions);

} // namespace cafe::gpu::vk::upscale
