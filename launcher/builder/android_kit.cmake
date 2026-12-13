# The kit with which an Android device builds the game program itself (from CMakeLists.txt when ANDROID; made by
# tools/android/build.sh with KIT=1). Nothing of the game is in it. Two folders, as an APK holds them:
#
# kit-tools/  the programs, named as an APK may hold them (lib*.so in its native library folder, the only folder
#             an app may start programs from): libttt2-build.so and libcafe-recomp.so; the toolchain's
#             libclang-ld-lld.so (clang and lld, tools/android/toolchain.sh) goes beside them. ttt2-build finds
#             them as ${TOOLS}: $TTT2_TOOLS, else its own folder.
# kit/        what they read: kit.ini, VERSION, include/cafe/, lib/*.a (the runtime as a whole and the archives it
#             uses) and lib/generated_stub.o, as on the PC; tools/android/sysroot.sh adds sysroot/ (the C and C++
#             libraries' headers, start files and stubs), clang/ (the compiler's own headers and runtime) and
#             NOTICE. ttt2-build finds it as ${KIT}: $TTT2_KIT.
#
# kit.ini's lines are the NDK's own for this build (its target, flags and libraries), with --sysroot, -resource-dir
# and the linker (-fuse-ld=lld --ld-path) pointing into ${KIT} and ${TOOLS}, so that the device compiles and links
# the generated code as tools/android/build.sh does on the PC. The objects are position-independent code (-fPIC),
# for a program or a shared object alike.

set(TTT2_KIT_TOOLS_DIR ${CMAKE_BINARY_DIR}/launcher/kit-tools)
set(TTT2_KIT_TOOLS_DIR ${TTT2_KIT_TOOLS_DIR} PARENT_SCOPE)
# (The packages' targets are visible only where they were found: found again here, as for the PC's kit.)
find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
find_package(ZLIB REQUIRED)
find_package(Vulkan REQUIRED)
find_package(SDL3 REQUIRED CONFIG)

# The runtime and main.cpp in one archive, linked as a whole (as the PC's kit).
add_library(ttt2_kit_main OBJECT ${CMAKE_SOURCE_DIR}/runtime/src/main.cpp)
target_link_libraries(ttt2_kit_main PRIVATE cafe_runtime)
target_compile_options(ttt2_kit_main PRIVATE -Wall -Wextra -Wpedantic)
add_library(ttt2_kit_runtime STATIC $<TARGET_OBJECTS:cafe_runtime> $<TARGET_OBJECTS:ttt2_kit_main>)
set_target_properties(ttt2_kit_runtime PROPERTIES
    OUTPUT_NAME ttt2_runtime ARCHIVE_OUTPUT_DIRECTORY ${TTT2_KIT_DIR}/lib LINKER_LANGUAGE CXX)
# (The kit's archives are without their debug information, which the NDK's flags add (-g): a quarter of the size
# for the device to hold; the code is the same.)
add_custom_command(TARGET ttt2_kit_runtime POST_BUILD
    COMMAND ${CMAKE_STRIP} --strip-debug $<TARGET_FILE:ttt2_kit_runtime> VERBATIM)

# What linking cafe_runtime brings in: archives (targets built here, or files of the dependencies' prefix) go into
# the kit (without debug information); the system's libraries become -l names, whose stubs the device's sysroot has (sysroot.sh); link options
# are kept.
function(ttt2_android_closure item)
    string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" item "${item}")
    if(TARGET ${item})
        get_target_property(aliased ${item} ALIASED_TARGET)
        if(aliased)
            set(item ${aliased})
        endif()
        get_property(seen GLOBAL PROPERTY TTT2_KIT_SEEN)
        if(item IN_LIST seen)
            return()
        endif()
        set_property(GLOBAL APPEND PROPERTY TTT2_KIT_SEEN ${item})
        get_target_property(type ${item} TYPE)
        get_target_property(imported ${item} IMPORTED)
        if(imported AND NOT type MATCHES "INTERFACE_LIBRARY")
            get_target_property(location ${item} LOCATION)
            ttt2_android_closure(${location})
        elseif(type STREQUAL "STATIC_LIBRARY")
            set_property(GLOBAL APPEND PROPERTY TTT2_KIT_ARCHIVES "$<TARGET_FILE:${item}>")
        elseif(NOT type MATCHES "INTERFACE_LIBRARY|OBJECT_LIBRARY")
            message(FATAL_ERROR "the Android kit cannot link ${item} (${type})")
        endif()
        get_target_property(options ${item} INTERFACE_LINK_OPTIONS)
        if(options)
            set_property(GLOBAL APPEND PROPERTY TTT2_KIT_LINK_OPTIONS ${options})
        endif()
        get_target_property(dependencies ${item} INTERFACE_LINK_LIBRARIES)
        foreach(dependency IN LISTS dependencies)
            if(dependency)
                ttt2_android_closure(${dependency})
            endif()
        endforeach()
    elseif(item MATCHES "\\$<|::")
        message(FATAL_ERROR "the Android kit cannot link ${item}")
    elseif(IS_ABSOLUTE ${item} AND item MATCHES "\\.a$")
        set_property(GLOBAL APPEND PROPERTY TTT2_KIT_ARCHIVES ${item})
    elseif(IS_ABSOLUTE ${item} AND item MATCHES "/lib([^/]+)\\.so$")
        set_property(GLOBAL APPEND PROPERTY TTT2_KIT_FLAGS -l${CMAKE_MATCH_1})
    elseif(item MATCHES "^-")
        set_property(GLOBAL APPEND PROPERTY TTT2_KIT_FLAGS ${item})
    elseif(item MATCHES "^[A-Za-z0-9_+.-]+$")
        set_property(GLOBAL APPEND PROPERTY TTT2_KIT_FLAGS -l${item})
    else()
        message(FATAL_ERROR "the Android kit cannot link ${item}")
    endif()
endfunction()
ttt2_android_closure(cafe_runtime)
get_property(archive_files GLOBAL PROPERTY TTT2_KIT_ARCHIVES)
get_property(link_flags GLOBAL PROPERTY TTT2_KIT_FLAGS)
get_property(link_options GLOBAL PROPERTY TTT2_KIT_LINK_OPTIONS)

set(kit_files)
set(kit_archives libttt2_runtime.a)
set(kit_archive_files ${TTT2_KIT_DIR}/lib/libttt2_runtime.a)
foreach(file IN LISTS archive_files)
    # (A target's file is known at build time only: its name is the target's archive name.)
    if(file MATCHES "^\\$<TARGET_FILE:(.*)>$")
        get_target_property(name ${CMAKE_MATCH_1} OUTPUT_NAME)
        if(NOT name)
            set(name ${CMAKE_MATCH_1})
        endif()
        set(name ${CMAKE_STATIC_LIBRARY_PREFIX}${name}${CMAKE_STATIC_LIBRARY_SUFFIX})
        set(dependency ${CMAKE_MATCH_1})
    else()
        get_filename_component(name ${file} NAME)
        set(dependency ${file})
    endif()
    if(name IN_LIST kit_archives)
        message(FATAL_ERROR "the Android kit has two archives named ${name}")
    endif()
    add_custom_command(OUTPUT ${TTT2_KIT_DIR}/lib/${name}
        COMMAND ${CMAKE_STRIP} --strip-debug -o ${TTT2_KIT_DIR}/lib/${name} ${file}
        DEPENDS ${dependency} VERBATIM)
    list(APPEND kit_files ${TTT2_KIT_DIR}/lib/${name})
    list(APPEND kit_archives ${name})
    list(APPEND kit_archive_files ${TTT2_KIT_DIR}/lib/${name})
endforeach()

file(GLOB headers CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/runtime/include/cafe/*.h)
set(kit_headers)
foreach(header IN LISTS headers)
    get_filename_component(name ${header} NAME)
    add_custom_command(OUTPUT ${TTT2_KIT_DIR}/include/cafe/${name}
        COMMAND ${CMAKE_COMMAND} -E copy ${header} ${TTT2_KIT_DIR}/include/cafe/${name}
        DEPENDS ${header} VERBATIM)
    list(APPEND kit_headers ${TTT2_KIT_DIR}/include/cafe/${name})
endforeach()
list(APPEND kit_files ${kit_headers})

# The programs, stripped, by the names the APK holds them under.
add_executable(ttt2-build src/main.cpp src/host.cpp src/children.cpp ${CMAKE_SOURCE_DIR}/runtime/src/wua.cpp)
target_include_directories(ttt2-build PRIVATE ${CMAKE_SOURCE_DIR}/runtime/src)
target_compile_features(ttt2-build PRIVATE cxx_std_20)
target_link_libraries(ttt2-build PRIVATE ZArchive::zarchive OpenSSL::Crypto)
target_compile_options(ttt2-build PRIVATE -Wall -Wextra -Wpedantic)
foreach(program ttt2-build cafe-recomp)
    add_custom_command(OUTPUT ${TTT2_KIT_TOOLS_DIR}/lib${program}.so
        COMMAND ${CMAKE_COMMAND} -E make_directory ${TTT2_KIT_TOOLS_DIR}
        COMMAND ${CMAKE_STRIP} --strip-all -o ${TTT2_KIT_TOOLS_DIR}/lib${program}.so $<TARGET_FILE:${program}>
        DEPENDS ${program} VERBATIM)
    list(APPEND kit_files ${TTT2_KIT_TOOLS_DIR}/lib${program}.so)
endforeach()

# The generated code's stub (as on the PC).
if(CMAKE_NM)
    set(nm ${CMAKE_NM})
else()
    find_program(nm NAMES llvm-nm nm REQUIRED)
endif()
set(stub_source ${CMAKE_CURRENT_BINARY_DIR}/generated_stub.cpp)
add_custom_command(OUTPUT ${stub_source}
    COMMAND ${CMAKE_COMMAND} -DNM=${nm} "-DARCHIVES=${kit_archive_files}" -DOUTPUT=${stub_source}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/kit_stub.cmake
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/kit_stub.cmake ttt2_kit_runtime ${kit_archive_files} VERBATIM)

# What the game is linked as: the app's shared object libttt2.so, exporting only what its export list names
# (runtime/src/android/app.map, which comes with the APK's code: the app loads the library, as it may not start
# programs it made), else a program (as adb shell runs it).
set(app_map ${CMAKE_SOURCE_DIR}/runtime/src/android/app.map)
if(EXISTS ${app_map})
    add_custom_command(OUTPUT ${TTT2_KIT_DIR}/lib/app.map
        COMMAND ${CMAKE_COMMAND} -E copy ${app_map} ${TTT2_KIT_DIR}/lib/app.map DEPENDS ${app_map} VERBATIM)
    list(APPEND kit_files ${TTT2_KIT_DIR}/lib/app.map)
    set(app_map_copy ${TTT2_KIT_DIR}/lib/app.map)
    set(link_mode -shared -Wl,-soname,libttt2.so -Wl,--version-script=\${KIT}/lib/app.map)
    set(ndk_link_flags "${CMAKE_SHARED_LINKER_FLAGS} ${CMAKE_SHARED_LINKER_FLAGS_RELEASE}")
    set(exports SDL_main JNI_OnLoad)
else()
    set(app_map_copy)
    set(link_mode -pie)
    set(ndk_link_flags "${CMAKE_EXE_LINKER_FLAGS} ${CMAKE_EXE_LINKER_FLAGS_RELEASE}")
    set(exports)
endif()

# The lines of kit.ini. The NDK's flags for C++ in a Release build (without -g: the device needs no debug
# information), its target, and the generated code's options; linking: the NDK's link flags, those the libraries
# ask for, the runtime as a whole, then the archives, then the libraries.
string(REGEX REPLACE "(^| )-g( |$)" " " ndk_flags "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE}")
separate_arguments(ndk_flags UNIX_COMMAND "${ndk_flags}")
separate_arguments(ndk_link_flags UNIX_COMMAND "${ndk_link_flags}")
separate_arguments(ndk_libraries UNIX_COMMAND "${CMAKE_CXX_STANDARD_LIBRARIES}")
set(device --target=${CMAKE_CXX_COMPILER_TARGET} --sysroot=\${KIT}/sysroot -resource-dir \${KIT}/clang)
set(compile ${device} ${ndk_flags} -std=gnu++20 -fPIC ${TTT2_GENERATED_OPTIONS} -I\${KIT}/include)
set(link ${device} -fuse-ld=lld --ld-path=\${TOOLS}/libclang-ld-lld.so ${link_mode} -static-libstdc++
    ${ndk_link_flags} ${link_options})
list(POP_FRONT kit_archives runtime)
list(APPEND link -Wl,--whole-archive \${KIT}/lib/${runtime} -Wl,--no-whole-archive -Wl,--start-group)
foreach(archive IN LISTS kit_archives)
    list(APPEND link \${KIT}/lib/${archive})
endforeach()
list(APPEND link -Wl,--end-group)
set(flags ${link_flags} -pthread ${ndk_libraries})
list(REMOVE_DUPLICATES flags)
set(ordered)
set(ordered_ldapr)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(ordered -DCAFE_ORDERED_MEMORY=1)
    set(ordered_ldapr -DCAFE_ORDERED_MEMORY=2)
endif()
# Where the PC's check finds what the device's kit holds: the NDK's own sysroot, resource directory and lld.
get_filename_component(ndk_bin ${CMAKE_CXX_COMPILER} DIRECTORY)
execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-resource-dir OUTPUT_VARIABLE resource_dir
    OUTPUT_STRIP_TRAILING_WHITESPACE)
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/android_kit_lines.cmake CONTENT
"set(COMPILE [==[${compile}]==])
set(LINK [==[${link}]==])
set(FLAGS [==[${flags}]==])
set(ORDERED [==[${ordered}]==])
set(ORDERED_LDAPR [==[${ordered_ldapr}]==])
set(CHECK_SYSROOT [==[${CMAKE_SYSROOT}]==])
set(CHECK_RESOURCE_DIR [==[${resource_dir}]==])
set(CHECK_LINKER [==[${ndk_bin}/ld.lld]==])
set(READELF [==[${ndk_bin}/llvm-readelf]==])
set(EXPORTS [==[${exports}]==])
")

# kit.ini, once the PC's NDK has compiled the stub with its lines and linked it with the kit into a program (not
# run: it is the device's).
add_custom_command(OUTPUT ${TTT2_KIT_DIR}/kit.ini ${TTT2_KIT_DIR}/lib/generated_stub.o
    COMMAND ${CMAKE_COMMAND} -DKIT_INI=${TTT2_KIT_DIR}/kit.ini -DVERSION=${TTT2_KIT_VERSION}
        -DLINES=${CMAKE_CURRENT_BINARY_DIR}/android_kit_lines.cmake -DCXX=${CMAKE_CXX_COMPILER}
        -DSTUB_SOURCE=${stub_source} -DSTUB_OBJECT=${TTT2_KIT_DIR}/lib/generated_stub.o
        -DCHECK=${CMAKE_CURRENT_BINARY_DIR}/kit_check -P ${CMAKE_CURRENT_SOURCE_DIR}/android_kit_ini.cmake
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/android_kit_ini.cmake ${CMAKE_CURRENT_BINARY_DIR}/android_kit_lines.cmake
        ${TTT2_KIT_DIR}/VERSION ${stub_source} ${kit_headers} ttt2_kit_runtime ${kit_archive_files}
        ${app_map_copy} VERBATIM)
list(APPEND kit_files ${TTT2_KIT_DIR}/kit.ini ${TTT2_KIT_DIR}/lib/generated_stub.o)

add_custom_target(ttt2_kit ALL DEPENDS ${kit_files} ttt2_kit_runtime)
