# Android (included by CMakeLists.txt here, with the NDK's toolchain: tools/android/build.sh LAUNCHER=1): the same
# launcher as the shared object the app's main activity loads, libttt2launcher.so (android/java/.../
# LauncherActivity.java, an SDLActivity: SDL's Java part runs its SDL_main on a thread of its own). Its sources are
# the PC program's, with backend_android.cpp in place of backend_linux.cpp; SDL is the game's (the pinned static SDL
# 3 of tools/android/build.sh), built in; the C++ fighters' importer (launcher/fighters) answers in it. Only the ways
# in from Java are exported (android_launcher.map).

add_library(ttt2launcher SHARED
    main.cpp
    app.cpp
    home.cpp
    fighters.cpp
    settings_screen.cpp
    gamepad_settings.cpp
    ../../runtime/src/host/padmap.cpp
    picker.cpp
    tests_hooks.cpp
    backend_sdl.cpp
    backend_android.cpp)
target_include_directories(ttt2launcher PRIVATE ../../runtime/src ../../runtime/include)
find_package(Threads REQUIRED)
target_link_libraries(ttt2launcher PRIVATE ttt2_launcher_app_parts ttt2_launcher_ui launcher_backend launcher_model
    ttt2_launcher_core_linux ttt2_launcher_game_art ttt2_fighters Threads::Threads android log)
ttt2_launcher_program(ttt2launcher NAME ttt2launcher FILENAME libttt2launcher.so DESCRIPTION "Golden Fist Launcher")
target_compile_definitions(ttt2launcher PRIVATE TTT2_LAUNCHER_BUILD_KIT="" TTT2_LAUNCHER_SOURCE_IMPORTER="")
set_target_properties(ttt2launcher PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/android_launcher.map")
target_link_options(ttt2launcher PRIVATE -Wl,--no-undefined
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/android_launcher.map")
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/build_commit.cpp @ONLY CONTENT
    "namespace launcher { extern const char* const kBuildCommit;\nconst char* const kBuildCommit = \"@TTT2_LAUNCHER_COMMIT@\"; }\n")
target_sources(ttt2launcher PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/build_commit.cpp)
