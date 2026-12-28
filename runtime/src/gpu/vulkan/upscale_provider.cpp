#include "gpu/vulkan/upscale_provider.h"

#include <cstdlib>

#ifdef TTT2_FSR3_BUILTIN
#include "gpu/vulkan/fsr3/shader_blobs.h"

// The built-in FSR 3.1's entry points: AMD's ffx-api/src/ffx_api.cpp, renamed by the build (runtime/fsr3.cmake) so
// that they never meet the ones of AMD's DLL.
extern "C" {
ffxReturnCode_t ttt2Fsr3CreateContext(ffxContext* context, ffxCreateContextDescHeader* desc,
                                      const ffxAllocationCallbacks* memCb);
ffxReturnCode_t ttt2Fsr3DestroyContext(ffxContext* context, const ffxAllocationCallbacks* memCb);
ffxReturnCode_t ttt2Fsr3Configure(ffxContext* context, const ffxConfigureDescHeader* desc);
ffxReturnCode_t ttt2Fsr3Query(ffxContext* context, ffxQueryDescHeader* desc);
ffxReturnCode_t ttt2Fsr3Dispatch(ffxContext* context, const ffxDispatchDescHeader* desc);
}
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "host/digest.h"

#include <mutex>
#include <vector>
#endif

// Linux on x86-64: AMD's DLLs through the ffx-vk-linux bridge (see load_amd).
#if defined(__linux__) && !defined(__ANDROID__) && defined(__x86_64__)
#define TTT2_FSR4_BRIDGE 1
#include "host/digest.h"

#include <dlfcn.h>

#include <atomic>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <vector>
#endif

namespace cafe::gpu::vk::upscale {

bool load_builtin(Api& api) {
#ifdef TTT2_FSR3_BUILTIN
    api.create = ttt2Fsr3CreateContext;
    api.destroy = ttt2Fsr3DestroyContext;
    api.configure = ttt2Fsr3Configure;
    api.query = ttt2Fsr3Query;
    api.dispatch = ttt2Fsr3Dispatch;
    api.source = "built-in FSR 3.1.4";
    return true;
#else
    api = Api{};
    return false;
#endif
}

void set_builtin_features(bool fp16, bool wave64) {
#ifdef TTT2_FSR3_BUILTIN
    fsr3::set_device_features({fp16, wave64});
#else
    (void)fp16;
    (void)wave64;
#endif
}

std::filesystem::path amd_directory() {
#ifdef _WIN32
    if (const wchar_t* d = _wgetenv(L"TTT2_FSR4_DIR"); d && *d) return std::filesystem::path(d);
    if (const wchar_t* d = _wgetenv(L"LOCALAPPDATA"); d && *d) return std::filesystem::path(d) / L"TTT2Ultimate" / L"fsr4";
    return {};
#else
    if (const char* d = std::getenv("TTT2_FSR4_DIR"); d && *d) return std::filesystem::path(d);
    if (const char* d = std::getenv("XDG_DATA_HOME"); d && *d) return std::filesystem::path(d) / "ttt2/fsr4";
    if (const char* h = std::getenv("HOME"); h && *h) return std::filesystem::path(h) / ".local/share/ttt2/fsr4";
    return {};
#endif
}

AmdFiles amd_files() {
#if defined(_WIN32) || defined(TTT2_FSR4_BRIDGE)
    const std::filesystem::path dir = amd_directory();
    std::error_code ec;
#ifdef _WIN32
    const bool there = !dir.empty() && std::filesystem::is_regular_file(dir / kAmdLoader.name, ec) &&
                       std::filesystem::is_regular_file(dir / kAmdUpscaler.name, ec);
#else
    const bool there = !dir.empty() && std::filesystem::is_regular_file(dir / "bridge.ini", ec);
#endif
    return there ? AmdFiles::kThere : AmdFiles::kMissing;
#else
    return AmdFiles::kNone;
#endif
}

namespace {

// The five entry points of a loaded library by AMD's names (lookup: GetProcAddress on Windows; on Linux the place for
// dlsym of a bridge library). All or nothing.
template <typename Lookup> bool resolve_entry_points(Api& a, Lookup lookup) {
    a.create = reinterpret_cast<PfnFfxCreateContext>(lookup("ffxCreateContext"));
    a.destroy = reinterpret_cast<PfnFfxDestroyContext>(lookup("ffxDestroyContext"));
    a.configure = reinterpret_cast<PfnFfxConfigure>(lookup("ffxConfigure"));
    a.query = reinterpret_cast<PfnFfxQuery>(lookup("ffxQuery"));
    a.dispatch = reinterpret_cast<PfnFfxDispatch>(lookup("ffxDispatch"));
    if (a.create && a.destroy && a.configure && a.query && a.dispatch) return true;
    a = Api{};
    return false;
}

#ifdef _WIN32
// A path for the log, in UTF-8: path::string() throws for letters outside the PC's code page, such as a user name's.
std::string text(const std::filesystem::path& path) {
    const std::u8string s = path.u8string();
    return std::string(s.begin(), s.end());
}
#endif

} // namespace

#if defined(_WIN32) || defined(TTT2_FSR4_BRIDGE)
namespace {

std::string hex(const std::array<uint8_t, 32>& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string s;
    for (uint8_t b : bytes) {
        s.push_back(digits[b >> 4]);
        s.push_back(digits[b & 15]);
    }
    return s;
}

} // namespace
#endif

#ifdef _WIN32
namespace {

// Opens one of AMD's files so that nobody can change or replace it while it is in use (no write or delete share,
// for the rest of the program: the loader opens the upscaler DLL only when a context is made), and checks it is
// AMD's: its size and SHA-256. The handle on success.
HANDLE open_checked(const std::filesystem::path& path, const AmdFile& pin, std::string& why) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        why = GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND
                  ? std::string("no ") + pin.name + " in " + text(path.parent_path())
                  : "cannot open " + text(path);
        return nullptr;
    }
    LARGE_INTEGER size{};
    std::vector<uint8_t> bytes;
    bool read = GetFileSizeEx(file, &size) && static_cast<uint64_t>(size.QuadPart) == pin.size;
    if (read) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        for (size_t at = 0; read && at < bytes.size(); at += got) {
            const DWORD want = static_cast<DWORD>(std::min<size_t>(bytes.size() - at, 1u << 24));
            read = ReadFile(file, bytes.data() + at, want, &got, nullptr) && got > 0;
        }
    }
    std::string digest;
    if (read) {
        try {
            digest = hex(host::digest<32>(bytes));
        } catch (const std::exception&) {
            digest = "(Windows cannot compute it)";
        }
    }
    if (digest != pin.sha256) {
        CloseHandle(file);
        why = text(path) + " is not AMD's " + pin.name + " of FidelityFX SDK 2.4.0 (" +
              (read ? "SHA-256 " + digest : std::to_string(size.QuadPart) + " bytes") + ")";
        return nullptr;
    }
    return file;
}

struct AmdModule {
    std::mutex mutex;
    HMODULE module = nullptr;
    Api api;
    std::string why;
    bool tried = false;
};

} // namespace
#endif

#ifdef TTT2_FSR4_BRIDGE
namespace {

// A file's size and SHA-256, read whole; false (and why) when it cannot be read.
bool file_digest(const std::filesystem::path& path, uint64_t& size, std::string& sha256, std::string& why) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::error_code ec;
        why = std::filesystem::exists(path, ec) ? "cannot read " + path.string()
                                                 : "no " + path.filename().string() + " in " + path.parent_path().string();
        return false;
    }
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    size = bytes.size();
    try {
        sha256 = hex(host::digest<32>(bytes));
    } catch (const std::exception&) {
        why = "cannot compute the SHA-256 of " + path.string();
        return false;
    }
    return true;
}

// One of AMD's files, checked as on Windows: its size and SHA-256 are the pinned ones.
bool amd_file_is_amds(const std::filesystem::path& dir, const AmdFile& pin, std::string& why) {
    uint64_t size = 0;
    std::string sha256;
    if (!file_digest(dir / pin.name, size, sha256, why)) return false;
    if (size == pin.size && sha256 == pin.sha256) return true;
    why = (dir / pin.name).string() + " is not AMD's " + pin.name + " of FidelityFX SDK 2.4.0 (" +
          std::to_string(size) + " bytes, SHA-256 " + sha256 + ")";
    return false;
}

// bridge.ini's "key = value" lines ('#' starts a comment line).
std::map<std::string, std::string> read_record(const std::filesystem::path& file) {
    std::map<std::string, std::string> values;
    std::ifstream in(file);
    std::string line;
    const auto trim = [](std::string t) {
        const size_t a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
    };
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        values[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    return values;
}

struct BridgeModule {
    std::mutex mutex;
    void* handle = nullptr;
    Api api;
    std::string why;
    bool tried = false;
};

std::atomic<bool> g_coopmat_conversions{false};

} // namespace
#endif

void set_amd_features(bool coopmat_conversions) {
#ifdef TTT2_FSR4_BRIDGE
    g_coopmat_conversions = coopmat_conversions;
#else
    (void)coopmat_conversions;
#endif
}

bool load_amd(Api& api, std::string& why) {
#ifdef _WIN32
    static AmdModule amd;
    std::lock_guard lock(amd.mutex);
    if (!amd.tried) {
        amd.tried = true;
        const std::filesystem::path dir = amd_directory();
        HANDLE loader = nullptr, upscaler = nullptr;
        if (dir.empty()) amd.why = "LOCALAPPDATA is not set";
        else if ((upscaler = open_checked(dir / kAmdUpscaler.name, kAmdUpscaler, amd.why)) == nullptr) {}
        else if ((loader = open_checked(dir / kAmdLoader.name, kAmdLoader, amd.why)) == nullptr) {}
        else if ((amd.module = LoadLibraryW((dir / kAmdLoader.name).c_str())) == nullptr)
            amd.why = std::string("Windows does not load ") + kAmdLoader.name + " (error " +
                      std::to_string(GetLastError()) + ")";
        if (amd.module != nullptr) {
            HMODULE module = amd.module;
            if (!resolve_entry_points(amd.api, [module](const char* name) {
                    return reinterpret_cast<void*>(GetProcAddress(module, name));
                })) {
                FreeLibrary(amd.module);
                amd.module = nullptr;
                amd.why = std::string(kAmdLoader.name) + " lacks the FFX API's functions";
            } else {
                amd.api.source = std::string("AMD ") + kAmdLoader.name + " (" + text(dir) + ")";
            }
        }
        // Held while the DLLs can be in use, that is for good once loaded.
        if (amd.module == nullptr) {
            if (loader) CloseHandle(loader);
            if (upscaler) CloseHandle(upscaler);
        }
    }
    if (amd.module == nullptr) {
        why = amd.why;
        if (amd_files() == AmdFiles::kMissing) amd.tried = false; // (the launcher may get them while the game runs)
        api = Api{};
        return false;
    }
    api = amd.api;
    return true;
#elif defined(TTT2_FSR4_BRIDGE)
    // Linux: AMD ships FSR 4 for Windows only, as these two DLLs. ffx-vk-linux (a third-party MIT library that loads
    // AMD's unchanged DLLs into a Linux program and gives it AMD's FFX API) runs them here. Neither is part of this
    // program: the launcher's Get FSR 4 downloads both and builds the library on the player's PC
    // (tools/characters/ttt2char/fsr4.py), into amd_directory() with bridge.ini, which names the library and its
    // SHA-256. Loaded only when AMD's files are AMD's (as on Windows) and the library is the one built there.
    static BridgeModule bridge;
    std::lock_guard lock(bridge.mutex);
    if (!bridge.tried) {
        bridge.tried = true;
        const std::filesystem::path dir = amd_directory();
        const std::filesystem::path record = dir / "bridge.ini";
        std::error_code ec;
        std::map<std::string, std::string> values;
        if (dir.empty()) bridge.why = "HOME is not set";
        else if (!std::filesystem::is_regular_file(record, ec))
            bridge.why = "no FSR 4 files in " + dir.string() +
                         " (the launcher's Get FSR 4, in Settings > Display > Upscaling, puts them there)";
        else if (values = read_record(record); values["bridge"].empty() ||
                                               values["bridge"].find('/') != std::string::npos ||
                                               values["bridge_sha256"].size() != 64)
            bridge.why = record.string() + " does not name the FSR 4 library: run Get FSR 4 again";
        else if (!amd_file_is_amds(dir, kAmdUpscaler, bridge.why) || !amd_file_is_amds(dir, kAmdLoader, bridge.why)) {
        } else {
            const std::filesystem::path library = dir / values["bridge"];
            uint64_t size = 0;
            std::string sha256;
            if (!file_digest(library, size, sha256, bridge.why)) {
            } else if (sha256 != values["bridge_sha256"]) {
                bridge.why = library.string() + " is not the library Get FSR 4 built (SHA-256 " + sha256 +
                             ", bridge.ini says " + values["bridge_sha256"] + "): run Get FSR 4 again";
            } else {
                // (The bridge rewrites the FP8 shaders' matrix conversions to VK_EXT_cooperative_matrix_maintenance1's
                // form when told the device has it enabled: RADV has no other. A value the player set stays.)
                setenv("FFXVK_COOPMAT_MAINTENANCE1", g_coopmat_conversions ? "1" : "0", 0);
                bridge.handle = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
                if (bridge.handle == nullptr) {
                    const char* e = dlerror();
                    bridge.why = "the FSR 4 library does not load (" + std::string(e ? e : "?") + ")";
                }
            }
        }
        if (bridge.handle != nullptr) {
            using LoadFn = int (*)(const char*);
            using ErrorFn = const char* (*)();
            void* handle = bridge.handle;
            const auto load = reinterpret_cast<LoadFn>(dlsym(handle, "ffxvkLoad"));
            const auto error = reinterpret_cast<ErrorFn>(dlsym(handle, "ffxvkError"));
            if (load == nullptr || error == nullptr ||
                !resolve_entry_points(bridge.api, [handle](const char* name) { return dlsym(handle, name); })) {
                bridge.why = "the FSR 4 library lacks ffxvkLoad or the FFX API's functions";
            } else if (load(dir.c_str()) != 0) {
                const char* e = error();
                bridge.why = "ffx-vk-linux does not load AMD's DLLs (" + std::string(e ? e : "?") + ")";
                bridge.api = Api{};
            } else {
                bridge.api.source = std::string("AMD ") + kAmdUpscaler.name + " through ffx-vk-linux (" +
                                    dir.string() + ")";
            }
            // (A library that loaded stays: AMD's code in it may have started threads.)
            if (bridge.api.create == nullptr) bridge.handle = nullptr;
        }
    }
    if (bridge.api.create == nullptr) {
        why = bridge.why;
        if (amd_files() == AmdFiles::kMissing) bridge.tried = false; // (the launcher may get them while the game runs)
        api = Api{};
        return false;
    }
    api = bridge.api;
    return true;
#else
    // Other systems: AMD ships FSR 4 for Windows only (Linux takes it through ffx-vk-linux, an x86-64 library).
    api = Api{};
    why = "AMD ships FSR 4 for Windows only (and for x86-64 Linux through ffx-vk-linux)";
    return false;
#endif
}

} // namespace cafe::gpu::vk::upscale
