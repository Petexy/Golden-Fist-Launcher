// The built-in FSR 3.1's shader blobs, made at run time: AMD's Vulkan backend (ffx_vk.cpp) asks for each pass's
// SPIR-V and its bindings through ffxGetPermutationBlobByIndex; AMD's SDK answers from tables its Windows-only
// shader compiler generated. Here the pass's GLSL (built into the program: ttt2_fsr3_shaders) is compiled with
// shaderc, which the game links anyway, with the defines AMD's build gives that permutation
// (CMakeCompileFSR3UpscalerShaders.txt, CMakeShadersFSR3Upscaler.txt), and its bindings are read from the SPIR-V
// (spirv_reflect.cpp). Each result is kept in memory for the program's life and on disk for the next start.
#include "shader_blobs.h"

#include "spirv_reflect.h"

#include <FidelityFX/host/ffx_frameinterpolation.h>
#include <FidelityFX/host/ffx_fsr3upscaler.h>
#include <FidelityFX/host/ffx_opticalflow.h>
#include <ffx_shader_blobs.h>
#include <frameinterpolation/ffx_frameinterpolation_private.h>
#include <fsr3upscaler/ffx_fsr3upscaler_private.h>
#include <opticalflow/ffx_opticalflow_private.h>
#include <shaderc/shaderc.h>
#include <ttt2_fsr3_shaders.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>

namespace cafe::gpu::vk::fsr3 {
namespace {

// Bumped when what is compiled changes in a way the sources and defines do not show (shaderc's options).
constexpr const char* kCompileVersion = "ttt2-fsr3-blobs 2: vulkan1.2, size, names of an unoptimised build";

constexpr const char* kShaderDirectory = "src/backends/vk/shaders/";
constexpr const char* kIncludeDirectories[] = {"include/FidelityFX/gpu/", "include/FidelityFX/gpu/fsr3upscaler/",
                                               "include/FidelityFX/gpu/frameinterpolation/",
                                               "include/FidelityFX/gpu/opticalflow/"};

// Which passes have a half-precision build: on Vulkan the SDK's table (blob_accessors/
// ffx_fsr3upscaler_shaderblobs.cpp) gives one to these four only, and none to frame generation's (its optical flow
// and its interpolation, two effects).
struct Pass {
    uint32_t effect;
    uint32_t id;
    const char* file;
    bool half;
};
constexpr Pass kPasses[] = {
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_PREPARE_INPUTS,
     "fsr3upscaler/ffx_fsr3upscaler_prepare_inputs_pass.glsl", false},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_LUMA_PYRAMID,
     "fsr3upscaler/ffx_fsr3upscaler_luma_pyramid_pass.glsl", false},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_SHADING_CHANGE_PYRAMID,
     "fsr3upscaler/ffx_fsr3upscaler_shading_change_pyramid_pass.glsl", false},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_SHADING_CHANGE,
     "fsr3upscaler/ffx_fsr3upscaler_shading_change_pass.glsl", true},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_PREPARE_REACTIVITY,
     "fsr3upscaler/ffx_fsr3upscaler_prepare_reactivity_pass.glsl", true},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_LUMA_INSTABILITY,
     "fsr3upscaler/ffx_fsr3upscaler_luma_instability_pass.glsl", false},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_ACCUMULATE,
     "fsr3upscaler/ffx_fsr3upscaler_accumulate_pass.glsl", true},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_ACCUMULATE_SHARPEN,
     "fsr3upscaler/ffx_fsr3upscaler_accumulate_pass.glsl", true},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_RCAS,
     "fsr3upscaler/ffx_fsr3upscaler_rcas_pass.glsl", false},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_DEBUG_VIEW,
     "fsr3upscaler/ffx_fsr3upscaler_debug_view_pass.glsl", false},
    {FFX_EFFECT_FSR3UPSCALER, FFX_FSR3UPSCALER_PASS_GENERATE_REACTIVE,
     "fsr3upscaler/ffx_fsr3upscaler_autogen_reactive_pass.glsl", true},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_RECONSTRUCT_AND_DILATE,
     "frameinterpolation/ffx_frameinterpolation_reconstruct_and_dilate_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_SETUP,
     "frameinterpolation/ffx_frameinterpolation_setup_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_RECONSTRUCT_PREV_DEPTH,
     "frameinterpolation/ffx_frameinterpolation_reconstruct_previous_depth_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_GAME_MOTION_VECTOR_FIELD,
     "frameinterpolation/ffx_frameinterpolation_game_motion_vector_field_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_OPTICAL_FLOW_VECTOR_FIELD,
     "frameinterpolation/ffx_frameinterpolation_optical_flow_vector_field_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_DISOCCLUSION_MASK,
     "frameinterpolation/ffx_frameinterpolation_disocclusion_mask_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_INTERPOLATION,
     "frameinterpolation/ffx_frameinterpolation_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_INPAINTING_PYRAMID,
     "frameinterpolation/ffx_frameinterpolation_compute_inpainting_pyramid_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_INPAINTING,
     "frameinterpolation/ffx_frameinterpolation_inpainting_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_GAME_VECTOR_FIELD_INPAINTING_PYRAMID,
     "frameinterpolation/ffx_frameinterpolation_compute_game_vector_field_inpainting_pyramid_pass.glsl", false},
    {FFX_EFFECT_FRAMEINTERPOLATION, FFX_FRAMEINTERPOLATION_PASS_DEBUG_VIEW,
     "frameinterpolation/ffx_frameinterpolation_debug_view_pass.glsl", false},
    {FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_PREPARE_LUMA,
     "opticalflow/ffx_opticalflow_prepare_luma_pass.glsl", false},
    {FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_GENERATE_OPTICAL_FLOW_INPUT_PYRAMID,
     "opticalflow/ffx_opticalflow_compute_luminance_pyramid_pass.glsl", false},
    {FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_GENERATE_SCD_HISTOGRAM,
     "opticalflow/ffx_opticalflow_generate_scd_histogram_pass.glsl", false},
    {FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_COMPUTE_SCD_DIVERGENCE,
     "opticalflow/ffx_opticalflow_compute_scd_divergence_pass.glsl", false},
    {FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_COMPUTE_OPTICAL_FLOW_ADVANCED_V5,
     "opticalflow/ffx_opticalflow_compute_optical_flow_advanced_pass_v5.glsl", false},
    {FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_FILTER_OPTICAL_FLOW_V5,
     "opticalflow/ffx_opticalflow_filter_optical_flow_pass_v5.glsl", false},
    {FFX_EFFECT_OPTICALFLOW, FFX_OPTICALFLOW_PASS_SCALE_OPTICAL_FLOW_ADVANCED_V5,
     "opticalflow/ffx_opticalflow_scale_optical_flow_advanced_pass_v5.glsl", false},
};

// A compiled permutation and its bindings in the form FfxShaderBlob points at.
struct Blob {
    std::vector<uint32_t> spirv;
    std::string error;
    SpirvReflection reflection;
    struct List {
        std::vector<const char*> names;
        std::vector<uint32_t> bindings, counts, spaces;
        void fill(const std::vector<SpirvBinding>& from) {
            for (const SpirvBinding& b : from) {
                names.push_back(b.name.c_str());
                bindings.push_back(b.binding);
                counts.push_back(b.count);
                spaces.push_back(b.set);
            }
        }
        uint32_t size() const { return static_cast<uint32_t>(names.size()); }
    };
    List cb, srv_texture, uav_texture, srv_buffer, uav_buffer, sampler;
};

struct State {
    std::mutex mutex;
    DeviceFeatures features;
    bool cache_set = false;
    std::filesystem::path cache;
    std::map<std::string, std::unique_ptr<Blob>> blobs;  // by file and defines
    shaderc_compiler_t compiler = nullptr;
    BlobStats stats;
};
State& state() {
    static State s;
    return s;
}

std::filesystem::path default_cache_directory() {
#ifdef _WIN32
    if (const wchar_t* x = _wgetenv(L"LOCALAPPDATA"); x && *x) return std::filesystem::path(x) / L"TTT2Ultimate/cache/fsr";
    return {};
#else
    std::filesystem::path d;
    if (const char* x = std::getenv("XDG_CACHE_HOME"); x && *x) d = x;
    else if (const char* h = std::getenv("HOME"); h && *h) d = std::filesystem::path(h) / ".cache";
    else return {};
    return d / "ttt2/fsr";
#endif
}

uint64_t fnv1a(uint64_t h, const void* data, size_t size) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}
constexpr uint64_t kFnvBasis = 0xcbf29ce484222325ull;

// Every embedded source file, so that a change of any of them makes new cache names.
uint64_t sources_fingerprint() {
    static const uint64_t value = [] {
        uint64_t h = fnv1a(kFnvBasis, kCompileVersion, std::strlen(kCompileVersion));
        for (size_t i = 0; i < ttt2_fsr3_shaders::kCount; ++i) {
            const ttt2_fsr3_shaders::File* f = ttt2_fsr3_shaders::kFiles[i];
            h = fnv1a(h, f->path, std::strlen(f->path) + 1);
            h = fnv1a(h, f->data, f->size);
        }
        return h;
    }();
    return value;
}

// "a/b/../c" -> "a/c"
std::string normalize(const std::string& path) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        const std::string part = path.substr(start, end - start);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        start = end + 1;
    }
    std::string out;
    for (const std::string& part : parts) out += (out.empty() ? "" : "/") + part;
    return out;
}

// #include from the embedded files: beside the including file first ("..."), then the include directories.
struct Include {
    std::string name, text;
    shaderc_include_result result{};
};
shaderc_include_result* resolve_include(void*, const char* requested, int type, const char* requesting, size_t) {
    auto* include = new Include;
    std::vector<std::string> candidates;
    if (type == shaderc_include_type_relative) {
        const std::string from = requesting ? requesting : "";
        const size_t slash = from.rfind('/');
        candidates.push_back(normalize((slash == std::string::npos ? std::string() : from.substr(0, slash + 1)) + requested));
    }
    for (const char* directory : kIncludeDirectories) candidates.push_back(normalize(std::string(directory) + requested));
    for (const std::string& candidate : candidates)
        if (const ttt2_fsr3_shaders::File* f = ttt2_fsr3_shaders::find(candidate)) {
            include->name = candidate;
            include->text.assign(reinterpret_cast<const char*>(f->data), f->size);
            break;
        }
    if (include->name.empty()) include->text = std::string("not built in: ") + requested;
    include->result.source_name = include->name.c_str();
    include->result.source_name_length = include->name.size();
    include->result.content = include->text.c_str();
    include->result.content_length = include->text.size();
    include->result.user_data = include;
    return &include->result;
}
void release_include(void*, shaderc_include_result* result) {
    delete static_cast<Include*>(result->user_data);
}

const Pass* find_pass(uint32_t effect, uint32_t pass) {
    for (const Pass& p : kPasses)
        if (p.effect == effect && p.id == pass) return &p;
    return nullptr;
}

std::vector<std::pair<std::string, std::string>> define_list(const std::string& defines) {
    std::vector<std::pair<std::string, std::string>> out;
    size_t start = 0;
    while (start < defines.size()) {
        size_t end = defines.find('\n', start);
        if (end == std::string::npos) end = defines.size();
        const std::string line = defines.substr(start, end - start);
        const size_t eq = line.find('=');
        out.emplace_back(line.substr(0, eq), eq == std::string::npos ? std::string() : line.substr(eq + 1));
        start = end + 1;
    }
    return out;
}

std::vector<uint32_t> compile(State& s, const Permutation& p, shaderc_optimization_level level, std::string& why) {
    if (s.compiler == nullptr) s.compiler = shaderc_compiler_initialize();
    if (s.compiler == nullptr) {
        why = "shaderc cannot start";
        return {};
    }
    const std::string path = std::string(kShaderDirectory) + p.file;
    const ttt2_fsr3_shaders::File* source = ttt2_fsr3_shaders::find(path);
    if (source == nullptr) {
        why = "not built in: " + path;
        return {};
    }
    shaderc_compile_options_t options = shaderc_compile_options_initialize();
    shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_2);
    shaderc_compile_options_set_optimization_level(options, level);
    shaderc_compile_options_set_include_callbacks(options, resolve_include, release_include, nullptr);
    for (const auto& [name, value] : define_list(p.defines))
        shaderc_compile_options_add_macro_definition(options, name.data(), name.size(), value.data(), value.size());
    const auto start = std::chrono::steady_clock::now();
    shaderc_compilation_result_t result =
        shaderc_compile_into_spv(s.compiler, reinterpret_cast<const char*>(source->data), source->size,
                                 shaderc_compute_shader, path.c_str(), "main", options);
    shaderc_compile_options_release(options);
    std::vector<uint32_t> code;
    if (shaderc_result_get_compilation_status(result) == shaderc_compilation_status_success) {
        const auto* bytes = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        code.assign(bytes, bytes + shaderc_result_get_length(result) / 4);
    } else {
        why = shaderc_result_get_error_message(result);
    }
    shaderc_result_release(result);
    s.stats.compile_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return code;
}

std::filesystem::path cache_file(const State& s, const Permutation& p) {
    if (s.cache.empty()) return {};
    uint64_t h = sources_fingerprint();
    h = fnv1a(h, p.file, std::strlen(p.file) + 1);
    h = fnv1a(h, p.defines.data(), p.defines.size());
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.spv", static_cast<unsigned long long>(h));
    return s.cache / name;
}

std::vector<uint32_t> load(const std::filesystem::path& path) {
    std::vector<uint32_t> code;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return code;
    const std::streamsize size = in.tellg();
    if (size < 20 || size % 4) return code;
    code.resize(static_cast<size_t>(size) / 4);
    in.seekg(0);
    in.read(reinterpret_cast<char*>(code.data()), size);
    if (!in || code[0] != 0x07230203u) code.clear();
    return code;
}

void store(const std::filesystem::path& path, const std::vector<uint32_t>& code) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(code.data()), static_cast<std::streamsize>(code.size() * 4));
        if (!out) return;
    }
    std::filesystem::rename(temporary, path, ec);
    if (ec) std::filesystem::remove(temporary, ec);
}

// The blob of a permutation, made once (the caller holds the mutex).
Blob& blob_for(State& s, uint32_t effect, uint32_t pass, uint32_t options) {
    if (!s.cache_set) {
        s.cache = default_cache_directory();
        s.cache_set = true;
    }
    Permutation p;
    const bool known = permutation(effect, pass, options, p);
    const std::string key = known ? std::string(p.file) + "\n" + p.defines : "unknown pass " + std::to_string(effect) + "/" + std::to_string(pass);
    std::unique_ptr<Blob>& slot = s.blobs[key];
    if (slot) {
        s.stats.from_memory++;
        return *slot;
    }
    slot = std::make_unique<Blob>();
    Blob& b = *slot;
    if (!known) {
        b.error = "FSR 3.1 has no pass " + std::to_string(pass) + " of effect " + std::to_string(effect);
        return b;
    }
    const std::filesystem::path file = cache_file(s, p);
    std::string why;
    if (!file.empty()) {
        b.spirv = load(file);
        if (!b.spirv.empty() && reflect_spirv(b.spirv.data(), b.spirv.size(), b.reflection, why) &&
            b.reflection.entry_point == "main") {
            s.stats.from_disk++;
        } else {
            b.spirv.clear();
        }
    }
    if (b.spirv.empty()) {
        // Optimised for size as AMD builds them (which also drops what the pass does not use), with the names of
        // its descriptors from a build without optimisation, which keeps them: AMD's backend binds by name.
        s.stats.compiled++;
        b.spirv = compile(s, p, shaderc_optimization_level_size, why);
        if (!b.spirv.empty()) {
            const std::vector<uint32_t> named = compile(s, p, shaderc_optimization_level_zero, why);
            SpirvReflection names;
            if (named.empty() || !reflect_spirv(named.data(), named.size(), names, why) ||
                !name_descriptors(b.spirv, names, why))
                b.spirv.clear();
        }
        if (b.spirv.empty() || !reflect_spirv(b.spirv.data(), b.spirv.size(), b.reflection, why)) {
            b.spirv.clear();
            b.error = std::string(p.file) + ": " + why;
            std::fprintf(stderr, "ttt2: upscale: FSR 3.1 shader %s does not compile: %s\n", p.file, why.c_str());
            return b;
        }
        if (!file.empty()) store(file, b.spirv);
    }
    b.cb.fill(b.reflection.constant_buffers);
    b.srv_texture.fill(b.reflection.sampled_textures);
    b.uav_texture.fill(b.reflection.storage_textures);
    b.srv_buffer.fill(b.reflection.read_buffers);
    b.uav_buffer.fill(b.reflection.storage_buffers);
    b.sampler.fill(b.reflection.samplers);
    return b;
}

} // namespace

void set_device_features(const DeviceFeatures& features) {
    State& s = state();
    std::lock_guard lock(s.mutex);
    s.features = features;
}

DeviceFeatures device_features() {
    State& s = state();
    std::lock_guard lock(s.mutex);
    return s.features;
}

void set_cache_directory(const std::filesystem::path& directory) {
    State& s = state();
    std::lock_guard lock(s.mutex);
    s.cache = directory;
    s.cache_set = true;
}

std::filesystem::path cache_directory() {
    State& s = state();
    std::lock_guard lock(s.mutex);
    if (!s.cache_set) {
        s.cache = default_cache_directory();
        s.cache_set = true;
    }
    return s.cache;
}

bool permutation(uint32_t effect, uint32_t pass, uint32_t options, Permutation& out) {
    const Pass* p = find_pass(effect, pass);
    if (p == nullptr) return false;
    const DeviceFeatures features = state().features;  // (read without the lock: two bools, set before use)
    auto bit = [&](uint32_t flag) { return (options & flag) ? "1" : "0"; };
    out.file = p->file;
    if (effect != FFX_EFFECT_FSR3UPSCALER) {
        // Frame generation (CMakeCompileFrameinterpolationShaders.txt, CMakeCompileOpticalflowShaders.txt).
        out.half = false;
        out.defines = "FFX_GPU=1\nFFX_GLSL=1\nFFX_HALF=0\n";
        if (effect == FFX_EFFECT_OPTICALFLOW) {
            out.wave64 = (options & OPTICALFLOW_SHADER_PERMUTATION_FORCE_WAVE64) && features.wave64;
            out.defines += "FFX_OPTICALFLOW_OPTION_HDR_COLOR_INPUT=0";
        } else {
            out.wave64 = (options & FRAMEINTERPOLATION_SHADER_PERMUTATION_FORCE_WAVE64) && features.wave64;
            out.defines += std::string("FFX_FRAMEINTERPOLATION_OPTION_LOW_RES_MOTION_VECTORS=") +
                           bit(FRAMEINTERPOLATION_SHADER_PERMUTATION_LOW_RES_MOTION_VECTORS) + "\n" +
                           "FFX_FRAMEINTERPOLATION_OPTION_JITTER_MOTION_VECTORS=" +
                           bit(FRAMEINTERPOLATION_SHADER_PERMUTATION_JITTER_MOTION_VECTORS) + "\n" +
                           "FFX_FRAMEINTERPOLATION_OPTION_INVERTED_DEPTH=" +
                           bit(FRAMEINTERPOLATION_SHADER_PERMUTATION_DEPTH_INVERTED);
        }
        return true;
    }
    out.half = p->half && (options & FSR3UPSCALER_SHADER_PERMUTATION_ALLOW_FP16) && features.fp16;
    out.wave64 = (options & FSR3UPSCALER_SHADER_PERMUTATION_FORCE_WAVE64) && features.wave64;
    out.defines = std::string("FFX_GPU=1\nFFX_GLSL=1\n") + "FFX_HALF=" + (out.half ? "1" : "0") + "\n" +
                  "FFX_FSR3UPSCALER_OPTION_UPSAMPLE_SAMPLERS_USE_DATA_HALF=0\n"
                  "FFX_FSR3UPSCALER_OPTION_ACCUMULATE_SAMPLERS_USE_DATA_HALF=0\n"
                  "FFX_FSR3UPSCALER_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF=1\n"
                  "FFX_FSR3UPSCALER_OPTION_POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF=0\n"
                  "FFX_FSR3UPSCALER_OPTION_UPSAMPLE_USE_LANCZOS_TYPE=2\n" +
                  "FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE=" +
                  bit(FSR3UPSCALER_SHADER_PERMUTATION_USE_LANCZOS_TYPE) + "\n" +
                  "FFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT=" + bit(FSR3UPSCALER_SHADER_PERMUTATION_HDR_COLOR_INPUT) +
                  "\n" + "FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS=" +
                  bit(FSR3UPSCALER_SHADER_PERMUTATION_LOW_RES_MOTION_VECTORS) + "\n" +
                  "FFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS=" +
                  bit(FSR3UPSCALER_SHADER_PERMUTATION_JITTER_MOTION_VECTORS) + "\n" +
                  "FFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH=" + bit(FSR3UPSCALER_SHADER_PERMUTATION_DEPTH_INVERTED) +
                  "\n" + "FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING=" +
                  bit(FSR3UPSCALER_SHADER_PERMUTATION_ENABLE_SHARPENING);
    return true;
}

const std::vector<uint32_t>& spirv(uint32_t effect, uint32_t pass, uint32_t options, std::string* why) {
    State& s = state();
    std::lock_guard lock(s.mutex);
    Blob& b = blob_for(s, effect, pass, options);
    if (why) *why = b.error;
    return b.spirv;
}

BlobStats blob_stats() {
    State& s = state();
    std::lock_guard lock(s.mutex);
    return s.stats;
}

} // namespace cafe::gpu::vk::fsr3

using namespace cafe::gpu::vk::fsr3;

// AMD's Vulkan backend asks here for the shader of each pipeline it makes (ffx_shader_blobs.h).
FfxErrorCode ffxGetPermutationBlobByIndex(FfxEffect effectId, FfxPass passId, FfxBindStage, uint32_t permutationOptions,
                                          FfxShaderBlob* outBlob) {
    std::memset(static_cast<void*>(outBlob), 0, sizeof(FfxShaderBlob));
    if (find_pass(effectId, passId) == nullptr) return FFX_ERROR_INVALID_ARGUMENT;
    State& s = state();
    std::lock_guard lock(s.mutex);
    const Blob& b = blob_for(s, effectId, passId, permutationOptions);
    if (b.spirv.empty()) return FFX_ERROR_BACKEND_API_ERROR;
    const FfxShaderBlob blob = {
        reinterpret_cast<const uint8_t*>(b.spirv.data()),
        static_cast<uint32_t>(b.spirv.size() * 4),
        b.cb.size(),
        b.srv_texture.size(),
        b.uav_texture.size(),
        b.srv_buffer.size(),
        b.uav_buffer.size(),
        b.sampler.size(),
        0,
        const_cast<const char**>(b.cb.names.data()), b.cb.bindings.data(), b.cb.counts.data(), b.cb.spaces.data(),
        const_cast<const char**>(b.srv_texture.names.data()), b.srv_texture.bindings.data(),
        b.srv_texture.counts.data(), b.srv_texture.spaces.data(),
        const_cast<const char**>(b.uav_texture.names.data()), b.uav_texture.bindings.data(),
        b.uav_texture.counts.data(), b.uav_texture.spaces.data(),
        const_cast<const char**>(b.srv_buffer.names.data()), b.srv_buffer.bindings.data(),
        b.srv_buffer.counts.data(), b.srv_buffer.spaces.data(),
        const_cast<const char**>(b.uav_buffer.names.data()), b.uav_buffer.bindings.data(),
        b.uav_buffer.counts.data(), b.uav_buffer.spaces.data(),
        const_cast<const char**>(b.sampler.names.data()), b.sampler.bindings.data(), b.sampler.counts.data(),
        b.sampler.spaces.data(),
        nullptr, nullptr, nullptr, nullptr,
    };
    std::memcpy(static_cast<void*>(outBlob), &blob, sizeof blob);
    return FFX_OK;
}

FfxErrorCode ffxIsWave64(FfxEffect effectId, uint32_t permutationOptions, bool& isWave64) {
    uint32_t flag = 0;
    if (effectId == FFX_EFFECT_FSR3UPSCALER) flag = FSR3UPSCALER_SHADER_PERMUTATION_FORCE_WAVE64;
    if (effectId == FFX_EFFECT_FRAMEINTERPOLATION) flag = FRAMEINTERPOLATION_SHADER_PERMUTATION_FORCE_WAVE64;
    if (effectId == FFX_EFFECT_OPTICALFLOW) flag = OPTICALFLOW_SHADER_PERMUTATION_FORCE_WAVE64;
    isWave64 = (permutationOptions & flag) != 0 && device_features().wave64;
    return FFX_OK;
}
