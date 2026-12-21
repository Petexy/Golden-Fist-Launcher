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

#ifdef _WIN32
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
        api = Api{};
        return false;
    }
    api = amd.api;
    return true;
#else
    // Linux: AMD ships FSR 4 for Windows only. A bridge that runs AMD's Windows DLLs in a Linux process (built by the
    // launcher on the player's PC, never part of this repository) would go here: dlopen of the bridge library in
    // amd_directory(), its files checked as on Windows, then resolve_entry_points() with dlsym.
    api = Api{};
    why = "AMD ships FSR 4 for Windows only";
    return false;
#endif
}

} // namespace cafe::gpu::vk::upscale
