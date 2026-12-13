# Writes the Android kit's kit.ini (cmake -P, from android_kit.cmake): how ttt2-build on the device compiles and
# links the game program. ${KIT} stands for the kit's folder, ${TOOLS} for the programs' folder (kit-tools on the
# PC, the APK's native library folder on a device).
#
# compiler       the program that is clang (and lld: tools/android/toolchain.sh)
# compiler_name  the argv[0] it is started with to be the C++ compiler
# recomp         cafe-recomp
# compile, link, flags, ordered, ordered_ldapr   as on the PC (kit_ini.cmake); libraries: none (the device's
#                sysroot has the stubs the -l flags name)
# needs          what the device needs, in words
#
# It is written once the PC's NDK has compiled the generated code's stub (STUB_SOURCE) with these lines and linked
# it with the kit (CHECK), with the NDK's own sysroot, resource directory and lld in place of the device's; when
# the game is the app's shared object (EXPORTS: what it must export), the check exports those.

include(${LINES})
get_filename_component(kit ${KIT_INI} DIRECTORY)
function(for_check out)
    set(arguments ${ARGN})
    list(TRANSFORM arguments REPLACE "\\\${KIT}/sysroot" "${CHECK_SYSROOT}")
    list(TRANSFORM arguments REPLACE "\\\${KIT}/clang" "${CHECK_RESOURCE_DIR}")
    list(TRANSFORM arguments REPLACE "\\\${TOOLS}/libclang-ld-lld.so" "${CHECK_LINKER}")
    list(TRANSFORM arguments REPLACE "\\\${KIT}" "${kit}")
    set(${out} ${arguments} PARENT_SCOPE)
endfunction()
for_check(compile_check ${COMPILE})
for_check(link_check ${LINK})
execute_process(COMMAND ${CXX} ${compile_check} -c ${STUB_SOURCE} -o ${STUB_OBJECT} RESULT_VARIABLE failed)
if(failed)
    message(FATAL_ERROR "kit.ini: the generated code's stub does not compile")
endif()
execute_process(COMMAND ${CXX} -o ${CHECK} ${STUB_OBJECT} ${link_check} ${FLAGS} RESULT_VARIABLE failed)
if(failed)
    message(FATAL_ERROR "kit.ini: the kit does not link with the generated code's stub (kit_stub.cmake)")
endif()
if(EXPORTS)
    execute_process(COMMAND ${READELF} --dyn-syms -W ${CHECK} OUTPUT_VARIABLE symbols RESULT_VARIABLE failed)
    foreach(symbol IN LISTS EXPORTS)
        if(failed OR NOT symbols MATCHES " ${symbol}\n")
            message(FATAL_ERROR "kit.ini: the game linked with the generated code's stub does not export ${symbol}")
        endif()
    endforeach()
endif()

foreach(name COMPILE LINK FLAGS ORDERED ORDERED_LDAPR)
    list(JOIN ${name} " " ${name})
endforeach()
file(CONFIGURE OUTPUT ${KIT_INI} CONTENT [[
# How ttt2-build compiles and links the game program on an Android device (made by
# launcher/builder/android_kit_ini.cmake). ${KIT} is this folder, ${TOOLS} the programs' folder.
version = @VERSION@
compiler = ${TOOLS}/libclang-ld-lld.so
compiler_name = clang++
recomp = ${TOOLS}/libcafe-recomp.so
compile = @COMPILE@
link = @LINK@
libraries =
flags = @FLAGS@
needs = Android 13
]] @ONLY)
if(ORDERED)
    file(APPEND ${KIT_INI} "ordered = ${ORDERED}\n")
endif()
if(ORDERED_LDAPR)
    file(APPEND ${KIT_INI} "ordered_ldapr = ${ORDERED_LDAPR}\n")
endif()
