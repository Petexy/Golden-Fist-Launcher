# SPDX-License-Identifier: MIT
# libttt2_nr.so (NVIDIA Ada+ backend): implements runtime/src/gpu/vulkan/nr_plugin.h (ABI v5) using OpenDLSS-NR.
# Leaves nr_plugin.h, plugins/nr/, and dlss5.lock.json completely untouched so AMD RDNA 4 recipe_id is unchanged.
cmake_minimum_required(VERSION 3.20)
project(ttt2_nr_nvidia LANGUAGES C CXX)

set(TTT2_NR_NV_SOURCE "" CACHE PATH "OpenDLSS-NR checkout (github.com/maanHimself/OpenDLSS-NR, MIT)")
set(TTT2_NR_ABI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/gpu/vulkan" CACHE PATH "folder with nr_plugin.h")
set(TTT2_NR_SHARED_SHADERS "${CMAKE_CURRENT_SOURCE_DIR}/../nr/src" CACHE PATH "read-only folder with nr_compose.comp / nr_motion.comp")

if(NOT TTT2_NR_NV_SOURCE OR NOT EXISTS "${TTT2_NR_NV_SOURCE}/src/nr_graph.cpp")
    message(FATAL_ERROR "set TTT2_NR_NV_SOURCE to an OpenDLSS-NR checkout")
endif()
if(NOT EXISTS "${TTT2_NR_ABI_DIR}/nr_plugin.h")
    message(FATAL_ERROR "nr_plugin.h not found in TTT2_NR_ABI_DIR=${TTT2_NR_ABI_DIR}")
endif()

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Vulkan REQUIRED)
find_package(Threads REQUIRED)
find_program(TTT2_NR_GLSLANG NAMES glslangValidator glslang REQUIRED)

function(compile_spv out_var src sym)
    set(out_h "${CMAKE_CURRENT_BINARY_DIR}/${sym}.h")
    add_custom_command(OUTPUT "${out_h}"
        COMMAND "${TTT2_NR_GLSLANG}" -V --target-env vulkan1.3 --vn "${sym}" "${src}" -o "${out_h}"
        DEPENDS "${src}"
        COMMENT "glslang ${src}")
    set(${out_var} "${out_h}" PARENT_SCOPE)
endfunction()

compile_spv(pre_h     "${CMAKE_CURRENT_SOURCE_DIR}/src/nr_nv_preprocess.comp" ttt2_nr_nv_preprocess_spv)
compile_spv(comp_h    "${CMAKE_CURRENT_SOURCE_DIR}/src/nr_nv_composite.comp"  ttt2_nr_nv_composite_spv)
compile_spv(compose_h "${TTT2_NR_SHARED_SHADERS}/nr_compose.comp"             ttt2_nr_compose_spv)
compile_spv(motion_h  "${TTT2_NR_SHARED_SHADERS}/nr_motion.comp"              ttt2_nr_motion_spv)

set(nv_src "${TTT2_NR_NV_SOURCE}/src")
set(volk_c "${TTT2_NR_NV_SOURCE}/tools/volk/volk.c")

add_library(ttt2_nr SHARED
    src/ttt2_nr_nvidia.cpp
    src/nr_nv_device.cpp
    "${pre_h}"
    "${comp_h}"
    "${compose_h}"
    "${motion_h}"
    "${nv_src}/vk_context.cpp"
    "${nv_src}/nr_model.cpp"
    "${nv_src}/kernels.cpp"
    "${nv_src}/nr_graph.cpp"
    "${nv_src}/reference.cpp"
    "${volk_c}")

target_include_directories(ttt2_nr PRIVATE
    "${TTT2_NR_ABI_DIR}"
    "${nv_src}"
    "${TTT2_NR_NV_SOURCE}/tools/volk"
    "${CMAKE_CURRENT_BINARY_DIR}"
    src)

target_compile_definitions(ttt2_nr PRIVATE NDEBUG VK_ENABLE_BETA_EXTENSIONS)
target_compile_options(ttt2_nr PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-include;cstring>")
set_source_files_properties(
    "${nv_src}/vk_context.cpp"
    "${nv_src}/nr_model.cpp"
    "${nv_src}/kernels.cpp"
    "${nv_src}/nr_graph.cpp"
    "${nv_src}/reference.cpp"
    PROPERTIES COMPILE_OPTIONS "-w")
set_source_files_properties("${volk_c}" PROPERTIES COMPILE_OPTIONS "-w")

target_link_libraries(ttt2_nr PRIVATE Vulkan::Vulkan Threads::Threads ${CMAKE_DL_LIBS})
set_target_properties(ttt2_nr PROPERTIES
    OUTPUT_NAME ttt2_nr
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(UNIX)
    target_link_options(ttt2_nr PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map"
        "-Wl,--no-undefined")
    set_property(TARGET ttt2_nr APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map")
endif()
