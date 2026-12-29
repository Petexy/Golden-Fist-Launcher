// The optional neural-rendering stage (nr.h): the plugin's loading, its
// instances, and where the renderer runs it.

#include "gpu/vulkan/nr.h"

#include "gpu/dlss5.h"
#include "gpu/gpu.h"
#include "gpu/vulkan/renderer.h"
#include "host/display_settings.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

// (The network's cards are in x86-64 PCs.)
#if defined(__x86_64__) && defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define TTT2_NR_LOADS 1
#elif defined(__x86_64__) && defined(__linux__) && !defined(__ANDROID__)
#include <dlfcn.h>
#define TTT2_NR_LOADS 1
#endif

namespace cafe::gpu::vk {
namespace nr {
namespace {

using AbiFn = uint32_t (*)();
using SupportedFn = int (*)(VkInstance, VkPhysicalDevice, PFN_vkGetInstanceProcAddr, char*, size_t);
using PatchFn = int (*)(VkInstance, VkPhysicalDevice, PFN_vkGetInstanceProcAddr, VkDeviceCreateInfo*);
using CreateFn = ttt2_nr* (*)(const ttt2_nr_host*, const ttt2_nr_config*, char*, size_t);
using RecordFn = int (*)(ttt2_nr*, VkCommandBuffer, const ttt2_nr_frame*);
using ControlsFn = void (*)(ttt2_nr*, const ttt2_nr_controls*);
using DestroyFn = void (*)(ttt2_nr*);
using UnloadFn = void (*)();

struct Plugin {
    void* library = nullptr;
    AbiFn abi = nullptr;
    SupportedFn supported = nullptr;
    PatchFn patch = nullptr;
    CreateFn create = nullptr;
    RecordFn record = nullptr;
    ControlsFn controls = nullptr;
    DestroyFn destroy = nullptr;
    UnloadFn unload = nullptr;
    bool folder = false; // the player's (display.ini's dlss5), not the tests' (TTT2_NR=1)
    std::string path, root, weights, small, heads_weights, scenery_weights, cache; // UTF-8; `small`: the guard's
    uint32_t rows = 480;  // the picture's network's
    float aspect = 16.0f / 9.0f; // the picture's shape as shown
    float intensity = 1;
    int scenery_style = 2;
    bool patched = false; // the device create info has its additions (and the device was made with them)
};

Plugin& plugin() {
    static Plugin p;
    return p;
}

bool g_for_player = false; // plugin_for_player()
std::string g_last_reason;

void off(const std::string& why) {
    g_last_reason = why;
    std::fprintf(stderr, "ttt2: %s: off: %s\n", plugin().folder ? "dlss5" : "nr", why.c_str());
    dlss5::started(); // (no crash)
}

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr ? std::string(v) : std::string();
}

#if TTT2_NR_LOADS
bool readable(const std::string& path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(dlss5::from_utf8(path), ec);
}

void* open_library(const std::string& path, std::string& why) {
#ifdef _WIN32
    // (Its own folder for what it imports, none of the program's or the system's search path.)
    HMODULE library = LoadLibraryExW(dlss5::from_utf8(path).c_str(), nullptr,
                                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (library == nullptr) why = "Windows does not load " + path + " (error " + std::to_string(GetLastError()) + ")";
    return reinterpret_cast<void*>(library);
#else
    void* library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        const char* e = dlerror();
        why = "the plugin " + path + " did not load: " + (e ? e : "?");
    }
    return library;
#endif
}
void* symbol_of(void* library, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(library), name));
#else
    return dlsym(library, name);
#endif
}
void close_library(void* library) {
#ifdef _WIN32
    FreeLibrary(reinterpret_cast<HMODULE>(library));
#else
    dlclose(library);
#endif
}

// The plugin's files as the tests name them (TTT2_NR=1). False: something is missing (logged).
bool tests_files(Plugin& p) {
    p.path = dlss5::utf8(dlss5::path_variable("TTT2_NR_PLUGIN"));
    p.root = dlss5::utf8(dlss5::path_variable("TTT2_NR_ROOT"));
    p.weights = dlss5::utf8(dlss5::path_variable("TTT2_NR_WEIGHTS"));
    p.small = dlss5::utf8(dlss5::path_variable("TTT2_NR_SMALL_WEIGHTS"));
    for (const auto& [path, name] : {std::pair{&p.path, "TTT2_NR_PLUGIN"}, std::pair{&p.weights, "TTT2_NR_WEIGHTS"}}) {
        if (readable(*path)) continue;
        off("no file " + *path + " (" + name + ")");
        return false;
    }
    return true;
}

// The player's folder, checked, with the marker file written. False: no network this time (logged).
bool players_files(Plugin& p, dlss5::Backend backend) {
    const std::filesystem::path folder = dlss5::directory();
    if (dlss5::stopped(folder)) {
        off("the last start with Neural Rendering did not end well, so it stays off: the launcher's Settings turn it on again (or "
            "delete " + dlss5::utf8(folder / dlss5::kMarker) + ")");
        return false;
    }
    const double begin = now_ms();
    const dlss5::Folder f = dlss5::check(folder, TTT2_NR_ABI_VERSION, true, backend);
    if (f.state != dlss5::Folder::State::kReady) {
        off(f.why);
        return false;
    }
    p.path = dlss5::utf8(f.plugin);
    p.root = dlss5::utf8(f.root);
    p.weights = dlss5::utf8(f.large_model);
    p.small = dlss5::utf8(f.small_model);
    if (!dlss5::starting(folder, "Tekken Tag Tournament 2 is starting with Neural Rendering. If this file stays, that start crashed.\n")) {
        off("cannot write " + dlss5::utf8(folder / dlss5::kMarker));
        return false;
    }
    std::fprintf(stderr, "ttt2: dlss5: %s: engine %.12s, every file as made (%.0f ms)\n", dlss5::utf8(folder).c_str(), f.engine.c_str(),
                 now_ms() - begin);
    return true;
}
#endif

} // namespace

// The card as the driver tells it. Only properties: what the network needs is asked of a card that passes alone.
dlss5::Card card_of(VkPhysicalDevice physical) {
    dlss5::Card card;
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p.pNext = &driver;
    vkGetPhysicalDeviceProperties2(physical, &p);
    card.vendor = p.properties.vendorID;
    card.device = p.properties.deviceID;
    card.name = p.properties.deviceName;
    card.driver = driver.driverInfo;
    card.kind = driver.driverID == VK_DRIVER_ID_MESA_RADV         ? dlss5::Card::Driver::kMesa
                : driver.driverID == VK_DRIVER_ID_AMD_PROPRIETARY ? dlss5::Card::Driver::kAmd
                : driver.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY ? dlss5::Card::Driver::kNvidia
                                                                  : dlss5::Card::Driver::kOther;
    // Tests: another card (vendor:device, hexadecimal), another version of its driver.
    if (unsigned vendor = 0, device = 0; std::sscanf(env("TTT2_DLSS5_TEST_GPU").c_str(), "%x:%x", &vendor, &device) == 2) {
        card.vendor = vendor, card.device = device;
        card.name = "a test's card";
    }
    if (const std::string v = env("TTT2_DLSS5_TEST_DRIVER"); !v.empty()) card.driver = v;
    if (!dlss5::passes(card).ok) return card;
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> list(n);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, list.data());
    using Names = std::vector<const char*>;
    const Names needs = dlss5::backend_of(card) == dlss5::Backend::kNvidia
                            ? Names{"VK_KHR_cooperative_matrix", "VK_EXT_shader_float8", "VK_NV_cooperative_matrix2",
                                    "VK_NV_cuda_kernel_launch"}
                            : Names{"VK_KHR_cooperative_matrix", "VK_EXT_shader_float8", "VK_KHR_workgroup_memory_explicit_layout"};
    for (const char* needed : needs) {
        if (std::none_of(list.begin(), list.end(), [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, needed) == 0; })) {
            card.missing += (card.missing.empty() ? "" : ", ") + std::string(needed);
        }
    }
    return card;
}

void plugin_for_player() { g_for_player = true; }
const std::string& last_reason() { return g_last_reason; }

bool wanted() {
#if defined(__ANDROID__)
    return false;
#else
    static const bool on = [] {
        if (g_for_player) return plugin().folder = true;
        if (const std::string v = env("TTT2_NR"); !v.empty()) return v == "1";
        plugin().folder = host::display::load(host::display::file_path()).settings.dlss5;
        if (const std::string v = env("TTT2_DLSS5"); v == "0" || v == "1") plugin().folder = v == "1";
        return plugin().folder;
    }();
    return on;
#endif
}

bool players() { return wanted() && plugin().folder; }

const std::string& small_weights() { return plugin().small; }

bool patch_device(VkInstance instance, VkPhysicalDevice physical, VkDeviceCreateInfo& info) {
    if (!wanted()) return false;
#if !TTT2_NR_LOADS
    (void)instance, (void)physical, (void)info;
    off("it needs an x86-64 PC with Linux or Windows");
    return false;
#else
    Plugin& p = plugin();
    if (p.library != nullptr) { // (a second device: the first one's checks hold)
        p.patched = p.patch(instance, physical, vkGetInstanceProcAddr, &info) != 0;
        return p.patched;
    }
    // The card first: nothing of the network's is asked of a driver whose card cannot run it.
    const dlss5::Card card = card_of(physical);
    if (const dlss5::Verdict v = dlss5::judge(card); !v.ok) {
        off(v.text);
        return false;
    }
    if (!(p.folder ? players_files(p, dlss5::backend_of(card)) : tests_files(p))) return false;
    const auto other = [&](const char* name) {
        std::string path = dlss5::utf8(dlss5::path_variable(name));
        if (!path.empty() && !readable(path)) {
            std::fprintf(stderr, "ttt2: nr: cannot read %s (%s): the picture's instead\n", path.c_str(), name);
            path.clear();
        }
        return path;
    };
    p.heads_weights = other("TTT2_NR_HEADS_WEIGHTS");
    p.scenery_weights = other("TTT2_NR_STAGE_WEIGHTS");
    if (const std::string s = env("TTT2_NR_STAGE_STYLE"); !s.empty()) p.scenery_style = std::clamp(std::atoi(s.c_str()), 0, 2);
    p.cache = dlss5::utf8(dlss5::cache_directory());
    if (const std::string s = env("TTT2_NR_ROWS"); !s.empty()) {
        p.rows = static_cast<uint32_t>(std::clamp(std::atoi(s.c_str()), 240, 4320));
    }
    if (const std::string s = env("TTT2_NR_INTENSITY"); !s.empty()) {
        p.intensity = std::clamp(std::strtof(s.c_str(), nullptr), 0.0f, 2.0f);
    }

    std::string why;
    void* library = open_library(p.path, why);
    if (library == nullptr) {
        off(why);
        return false;
    }
    const auto symbol = [&](const char* name) {
        void* f = symbol_of(library, name);
        if (f == nullptr && why.empty()) why = std::string("the plugin has no ") + name;
        return f;
    };
    Plugin loaded = p;
    loaded.library = library;
    loaded.abi = reinterpret_cast<AbiFn>(symbol("ttt2_nr_abi"));
    loaded.supported = reinterpret_cast<SupportedFn>(symbol("ttt2_nr_supported"));
    loaded.patch = reinterpret_cast<PatchFn>(symbol("ttt2_nr_patch_device_create"));
    loaded.create = reinterpret_cast<CreateFn>(symbol("ttt2_nr_create"));
    loaded.record = reinterpret_cast<RecordFn>(symbol("ttt2_nr_record"));
    loaded.controls = reinterpret_cast<ControlsFn>(symbol("ttt2_nr_set_controls"));
    loaded.destroy = reinterpret_cast<DestroyFn>(symbol("ttt2_nr_destroy"));
    loaded.unload = reinterpret_cast<UnloadFn>(symbol("ttt2_nr_unload"));
    if (why.empty() && loaded.abi() != TTT2_NR_ABI_VERSION) {
        why = "the plugin's interface is version " + std::to_string(loaded.abi()) + ", the game's " +
              std::to_string(TTT2_NR_ABI_VERSION);
    }
    char reason[512] = {};
    if (why.empty() && loaded.supported(instance, physical, vkGetInstanceProcAddr, reason, sizeof reason) == 0) {
        why = std::string("the graphics driver lacks what the network needs: ") + (reason[0] ? reason : "?");
    }
    if (!why.empty()) {
        close_library(library);
        off(why);
        return false;
    }
    p = loaded;
    if (p.patch(instance, physical, vkGetInstanceProcAddr, &info) == 0) {
        off("the plugin could not add the GPU features it needs");
        return false;
    }
    if (!env("TTT2_DLSS5_TEST_REFUSE").empty()) { // tests: a driver that takes the device without all this alone
        static std::vector<const char*> names;
        names.assign(info.ppEnabledExtensionNames, info.ppEnabledExtensionNames + info.enabledExtensionCount);
        names.push_back("VK_TTT2_no_such_extension");
        info.ppEnabledExtensionNames = names.data();
        info.enabledExtensionCount = static_cast<uint32_t>(names.size());
    }
    p.patched = true;
    return true;
#endif
}

void device_refused() {
    Plugin& p = plugin();
    if (!p.patched) return;
    p.patched = false;
    off("the GPU's driver refused the device with the network's features; made without them");
}

bool device_ready() { return plugin().patched; }

void set_aspect(float aspect) { plugin().aspect = aspect; }

void unload() {
    Plugin& p = plugin();
    if (p.unload != nullptr) p.unload();
}

// ------------------------------------------------------------------ Stage

ttt2_nr* Stage::make(uint32_t width, uint32_t height, VkFormat format, bool first) {
    const Plugin& p = plugin();
    ttt2_nr_config c{};
    c.root = p.root.c_str();
    const std::string& own = !weights_.empty() ? weights_ : work_ == Work::Heads ? p.heads_weights : work_ == Work::Scenery ? p.scenery_weights : p.weights;
    const std::string& weights = own.empty() ? p.weights : own;
    const bool whole = work_ == Work::Picture;
    c.weights_file = weights.c_str();
    c.cache_dir = p.cache.c_str();
    c.width = width;
    c.height = height;
    c.format = format;
    c.model_scale = whole ? std::min(1.0f, static_cast<float>(p.rows) / static_cast<float>(height)) : 1.0f;
    c.aspect = whole ? p.aspect : static_cast<float>(width) / static_cast<float>(height);
    c.intensity = p.intensity;
    c.style = work_ == Work::Scenery ? p.scenery_style : -1;
    char why[512] = {};
    const double begin = now_ms();
    ttt2_nr* state = p.create(&host_, &c, why, sizeof why);
    const double took = now_ms() - begin;
    const uint32_t nh = static_cast<uint32_t>(height * c.model_scale + 0.5f);
    const uint32_t nw = static_cast<uint32_t>(nh * c.aspect + 0.5f);
    if (state == nullptr) {
        failed_ = "the network did not start for " + std::to_string(width) + "x" + std::to_string(height) + ": " + (why[0] ? why : "?");
        return nullptr;
    }
    std::fprintf(stderr, "ttt2: nr: %s %ux%u, format %d, the network at about %ux%u, strength %g (made in %.0f ms)\n",
                 work_ == Work::Heads ? "the heads' own run: pictures of"
                 : work_ == Work::Scenery ? "the stage's own run: pictures of"
                 : first ? "neural rendering on: pictures of" : "network for pictures of", width, height,
                 static_cast<int>(format), nw, nh, static_cast<double>(c.intensity), took);
    if (controls_) p.controls(state, &*controls_);
    return state;
}

void Stage::set_controls(float intensity, int style, float tone, float structure) {
    controls_ = ttt2_nr_controls{intensity, work_ == Work::Scenery ? plugin().scenery_style : style, tone, structure};
    for (Instance& x : instances_) plugin().controls(x.state, &*controls_);
}

bool Stage::start(const ttt2_nr_host& host, uint32_t width, uint32_t height, VkFormat format, float timestamp_period,
                  Work work) {
    if (!device_ready()) return false;
    work_ = work;
    host_ = host;
    period_ = timestamp_period;
    ttt2_nr* state = make(width, height, format, true);
    if (state == nullptr) return false;
    instances_.push_back({width, height, format, state, 0});
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * kTimed;
    if (vkCreateQueryPool(host_.device, &qci, nullptr, &queries_) != VK_SUCCESS) queries_ = VK_NULL_HANDLE;
    on_ = true;
    return true;
}

bool Stage::prepare(uint32_t width, uint32_t height, VkFormat format, const std::function<void()>& idle) {
    current_ = -1;
    if (!on_) return false;
    for (size_t i = 0; i < instances_.size(); ++i) {
        const Instance& x = instances_[i];
        if (x.width == width && x.height == height && x.format == format) {
            current_ = static_cast<int>(i);
            return true;
        }
    }
    if (!failed_.empty()) return false;
    if (instances_.size() >= kInstances) {
        // The one used longest ago goes (the GPU done with it first).
        const auto oldest = std::min_element(instances_.begin(), instances_.end(),
                                             [](const Instance& a, const Instance& b) { return a.used < b.used; });
        idle();
        plugin().destroy(oldest->state);
        if (last_ == static_cast<int>(oldest - instances_.begin())) last_ = -1;
        else if (last_ > static_cast<int>(oldest - instances_.begin())) --last_;
        instances_.erase(oldest);
    }
    ttt2_nr* state = make(width, height, format, false);
    if (state == nullptr) return false;
    instances_.push_back({width, height, format, state, 0});
    current_ = static_cast<int>(instances_.size() - 1);
    return true;
}

bool Stage::record(VkCommandBuffer cb, ttt2_nr_frame& frame, uint64_t frame_number) {
    if (!on_ || current_ < 0 || !failed_.empty()) return false;
    Instance& x = instances_[current_];
    // No history across sizes, nor over frames it did not run in (a menu,
    // a cut to another screen, a size it could not do).
    frame.reset = frame.reset || last_ != current_ || last_frame_ + 1 != frame_number;
    x.used = ++uses_;
    uint32_t pair = UINT32_MAX;
    if (queries_ != VK_NULL_HANDLE) {
        pair = query_next_;
        query_next_ = (query_next_ + 1) % kTimed;
        if (query_written_[pair]) {
            uint64_t ts[2];
            if (vkGetQueryPoolResults(host_.device, queries_, 2 * pair, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) ==
                    VK_SUCCESS &&
                ts[1] >= ts[0]) {
                const double ms = static_cast<double>(ts[1] - ts[0]) * period_ * 1e-6;
                gpu_ms_ += ms;
                last_ms_ = ms;
                gpu_max_ms_ = std::max(gpu_max_ms_, ms);
                ++timed_;
                ++finished_;
            }
        }
        vkCmdResetQueryPool(cb, queries_, 2 * pair, 2);
        vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, 2 * pair);
    }
    // (TTT2_DLSS5_TEST_FAIL=n, a test: the plugin fails after so many runs.)
    static const uint64_t fails = std::strtoull(env("TTT2_DLSS5_TEST_FAIL").c_str(), nullptr, 10);
    const bool recorded = plugin().record(x.state, cb, &frame) != 0 && (fails == 0 || uses_ < fails);
    if (pair != UINT32_MAX) {
        vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, 2 * pair + 1);
        query_written_[pair] = true;
    }
    if (!recorded) {
        failed_ = "the network recorded nothing for a picture of " + std::to_string(x.width) + "x" + std::to_string(x.height) +
                  " (format " + std::to_string(static_cast<int>(x.format)) + ")";
        last_ = -1;
        return false;
    }
    last_ = current_;
    last_frame_ = frame_number;
    ++runs_;
    return true;
}

void Stage::use_weights(const std::string& weights, const std::function<void()>& idle) {
    weights_ = weights;
    if (!on_) return;
    idle();
    for (Instance& x : instances_) plugin().destroy(x.state);
    instances_.clear();
    current_ = last_ = -1;
}

void Stage::report() {
    if (!on_ || (runs_ == 0 && stills_ == 0)) return;
    std::fprintf(stderr, "ttt2: nr: %s%llu runs, %llu stills kept as processed; network %.2f ms a run on the GPU "
                         "(%.2f max, %llu timed); %zu instance(s), the last picture %ux%u\n",
                 work_ == Work::Heads ? "the heads: " : work_ == Work::Scenery ? "the stage: " : "", static_cast<unsigned long long>(runs_),
                 static_cast<unsigned long long>(stills_), timed_ ? gpu_ms_ / static_cast<double>(timed_) : 0.0, gpu_max_ms_,
                 static_cast<unsigned long long>(timed_), instances_.size(), last_ >= 0 ? instances_[last_].width : 0,
                 last_ >= 0 ? instances_[last_].height : 0);
    runs_ = stills_ = timed_ = 0;
    gpu_ms_ = gpu_max_ms_ = 0;
}

void Stage::stop(const std::function<void()>& idle) {
    if (!on_) return;
    idle();
    for (Instance& x : instances_) plugin().destroy(x.state);
    instances_.clear();
    if (queries_ != VK_NULL_HANDLE) vkDestroyQueryPool(host_.device, queries_, nullptr);
    queries_ = VK_NULL_HANDLE;
    on_ = false;
}

} // namespace nr

// ------------------------------------------------------------- renderer

void Renderer::init_neural() {
    if (!nr::device_ready()) return;
    ttt2_nr_host& host = nr_host_;
    host.abi_version = TTT2_NR_ABI_VERSION;
    host.instance = ctx_.instance;
    host.physical = ctx_.physical;
    host.device = ctx_.device;
    host.queue = ctx_.queue;
    host.queue_family = ctx_.queue_family;
    host.get_instance_proc_addr = vkGetInstanceProcAddr;
    host.queue_lock = [](void* user) { static_cast<Renderer*>(user)->queue_mutex_.lock(); };
    host.queue_unlock = [](void* user) { static_cast<Renderer*>(user)->queue_mutex_.unlock(); };
    host.log = [](void*, const char* line) { std::fprintf(stderr, "ttt2: nr: %s\n", line); };
    host.user = this;
    // (The whole picture: the title's scene at its full width. Other widths
    // get theirs when they come.)
    nr::set_aspect(static_cast<float>(picture_w_) / static_cast<float>(picture_h_));
    if (!nr_.start(host, render_w_, render_h_, VK_FORMAT_R8G8B8A8_UNORM, ctx_.properties.limits.timestampPeriod)) {
        nr::off(nr_.failed());
        nr::unload();
        return;
    }
    nr_guard_ = nr::Guard(!nr::small_weights().empty());
    nr_guard_on_ = nr::env("TTT2_NR_GUARD") != "0";
    if (const char* at = std::getenv("TTT2_NR_AT"); at != nullptr && at[0] != '\0') {
        nr_at_scene_ = std::strcmp(at, "final") != 0;
        if (nr_at_scene_ && std::strcmp(at, "scene") != 0) {
            std::fprintf(stderr, "ttt2: nr: TTT2_NR_AT=%s is not scene or final: on the scene\n", at);
        }
    }
    const char* motion = std::getenv("TTT2_NR_MOTION");
    nr_vectors_ = motion == nullptr || std::strcmp(motion, "0") != 0;
    if (nr_vectors_) neural_heads_start(host);
    if (nr_vectors_) neural_scenery_start(host);
    std::fprintf(stderr, "ttt2: nr: %s%s%s\n",
                 nr_at_scene_ ? "on the 3D scene, before the title's post effects" : "on the title's finished picture",
                 upscaling_ ? ", before the upscaler" : "", nr_vectors_ ? ", with motion vectors" : ", without motion vectors");
    if (nr_vectors_) {
        upscale_motion_start();
        gpu::set_upscaling(true); // (the fighters' velocity pass kept, title/fighter_vectors.cpp)
    }
    // What the run starts with, for the panel.
    const auto number = [](const char* name, float highest, float otherwise) {
        const char* v = std::getenv(name);
        if (v == nullptr || v[0] == '\0') return otherwise;
        const float f = std::strtof(v, nullptr);
        return std::isfinite(f) ? std::clamp(f, 0.0f, highest) : otherwise;
    };
    using namespace nr_panel;
    nr_set_[kOn] = number("TTT2_NR_REST", 1, 0) == 0;
    nr_set_[kSplit] = number("TTT2_NR_SPLIT", 1, 0) != 0;
    nr_set_[kHeads] = nr_heads_.on;
    nr_set_[kStage] = nr_scenery_.on;
    nr_set_[kStageStrength] = number("TTT2_NR_STAGE_STRENGTH", 2, 1);
    nr_set_[kStageEvery] = std::floor(std::max(1.0f, number("TTT2_NR_STAGE_EVERY", 4, 2)));
    nr_set_[kBody] = number("TTT2_NR_BODY", 1, 1);
    nr_set_[kLook] = std::floor(number("TTT2_NR_STYLE", 2, 0));
    nr_set_[kIntensity] = number("TTT2_NR_INTENSITY", 2, 1);
    nr_set_[kTone] = number("TTT2_NR_TONE", 2, kDefaults[kTone]);
    nr_set_[kStructure] = number("TTT2_NR_STRUCTURE", 2, kDefaults[kStructure]);
    const float* sharpness = upscale_sharpness();
    if (sharpness != nullptr) nr_set_[kSharpness] = *sharpness;
    // The list is for tests: without TTT2_NR_PANEL=1 there is none, and F10 and the arrows are the game's.
    if (number("TTT2_NR_PANEL", 1, 0) != 0) nr_panel::start(nr_set_, sharpness != nullptr);
}

// Between two frames: what failed, how fast it goes, the marker file.
void Renderer::neural_watch() {
    const double busy = std::exchange(nr_guard_busy_, 0.0);
    if (!nr_.on()) return;
    for (const nr::Stage* s : {&nr_, &nr_heads_.stage, &nr_scenery_.stage}) {
        if (!s->failed().empty()) {
            neural_off(s->failed());
            return;
        }
    }
    if (nr_starting_ && nr_.finished() >= dlss5::kGoodFrames) {
        nr_starting_ = false;
        dlss5::started();
    }
    if (!nr_guard_on_ || nr_frame_ != frame_number_) return; // (the network was not in this frame)
    // (TTT2_DLSS5_TEST_SLOW=1.5, a test: as if everything took so many times as long.)
    static const double slower = std::max(1.0, std::atof(nr::env("TTT2_DLSS5_TEST_SLOW").c_str()));
    if (!nr_guard_.frame(frame_seconds_ * slower, busy * slower, nr_.seconds() * slower)) return;
    const auto idle = [this] { submit(true); };
    const char* what = "";
    switch (nr_guard_.level()) {
    case nr::Level::kFull: break;
    case nr::Level::kSmallPicture:
        what = "the smaller network for the picture and the stage";
        nr_.use_weights(nr::small_weights(), idle);
        nr_scenery_.stage.use_weights(nr::small_weights(), idle);
        break;
    case nr::Level::kSmallAll:
        what = "the smaller network for the heads too";
        nr_heads_.stage.use_weights(nr::small_weights(), idle);
        break;
    case nr::Level::kNoStage:
        what = "no run of its own for the stage";
        neural_scenery_stop();
        break;
    case nr::Level::kNoHeads:
        what = "no run of their own for the heads";
        neural_heads_stop();
        break;
    case nr::Level::kOff: break;
    }
    char times[120];
    std::snprintf(times, sizeof times, "too slow here (%.1f ms a frame, the GPU busy for %.1f of it)", nr_guard_.seconds() * 1000,
                  nr_guard_.busy() * 1000);
    if (nr_guard_.level() == nr::Level::kOff) {
        neural_off(std::string(times) + ", also with the least of it");
        return;
    }
    std::fprintf(stderr, "ttt2: nr: %s: %s from now on\n", times, what);
}

// No network from here on; the game as without it. Between two frames.
void Renderer::neural_off(const std::string& why) {
    nr::off(why);
    neural_stop();
    nr_starting_ = false;
    if (!nr_vectors_) return;
    nr_vectors_ = false;
    // (The vectors were for it alone where nothing else takes them: framegen_unused.)
    if (upscale_.ffx == nullptr && !generates_frames()) {
        gpu::set_upscaling(false);
        upscale_mv_.on = false;
    }
}

void Renderer::neural_apply() {
    neural_watch();
    if (!nr_panel::ready()) return; // (the panel is the ray traced light's too: light_on())
    nr_panel::frame(frame_seconds_, std::max(0.0, busy_seconds_ - nr_busy_seen_));
    nr_busy_seen_ = busy_seconds_; // (it starts again every ten seconds: one frame's figure lost)
    const nr_panel::Values set = nr_panel::values();
    if (set == nr_set_) return;
    using namespace nr_panel;
    nr_set_ = set;
    if (!nr_.on()) return;
    // Runs left out at the start are made when they are first asked for: a short halt once.
    if (nr_vectors_) {
        NeuralHeads& h = nr_heads_;
        if (!h.on && (set[kHeads] != 0 || set[kBody] < 1) && nr_guard_.level() < nr::Level::kNoHeads) neural_heads_start(nr_host_, true);
        h.wanted = set[kHeads] != 0;
        h.body = set[kBody];
        NeuralScenery& s = nr_scenery_;
        if (!s.on && set[kStage] != 0 && nr_guard_.level() < nr::Level::kNoStage) neural_scenery_start(nr_host_, true);
        s.wanted = set[kStage] != 0;
        s.strength = set[kStageStrength];
        s.every = static_cast<uint32_t>(set[kStageEvery]);
    }
    for (nr::Stage* s : {&nr_, &nr_heads_.stage, &nr_scenery_.stage}) {
        if (s->on()) s->set_controls(set[kIntensity], static_cast<int>(set[kLook]), set[kTone], set[kStructure]);
    }
    if (float* sharpness = upscale_sharpness()) *sharpness = set[kSharpness];
}

void Renderer::neural_stop() {
    neural_scenery_stop();
    neural_heads_stop();
    if (nr_.on()) {
        nr_.stop([this] { submit(true); });
        nr::unload();
    }
    if (nr_split_.image != VK_NULL_HANDLE) destroy_image(nr_split_);
    for (Image& old : nr_split_old_) destroy_image(old);
    nr_split_ = Image{};
    nr_split_old_.clear();
}

void Renderer::neural_scene_draw(const Target* color) {
    if (nr_scene_frame_ != frame_number_) {
        ++nr_scene_frames_;
        nr_scene_counts_ = {};
        nr_scene_target_ = nullptr;
    }
    nr_scene_frame_ = frame_number_;
    if (nr_frame_ != frame_number_) {
        // The scene's picture: the target most of the frame's scene draws
        // went into (not an effect's drawn into another).
        uint32_t mine = 0, best = 0;
        for (auto& [target, n] : nr_scene_counts_) {
            if (target == nullptr && mine == 0) target = color;
            if (target == color && mine == 0) mine = ++n;
            if (target == nr_scene_target_) best = n;
        }
        if (nr_scene_target_ == nullptr || mine > best) nr_scene_target_ = color;
    } else if (color == nr_run_target_) { // (into the picture the network ran on: it came too early for it)
        ++nr_late_draws_;
        if (nr_late_frame_ != frame_number_) ++nr_late_frames_;
        nr_late_frame_ = frame_number_;
        if (tracing()) std::fprintf(stderr, "trace: a scene draw into the picture after the neural rendering\n");
    }
}

// At the title's upscale of its finished scene into the TV image (draw.cpp,
// nr.h): the network over the picture it samples, in place, in a frame in
// which it did not run at the scene.
void Renderer::neural_stage(const Texture& picture) {
    if (nr_frame_ == frame_number_ || nr_scene_frame_ != frame_number_) return;
    // The target shown as the texture itself, or the texture's copy of one.
    const Target* shown = picture.viewed;
    const Target* origin = shown != nullptr ? shown : picture.source;
    if (origin == nullptr || origin->depth || origin->height != 720 || origin->address == tv_address_) return;
    neural_run(*origin, shown != nullptr ? shown->image : picture.image,
               shown != nullptr ? shown->written : picture.loaded, shown != nullptr, false);
}

// The scene (draw.cpp, nr.h): at the first draw after the scene's
// that reads its picture, the network over the scene's target in place.
void Renderer::neural_scene(const Target& scene) {
    if (nr_frame_ == frame_number_ || nr_scene_frame_ != frame_number_ || &scene != nr_scene_target_) return;
    do_clear(scene); // (none after a scene's draws; as any reader of a target does)
    neural_run(scene, scene.image, scene.written, true, true);
}

void Renderer::neural_run(const Target& origin, const Image& image, uint64_t content, bool itself, bool at_scene) {
    if (nr_set_[nr_panel::kOn] == 0) return; // (the panel's switch; the runs after it look for this one's frame)
    nr_frame_ = frame_number_;
    nr_run_target_ = &origin;
    if (nr_processed_.size() > 64) nr_processed_.clear(); // (images come and go)
    uint64_t& processed = nr_processed_[image.image];
    if (processed == content) { // (kept from a frame before: already the network's)
        nr_.still();
        return;
    }
    nr::set_aspect(static_cast<float>(picture_w_) / static_cast<float>(picture_h_)); // (the window reshaped)
    if (!nr_.prepare(image.width, image.height, image.format, [this] { submit(true); })) return;
    ttt2_nr_frame frame{};
    frame.colour.image = image.image;
    frame.colour.format = image.format;
    frame.colour.width = image.width; // (the whole image: a picture the quad samples whole)
    frame.colour.height = image.height;
    frame.colour.image_width = image.width;
    frame.colour.image_height = image.height;
    frame.colour.layout = VK_IMAGE_LAYOUT_GENERAL;
    frame.colour.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                         (itself ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0);
    frame.feature = 1;
    if (rendering_) end_rendering();
    else barrier(); // (the picture's writes, before the network reads it)
    // Its motion vectors and the scene's depth (upscale_motion.cpp). In a
    // jittered scene (an upscaler's) the vectors are without the jitter,
    // while the network's history, its last answer, is as jittered as the
    // picture that was of: the difference goes with them.
    float jitter[2] = {};
    if (upscale_.jittered) std::copy(upscale_.jitter, upscale_.jitter + 2, jitter);
    UpscaleFrame vectors;
    std::copy(jitter, jitter + 2, vectors.jitter);
    vectors.reset = false;
    const bool motion = nr_vectors_ && upscale_vectors(image, vectors);
    if (motion) {
        const auto given = [&](const Image& i, VkImageUsageFlags usage) {
            return ttt2_nr_image{i.image, i.format, image.width, image.height, i.width, i.height, VK_IMAGE_LAYOUT_GENERAL,
                                 usage};
        };
        frame.motion = given(*vectors.motion, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        frame.motion_scale_x = 1.0f / static_cast<float>(image.width);
        frame.motion_scale_y = 1.0f / static_cast<float>(image.height);
        frame.motion_offset_x = nr_last_jitter_[0] - jitter[0];
        frame.motion_offset_y = nr_last_jitter_[1] - jitter[1];
        if (vectors.depth != nullptr) {
            frame.depth = given(*vectors.depth, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        }
        frame.reset = vectors.reset;
    }
    const bool heads = nr_heads_.on && (nr_heads_.wanted || nr_heads_.body < 1) && motion && neural_heads_make(image, vectors, jitter, vectors.reset);
    // (At the scene the target is written now: a texture copied from it
    // before is out of date. Its stamp, the one processed.)
    const auto written = [&] {
        if (at_scene) const_cast<Target&>(origin).written = stamp();
        processed = at_scene ? origin.written : content;
    };
    const bool split = nr_set_[nr_panel::kSplit] != 0;
    const VkImageCopy left{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0},
                           {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0},
                           {image.width / 2, image.height, 1}};
    if (split) {
        if (nr_split_.image != VK_NULL_HANDLE &&
            (nr_split_.width < image.width || nr_split_.height < image.height || nr_split_.format != image.format))
            nr_split_old_.push_back(std::exchange(nr_split_, Image{})); // (may still be in flight: freed at exit)
        if (nr_split_.image == VK_NULL_HANDLE)
            nr_split_ = create_image(image.format, VK_IMAGE_ASPECT_COLOR_BIT, image.width, image.height, 1, 1,
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                     VK_IMAGE_VIEW_TYPE_2D);
        vkCmdCopyImage(cmd(), image.image, VK_IMAGE_LAYOUT_GENERAL, nr_split_.image, VK_IMAGE_LAYOUT_GENERAL, 1, &left);
        barrier();
    }
    // (For the stage beside the fighters: the picture as drawn, the heads' copy or its own.)
    const bool edges = nr_scenery_.on && nr_scenery_.wanted && nr_scenery_.edges && motion && at_scene && image.format == VK_FORMAT_R8G8B8A8_UNORM;
    if (edges) {
        neural_scenery_result(image);
        if (!heads) {
            NeuralScenery& s = nr_scenery_;
            if (s.before.image == VK_NULL_HANDLE) {
                s.before = create_image(image.format, VK_IMAGE_ASPECT_COLOR_BIT, image.width, image.height, 1, 1,
                                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_VIEW_TYPE_2D);
            }
            const VkImageCopy all{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                  {0, 0, 0}, {image.width, image.height, 1}};
            vkCmdCopyImage(cmd(), image.image, VK_IMAGE_LAYOUT_GENERAL, s.before.image, VK_IMAGE_LAYOUT_GENERAL, 1, &all);
            barrier();
        }
    }
    // (No history from the other place's pictures: a frame that fell back.)
    frame.reset = frame.reset || nr_last_place_ != static_cast<int>(at_scene);
    const bool recorded = nr_.record(cmd(), frame, frame_number_);
    if (!recorded) return;
    std::copy(jitter, jitter + 2, nr_last_jitter_);
    nr_last_place_ = static_cast<int>(at_scene);
    barrier();
    if (edges) neural_scenery_edges(image, heads ? nr_heads_.before : nr_scenery_.before, vectors, jitter);
    if (heads) neural_heads_run(image, vectors, jitter);
    gpu::leave_untimed(nr_.seconds() + (heads ? nr_heads_.stage.seconds() : 0)); // (or the title draws a narrower scene: nr.h)
    if (split) {
        vkCmdCopyImage(cmd(), nr_split_.image, VK_IMAGE_LAYOUT_GENERAL, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &left);
        barrier();
    }
    // The plugin's pipelines and descriptors are bound in this command buffer now.
    bound_pipeline_ = nullptr;
    dynamic_valid_ = false;
    written();
    ++(at_scene ? nr_scene_runs_ : nr_final_runs_);
    const char* where = at_scene ? "at the scene" : "at the finished picture";
    profile_mark(at_scene ? "neural rendering at the scene" : "neural rendering", origin.address, image.width,
                 image.height);
    if (tracing()) {
        std::fprintf(stderr, "trace: neural rendering on 0x%08X fmt 0x%03X %ux%u (%ux%u image pixels, %s), %s%s%s\n",
                     origin.address, origin.format, origin.pitch, origin.height, image.width, image.height,
                     itself ? "the target itself" : "a texture's copy", where, frame.reset ? ", reset" : "",
                     motion ? ", motion vectors" : "");
    }
    static bool told = false;
    if (!told) {
        told = true;
        std::fprintf(stderr,
                     "ttt2: nr: first picture: 0x%08X fmt 0x%03X %ux%u (%ux%u image pixels, %s), %s, frame %llu\n",
                     origin.address, origin.format, origin.pitch, origin.height, image.width, image.height,
                     itself ? "the target itself" : "a texture's copy", where,
                     static_cast<unsigned long long>(frame_number_));
    }
}

// Every 10 s: the network's time; where it ran, in how many of the frames
// that drew a scene; its vectors (upscale_motion.cpp).
void Renderer::neural_report() {
    if (!nr_.on()) return;
    nr_.report();
    neural_heads_report();
    neural_scenery_report();
    if (nr_vectors_ && !upscale_trace_) upscale_motion_report(); // (else it has been)
    if (nr_scene_frames_ != 0) {
        std::fprintf(stderr, "ttt2: nr: %llu frames with a 3D scene: the network at the scene in %llu, at the "
                             "finished picture in %llu; %llu scene draws into its picture after it, in %llu frames\n",
                     static_cast<unsigned long long>(nr_scene_frames_), static_cast<unsigned long long>(nr_scene_runs_),
                     static_cast<unsigned long long>(nr_final_runs_), static_cast<unsigned long long>(nr_late_draws_),
                     static_cast<unsigned long long>(nr_late_frames_));
    }
    nr_scene_frames_ = nr_scene_runs_ = nr_final_runs_ = nr_late_draws_ = nr_late_frames_ = 0;
}

} // namespace cafe::gpu::vk

namespace cafe::gpu::dlss5 {

int check_command() {
    using namespace vk;
#if TTT2_NR_LOADS
    Context ctx;
    ctx.offscreen = ctx.only_choose = true; // (no window; the card the game would take, no device)
    ctx.init({});
    const Card card = nr::card_of(ctx.physical);
    Verdict verdict = judge(card);
    // The launcher's Get Neural Rendering builds plugins/nr alone: it must not offer that on NVIDIA.
    if (verdict.ok && backend_of(card) == Backend::kNvidia) {
        verdict = {false, "vendor", {}, card.name + ": the NVIDIA backend is set up by hand (plugins/nr-nvidia/README.md)"};
    }
    const std::filesystem::path place = directory();
    const Folder f = check(place, TTT2_NR_ABI_VERSION, true);
    using State = Folder::State;
    const char* state = f.state == State::kMissing     ? "missing"
                        : f.state == State::kInterface ? "interface"
                        : f.state == State::kBroken    ? "broken"
                        : stopped(place)               ? "stopped"
                                                       : "ready";
    const std::string text = !verdict.ok || f.state == State::kReady ? verdict.text : verdict.text + "; " + f.why;
    const std::string rays_lack = ray_light_lacks(ctx.physical);
#else
    const Card card;
    const Verdict verdict{false, "system", {}, "Neural Rendering needs an x86-64 PC with Linux or Windows"};
    const char* state = "missing";
    const std::string text = verdict.text;
    const std::string rays_lack = "an x86-64 PC with Linux or Windows";
#endif
    std::printf("%s\n", check_line(card, verdict, state, text, rays_lack).c_str());
    std::fflush(stdout);
    return 0;
}

int prepare_command() {
    using namespace vk;
    const auto fails = [](const std::string& why) {
        started();
        std::printf("@error %s\n", why.empty() ? "Neural Rendering cannot be prepared (above: why)" : why.c_str());
        std::fflush(stdout);
        return 1;
    };
#if TTT2_NR_LOADS
    std::printf("@step dlss5 Preparing Neural Rendering\n");
    std::fflush(stdout);
    nr::plugin_for_player();
    Context ctx;
    ctx.offscreen = ctx.neural = true;
    ctx.init({});
    if (!nr::device_ready()) return fails(nr::last_reason());
    ttt2_nr_host host{};
    host.abi_version = TTT2_NR_ABI_VERSION;
    host.instance = ctx.instance;
    host.physical = ctx.physical;
    host.device = ctx.device;
    host.queue = ctx.queue;
    host.queue_family = ctx.queue_family;
    host.get_instance_proc_addr = vkGetInstanceProcAddr;
    host.queue_lock = host.queue_unlock = [](void*) {};
    host.log = [](void*, const char* line) { std::fprintf(stderr, "ttt2: nr: %s\n", line); };
    // (The networks' shaders are the same at every size. The smaller network is the speed guard's.)
    const auto idle = [&] { vkDeviceWaitIdle(ctx.device); };
    nr::Stage stage;
    if (!stage.start(host, 2560, 1440, VK_FORMAT_R8G8B8A8_UNORM, ctx.properties.limits.timestampPeriod)) return fails(stage.failed());
    if (const std::string& small = nr::small_weights(); !small.empty()) {
        stage.use_weights(small, idle);
        if (!stage.prepare(2560, 1440, VK_FORMAT_R8G8B8A8_UNORM, idle)) return fails(stage.failed());
    }
    stage.stop(idle);
    nr::unload();
    started();
    std::printf("@done\n");
    std::fflush(stdout);
    return 0;
#else
    return fails("Neural Rendering needs an x86-64 PC with Linux or Windows");
#endif
}

} // namespace cafe::gpu::dlss5
