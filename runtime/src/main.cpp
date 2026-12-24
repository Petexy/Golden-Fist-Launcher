#include "title/fighter_detail.h"
#include "cafe/export.h"
#include "cafe/generated.h"
#include "cafe/guest.h"
#include "cafe/layout.h"
#include "cafe/runtime.h"
#include "cafe/sysmem.h"
#include "cafe/vfs.h"

#include "gpu/backend.h"
#include "gpu/dlss5.h"

#include "host/audio.h"
#include "host/fast_cores.h"
#include "host/game_settings.h"
#include "host/memory_order.h"
#include "host/window.h"
#include "install.h"
#include "title/controllers.h"
#include "title/language.h"
#include "title/paint.h"
#include "title/player_name.h"
#include "title/presentation.h"
#include "title/roster.h"
#include "title/solo_ghost.h"
#include "title/transformation.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

namespace cafe::os {
void init_heaps(uint32_t mem2_begin);
void set_system_language(uint32_t language);
int run_main_thread(uint32_t entry, uint32_t argc, uint32_t argv, uint32_t stack_size,
                    uint32_t sda_base, uint32_t sda2_base);
} // namespace cafe::os

namespace {

void usage(const char* argv0) {
    std::fprintf(stderr,
                 "usage: %s [GAME]\n"
                 "       %s --install [GAME [FOLDER]] [--no-launcher]\n"
                 "       %s --update [FOLDER]\n"
                 "       %s --precompile\n"
                 "  GAME is the title's .wua archive, or a folder with code/,\n"
                 "  content/ and meta/; without it the installed game runs.\n"
                 "  --install copies the game, this executable and its icon into\n"
                 "  FOLDER (chosen in a dialog when not given) and adds it to the\n"
                 "  application menu; --update copies this executable into the\n"
                 "  install after a rebuild. Saves go to $TTT2_SAVE_DIR, default\n"
                 "  ~/.local/share/ttt2/save. Fullscreen, the resolution and the\n"
                 "  frame rate come from $XDG_CONFIG_HOME/ttt2/display.ini (default\n"
                 "  ~/.config/ttt2/display.ini; the launcher's Settings write it),\n"
                 "  read when the game starts. TTT2_FULLSCREEN, TTT2_SCALE and\n"
                 "  TTT2_FPS win over it. --precompile makes ready the shaders the\n"
                 "  game has used on this computer, without starting it.\n",
                 argv0, argv0, argv0, argv0);
}

// Objects the game imports as data are created by the library that owns
// them; anything the runtime does not provide yet stays zeroed.
void init_data_imports() {
    for (size_t i = 0; i < cafe_guest_import_count; ++i) {
        const cafe::GuestImport& import = cafe_guest_imports[i];
        if (!import.is_data) continue;
        if (const cafe::DataExport* data = cafe::find_data_export(import.module, import.name)) {
            data->initialize(import.address);
        } else {
            std::fprintf(stderr, "ttt2: warning: data import %s:%s is not provided\n", import.module,
                         import.name);
        }
    }
}

uint32_t guest_strdup(const char* text) {
    const uint32_t address = cafe::system_alloc(static_cast<uint32_t>(std::strlen(text) + 1));
    std::memcpy(cafe::guest_pointer(address), text, std::strlen(text) + 1);
    return address;
}

// Sees to it that the game's threads find each other's data in order: the
// processor does it, or the generated code was compiled to (slower). False
// if neither. TTT2_MEMORY_ORDER=software leaves it to the generated code.
bool order_memory() {
    const char* asked = std::getenv("TTT2_MEMORY_ORDER");
    const bool software = cafe_program_info.ordered_memory;
    if (software && asked != nullptr && std::strcmp(asked, "software") == 0) {
        cafe::host::set_x86_memory_order(false);
    } else if (cafe::host::set_x86_memory_order(true)) {
        return true;
    }
#if defined(__aarch64__)
    cafe::guest_barriers = software; // (the runtime's part: cafe/guest.h)
#endif
    return software;
}

#if defined(__ANDROID__) && defined(__x86_64__)
// The generated code is compiled for x86-64-v3 (CMakeLists.txt), as on the
// PC, where the launcher's builder checks the processor first. Android's
// x86-64 devices are mostly the emulator, whose default processor lacks
// AVX2, FMA and BMI2: said here rather than as an illegal instruction. The
// whole level is asked (x86-64-v2 and AVX, AVX2, BMI1, BMI2, F16C, FMA,
// LZCNT, MOVBE, as the compiler's runtime tells them), as the compiler may
// use any of it.
void check_processor() {
    __builtin_cpu_init();
    if (!__builtin_cpu_supports("x86-64-v3")) {
        cafe::fatal("this processor lacks part of x86-64-v3 (AVX, AVX2, BMI1, BMI2, F16C, FMA, LZCNT, MOVBE,\n"
                    "  SSE4.2, POPCNT...), which the game program is built for\n"
                    "  (Android's emulator gives the PC's processor with -qemu -cpu host)");
    }
}
#endif

} // namespace

#if defined(__ANDROID__)
// Android: android/app.cpp runs this, from the program's main (adb shell)
// or from the app's SDL_main (the game as the app's shared object).
#define main ttt2_main
#endif
int main(int argc, char** argv) {
    using namespace cafe;
#if defined(__ANDROID__) && defined(__x86_64__)
    check_processor();
#endif
    const bool ordered = order_memory(); // (before any other thread)
    if (host::prefer_fast_cores()) std::fprintf(stderr, "ttt2: CPU: fast and slow cores: the game asks for fast ones\n");
    if (argc >= 2 && (std::strcmp(argv[1], "--install") == 0 || std::strcmp(argv[1], "--update") == 0)) {
        return install::run(std::vector<std::string>(argv + 1, argv + argc));
    }
    if (argc == 2 && std::strcmp(argv[1], "--precompile") == 0) return cafe::gpu::precompile_shaders();
    if (argc == 2 && std::strcmp(argv[1], "--dlss5-check") == 0) return cafe::gpu::dlss5::check_command();
    if (argc == 2 && std::strcmp(argv[1], "--dlss5-prepare") == 0) return cafe::gpu::dlss5::prepare_command();
    if (argc >= 2 && std::strcmp(argv[1], "--reduce-fighters") == 0) return cafe::title::fighter_detail::command_line(argc, argv);
    if (argc >= 2 && (std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0)) {
        usage(argv[0]);
        return 0;
    }
    std::filesystem::path game;
    if (argc == 2) {
        game = argv[1];
    } else if (const auto installed = install::installed_game(); argc == 1 && installed) {
        game = *installed;
    } else {
        usage(argv[0]);
        return 2;
    }
    if (!ordered) {
        fatal("this processor does not order memory as x86-64 does, and the game program was built for one that does:\n"
              "  build it again on this computer");
    }
#if defined(__aarch64__)
    if (cafe_program_info.ordered_memory_way == 2 && !host::load_acquire_pc()) {
        fatal("the game program was built for processors with LDAPR (ARMv8.3's LRCPC), and this one has none:\n"
              "  build it again on this computer");
    }
#endif
    install::configure_user_paths();
    install_fault_handler();
    vfs::open_game(game);
    if (const char* save = std::getenv("TTT2_SAVE_DIR")) {
        vfs::set_save_root(save);
    } else {
#ifdef _WIN32
        const char* data = std::getenv("LOCALAPPDATA");
        if (!data) fatal("LOCALAPPDATA is unavailable; set TTT2_SAVE_DIR");
        vfs::set_save_root(std::filesystem::path(data) / "TTT2Ultimate/save");
#else
        const char* home = std::getenv("HOME");
        vfs::set_save_root(std::filesystem::path(home ? home : ".") / ".local/share/ttt2/save");
#endif
    }
    const auto rpx = vfs::read_whole("/vol/code/Tekken.rpx");
    if (!rpx) fatal("the game source has no code/Tekken.rpx");
    reserve_guest_memory();
    gpu::prepare_guest_memory();
    init_system_heap();
    const LoadedImage image = load_image(*rpx);
    build_dispatch_table();
    os::init_heaps(image.data_end);
    init_data_imports();
    // game.ini, read once: the console's language the title reads, and the
    // player's name.
    const host::game::Loaded game_settings = host::game::load(host::game::file_path());
    for (const std::string& line : game_settings.log) std::fprintf(stderr, "ttt2: %s\n", line.c_str());
    const host::game::Language& language = host::game::language_of(game_settings.settings);
    os::set_system_language(language.wiiu);
    title::language::set(language);
    std::fprintf(stderr, "ttt2: the console's language: %.*s (cafe.language %u%s)\n",
                 static_cast<int>(language.name.size()), language.name.data(), language.wiiu,
                 language.added ? "; the port's own texts over English's" : "");
    title::prepare_presentation();
    title::prepare_controllers();
    title::prepare_paint();
    title::prepare_roster();
    title::prepare_subtitles();
    title::prepare_solo_ghost_battle();
    title::prepare_player_name(game_settings.settings.player_name);
    title::transformation::prepare(game_settings.settings.tag_transforms);
    {
        // The on-screen gamepad: with no line, shown while no controller is
        // in use on a phone, never on a computer.
        using host::game::TouchGamepad;
        const TouchGamepad touch = game_settings.settings.touch_gamepad;
#if defined(__ANDROID__)
        constexpr TouchGamepad kOwn = TouchGamepad::kAuto;
#else
        constexpr TouchGamepad kOwn = TouchGamepad::kOff;
#endif
        const TouchGamepad mode = touch == TouchGamepad::kDefault ? kOwn : touch;
        host::set_touch_gamepad(mode == TouchGamepad::kAuto     ? host::touch_pad::Mode::kAuto
                                : mode == TouchGamepad::kAlways ? host::touch_pad::Mode::kAlways
                                                                : host::touch_pad::Mode::kOff);
    }
    title::prepare_customize_select();
    std::fprintf(stderr, "ttt2: loaded image, entry 0x%08X, %zu/%zu guest entries compiled\n",
                 image.entry_point, cafe_program_info.compiled_entries,
                 cafe_program_info.total_entries);

    // argv[0] is the executable name, as the Cafe loader passes it.
    const uint32_t guest_argv = system_alloc(8);
    *reinterpret_cast<uint32_t*>(guest_pointer(guest_argv)) = __builtin_bswap32(guest_strdup("Tekken.rpx"));
    const auto run = [&] {
        return os::run_main_thread(image.entry_point, 1, guest_argv, image.stack_size, image.sda_base,
                                   image.sda2_base);
    };
    // The window's event loop needs the process's main thread; the title
    // runs beside it. TTT2_GPU=null runs headless, TTT2_GPU=offscreen
    // renders without a window (on the title's thread too).
    const char* gpu = std::getenv("TTT2_GPU");
    const bool offscreen = gpu && std::strcmp(gpu, "offscreen") == 0;
    if (offscreen) host::open_offscreen();
    const bool headless = (gpu && std::strcmp(gpu, "null") == 0) || offscreen ||
                          !host::open_window("Tekken Tag Tournament 2");
    if (!headless) {
        std::vector<uint8_t> icon;
        uint32_t width = 0, height = 0;
        if (const auto tga = vfs::read_whole("/vol/meta/iconTex.tga"); tga && install::decode_tga(*tga, icon, width, height)) {
            host::set_window_icon(icon, width, height);
        }
    }
    host::open_audio();
    if (offscreen) host::start_test_keys();
    if (headless) {
        const int result = run();
        gpu::finish_cache_writes();
        gpu::dlss5::started(); // (a normal end: no crash, however soon)
        return result;
    }
    std::atomic<bool> finished{false};
    int result = 0;
    std::thread title([&] {
        result = run();
        finished = true;
    });
    if (!host::run_event_loop([&] { return finished.load(); })) { // window closed
        gpu::finish_cache_writes();
        gpu::dlss5::started();
        std::_Exit(0);
    }
    title.join();
    gpu::finish_cache_writes();
    gpu::dlss5::started();
    return result;
}
