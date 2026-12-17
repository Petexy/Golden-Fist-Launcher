#!/bin/bash
# One test program of an Android tests build (tools/android/build.sh with TESTS=1), run on the device or emulator
# that ANDROID_SERIAL names: ctest's CMAKE_CROSSCOMPILING_EMULATOR, called in the test's working folder as
#   test_on_device.sh PROGRAM [ARGUMENT]...
# The program and every file an argument names are pushed to the device under ROOT, the arguments rewritten to name
# them there: the build tree (the folder of PROGRAM's CMakeCache.txt) as ROOT/build, this repository as ROOT/source,
# any other path (a header of the NDK, ...) as ROOT/host/<its path>. A folder of the build tree is made there empty
# (the tests' scratch); any other folder goes with what it holds; a path that does not exist yet gets its parent
# folder. The program runs in the working folder's counterpart with the test's own variables (ctest's ENVIRONMENT:
# those named TTT2_* and SDL_*; never the PC's locale), HOME, TMPDIR and XDG_* inside ROOT; its exit status is this
# script's.
# Environment: ANDROID_SERIAL (required: never whichever device happens to be the only one), ADB (default: adb on
# PATH, else $ANDROID_HOME/platform-tools/adb), TTT2_TEST_ROOT (default /data/local/tmp/ttt2-tests).
set -euo pipefail

if [ $# -lt 1 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
[ -n "${ANDROID_SERIAL:-}" ] || { echo "test_on_device.sh: set ANDROID_SERIAL to the device (adb devices -l)" >&2; exit 2; }
adb=${ADB:-$(command -v adb || echo "${ANDROID_HOME:-}/platform-tools/adb")}
root=${TTT2_TEST_ROOT:-/data/local/tmp/ttt2-tests}
source=$(cd "$(dirname "$0")/../.." && pwd -P)
program=$(realpath "$1")
shift
build=$(dirname "$program")
while [ ! -f "$build/CMakeCache.txt" ]; do
    [ "$build" = / ] && { echo "test_on_device.sh: $program is in no CMake build tree" >&2; exit 2; }
    build=$(dirname "$build")
done

# A path here -> its counterpart on the device (the build tree first: it may be inside this repository).
there() {
    case $1 in
        "$build" | "$build"/*) printf '%s' "$root/build${1#"$build"}" ;;
        "$source" | "$source"/*) printf '%s' "$root/source${1#"$source"}" ;;
        *) printf '%s' "$root/host$1" ;;
    esac
}
quote() { printf "'%s'" "${1//\'/\'\\\'\'}"; }

folders=() # (made in one go before anything is pushed)
pushes=()  # "here|there" pairs
# A path an argument names: what it needs on the device; the device's path in its place (taken). (Not called in
# $(...): its lists would stay in the subshell.)
take() {
    local path device
    path=$(realpath -m "$1")
    device=$(there "$path")
    if [ -d "$path" ]; then
        case $path in
            "$build" | "$build"/*) folders+=("$device") ;;
            *) folders+=("$(dirname "$device")"); pushes+=("$path|$device") ;;
        esac
    elif [ -e "$path" ]; then
        folders+=("$(dirname "$device")")
        pushes+=("$path|$device")
    else
        folders+=("$(dirname "$device")")
    fi
    taken=$device
}

args=()
for arg in "$@"; do
    case $arg in
        /*) take "$arg"; args+=("$taken") ;;
        --*=/*) take "${arg#*=}"; args+=("${arg%%=*}=$taken") ;;
        *) args+=("$arg") ;;
    esac
done
take "$program"
device_program=$taken
cwd=$(there "$(pwd -P)")
folders+=("$cwd" "$root/home" "$root/tmp")

"$adb" shell "mkdir -p $(for f in "${folders[@]}"; do quote "$f"; printf ' '; done)" >/dev/null
for pair in "${pushes[@]}"; do
    here=${pair%%|*} device=${pair#*|}
    # (a folder into its parent: adb push makes PARENT/NAME of a folder, and adds to one that is there. What adb says
    # is shown only when it fails: the test's output is the program's alone, some tests match it whole.)
    [ -d "$here" ] && to=$(dirname "$device")/ || to=$device
    if ! said=$("$adb" push --sync "$here" "$to" 2>&1); then
        echo "test_on_device.sh: adb push $here $to failed: $said" >&2
        exit 1
    fi
done

environment=("HOME=$root/home" "TMPDIR=$root/tmp" "XDG_CONFIG_HOME=$root/home/config" "XDG_DATA_HOME=$root/home/data"
             "XDG_CACHE_HOME=$root/home/cache" "XDG_RUNTIME_DIR=$root/tmp")
for name in $(compgen -e); do
    case $name in
        TTT2_TEST_ROOT) ;;
        TTT2_* | SDL_*) environment+=("$name=${!name}") ;;
    esac
done
command="cd $(quote "$cwd") && chmod 755 $(quote "$device_program") && env"
for e in "${environment[@]}"; do command+=" $(quote "$e")"; done
command+=" $(quote "$device_program")"
for a in "${args[@]}"; do command+=" $(quote "$a")"; done
# (adb's shell protocol gives the program's exit status; its output comes through as it is written)
exec "$adb" shell "$command"
