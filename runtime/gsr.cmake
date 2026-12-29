# Upscaling with Snapdragon GSR 1 (gpu/vulkan/gsr1.h), on every system; included by runtime/CMakeLists.txt.
#
# ttt2_gsr1   Qualcomm's fragment shaders (third_party/snapdragon-gsr, BSD-3-Clause, unchanged), GSR 1's one and
#             GSR 2's two, built into the program, and what makes SPIR-V of them when the game starts.
#
# Inputs: SHADERC_LIBRARY, TTT2_SHADERC_INCLUDE_DIR (when shaderc's header is not on the system's path).
set(gsr_runtime "${CMAKE_CURRENT_LIST_DIR}")
include("${gsr_runtime}/../cmake/EmbedFiles.cmake")
set(gsr_dir "${gsr_runtime}/third_party/snapdragon-gsr")
ttt2_embed_files(ttt2_gsr_shaders NAMESPACE ttt2_gsr_shaders BASE_DIR "${gsr_dir}"
    FILES "${gsr_dir}/sgsr/v1/include/glsl/sgsr1_shader_mobile_edge_direction.frag"
        "${gsr_dir}/sgsr/v2/include/glsl_2_pass_fs/sgsr2_convert.fs"
        "${gsr_dir}/sgsr/v2/include/glsl_2_pass_fs/sgsr2_upscale.fs")
add_library(ttt2_gsr1 STATIC ${gsr_runtime}/src/gpu/vulkan/gsr1.cpp ${gsr_runtime}/src/gpu/vulkan/gsr2.cpp)
target_compile_features(ttt2_gsr1 PUBLIC cxx_std_20)
target_include_directories(ttt2_gsr1 PRIVATE ${gsr_runtime}/src)
if(TTT2_SHADERC_INCLUDE_DIR)
    target_include_directories(ttt2_gsr1 PRIVATE "${TTT2_SHADERC_INCLUDE_DIR}")
endif()
target_compile_options(ttt2_gsr1 PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(ttt2_gsr1 PUBLIC ttt2_gsr_shaders ${SHADERC_LIBRARY})
