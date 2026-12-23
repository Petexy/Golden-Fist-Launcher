# SPDX-License-Identifier: MIT
# libttt2_nr.so / ttt2_nr.dll: the optional neural-rendering plugin (runtime/src/gpu/vulkan/nr_plugin.h), built on the
# player's PC from the DLSSNR-AMD source the launcher fetched, given as TTT2_NR_SOURCE. Not part of the top-level build;
# nothing of DLSSNR-AMD (code, shaders, tables) is in this repository.
#
#   cmake -S plugins/nr -B <build> -DTTT2_NR_SOURCE=<DLSSNR-AMD source, tag v0.1.1-alpha-hotfix>
#   cmake --build <build>
#   python3 -I plugins/nr/tools/build_nr_root.py --source <the same> --out <engine root>
cmake_minimum_required(VERSION 3.20)
project(ttt2_nr LANGUAGES CXX)

# The engine has a tree of its own for each system: the Windows one's shaders are written for AMD's own driver there
# (32 KB of shared memory in a workgroup, loops its compiler does well with).
if(WIN32)
    set(tree windows)
else()
    set(tree linux)
endif()

set(TTT2_NR_SOURCE "" CACHE PATH "DLSSNR-AMD checkout (gitlab.com/mochizuki0323/DLSSNR-AMD, MIT)")
set(TTT2_NR_ABI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/gpu/vulkan" CACHE PATH "folder with nr_plugin.h")
if(NOT TTT2_NR_SOURCE OR NOT EXISTS "${TTT2_NR_SOURCE}/${tree}/src/core/nr_runtime.cpp")
    message(FATAL_ERROR "set TTT2_NR_SOURCE to a DLSSNR-AMD checkout (${tree}/src/core/nr_runtime.cpp not found)")
endif()
if(NOT EXISTS "${TTT2_NR_ABI_DIR}/nr_plugin.h")
    message(FATAL_ERROR "nr_plugin.h not found in TTT2_NR_ABI_DIR=${TTT2_NR_ABI_DIR}")
endif()

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Vulkan REQUIRED)
find_package(Threads REQUIRED)
find_program(TTT2_NR_GLSLANG NAMES glslangValidator glslang REQUIRED)

set(core "${TTT2_NR_SOURCE}/${tree}/src/core")

# The engine's host side must be compiled with the constants its shaders were built with (it compares them with
# shader-constants.txt at startup): read them from the checkout's own architecture file, <tree>/build/arch/rdna4.sh.
file(READ "${TTT2_NR_SOURCE}/${tree}/build/arch/rdna4.sh" arch_text)
string(REGEX MATCH "NR_PRODUCT_DEFINES=\\(([^)]*)\\)" _ "${arch_text}")
if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR "NR_PRODUCT_DEFINES not found in ${tree}/build/arch/rdna4.sh")
endif()
string(REGEX MATCHALL "-D[A-Za-z0-9_]+(=[^ \t\r\n]+)?" arch_flags "${CMAKE_MATCH_1}")
set(arch_defines "")
foreach(flag IN LISTS arch_flags)
    string(SUBSTRING "${flag}" 2 -1 def)
    list(APPEND arch_defines "${def}")
endforeach()
list(LENGTH arch_defines arch_count)
message(STATUS "ttt2_nr: ${arch_count} engine constants from rdna4.sh")

# Our own compute passes, compiled to C arrays: the composition below the picture's size (nr_compose.comp) and the host's
# motion vectors + depth onto the network's grid (nr_motion.comp).
set(compose_h "${CMAKE_CURRENT_BINARY_DIR}/nr_compose_spv.h")
add_custom_command(OUTPUT "${compose_h}"
    COMMAND "${TTT2_NR_GLSLANG}" -V --target-env vulkan1.3 --vn ttt2_nr_compose_spv
            "${CMAKE_CURRENT_SOURCE_DIR}/src/nr_compose.comp" -o "${compose_h}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/nr_compose.comp"
    COMMENT "glslang nr_compose.comp")
set(motion_h "${CMAKE_CURRENT_BINARY_DIR}/nr_motion_spv.h")
add_custom_command(OUTPUT "${motion_h}"
    COMMAND "${TTT2_NR_GLSLANG}" -V --target-env vulkan1.3 --vn ttt2_nr_motion_spv
            "${CMAKE_CURRENT_SOURCE_DIR}/src/nr_motion.comp" -o "${motion_h}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/nr_motion.comp"
    COMMENT "glslang nr_motion.comp")

add_library(ttt2_nr SHARED
    src/ttt2_nr.cpp
    src/nr_device.cpp
    "${compose_h}"
    "${motion_h}"
    "${core}/nr_runtime.cpp"
    "${core}/nr_native_plan.cpp")
set_source_files_properties("${core}/nr_runtime.cpp" PROPERTIES COMPILE_DEFINITIONS "${arch_defines}")
# Upstream code: its own warnings are not ours to fix.
set_source_files_properties("${core}/nr_runtime.cpp" "${core}/nr_native_plan.cpp" PROPERTIES COMPILE_OPTIONS "-w")
target_include_directories(ttt2_nr PRIVATE "${core}" "${TTT2_NR_ABI_DIR}" "${CMAKE_CURRENT_BINARY_DIR}" src)
target_compile_definitions(ttt2_nr PRIVATE NDEBUG)
target_link_libraries(ttt2_nr PRIVATE Vulkan::Vulkan Threads::Threads ${CMAKE_DL_LIBS})
set_target_properties(ttt2_nr PROPERTIES
    OUTPUT_NAME ttt2_nr
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    set_target_properties(ttt2_nr PROPERTIES PREFIX "") # (ttt2_nr.dll)
    target_sources(ttt2_nr PRIVATE src/nr_paths_win.cpp)
    foreach(function
            _ZNSt3__14__fs10filesystem14__char_to_wideERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEEPwy
            _ZNSt3__14__fs10filesystem14__wide_to_charERKNS_12basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEEEPcy)
        target_link_options(ttt2_nr PRIVATE "-Wl,--wrap=${function}")
    endforeach()
    target_link_options(ttt2_nr PRIVATE -static) # (needs no DLL of the compiler's; only the marked functions leave it)
else()
    target_link_options(ttt2_nr PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map"
                                        "-Wl,--no-undefined")
    set_property(TARGET ttt2_nr APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map")
endif()
