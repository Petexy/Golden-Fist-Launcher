# Importing fighters from a file (import_character.py --import) and telling what is in one (launcher.py file), in C++
# for the launcher where there is no Python (Android): ttt2_fighters, which the launcher calls in its own process, and
# ttt2-fighters, the same on the command line (tests). The PC's launcher still runs the Python importer.
#
# Needs zlib (the game's own dependency; Android's NDK has it): without it this folder is left out.
if(NOT TARGET ZLIB::ZLIB)
    find_package(ZLIB QUIET)
endif()
if(NOT TARGET ZLIB::ZLIB)
    message(STATUS "launcher/fighters: no zlib, the C++ file import is left out")
    return()
endif()

add_library(ttt2_fighters STATIC
    archive.cpp
    art.cpp
    bc.cpp
    definitions.cpp
    fighter_file.cpp
    fighters.cpp
    image.cpp
    lmb.cpp
    nut.cpp
    packs.cpp
    pyjson.cpp
    shared_build.cpp
    fighters_status.cpp
    subtitles.cpp
    unicode.cpp
    voice.cpp
    zip.cpp)
target_include_directories(ttt2_fighters PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(ttt2_fighters PUBLIC cxx_std_20)
target_compile_options(ttt2_fighters PRIVATE -Wall -Wextra)
# (what is made from the packs' pictures must come out as the Python's arithmetic makes it: no fused multiply-adds)
target_compile_options(ttt2_fighters PRIVATE -ffp-contract=off)
target_link_libraries(ttt2_fighters PUBLIC ttt2_launcher_core PRIVATE ZLIB::ZLIB)
# The game read from the player's .wua where it is (the Android app never unpacks it), as the game itself reads it
# (runtime/src/wua.cpp): where ZArchive is built (not in the launcher-only builds).
if(TARGET ZArchive::zarchive)
    target_sources(ttt2_fighters PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src/wua.cpp)
    target_include_directories(ttt2_fighters PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/src)
    target_link_libraries(ttt2_fighters PRIVATE ZArchive::zarchive)
    target_compile_definitions(ttt2_fighters PRIVATE TTT2_FIGHTERS_WUA=1)
endif()

add_executable(ttt2-fighters tool.cpp)
target_link_libraries(ttt2-fighters PRIVATE ttt2_fighters)
if(ANDROID)
    # (The app runs it from its native library folder, the only place an app may start programs from, where Android
    # puts only lib*.so: FightersService starts it.)
    set_target_properties(ttt2-fighters PROPERTIES OUTPUT_NAME libttt2-fighters SUFFIX ".so"
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

if(BUILD_TESTING OR NOT DEFINED BUILD_TESTING)
    add_executable(ttt2_fighters_test fighters_test.cpp)
    target_link_libraries(ttt2_fighters_test PRIVATE ttt2_fighters ZLIB::ZLIB)
    add_test(NAME launcher_fighters_test COMMAND ttt2_fighters_test)
    set_tests_properties(launcher_fighters_test PROPERTIES LABELS launcher)
endif()
