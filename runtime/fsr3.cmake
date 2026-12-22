# Upscaling through AMD's FFX API (gpu/vulkan/upscale_provider.h), included by runtime/CMakeLists.txt.
#
# ttt2_ffx_api   AMD's public FFX API headers of FidelityFX SDK 2.4.0 (third_party/fidelityfx-api-2.4.0), all
#                the game sees of any FSR implementation.
# ttt2_fsr3      the built-in FSR 3.1 (not on Android): AMD's FidelityFX SDK 1.1.4 FSR 3.1.4 upscaler, its Vulkan
#                backend and its FFX API layer (third_party/fidelityfx-sdk-1.1.4, MIT), with our provider list and
#                our run-time shader blobs (src/gpu/vulkan/fsr3/). Its five entry points are renamed ttt2Fsr3*,
#                so they never meet AMD's own (amd_fidelityfx_loader_vk.dll, or a bridge library on Linux).
# ttt2_upscale   load_builtin / load_amd (src/gpu/vulkan/upscale_provider.cpp), what the renderer links (load_amd:
#                AMD's DLLs on Windows, through the ffx-vk-linux library the launcher builds on x86-64 Linux).
#
# Inputs: TTT2_VULKAN (the Vulkan target), SHADERC_LIBRARY, TTT2_SHADERC_INCLUDE_DIR (when shaderc's header is not
# on the system's path).
set(fsr3_runtime "${CMAKE_CURRENT_LIST_DIR}")  # (paths from this file: it can be included from elsewhere)
include("${fsr3_runtime}/../cmake/EmbedFiles.cmake")

set(TTT2_FFX_API_DIR "${fsr3_runtime}/third_party/fidelityfx-api-2.4.0")
add_library(ttt2_ffx_api INTERFACE)
target_include_directories(ttt2_ffx_api SYSTEM INTERFACE "${TTT2_FFX_API_DIR}/api/include"
    "${TTT2_FFX_API_DIR}/upscalers/include" "${TTT2_FFX_API_DIR}/framegeneration/include")

set(TTT2_FSR3_BUILTIN OFF)
if(NOT ANDROID)
    set(TTT2_FSR3_BUILTIN ON)
    set(sdk "${fsr3_runtime}/third_party/fidelityfx-sdk-1.1.4")

    # The shaders' GLSL and the headers they include, built into the program (compiled at run time:
    # src/gpu/vulkan/fsr3/shader_blobs.cpp), by their path under sdk/.
    file(GLOB fsr3_passes "${sdk}/sdk/src/backends/vk/shaders/fsr3upscaler/*.glsl"
        "${sdk}/sdk/src/backends/vk/shaders/frameinterpolation/*.glsl"
        "${sdk}/sdk/src/backends/vk/shaders/opticalflow/*.glsl")
    file(GLOB_RECURSE fsr3_gpu_headers "${sdk}/sdk/include/FidelityFX/gpu/*.h")
    ttt2_embed_files(ttt2_fsr3_shaders NAMESPACE ttt2_fsr3_shaders BASE_DIR "${sdk}/sdk"
        FILES ${fsr3_passes} ${fsr3_gpu_headers})

    set(fsr3_amd_sources
        ${sdk}/sdk/src/components/frameinterpolation/ffx_frameinterpolation.cpp
        ${sdk}/sdk/src/components/fsr3upscaler/ffx_fsr3upscaler.cpp
        ${sdk}/sdk/src/components/opticalflow/ffx_opticalflow.cpp
        ${sdk}/sdk/src/backends/vk/ffx_vk.cpp
        ${sdk}/sdk/src/shared/ffx_assert.cpp
        ${sdk}/sdk/src/shared/ffx_breadcrumbs_list.cpp
        ${sdk}/sdk/src/shared/ffx_message.cpp
        ${sdk}/sdk/src/shared/ffx_object_management.cpp
        ${sdk}/ffx-api/src/ffx_api.cpp
        ${sdk}/ffx-api/src/backends.cpp
        ${sdk}/ffx-api/src/ffx_provider_framegeneration.cpp
        ${sdk}/ffx-api/src/ffx_provider_fsr3upscale.cpp
        ${sdk}/ffx-api/src/validation.cpp)
    set(fsr3_own_sources
        ${fsr3_runtime}/src/gpu/vulkan/fsr3/providers.cpp
        ${fsr3_runtime}/src/gpu/vulkan/fsr3/shader_blobs.cpp
        ${fsr3_runtime}/src/gpu/vulkan/fsr3/spirv_reflect.cpp)
    add_library(ttt2_fsr3 STATIC ${fsr3_amd_sources} ${fsr3_own_sources})
    target_compile_features(ttt2_fsr3 PRIVATE cxx_std_20)
    # AMD's headers by the paths AMD's sources use; none of them is seen outside (the game uses 2.4.0's).
    target_include_directories(ttt2_fsr3 SYSTEM PRIVATE
        "${sdk}/sdk/include" "${sdk}/sdk/src/shared" "${sdk}/sdk/src/backends/shared" "${sdk}/sdk/src/components"
        "${sdk}/ffx-api/include" "${sdk}/ffx-api/src")
    target_include_directories(ttt2_fsr3 PRIVATE ${fsr3_runtime}/src/gpu/vulkan/fsr3)
    if(TTT2_SHADERC_INCLUDE_DIR)
        target_include_directories(ttt2_fsr3 PRIVATE "${TTT2_SHADERC_INCLUDE_DIR}")
    endif()
    target_compile_definitions(ttt2_fsr3 PRIVATE FFX_BACKEND_VK=1
        ffxCreateContext=ttt2Fsr3CreateContext ffxDestroyContext=ttt2Fsr3DestroyContext
        ffxConfigure=ttt2Fsr3Configure ffxQuery=ttt2Fsr3Query ffxDispatch=ttt2Fsr3Dispatch)
    # What AMD's MSVC-only code needs of GCC and Clang (src/gpu/vulkan/fsr3/compat.h), in every file.
    target_compile_options(ttt2_fsr3 PRIVATE
        "SHELL:-include ${fsr3_runtime}/src/gpu/vulkan/fsr3/compat.h")
    # AMD's files as they are: their warnings are AMD's (ours are checked as the runtime's are).
    set_source_files_properties(${fsr3_amd_sources} PROPERTIES COMPILE_OPTIONS "-w")
    set_source_files_properties(${fsr3_own_sources} PROPERTIES
        COMPILE_OPTIONS "-Wall;-Wextra;-Wno-missing-field-initializers")
    target_link_libraries(ttt2_fsr3 PUBLIC ttt2_fsr3_shaders ${TTT2_VULKAN} ${SHADERC_LIBRARY})
endif()

add_library(ttt2_upscale STATIC ${fsr3_runtime}/src/gpu/vulkan/upscale_provider.cpp)
target_compile_features(ttt2_upscale PUBLIC cxx_std_20)
target_include_directories(ttt2_upscale PRIVATE ${fsr3_runtime}/src)
target_compile_options(ttt2_upscale PRIVATE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)
target_link_libraries(ttt2_upscale PUBLIC ttt2_ffx_api ${TTT2_VULKAN})
if(TTT2_FSR3_BUILTIN)
    target_compile_definitions(ttt2_upscale PRIVATE TTT2_FSR3_BUILTIN=1)
    target_link_libraries(ttt2_upscale PUBLIC ttt2_fsr3)
endif()
if(WIN32)
    target_link_libraries(ttt2_upscale PUBLIC bcrypt)  # (host/digest.h: the DLLs' SHA-256)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    # (host/digest.h: the SHA-256 of AMD's DLLs and of the ffx-vk-linux library; dlopen of that library)
    # ("-ldl" as a flag: the launcher's kit passes plain names on to the player's link as they are.)
    target_link_libraries(ttt2_upscale PUBLIC OpenSSL::Crypto -ldl)
endif()
