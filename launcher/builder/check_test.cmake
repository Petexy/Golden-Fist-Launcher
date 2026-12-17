# ttt2-build's check of this computer in situations made for it (cmake -P,
# from CMakeLists.txt's tests), in WORK (deleted first):
#
# masquerade  ccache's folder first in PATH, where clang++ and g++ are links
#             to one program and clang is not installed: g++ is still tried
# other_processor  a compiler that makes programs for another processor than
#             the kit's is refused, saying so
# memory_order  (ARM64) on a computer that cannot order memory as x86-64
#             does, the game's code is compiled with the kit's option for it
# broken_kit  a copy of the kit whose runtime needs a C++ library function
#             this system lacks: the check step says so, before any build
#
# BUILD the kit's ttt2-build, CXX this build's compiler, AR its archiver.

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

function(run_check expected)
    execute_process(COMMAND ${ARGN} OUTPUT_VARIABLE out ERROR_VARIABLE log RESULT_VARIABLE result)
    message("${log}${out}")
    foreach(text IN LISTS expected)
        string(FIND "${out}${log}" "${text}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "${CASE}: no \"${text}\" in what ttt2-build said (exit ${result})")
        endif()
    endforeach()
endfunction()

if(CASE STREQUAL "masquerade")
    set(masq ${WORK}/masq)
    file(MAKE_DIRECTORY ${masq})
    file(CONFIGURE OUTPUT ${WORK}/ccache CONTENT [[
#!/bin/sh
# As ccache's links run the compiler they are named after.
case "${0##*/}" in
g++) exec "@CXX@" "$@" ;;
esac
echo "ccache: error: Could not find compiler \"${0##*/}\" in PATH" >&2
exit 1
]] @ONLY)
    file(CHMOD ${WORK}/ccache PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    file(CREATE_LINK ../ccache ${masq}/clang++ SYMBOLIC)
    file(CREATE_LINK ../ccache ${masq}/g++ SYMBOLIC)
    set(expected "@ok")
    # (Versioned compilers elsewhere in PATH would be tried before g++.)
    string(REPLACE ":" ";" folders "$ENV{PATH}")
    set(versioned)
    foreach(folder IN LISTS folders)
        file(GLOB found "${folder}/clang++-[0-9]*" "${folder}/g++-[0-9]*")
        list(APPEND versioned ${found})
    endforeach()
    if(NOT versioned)
        list(APPEND expected "(${masq}/g++)")
    endif()
    run_check("${expected}" ${CMAKE_COMMAND} -E env --unset=CXX "PATH=${masq}:$ENV{PATH}"
        ${BUILD} check --work ${WORK}/work)
elseif(CASE STREQUAL "other_processor")
    # (A cross compiler, as its macros say: ttt2-build asks for them first.)
    cmake_host_system_information(RESULT processor QUERY OS_PLATFORM)
    if(processor MATCHES "^(aarch64|arm64)$")
        set(other __x86_64__)
        set(said "it does not make ARM64 programs")
    else()
        set(other __aarch64__)
        set(said "it does not make x86-64 programs")
    endif()
    file(WRITE ${WORK}/clang++ "#!/bin/sh\necho '#define __clang__ 1'\necho '#define __clang_major__ 21'\necho '#define ${other} 1'\n")
    file(CHMOD ${WORK}/clang++ PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    run_check("@error cannot use the compiler ${WORK}/clang++: ${said}"
        ${BUILD} check --compiler ${WORK}/clang++ --work ${WORK}/work)
elseif(CASE STREQUAL "memory_order")
    # (TTT2_MEMORY_ORDER=software: as if the kernel could not. The compiler's
    # arguments are kept, one per line.)
    file(WRITE ${WORK}/clang++ "#!/bin/sh\nprintf '%s\\n' \"$@\" >> '${WORK}/arguments'\nexec '${CXX}' \"$@\"\n")
    file(CHMOD ${WORK}/clang++ PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
    run_check("@ok;memory order: ARM64's (TTT2_MEMORY_ORDER=software)"
        ${CMAKE_COMMAND} -E env TTT2_MEMORY_ORDER=software ${BUILD} check --compiler ${WORK}/clang++ --work ${WORK}/work)
    # (2 where the processor has LDAPR: /proc/cpuinfo lists lrcpc)
    set(way 1)
    if(EXISTS /proc/cpuinfo)
        file(STRINGS /proc/cpuinfo features REGEX "^Features.* lrcpc( |$)")
        if(features)
            set(way 2)
        endif()
    endif()
    file(STRINGS ${WORK}/arguments arguments REGEX "^-DCAFE_ORDERED_MEMORY=${way}$")
    if(NOT arguments)
        message(FATAL_ERROR "${CASE}: the code was not compiled with -DCAFE_ORDERED_MEMORY=${way}")
    endif()
elseif(CASE STREQUAL "broken_kit")
    get_filename_component(kit ${BUILD} DIRECTORY)
    get_filename_component(kit ${kit} DIRECTORY)
    file(COPY ${kit}/ DESTINATION ${WORK}/kit)
    file(WRITE ${WORK}/newer.cpp [[
// As if the runtime had been compiled against a newer C++ library.
namespace std {
void ttt2_kit_test_newer();
}
void ttt2_kit_test() { std::ttt2_kit_test_newer(); }
]])
    execute_process(COMMAND ${CXX} -fPIE -c ${WORK}/newer.cpp -o ${WORK}/newer.o RESULT_VARIABLE failed)
    if(NOT failed)
        execute_process(COMMAND ${AR} q ${WORK}/kit/lib/libttt2_runtime.a ${WORK}/newer.o RESULT_VARIABLE failed)
    endif()
    if(failed)
        message(FATAL_ERROR "${CASE}: cannot make the broken kit")
    endif()
    run_check("@error The game program cannot be linked on this system;older than the launcher's;ttt2_kit_test_newer"
        ${CMAKE_COMMAND} -E env --unset=CXX ${WORK}/kit/bin/ttt2-build check --compiler ${CXX} --work ${WORK}/work)
else()
    message(FATAL_ERROR "unknown case ${CASE}")
endif()
file(REMOVE_RECURSE ${WORK})
