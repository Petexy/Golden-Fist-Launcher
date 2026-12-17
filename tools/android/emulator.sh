#!/bin/bash
# The Android emulator without a window or sound, for tests (CI: .github/workflows/build.yml's Android x86_64 job):
# an AVD of a phone's shape (1080 x 2400, 4 cores, 4 GB) made from a system image, booted, waited for, stopped.
#
# usage: tools/android/emulator.sh start NAME IMAGE PORT LOG   make AVD NAME of IMAGE (once) and boot it headless on
#                                                               PORT (its serial: emulator-PORT); its output to LOG;
#                                                               returns once Android has booted (the emulator runs on)
#        tools/android/emulator.sh stop PORT                    stop the emulator on PORT (started by `start`)
#        tools/android/emulator.sh delete NAME                  delete AVD NAME
#        tools/android/emulator.sh session API IMAGE PORT BUILD APK OUT
#                                     all of a test run on one Android: AVD ci<API> of IMAGE booted on PORT, BUILD's
#                                     tests run there (tools/android/run_tests.sh), APK started as a player first
#                                     starts it (tools/android/smoke_apk.sh), the emulator stopped and the AVD
#                                     deleted; OUT gets emulator.txt, tests.txt and smoke/ (what the app showed).
#                                     Fails when either failed (both always run)
#   IMAGE  the SDK's package, e.g. "system-images;android-37.0;google_apis;x86_64" (installed with sdkmanager)
# Environment: ANDROID_HOME (the SDK, with the emulator and the image), ANDROID_AVD_HOME (where AVDs are kept; default
# ~/.android/avd), EMULATOR_GPU (-gpu: default swiftshader_indirect, the processor's own rendering, for machines
# without a GPU), BOOT_TIMEOUT (seconds, default 600).
# The emulated processor is the host's (-qemu -cpu host, KVM): the tests are built for x86-64-v3, as the game is.
set -euo pipefail

usage() { sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
[ $# -ge 1 ] || usage
sdk=${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}
adb=$sdk/platform-tools/adb
avds=${ANDROID_AVD_HOME:-$HOME/.android/avd}
export ANDROID_AVD_HOME=$avds ANDROID_SDK_ROOT=$sdk

case $1 in
start)
    [ $# -eq 5 ] || usage
    name=$2 image=$3 port=$4 log=$5 serial=emulator-$4
    mkdir -p "$avds"
    if [ ! -f "$avds/$name.avd/config.ini" ]; then
        # (The question answered "no" is avdmanager's "custom hardware profile?", not a licence.)
        echo no | "$sdk/cmdline-tools/latest/bin/avdmanager" -s create avd -n "$name" -k "$image" >/dev/null
        # A phone's shape and room (the defaults are a small screen and 2 GB), a keyboard for the launcher's keys.
        cat >> "$avds/$name.avd/config.ini" <<'EOF'
hw.lcd.width=1080
hw.lcd.height=2400
hw.lcd.density=420
hw.ramSize=4096
hw.cpu.ncore=4
hw.keyboard=yes
disk.dataPartition.size=6G
EOF
    fi
    # (setsid: the emulator outlives this script and the step that ran it; its process id is kept to stop it)
    setsid "$sdk/emulator/emulator" -avd "$name" -port "$port" -no-window -no-audio -no-boot-anim -no-snapshot \
        -gpu "${EMULATOR_GPU:-swiftshader_indirect}" -memory 4096 -cores 4 -qemu -cpu host >"$log" 2>&1 </dev/null &
    pid=$!
    echo "$pid" > "$avds/emulator-$port.pid"
    start=$(date +%s)
    until [ "$("$adb" -s "$serial" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ]; do
        if ! kill -0 "$pid" 2>/dev/null; then
            echo "emulator.sh: the emulator ended before Android booted; its output:" >&2
            tail -n 40 "$log" >&2
            exit 1
        fi
        if [ $(($(date +%s) - start)) -gt "${BOOT_TIMEOUT:-600}" ]; then
            echo "emulator.sh: Android did not boot in ${BOOT_TIMEOUT:-600} s; the emulator's output:" >&2
            tail -n 40 "$log" >&2
            exit 1
        fi
        sleep 5
    done
    # Awake, unlocked, no animations (pictures and timings as tests expect them), the screen on for good.
    "$adb" -s "$serial" shell 'input keyevent KEYCODE_WAKEUP; wm dismiss-keyguard; svc power stayon true;
        settings put global window_animation_scale 0; settings put global transition_animation_scale 0;
        settings put global animator_duration_scale 0' >/dev/null 2>&1 || true
    echo "emulator.sh: $name ($image) booted as $serial in $(($(date +%s) - start)) s:" \
        "Android $("$adb" -s "$serial" shell getprop ro.build.version.release | tr -d '\r')," \
        "API $("$adb" -s "$serial" shell getprop ro.build.version.sdk | tr -d '\r')," \
        "page size $("$adb" -s "$serial" shell getconf PAGE_SIZE | tr -d '\r')" >&2
    ;;
stop)
    [ $# -eq 2 ] || usage
    port=$2
    pidfile=$avds/emulator-$port.pid
    [ -f "$pidfile" ] || { echo "emulator.sh: no emulator of ours on port $port" >&2; exit 0; }
    pid=$(cat "$pidfile")
    "$adb" -s "emulator-$port" emu kill >/dev/null 2>&1 || true
    for _ in $(seq 60); do
        kill -0 "$pid" 2>/dev/null || break
        sleep 1
    done
    if kill -0 "$pid" 2>/dev/null; then
        echo "emulator.sh: the emulator ($pid) did not end in 60 s: killed" >&2
        kill -9 "$pid" 2>/dev/null || true
    fi
    rm -f "$pidfile"
    ;;
delete)
    [ $# -eq 2 ] || usage
    "$sdk/cmdline-tools/latest/bin/avdmanager" -s delete avd -n "$2" >/dev/null
    ;;
session)
    [ $# -eq 7 ] || usage
    api=$2 image=$3 port=$4 build=$5 apk=$6 out=$7
    here=$(cd "$(dirname "$0")" && pwd)
    mkdir -p "$out"
    trap '"$0" stop "$port" || true; "$0" delete "ci$api" 2>/dev/null || true' EXIT
    "$0" start "ci$api" "$image" "$port" "$out/emulator.txt"
    status=0
    echo "== the tests on Android API $api (tools/android/run_tests.sh)" >&2
    "$here/run_tests.sh" "$build" "emulator-$port" --timeout 300 > >(tee "$out/tests.txt") 2>&1 || status=1
    echo "== the app on Android API $api (tools/android/smoke_apk.sh)" >&2
    "$here/smoke_apk.sh" "emulator-$port" "$apk" "$out/smoke" 30 || status=1
    exit $status
    ;;
*) usage ;;
esac
