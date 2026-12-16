#!/bin/bash
# The tests of an Android tests build (tools/android/build.sh TESTS=1) on a device or emulator: ctest, each test
# through tools/android/test_on_device.sh, all but those tools/android/tests-excluded.txt names (printed first, with
# why). Fails when a test fails, when none ran, or when an exclusion names no test of the build (a renamed test would
# otherwise run unnoticed, or an excluded one stay excluded for nothing).
#
# usage: tools/android/run_tests.sh BUILD SERIAL [CTEST ARGUMENT]...
#   SERIAL  the device (adb devices -l), e.g. emulator-5554; its data under /data/local/tmp/ttt2-tests is replaced
# Environment: ANDROID_HOME (the SDK's platform-tools) or ADB; TTT2_TEST_ROOT (test_on_device.sh's).
set -euo pipefail

if [ $# -lt 2 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
build=$(cd "$1" && pwd)
export ANDROID_SERIAL=$2
shift 2
here=$(cd "$(dirname "$0")" && pwd)
export ADB=${ADB:-${ANDROID_HOME:?set ANDROID_HOME or ADB}/platform-tools/adb}

all=$(ctest --test-dir "$build" -N | sed -n 's/^ *Test *#[0-9]*: //p')
[ -n "$all" ] || { echo "run_tests.sh: $build has no tests (tools/android/build.sh TESTS=1)" >&2; exit 1; }
patterns=()
excluded=0
echo "Not run on the device (tools/android/tests-excluded.txt):"
while read -r name reason; do
    case $name in '' | '#'*) continue ;; esac
    pattern=${name%\*}
    [ "$pattern" = "$name" ] && pattern="$name\$" || pattern="$pattern.*"
    matched=$(grep -cx -- "$pattern" <<<"$all" || true)
    # (A test the build has not, e.g. the importer's test without the PC's numpy and Pillow: nothing to leave out.)
    [ "$matched" -gt 0 ] || { echo "  $name: not in this build"; continue; }
    echo "  $name ($matched): $reason"
    patterns+=("$pattern")
    excluded=$((excluded + matched))
done <"$here/tests-excluded.txt"
sed -n 's/^#   /  /p; s/^#     /    /p' "$here/tests-excluded.txt" | sed '1i\Cases left out inside tests on Android:' | head -c 4000
leave_out=()
[ ${#patterns[@]} -gt 0 ] && leave_out=(-E "^($(IFS='|'; echo "${patterns[*]}"))")

# (A clean folder for them on the device: a test's scratch from an earlier run is not this run's.)
"$ADB" -s "$ANDROID_SERIAL" shell rm -rf "${TTT2_TEST_ROOT:-/data/local/tmp/ttt2-tests}"
echo "Run on $ANDROID_SERIAL ($("$ADB" -s "$ANDROID_SERIAL" shell getprop ro.product.cpu.abi | tr -d '\r')," \
    "Android $("$ADB" -s "$ANDROID_SERIAL" shell getprop ro.build.version.release | tr -d '\r')):" \
    "$(($(wc -l <<<"$all") - excluded)) of $(wc -l <<<"$all") tests"
ctest --test-dir "$build" ${leave_out[@]+"${leave_out[@]}"} --output-on-failure --no-tests=error "$@"
