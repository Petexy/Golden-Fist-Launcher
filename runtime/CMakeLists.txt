set(TTT2_INSTALL_SOURCE src/install.cpp)
if(NOT WIN32)
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
endif()
find_package(ZLIB REQUIRED)

# Linked as objects, not an archive: strong import implementations here must
# replace the weak defaults in the generated imports.cpp, and the export
# registrations must not be dropped by the linker.
add_library(cafe_runtime OBJECT
    src/memory.cpp
    src/loader.cpp
    src/dispatch.cpp
    src/diagnostics.cpp
    src/exports.cpp
    src/sysmem.cpp
    src/os/thread.cpp
    src/os/sync.cpp
    src/os/alarm.cpp
    src/os/heap.cpp
    src/os/dynload.cpp
    src/os/coreinit_misc.cpp
    src/os/guest_format.cpp
    src/os/nn_services.cpp
    src/os/proc_ui.cpp
    src/os/system_config.cpp
    src/os/input.cpp
    src/os/fs.cpp
    src/os/ax.cpp
    src/os/snd_user.cpp
    src/os/network.cpp
    src/os/swkbd.cpp
    src/os/erreula.cpp
    src/os/dmae.cpp
    src/os/hardware.cpp
    src/vfs.cpp
    src/wua.cpp
    ${TTT2_INSTALL_SOURCE}
    src/gpu/command_processor.cpp
    src/gpu/display.cpp
    src/gpu/dlss5.cpp
    src/gpu/looks.cpp
    src/gpu/nr_panel.cpp
    src/gpu/null_backend.cpp
    src/gpu/overlay.cpp
    src/gpu/replacements.cpp
    src/gpu/shader_dump.cpp
    src/gpu/tiling.cpp
    src/gpu/vulkan/context.cpp
    src/gpu/vulkan/draw.cpp
    src/gpu/vulkan/formats.cpp
    src/gpu/vulkan/guest_caches.cpp
    src/gpu/vulkan/interpolate.cpp
    src/gpu/vulkan/live_settings.cpp
    src/gpu/room_light.cpp
    src/gpu/studio.cpp
    src/gpu/vulkan/room_tracer.cpp
    src/gpu/vulkan/room_tracer_points.cpp
    src/gpu/stage_load.cpp
    src/gpu/vulkan/memory_watch.cpp
    src/gpu/vulkan/ray_light.cpp
    src/gpu/vulkan/ray_shadows.cpp
    src/gpu/vulkan/nr.cpp
    src/gpu/vulkan/nr_heads.cpp
    src/gpu/vulkan/nr_scenery.cpp
    src/gpu/vulkan/backdrop.cpp
    src/gpu/vulkan/bench.cpp
    src/gpu/vulkan/overlay.cpp
    src/gpu/vulkan/present.cpp
    src/gpu/vulkan/png.cpp
    src/gpu/vulkan/renderer.cpp
    src/gpu/vulkan/shadows.cpp
    src/gpu/vulkan/stream_out.cpp
    src/gpu/vulkan/targets.cpp
    src/gpu/vulkan/textures.cpp
    src/gpu/vulkan/upscale.cpp
    src/gpu/vulkan/upscale_gsr2.cpp
    src/gpu/vulkan/framegen.cpp
    src/gpu/vulkan/upscale_motion.cpp
    src/gpu/vulkan/stretch_check.cpp
    src/host/audio.cpp
    src/host/background_thread.cpp
    src/host/display_settings.cpp
    src/host/game_settings.cpp
    src/host/get_fsr4.cpp
    src/host/keymap.cpp
    src/host/touch_pad.cpp
    src/host/touch_pad_look.cpp
    src/host/valve_hid.cpp
    src/host/window.cpp
    src/gx2/cbpool.cpp
    src/gx2/display.cpp
    src/gx2/draw.cpp
    src/gx2/format.cpp
    src/gx2/gx2r.cpp
    src/gx2/registers.cpp
    src/gx2/shader.cpp
    src/gx2/state.cpp
    src/gx2/surface.cpp
    src/gx2/texture.cpp
    src/title/fight_camera.cpp
    src/title/fight_replay.cpp
    src/title/fighter_detail.cpp
    src/title/improved_models.cpp
    src/title/coats.cpp
    src/title/giant_body.cpp
    src/title/framedata.cpp
    src/title/gauge.cpp
    src/title/fighter_heads.cpp
    src/title/fighter_vectors.cpp
    src/title/graphics_room.cpp
    src/title/skinning_wait.cpp
    src/title/spring_bones.cpp
    src/title/input_delay.cpp
    src/title/snow_field.cpp
    src/title/stage_light.cpp
    src/title/paint.cpp
    src/title/player_name.cpp
    src/title/controllers.cpp
    src/title/practice.cpp
    src/title/test_room.cpp
    src/title/unseen.cpp
    src/title/presentation.cpp
    src/title/roster.cpp
    src/title/select_light.cpp
    src/title/select_models.cpp
    src/title/select_voice.cpp
    src/title/graphics_menu.cpp
    src/title/solo_ghost.cpp
    src/title/transformation.cpp
    src/title/warp.cpp
    src/title/wide_view.cpp)
target_include_directories(cafe_runtime PUBLIC include PRIVATE src)
target_compile_features(cafe_runtime PUBLIC cxx_std_20)
# The importer's mesh decimator (C, our own), for the fighters' detail (src/title/fighter_detail.h): the same file
# the Python importer compiles on the player's computer.
target_sources(cafe_runtime PRIVATE ${CMAKE_SOURCE_DIR}/tools/characters/ttt2char/convert/decimate.c)
if(ANDROID)
    # The game's ways in on Android (main for adb shell, SDL_main for the app), and the app's GPU check.
    target_sources(cafe_runtime PRIVATE src/android/app.cpp src/android/perf_hint.cpp)
    target_link_libraries(cafe_runtime PUBLIC log)
    add_library(ttt2check SHARED src/android/gpu_check.cpp)
    target_compile_features(ttt2check PRIVATE cxx_std_20)
    target_include_directories(ttt2check PRIVATE src)
    target_compile_options(ttt2check PRIVATE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)
    target_link_libraries(ttt2check PRIVATE log ${CMAKE_DL_LIBS})
    target_link_options(ttt2check PRIVATE -Wl,--no-undefined
        -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/android/check.map)
    set_target_properties(ttt2check PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
        LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/android/check.map)
    # The app's build process starts ttt2-build through it (the .wua's open file inherited: src/android/spawn.c).
    add_library(ttt2spawn SHARED src/android/spawn.c)
    target_compile_options(ttt2spawn PRIVATE -Wall -Wextra -Wpedantic)
    target_link_options(ttt2spawn PRIVATE -Wl,--no-undefined
        -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/android/check.map)
    set_target_properties(ttt2spawn PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
        LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/android/check.map)
    # Turnip on Adreno GPUs (src/android/driver.cpp, ARM64): libadrenotools (BSD-2-Clause), its source fetched
    # pinned by tools/android/build.sh; its hook libraries go into the app with libttt2driver.so.
    set(TTT2_ADRENOTOOLS_DIR "" CACHE PATH "libadrenotools' source (with lib/linkernsbypass), ARM64 only")
    if(TTT2_ADRENOTOOLS_DIR)
        add_subdirectory(${TTT2_ADRENOTOOLS_DIR} ${CMAKE_BINARY_DIR}/adrenotools EXCLUDE_FROM_ALL)
        add_library(ttt2driver SHARED src/android/driver.cpp)
        target_compile_features(ttt2driver PRIVATE cxx_std_20)
        target_compile_options(ttt2driver PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
        target_link_libraries(ttt2driver PRIVATE adrenotools log ${CMAKE_DL_LIBS})
        target_link_options(ttt2driver PRIVATE -Wl,--no-undefined
            -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/android/check.map)
        set_target_properties(ttt2driver main_hook file_redirect_hook gsl_alloc_hook hook_impl PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
        set_target_properties(ttt2driver PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/android/check.map)
    endif()
endif()
find_package(Vulkan REQUIRED)
find_package(SDL3 REQUIRED CONFIG)
set(TTT2_VULKAN Vulkan::Vulkan)
# GLSL -> SPIR-V at run time.
if(WIN32)
    target_include_directories(cafe_runtime PRIVATE ${CMAKE_SOURCE_DIR}/third_party/shaderc/libshaderc/include)
    target_link_libraries(cafe_runtime PUBLIC bcrypt winpthread ole32 shell32 uuid)
elseif(ANDROID)
    # The NDK's shaderc, as tools/android/build.sh builds it (one static archive with glslang and SPIRV-Tools).
    find_library(SHADERC_LIBRARY NAMES shaderc_combined REQUIRED)
    find_path(SHADERC_INCLUDE_DIR shaderc/shaderc.h REQUIRED)
    target_include_directories(cafe_runtime PRIVATE ${SHADERC_INCLUDE_DIR})
    target_link_libraries(cafe_runtime PUBLIC OpenSSL::Crypto)
    target_compile_definitions(cafe_runtime PRIVATE VK_USE_PLATFORM_ANDROID_KHR)
else()
    find_library(SHADERC_LIBRARY NAMES shaderc_shared REQUIRED)
    target_link_libraries(cafe_runtime PUBLIC OpenSSL::Crypto)
endif()
if(WIN32 OR ANDROID)
    # Vulkan by function pointers (gpu/vulkan/loader.h), not linked to the system's loader: on Android it may come from
    # a driver of the game's own; a Windows PC's vulkan-1.dll may be older than its driver, without Vulkan 1.3's
    # functions. volk (MIT, pinned), its header only (compiled in loader.cpp; not its CMake project).
    include(FetchContent)
    FetchContent_Declare(volk URL https://github.com/zeux/volk/archive/refs/tags/vulkan-sdk-1.4.335.0.tar.gz
        URL_HASH SHA256=ca2beb1ab9bf272895bc0152ef29b437d178d837bae4a76d0022b7bbafb3c483
        SOURCE_SUBDIR sources-only)
    FetchContent_MakeAvailable(volk)
    # Every target that calls Vulkan is compiled so: a call by name in one that is not would be a call of the pointer
    # itself, which has the function's name.
    function(ttt2_vulkan_by_pointers target)
        target_include_directories(${target} PRIVATE ${volk_SOURCE_DIR})
        target_compile_definitions(${target} PRIVATE VK_NO_PROTOTYPES)
        target_compile_options(${target} PRIVATE "SHELL:-include volk.h")
    endfunction()
    target_sources(cafe_runtime PRIVATE src/gpu/vulkan/loader.cpp)
    ttt2_vulkan_by_pointers(cafe_runtime)
    set(TTT2_VULKAN Vulkan::Headers)
endif()
if(WIN32)
    set(TTT2_SHADERC_INCLUDE_DIR ${CMAKE_SOURCE_DIR}/third_party/shaderc/libshaderc/include)
elseif(ANDROID)
    set(TTT2_SHADERC_INCLUDE_DIR ${SHADERC_INCLUDE_DIR})
endif()
# Upscaling (FSR) through AMD's FFX API: ttt2_upscale, with the built-in FSR 3.1 off Android.
include(fsr3.cmake)
if(WIN32)
    ttt2_vulkan_by_pointers(ttt2_fsr3)
endif()
# And with Snapdragon GSR 1: ttt2_gsr1, everywhere.
include(gsr.cmake)
target_link_libraries(cafe_runtime PUBLIC cafe_rpx cafe_title ZArchive::zarchive amd_addrlib cafe_latte
    ${TTT2_VULKAN} SDL3::SDL3 ${SHADERC_LIBRARY} ttt2_upscale ttt2_gsr1)
# Vulkan structures are initialised with only their sType.
target_compile_options(cafe_runtime PRIVATE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)

# The stages with traced light: a file each in gpu/stages/, whose function has its name.
file(GLOB TTT2_STAGES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/src/gpu/stages CONFIGURE_DEPENDS src/gpu/stages/*.cpp)
set(TTT2_STAGE_FILES)
set(TTT2_STAGE_NAMES)
set(TTT2_STAGE_LIST)
foreach(file IN LISTS TTT2_STAGES)
    get_filename_component(name ${file} NAME_WE)
    list(APPEND TTT2_STAGE_FILES src/gpu/stages/${file})
    string(APPEND TTT2_STAGE_NAMES "const Hand& ${name}();\n")
    string(APPEND TTT2_STAGE_LIST "&${name}(), ")
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/stages/all_hands.cpp CONTENT "// (runtime/CMakeLists.txt)
#include \"gpu/stage_scene.h\"

namespace cafe::gpu::stage {
@TTT2_STAGE_NAMES@
std::span<const Hand* const> all_hands() {
    static const Hand* const all[] = {@TTT2_STAGE_LIST@};
    return all;
}

} // namespace cafe::gpu::stage
" @ONLY)

# The title's file formats and the pictures and texts made from them
# (title/): no runtime, so tests use them on synthetic data.
add_library(cafe_title STATIC
    src/gpu/stage_files.cpp
    src/gpu/stage_fireworks.cpp
    ${TTT2_STAGE_FILES}
    ${CMAKE_CURRENT_BINARY_DIR}/stages/all_hands.cpp
    src/gpu/stage_scene.cpp
    src/title/archive.cpp
    src/title/command_list.cpp
    src/title/draw.cpp
    src/title/font.cpp
    src/title/graphics_rows.cpp
    src/title/image.cpp
    src/title/item_names.cpp
    src/title/language.cpp
    src/title/lettering.cpp
    src/title/menudata.cpp
    src/title/pictures.cpp
    src/title/polish_pictures.cpp
    src/title/subtitles.cpp
    src/title/text.cpp
    src/title/title_screen.cpp)
target_include_directories(cafe_title PUBLIC src)
target_compile_features(cafe_title PUBLIC cxx_std_20)
target_link_libraries(cafe_title PUBLIC ZLIB::ZLIB)
target_compile_options(cafe_title PRIVATE -Wall -Wextra -Wpedantic)

# Latte shader decoding and translation, shared by the runtime and tools.
add_library(cafe_latte STATIC
    src/latte/isa.cpp
    src/latte/decode.cpp
    src/latte/disassemble.cpp
    src/latte/environment.cpp
    src/latte/shadow_lookup.cpp
    src/latte/traced_light.cpp
    src/latte/translate.cpp)
target_include_directories(cafe_latte PUBLIC src)
target_compile_features(cafe_latte PUBLIC cxx_std_20)
target_compile_options(cafe_latte PRIVATE -Wall -Wextra -Wpedantic)

add_executable(cafe-shader src/latte/cafe_shader_main.cpp)
target_link_libraries(cafe-shader PRIVATE cafe_latte ${SHADERC_LIBRARY})
if(ANDROID)
    target_include_directories(cafe-shader PRIVATE ${SHADERC_INCLUDE_DIR})
endif()
target_compile_options(cafe-shader PRIVATE -Wall -Wextra -Wpedantic)
