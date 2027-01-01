# Differential semantics test: generated code vs Dolphin's interpreter.
# Needs the Dolphin reference checkout (third_party/ref/dolphin) and the game
# executable (TTT2_RPX), which supplies the instruction encodings under test.
set(TTT2_RPX "${CMAKE_SOURCE_DIR}/local/wua/000500001010f800_v16/code/Tekken.rpx"
    CACHE FILEPATH "Tekken.rpx used to sample test encodings")
set(DOLPHIN_CORE "${CMAKE_SOURCE_DIR}/third_party/ref/dolphin/Source/Core")
find_package(fmt QUIET)

if(EXISTS "${DOLPHIN_CORE}/Core/PowerPC/Interpreter/Interpreter_Tables.cpp"
   AND EXISTS "${TTT2_RPX}" AND fmt_FOUND)
    # Dolphin's Interpreter.h minus the emulator core interface, derived at
    # configure time so no Dolphin source is copied into this tree.
    file(READ "${DOLPHIN_CORE}/Core/PowerPC/Interpreter/Interpreter.h" interpreter_h)
    string(REPLACE " : public CPUCoreBase" "" interpreter_h "${interpreter_h}")
    string(REPLACE " override;" ";" interpreter_h "${interpreter_h}")
    string(REPLACE "private:" "public:" interpreter_h "${interpreter_h}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/oracle_shim/Core/PowerPC/Interpreter/Interpreter.h"
        "${interpreter_h}")
    # Likewise PowerPC.h's register state and access macros, without the
    # core manager and the debugger (oracle/PowerPC.h.in).
    file(READ "${DOLPHIN_CORE}/Core/PowerPC/PowerPC.h" powerpc_h)
    string(FIND "${powerpc_h}" "// TLB cache" state_begin)
    string(FIND "${powerpc_h}" "#ifdef _M_X86_64\n#ifdef __GNUC__" state_end)
    string(FIND "${powerpc_h}" "// Easy register access macros." macros_begin)
    string(FIND "${powerpc_h}" "void RoundingModeUpdated" macros_end)
    foreach(position state_begin state_end macros_begin macros_end)
        if(${position} LESS 0)
            message(FATAL_ERROR "semantics_test: Dolphin's PowerPC.h has changed (${position} not found)")
        endif()
    endforeach()
    math(EXPR state_length "${state_end} - ${state_begin}")
    math(EXPR macros_length "${macros_end} - ${macros_begin}")
    string(SUBSTRING "${powerpc_h}" ${state_begin} ${state_length} powerpc_state)
    string(SUBSTRING "${powerpc_h}" ${macros_begin} ${macros_length} powerpc_macros)
    string(REPLACE "InstructionCache iCache;" "NoopCache iCache;" powerpc_state "${powerpc_state}")
    string(REPLACE "Cache dCache;" "NoopCache dCache;" powerpc_state "${powerpc_state}")
    configure_file(oracle/PowerPC.h.in "${CMAKE_CURRENT_BINARY_DIR}/oracle_shim/Core/PowerPC/PowerPC.h" @ONLY)

    set(interp "${DOLPHIN_CORE}/Core/PowerPC/Interpreter")
    add_library(dolphin_oracle STATIC
        oracle/oracle.cpp
        ${interp}/Interpreter_Tables.cpp
        ${interp}/Interpreter_Integer.cpp
        ${interp}/Interpreter_LoadStore.cpp
        ${interp}/Interpreter_FloatingPoint.cpp
        ${interp}/Interpreter_Paired.cpp
        ${interp}/Interpreter_LoadStorePaired.cpp
        ${interp}/Interpreter_SystemRegisters.cpp
        ${interp}/Interpreter_Branch.cpp
        ${DOLPHIN_CORE}/Core/PowerPC/ConditionRegister.cpp
        ${DOLPHIN_CORE}/Common/FloatUtils.cpp)
    target_include_directories(dolphin_oracle PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}/oracle_shim" oracle/shim "${DOLPHIN_CORE}")
    target_compile_features(dolphin_oracle PRIVATE cxx_std_23)
    target_compile_options(dolphin_oracle PRIVATE -w)
    target_link_libraries(dolphin_oracle PRIVATE fmt::fmt)

    set(semantics_cases "${CMAKE_CURRENT_BINARY_DIR}/semantics_cases.cpp")
    add_custom_command(OUTPUT "${semantics_cases}"
        COMMAND cafe-semgen "${TTT2_RPX}" "${semantics_cases}" 48
        DEPENDS cafe-semgen
        COMMENT "Sampling instruction encodings from Tekken.rpx"
        VERBATIM)
    add_executable(semantics_test oracle/semantics_test.cpp "${semantics_cases}")
    target_include_directories(semantics_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include)
    target_link_libraries(semantics_test PRIVATE dolphin_oracle cafe_recomp)
    target_compile_features(semantics_test PRIVATE cxx_std_20)
    target_compile_options(semantics_test PRIVATE -O2 ${TTT2_PROCESSOR_OPTIONS} -Wno-unused-label)
    add_test(NAME semantics_test COMMAND semantics_test)

    add_executable(cafe-cfgen oracle/cfgen_main.cpp)
    target_link_libraries(cafe-cfgen PRIVATE cafe_recomp)
    set(control_flow_cases "${CMAKE_CURRENT_BINARY_DIR}/control_flow_cases.cpp")
    add_custom_command(OUTPUT "${control_flow_cases}"
        COMMAND cafe-cfgen "${control_flow_cases}"
        DEPENDS cafe-cfgen
        COMMENT "Assembling control-flow test programs"
        VERBATIM)
    add_executable(control_flow_test oracle/control_flow_test.cpp "${control_flow_cases}")
    target_include_directories(control_flow_test PRIVATE
        ${CMAKE_SOURCE_DIR}/runtime/include ${CMAKE_CURRENT_SOURCE_DIR}/oracle)
    target_link_libraries(control_flow_test PRIVATE dolphin_oracle)
    target_compile_features(control_flow_test PRIVATE cxx_std_20)
    target_compile_options(control_flow_test PRIVATE -O2 ${TTT2_PROCESSOR_OPTIONS} -Wno-unused-label)
    add_test(NAME control_flow_test COMMAND control_flow_test)
else()
    message(STATUS "semantics_test disabled: needs third_party/ref/dolphin, fmt and TTT2_RPX")
endif()

# The game's files from a .wua whose update is merged or beside the base
# game (synthetic archives; no game data needed).
add_executable(wua_layers_test wua_layers_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/wua.cpp)
target_include_directories(wua_layers_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(wua_layers_test PRIVATE cxx_std_20)
target_link_libraries(wua_layers_test PRIVATE ZArchive::zarchive)
add_test(NAME wua_layers_test COMMAND wua_layers_test)

# The title's file formats, icons and texts (synthetic data; no game files).
add_executable(title_test title_test.cpp)
target_link_libraries(title_test PRIVATE cafe_title)
target_compile_options(title_test PRIVATE -Wall -Wextra)
add_test(NAME title_test COMMAND title_test)

# The rows of the port's settings in the game's OPTIONS: their values, locks and texts (title/graphics_rows.h).
add_executable(graphics_rows_test graphics_rows_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/host/display_settings.cpp)
target_link_libraries(graphics_rows_test PRIVATE cafe_title)
target_compile_options(graphics_rows_test PRIVATE -Wall -Wextra)
add_test(NAME graphics_rows_test COMMAND graphics_rows_test)

# The game having the launcher get FSR 4's files, with a stand-in for the launcher (host/get_fsr4.h).
find_package(Threads REQUIRED)
add_executable(get_fsr4_test get_fsr4_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/host/get_fsr4.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/host/display_settings.cpp)
target_include_directories(get_fsr4_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(get_fsr4_test PRIVATE cxx_std_20)
target_compile_options(get_fsr4_test PRIVATE -UNDEBUG -Wall -Wextra)
target_link_libraries(get_fsr4_test PRIVATE Threads::Threads)
add_test(NAME get_fsr4_test COMMAND get_fsr4_test)

# The GamePad's touch screen on a computer: window points as points of the
# picture (letterboxing, scale), the stick's cursor (host/touch_screen.h).
add_executable(touch_screen_test touch_screen_test.cpp)
target_include_directories(touch_screen_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(touch_screen_test PRIVATE cxx_std_20)
target_compile_options(touch_screen_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME touch_screen_test COMMAND touch_screen_test)

# The on-screen gamepad: its layout in millimetres, the d-pad's sectors, the
# zones between buttons, slides and short taps (host/touch_pad.h).
add_executable(touch_pad_test touch_pad_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/host/touch_pad.cpp)
target_include_directories(touch_pad_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(touch_pad_test PRIVATE cxx_std_20)
target_compile_options(touch_pad_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME touch_pad_test COMMAND touch_pad_test)

# Its pictures: none cut off at its edge, each pixel on a pixel
# (host/touch_pad_look.h).
add_executable(touch_pad_look_test touch_pad_look_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/host/touch_pad.cpp
               ${CMAKE_SOURCE_DIR}/runtime/src/host/touch_pad_look.cpp)
target_include_directories(touch_pad_look_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(touch_pad_look_test PRIVATE cxx_std_20)
target_compile_options(touch_pad_look_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME touch_pad_look_test COMMAND touch_pad_look_test)

add_executable(screen_cover_test screen_cover_test.cpp)
target_include_directories(screen_cover_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(screen_cover_test PRIVATE cxx_std_20)
target_compile_options(screen_cover_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME screen_cover_test COMMAND screen_cover_test)

# Valve controllers in the Steam Deck's report format SDL leaves out (an
# InputPlumber handheld's own): reports as the title's buttons and sticks,
# other formats refused, SDL's device lists (host/valve_hid.h; no devices).
add_executable(valve_hid_test valve_hid_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/host/valve_hid.cpp)
target_include_directories(valve_hid_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src ${CMAKE_SOURCE_DIR}/runtime/include)
target_compile_features(valve_hid_test PRIVATE cxx_std_20)
target_compile_options(valve_hid_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME valve_hid_test COMMAND valve_hid_test)

# Exported Cafe OS functions' arguments past r10 come from the caller's stack (cafe/export.h).
add_executable(export_abi_test export_abi_test.cpp)
target_include_directories(export_abi_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include)
target_compile_features(export_abi_test PRIVATE cxx_std_20)
target_compile_options(export_abi_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME export_abi_test COMMAND export_abi_test)

add_executable(damage_scaling_test damage_scaling_test.cpp)
target_include_directories(damage_scaling_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_options(damage_scaling_test PRIVATE -Wall -Wextra)
add_test(NAME damage_scaling_test COMMAND damage_scaling_test)

# The keyboard's keys from keyboard.ini and its reloading (files in a
# scratch folder of the build tree; SDL only for its key names).
find_package(SDL3 REQUIRED CONFIG)
add_executable(keymap_test keymap_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/host/keymap.cpp)
target_include_directories(keymap_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src ${CMAKE_SOURCE_DIR}/runtime/include)
target_compile_features(keymap_test PRIVATE cxx_std_20)
target_link_libraries(keymap_test PRIVATE SDL3::SDL3)
target_compile_options(keymap_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME keymap_test COMMAND keymap_test ${CMAKE_CURRENT_BINARY_DIR}/keymap_test.d)

# keyboard.ini as the launcher writes it, read by the game's parser: their
# inputs, defaults and reserved keys stay the same.
add_executable(keyboard_file_test keyboard_file_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/host/keymap.cpp)
target_include_directories(keyboard_file_test PRIVATE
    ${CMAKE_SOURCE_DIR}/runtime/src ${CMAKE_SOURCE_DIR}/runtime/include)
target_link_libraries(keyboard_file_test PRIVATE ttt2_launcher_core SDL3::SDL3)
target_compile_options(keyboard_file_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME keyboard_file_test COMMAND keyboard_file_test)

# The display settings from display.ini, the environment over them and the
# window's size (files in a scratch folder of the build tree; no SDL).
# Added fighters' reduced detail (runtime/src/title/fighter_detail.h) on a made-up fighter.
add_executable(fighter_detail_test fighter_detail_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/title/fighter_detail.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/host/display_settings.cpp
    ${CMAKE_SOURCE_DIR}/tools/characters/ttt2char/convert/decimate.c)
target_include_directories(fighter_detail_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(fighter_detail_test PRIVATE cxx_std_20)
target_link_libraries(fighter_detail_test PRIVATE m)
add_test(NAME fighter_detail_test COMMAND fighter_detail_test)

# Their improved models (runtime/src/title/improved_models.h): which files of a made-up pack they are, and the choice.
add_executable(improved_models_test improved_models_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/title/improved_models.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/title/fighter_detail.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/host/display_settings.cpp
    ${CMAKE_SOURCE_DIR}/tools/characters/ttt2char/convert/decimate.c)
target_include_directories(improved_models_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(improved_models_test PRIVATE cxx_std_20)
target_compile_options(improved_models_test PRIVATE -Wall -Wextra)
target_link_libraries(improved_models_test PRIVATE m)
add_test(NAME improved_models_test COMMAND improved_models_test ${CMAKE_CURRENT_BINARY_DIR}/improved_models_test.d)

add_executable(display_settings_test display_settings_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/host/display_settings.cpp)
target_include_directories(display_settings_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(display_settings_test PRIVATE cxx_std_20)
target_compile_options(display_settings_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME display_settings_test
    COMMAND display_settings_test ${CMAKE_CURRENT_BINARY_DIR}/display_settings_test.d)

# The game settings from game.ini: the player's name and its limits (files in
# a scratch folder of the build tree; no SDL).
add_executable(game_settings_test game_settings_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/host/game_settings.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/host/display_settings.cpp)
target_include_directories(game_settings_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(game_settings_test PRIVATE cxx_std_20)
target_compile_options(game_settings_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME game_settings_test
    COMMAND game_settings_test ${CMAKE_CURRENT_BINARY_DIR}/game_settings_test.d)

# Guest polling loops must see other threads' stores (no Dolphin needed).
add_executable(memory_model_test memory_model_test.cpp)
target_include_directories(memory_model_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(memory_model_test PRIVATE cxx_std_20)
# The flags the port compiles generated code with.
target_compile_options(memory_model_test PRIVATE -O2 ${TTT2_PROCESSOR_OPTIONS} -Wno-unused-label)
add_test(NAME memory_model_test COMMAND memory_model_test)
# The same compiled for ARM64 processors that cannot be asked for x86-64's
# order (elsewhere that option changes nothing).
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    add_executable(memory_model_ordered_test memory_model_test.cpp)
    target_include_directories(memory_model_ordered_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include ${CMAKE_SOURCE_DIR}/runtime/src)
    target_compile_features(memory_model_ordered_test PRIVATE cxx_std_20)
    target_compile_options(memory_model_ordered_test PRIVATE -O2 ${TTT2_PROCESSOR_OPTIONS} -DCAFE_ORDERED_MEMORY=1 -Wno-unused-label)
    add_test(NAME memory_model_ordered_test COMMAND memory_model_ordered_test)
    # x86-64's order as the code keeps it, both ways (cafe/ppc_ops.h), in
    # litmus tests: 1 with barriers, 2 with LDAPR loads (skipped without them).
    find_package(Threads REQUIRED)
    foreach(way 1 2)
        add_executable(memory_order_litmus_test_${way} memory_order_litmus_test.cpp)
        target_include_directories(memory_order_litmus_test_${way} PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include ${CMAKE_SOURCE_DIR}/runtime/src)
        target_compile_features(memory_order_litmus_test_${way} PRIVATE cxx_std_20)
        target_compile_options(memory_order_litmus_test_${way} PRIVATE -O2 ${TTT2_PROCESSOR_OPTIONS} -DCAFE_ORDERED_MEMORY=${way} -Wno-unused-label)
        target_link_libraries(memory_order_litmus_test_${way} PRIVATE Threads::Threads)
        add_test(NAME memory_order_litmus_test_${way} COMMAND memory_order_litmus_test_${way})
        set_tests_properties(memory_order_litmus_test_${way} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()
endif()

# The thread keeping the memory the GPU reads on huge pages leaves its
# contents alone (Linux: the memory module's own program, six seconds).
if(NOT WIN32)
    add_executable(guest_memory_keeper_test guest_memory_keeper_test.cpp
        ${CMAKE_SOURCE_DIR}/runtime/src/memory.cpp)
    target_include_directories(guest_memory_keeper_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include)
    target_compile_features(guest_memory_keeper_test PRIVATE cxx_std_20)
    target_compile_options(guest_memory_keeper_test PRIVATE -O2 -Wall -Wextra -Wpedantic)
    find_package(Threads REQUIRED)
    target_link_libraries(guest_memory_keeper_test PRIVATE Threads::Threads)
    add_test(NAME guest_memory_keeper_test COMMAND guest_memory_keeper_test)
endif()

# Its rule (which blocks it asks the kernel for, how long it waits, what it
# tells the log) on made-up answers: no kernel needed.
add_executable(memory_keeper_test memory_keeper_test.cpp)
target_include_directories(memory_keeper_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(memory_keeper_test PRIVATE cxx_std_20)
target_compile_options(memory_keeper_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME memory_keeper_test COMMAND memory_keeper_test)

# The character importer's formats (tools/characters; synthetic data, no game
# files). Needs Python 3 with numpy and Pillow.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import numpy, PIL"
        RESULT_VARIABLE character_import_modules OUTPUT_QUIET ERROR_QUIET)
    if(character_import_modules EQUAL 0)
        add_test(NAME character_import_test
            COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s "${CMAKE_SOURCE_DIR}/tools/characters/tests")
        # (About a minute on CI: started among the first in ctest -j.)
        set_tests_properties(character_import_test PROPERTIES COST 50)
    else()
        message(STATUS "character_import_test disabled: needs Python 3 with numpy and Pillow")
    endif()
endif()

# Outfit namespace validation and loader/menu state transitions, without game assets.
add_executable(outfit_menu_test outfit_menu_test.cpp)
target_include_directories(outfit_menu_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(outfit_menu_test PRIVATE cxx_std_20)
target_compile_options(outfit_menu_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME outfit_menu_test COMMAND outfit_menu_test)

# How translated shaders read guest memory (latte/translate.cpp), on a shader
# made in the test; its GLSL compiled with shaderc.
if(NOT WIN32)
    add_executable(shader_translate_test shader_translate_test.cpp)
    target_compile_options(shader_translate_test PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(shader_translate_test PRIVATE cafe_latte ${SHADERC_LIBRARY})
    if(ANDROID)
        target_include_directories(shader_translate_test PRIVATE ${SHADERC_INCLUDE_DIR}) # (as cafe-shader's)
    endif()
    add_test(NAME shader_translate_test COMMAND shader_translate_test)
endif()

# The built-in FSR 3.1's shaders (gpu/vulkan/fsr3/shader_blobs.cpp), no GPU: every permutation the game asks for
# compiles with shaderc and reflects as AMD's Vulkan backend needs, with half precision off and on; then the same
# from the disk cache.
if(TARGET ttt2_fsr3)
    add_executable(fsr3_shader_test fsr3_shader_test.cpp)
    target_compile_features(fsr3_shader_test PRIVATE cxx_std_20)
    target_include_directories(fsr3_shader_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
    set(fsr3_sdk ${CMAKE_SOURCE_DIR}/runtime/third_party/fidelityfx-sdk-1.1.4/sdk)
    target_include_directories(fsr3_shader_test SYSTEM PRIVATE ${fsr3_sdk}/include ${fsr3_sdk}/src/components
        ${fsr3_sdk}/src/backends/shared)
    target_compile_options(fsr3_shader_test PRIVATE -UNDEBUG -Wall -Wextra -Wno-missing-field-initializers)
    target_link_libraries(fsr3_shader_test PRIVATE ttt2_fsr3)
    set(fsr3_shader_cache ${CMAKE_CURRENT_BINARY_DIR}/fsr3_shader_test_cache)
    add_test(NAME fsr3_shader_test COMMAND fsr3_shader_test ${fsr3_shader_cache} fresh)
    add_test(NAME fsr3_shader_cache_test COMMAND fsr3_shader_test ${fsr3_shader_cache} cached)
    set_tests_properties(fsr3_shader_test PROPERTIES FIXTURES_SETUP fsr3_shader_cache COST 30)
    set_tests_properties(fsr3_shader_cache_test PROPERTIES FIXTURES_REQUIRED fsr3_shader_cache)
    # On a GPU, by hand (not a ctest: CI has none): the built-in FSR 3.1 through the FFX API on its own Vulkan
    # device, 640x360 -> 1920x1080 on a moving scene, checked against the scene and a bilinear stretch.
    add_executable(fsr3_smoke fsr3_smoke.cpp)
    target_compile_features(fsr3_smoke PRIVATE cxx_std_20)
    target_include_directories(fsr3_smoke PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
    target_include_directories(fsr3_smoke SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/launcher/ui/third_party)
    target_compile_options(fsr3_smoke PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    target_link_libraries(fsr3_smoke PRIVATE ttt2_upscale ${SHADERC_LIBRARY})

    # Its frame generation, the same way (by hand: it needs a GPU).
    add_executable(framegen_smoke framegen_smoke.cpp)
    target_compile_features(framegen_smoke PRIVATE cxx_std_20)
    target_include_directories(framegen_smoke PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
    target_include_directories(framegen_smoke SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/launcher/ui/third_party)
    target_compile_options(framegen_smoke PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    target_link_libraries(framegen_smoke PRIVATE ttt2_upscale ${SHADERC_LIBRARY})
endif()

# Snapdragon GSR 1's shader (gpu/vulkan/gsr1.h), no GPU: Qualcomm's file as the game compiles it.
add_executable(gsr1_shader_test gsr1_shader_test.cpp)
target_compile_features(gsr1_shader_test PRIVATE cxx_std_20)
target_include_directories(gsr1_shader_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_options(gsr1_shader_test PRIVATE -UNDEBUG -Wall -Wextra)
target_link_libraries(gsr1_shader_test PRIVATE ttt2_gsr1)
add_test(NAME gsr1_shader_test COMMAND gsr1_shader_test)
if(NOT ANDROID)
    # On a GPU, by hand (not a ctest: CI has none): its picture checked against a bilinear stretch, and its time.
    add_executable(gsr1_smoke gsr1_smoke.cpp)
    target_compile_features(gsr1_smoke PRIVATE cxx_std_20)
    target_include_directories(gsr1_smoke PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
    target_include_directories(gsr1_smoke SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/launcher/ui/third_party)
    target_compile_options(gsr1_smoke PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    target_link_libraries(gsr1_smoke PRIVATE ttt2_gsr1 ttt2_upscale ${SHADERC_LIBRARY})
endif()

# The thread that writes the shader caches to the disk (gpu/vulkan/write_behind.h).
find_package(Threads REQUIRED)
add_executable(write_behind_test write_behind_test.cpp)
target_include_directories(write_behind_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(write_behind_test PRIVATE cxx_std_20)
target_compile_options(write_behind_test PRIVATE -UNDEBUG -Wall -Wextra)
target_link_libraries(write_behind_test PRIVATE Threads::Threads)
add_test(NAME write_behind_test COMMAND write_behind_test)

# Which draws may be left out while their shader is made in the background (gpu/vulkan/leave_out.h).
add_executable(leave_out_test leave_out_test.cpp)
target_include_directories(leave_out_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(leave_out_test PRIVATE cxx_std_20)
target_compile_options(leave_out_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME leave_out_test COMMAND leave_out_test)

# The load screen that waits for the stage's traced light (gpu/light_wait.h).
add_executable(light_wait_test light_wait_test.cpp)
target_include_directories(light_wait_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(light_wait_test PRIVATE cxx_std_20)
target_compile_options(light_wait_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME light_wait_test COMMAND light_wait_test)

# Threads that finish each other's jobs (gpu/vulkan/jobs.h).
add_executable(jobs_test jobs_test.cpp)
target_include_directories(jobs_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(jobs_test PRIVATE cxx_std_20)
target_compile_options(jobs_test PRIVATE -UNDEBUG -Wall -Wextra)
target_link_libraries(jobs_test PRIVATE Threads::Threads)
add_test(NAME jobs_test COMMAND jobs_test)

# The ray traced shadows' parts that need no GPU (latte/shadow_lookup.h, gpu/vulkan/ray_shadow_math.h).
if(TARGET cafe_latte)
    add_executable(ray_shadow_test ray_shadow_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/gpu/vulkan/memory_watch.cpp)
    target_include_directories(ray_shadow_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
    target_compile_features(ray_shadow_test PRIVATE cxx_std_20)
    target_compile_options(ray_shadow_test PRIVATE -UNDEBUG -Wall -Wextra)
    target_link_libraries(ray_shadow_test PRIVATE cafe_latte)
    add_test(NAME ray_shadow_test COMMAND ray_shadow_test)

    # And the traced light's (latte/traced_light.h, gpu/room_light.h).
    add_executable(traced_light_test traced_light_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/gpu/room_light.cpp)
    target_include_directories(traced_light_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
    target_compile_features(traced_light_test PRIVATE cxx_std_20)
    target_compile_options(traced_light_test PRIVATE -UNDEBUG -Wall -Wextra)
    target_link_libraries(traced_light_test PRIVATE cafe_latte)
    add_test(NAME traced_light_test COMMAND traced_light_test)

    # And the studio of the fighters' intros (gpu/studio.h).
    add_executable(studio_test studio_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/gpu/studio.cpp ${CMAKE_SOURCE_DIR}/runtime/src/gpu/room_light.cpp
                   ${CMAKE_SOURCE_DIR}/runtime/src/gpu/stage_files.cpp)
    target_include_directories(studio_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
    target_compile_features(studio_test PRIVATE cxx_std_20)
    target_compile_options(studio_test PRIVATE -UNDEBUG -Wall -Wextra)
    add_test(NAME studio_test COMMAND studio_test)

    # What the processor does of tracing a room's light (gpu/vulkan/room_tracer.h).
    find_package(Vulkan)
    if(Vulkan_FOUND)
        add_executable(room_tracer_test room_tracer_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/gpu/vulkan/room_tracer_points.cpp)
        target_include_directories(room_tracer_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src ${Vulkan_INCLUDE_DIRS})
        target_compile_features(room_tracer_test PRIVATE cxx_std_20)
        target_compile_options(room_tracer_test PRIVATE -UNDEBUG -Wall -Wextra)
        add_test(NAME room_tracer_test COMMAND room_tracer_test)
    endif()
endif()

# A stage's fireworks as light sources, on files made by the test (gpu/stage_fireworks.h).
add_executable(stage_fireworks_test stage_fireworks_test.cpp)
target_link_libraries(stage_fireworks_test PRIVATE cafe_title)
target_compile_options(stage_fireworks_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME stage_fireworks_test COMMAND stage_fireworks_test)

# And its room and lamps for the traced light (gpu/stage_scene.h).
add_executable(stage_scene_test stage_scene_test.cpp)
target_link_libraries(stage_scene_test PRIVATE cafe_title)
target_compile_options(stage_scene_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME stage_scene_test COMMAND stage_scene_test)

# Which picture a frame belongs to, and where what moves is then: with extra frames too (gpu/picture_time.h).
add_executable(picture_time_test picture_time_test.cpp)
target_include_directories(picture_time_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(picture_time_test PRIVATE cxx_std_20)
target_compile_options(picture_time_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME picture_time_test COMMAND picture_time_test)

# When the upscaler's history starts again: a cut, not a fast flight of the camera (gpu/vulkan/camera_cut.h).
add_executable(camera_cut_test camera_cut_test.cpp)
target_include_directories(camera_cut_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(camera_cut_test PRIVATE cxx_std_20)
target_compile_options(camera_cut_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME camera_cut_test COMMAND camera_cut_test)

# Which heads get neural rendering's run of their own, their boxes and cells (gpu/vulkan/nr_heads.h).
add_executable(nr_heads_test nr_heads_test.cpp)
target_include_directories(nr_heads_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(nr_heads_test PRIVATE cxx_std_20)
target_compile_options(nr_heads_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME nr_heads_test COMMAND nr_heads_test)

# Its speed guard (gpu/vulkan/nr_guard.h).
add_executable(nr_guard_test nr_guard_test.cpp)
target_include_directories(nr_guard_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(nr_guard_test PRIVATE cxx_std_20)
target_compile_options(nr_guard_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME nr_guard_test COMMAND nr_guard_test)

# DLSS 5's folder, the cards that can, the marker file (gpu/dlss5.h).
add_executable(dlss5_test dlss5_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/gpu/dlss5.cpp)
target_include_directories(dlss5_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(dlss5_test PRIVATE cxx_std_20)
target_compile_options(dlss5_test PRIVATE -UNDEBUG -Wall -Wextra)
if(WIN32)
    target_link_libraries(dlss5_test PRIVATE bcrypt)
else()
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
    target_link_libraries(dlss5_test PRIVATE OpenSSL::Crypto)
endif()
add_test(NAME dlss5_test COMMAND dlss5_test)

# What the light by rays needs of a Vulkan device, asked of made-up drivers (gpu/vulkan/ray_needs.h; the headers only,
# no driver is loaded).
find_package(Vulkan)
if(Vulkan_INCLUDE_DIRS)
    add_executable(ray_needs_test ray_needs_test.cpp)
    target_include_directories(ray_needs_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src ${Vulkan_INCLUDE_DIRS})
    target_compile_features(ray_needs_test PRIVATE cxx_std_20)
    target_compile_options(ray_needs_test PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    add_test(NAME ray_needs_test COMMAND ray_needs_test)

    # What a swapchain is asked for where it is refused (gpu/vulkan/swapchain_asks.h; the headers only too).
    add_executable(swapchain_asks_test swapchain_asks_test.cpp)
    target_include_directories(swapchain_asks_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src ${Vulkan_INCLUDE_DIRS})
    target_compile_features(swapchain_asks_test PRIVATE cxx_std_20)
    target_compile_options(swapchain_asks_test PRIVATE -Wall -Wextra)
    add_test(NAME swapchain_asks_test COMMAND swapchain_asks_test)

    # Which memory guest memory becomes (gpu/vulkan/guest_memory_type.h).
    add_executable(guest_memory_type_test guest_memory_type_test.cpp)
    target_include_directories(guest_memory_type_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src ${Vulkan_INCLUDE_DIRS})
    target_compile_features(guest_memory_type_test PRIVATE cxx_std_20)
    target_compile_options(guest_memory_type_test PRIVATE -Wall -Wextra)
    add_test(NAME guest_memory_type_test COMMAND guest_memory_type_test)
endif()

# Neural rendering's test panel: its steps, keys and the line it prints (gpu/nr_panel.h).
add_executable(nr_panel_test nr_panel_test.cpp ${CMAKE_SOURCE_DIR}/runtime/src/gpu/nr_panel.cpp
               ${CMAKE_SOURCE_DIR}/runtime/src/gpu/overlay.cpp)
target_include_directories(nr_panel_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(nr_panel_test PRIVATE cxx_std_20)
target_compile_options(nr_panel_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME nr_panel_test COMMAND nr_panel_test)

# Eliza's scoped native Tag Assault lifetime; no game assets required.
add_executable(eliza_assist_test eliza_assist_test.cpp)
target_include_directories(eliza_assist_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(eliza_assist_test PRIVATE cxx_std_20)
target_compile_options(eliza_assist_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME eliza_assist_test COMMAND eliza_assist_test)

add_executable(noctis_assault_test noctis_assault_test.cpp)
target_include_directories(noctis_assault_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(noctis_assault_test PRIVATE cxx_std_20)
target_compile_options(noctis_assault_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME noctis_assault_test COMMAND noctis_assault_test)

# The select grid's rings and the '?' two rows share; made-up grids.
add_executable(select_grid_test select_grid_test.cpp)
target_include_directories(select_grid_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(select_grid_test PRIVATE cxx_std_20)
target_compile_options(select_grid_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME select_grid_test COMMAND select_grid_test)

# The picture that asks for the select and VS screens' fighters' shaders is drawn, whatever the title leaves out.
add_executable(unseen_ask_test unseen_ask_test.cpp)
target_include_directories(unseen_ask_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(unseen_ask_test PRIVATE cxx_std_20)
target_compile_options(unseen_ask_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME unseen_ask_test COMMAND unseen_ask_test)

# When the VS screen's models have the players, and that the fight gets them back.
add_executable(versus_picture_test versus_picture_test.cpp)
target_include_directories(versus_picture_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(versus_picture_test PRIVATE cxx_std_20)
target_compile_options(versus_picture_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME versus_picture_test COMMAND versus_picture_test)

add_executable(select_room_test select_room_test.cpp)
target_include_directories(select_room_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(select_room_test PRIVATE cxx_std_20)
target_compile_options(select_room_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME select_room_test COMMAND select_room_test)

# An added fighter's play record (title/record_store.h): the port's own file per fighter code; made-up rows.
add_executable(record_store_test record_store_test.cpp)
target_include_directories(record_store_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(record_store_test PRIVATE cxx_std_20)
target_compile_options(record_store_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME record_store_test COMMAND record_store_test)

# Meshes the motion blur leaves out (title/unblurred.h); a made-up NUD.
add_executable(unblurred_test unblurred_test.cpp)
target_include_directories(unblurred_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(unblurred_test PRIVATE cxx_std_20)
target_compile_options(unblurred_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME unblurred_test COMMAND unblurred_test)

# The faces of the voices a pack adds (title/voice_faces.h); made-up lines of a character.ini.
add_executable(voice_faces_test voice_faces_test.cpp)
target_include_directories(voice_faces_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(voice_faces_test PRIVATE cxx_std_20)
target_compile_options(voice_faces_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME voice_faces_test COMMAND voice_faces_test)

# The round call's camera with a giant in the fight (title/round_call.h); made-up fighters.
add_executable(round_call_test round_call_test.cpp)
target_include_directories(round_call_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(round_call_test PRIVATE cxx_std_20)
target_compile_options(round_call_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME round_call_test COMMAND round_call_test)

# Added fighters' coats and skirts (title/coat.h); a made-up skirt round two legs.
add_executable(coat_test coat_test.cpp)
target_include_directories(coat_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(coat_test PRIVATE cxx_std_20)
target_compile_options(coat_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME coat_test COMMAND coat_test)

# Fades of a Tekken 8 fighter's summoned weapons (title/summon_fade.h); made-up values.
add_executable(summon_fade_test summon_fade_test.cpp)
target_include_directories(summon_fade_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(summon_fade_test PRIVATE cxx_std_20)
target_compile_options(summon_fade_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME summon_fade_test COMMAND summon_fade_test)

# The room a match gives its fighters' effects (title/effect_room.h); the packs' measured effects.
add_executable(effect_room_test effect_room_test.cpp)
target_include_directories(effect_room_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(effect_room_test PRIVATE cxx_std_20)
target_compile_options(effect_room_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME effect_room_test COMMAND effect_room_test)

# Graphics memory for added fighters (title/graphics_room.h); what the title was measured to take.
add_executable(graphics_room_test graphics_room_test.cpp)
target_include_directories(graphics_room_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(graphics_room_test PRIVATE cxx_std_20)
target_compile_options(graphics_room_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME graphics_room_test COMMAND graphics_room_test)

# A fighter's springs with any number of swinging bones (title/spring_bones.h); made-up spring files.
add_executable(spring_bones_test spring_bones_test.cpp)
target_include_directories(spring_bones_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(spring_bones_test PRIVATE cxx_std_20)
target_compile_options(spring_bones_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME spring_bones_test COMMAND spring_bones_test)

# The developer's customization record (title/test_record.h); made-up items and colours.
add_executable(test_record_test test_record_test.cpp)
target_include_directories(test_record_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(test_record_test PRIVATE cxx_std_20)
target_compile_options(test_record_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME test_record_test COMMAND test_record_test)

# The developer switch that lets test routes win or lose a match (title/test_weak.h).
add_executable(test_weak_test test_weak_test.cpp)
target_include_directories(test_weak_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(test_weak_test PRIVATE cxx_std_20)
target_compile_options(test_weak_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME test_weak_test COMMAND test_weak_test)

# An added fighter's saved customizations (title/customize_store.h): the port's own file per fighter code.
add_executable(customize_store_test customize_store_test.cpp)
target_include_directories(customize_store_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(customize_store_test PRIVATE cxx_std_20)
target_compile_options(customize_store_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME customize_store_test COMMAND customize_store_test)

# CUSTOMIZE mode's character grid with the added fighters' cells (title/customize_grid.h); a made-up script.
add_executable(tag_teams_test tag_teams_test.cpp)
target_include_directories(tag_teams_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(tag_teams_test PRIVATE cxx_std_20)
target_compile_options(tag_teams_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME tag_teams_test COMMAND tag_teams_test)

add_executable(customize_grid_test customize_grid_test.cpp)
target_include_directories(customize_grid_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(customize_grid_test PRIVATE cxx_std_20)
target_compile_options(customize_grid_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME customize_grid_test COMMAND customize_grid_test)

# CUSTOMIZE mode's pictures of an added fighter's own things (title/customize_pictures.h); made-up containers.
add_executable(customize_pictures_test customize_pictures_test.cpp)
target_include_directories(customize_pictures_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(customize_pictures_test PRIVATE cxx_std_20)
target_compile_options(customize_pictures_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME customize_pictures_test COMMAND customize_pictures_test)

# CUSTOMIZE mode's colours of an added fighter's own outfit (title/customize_colours.h); a made-up grid and table.
add_executable(customize_colours_test customize_colours_test.cpp)
target_include_directories(customize_colours_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(customize_colours_test PRIVATE cxx_std_20)
target_compile_options(customize_colours_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME customize_colours_test COMMAND customize_colours_test)

add_executable(win_pose_test win_pose_test.cpp)
target_include_directories(win_pose_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(win_pose_test PRIVATE cxx_std_20)
target_compile_options(win_pose_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME win_pose_test COMMAND win_pose_test)

add_executable(transformation_test transformation_test.cpp)
target_include_directories(transformation_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(transformation_test PRIVATE cxx_std_20)
target_compile_options(transformation_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME transformation_test COMMAND transformation_test)

add_executable(win_shot_test win_shot_test.cpp)
target_include_directories(win_shot_test PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(win_shot_test PRIVATE cxx_std_20)
target_compile_options(win_shot_test PRIVATE -UNDEBUG -Wall -Wextra)
add_test(NAME win_shot_test COMMAND win_shot_test)
