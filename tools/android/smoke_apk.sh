#!/bin/bash
# The app on a device or emulator as a player first starts it (CI: .github/workflows/build.yml's Android x86_64 job):
# installed fresh, its launcher started from its icon's activity, and then:
#   - the launcher draws its first frame (its logcat line, tag GoldenFist) and stays alive SECONDS (its process the
#     same throughout), no crash of the app's in logcat's crash buffer;
#   - the screen shows it: a screenshot that is not one colour (OUT/launcher.png);
#   - the GPU check (the :check process, which the first start runs by itself) writes its report with a verdict
#     ("cannot run" is a result too: an emulator's driver may lack what the game needs);
#   - a phone's defaults apply: added fighters' detail Reduced, on-screen gamepad Automatic, Vulkan driver Automatic
#     (the launcher's line; and the display.ini it writes once the check has answered says reduced).
# The game itself is never there: the app is started without one, as a player's first start is.
#
# usage: tools/android/smoke_apk.sh SERIAL APK OUT [SECONDS]
#   SERIAL   the device (adb devices -l), e.g. emulator-5554
#   OUT      folder for what it saw: logcat.txt, launcher.png, gpu-check.txt, launcher.log, display.ini
#   SECONDS  how long the launcher must stay alive after its first frame (default 30)
# Environment: ANDROID_HOME (the SDK's platform-tools). The app's data is removed first (adb uninstall): never on a
# player's phone.
set -euo pipefail

if [ $# -lt 3 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
serial=$1 apk=$2 out=$(mkdir -p "$3" && cd "$3" && pwd) seconds=${4:-30}
package=io.github.petexy.goldenfist
adb() { "${ANDROID_HOME:?set ANDROID_HOME}/platform-tools/adb" -s "$serial" "$@"; }
app_file() { adb shell run-as "$package" cat "$1" 2>/dev/null | tr -d '\r'; } # (a debuggable app's own files)
failed=0
ok() { echo "ok   $*"; }
fail() { echo "FAIL $*"; failed=1; }
# wait_for SECONDS COMMAND...: until COMMAND succeeds (each second), or false after SECONDS.
wait_for() {
    local until=$(($(date +%s) + $1))
    shift
    until "$@"; do
        [ "$(date +%s)" -lt "$until" ] || return 1
        sleep 1
    done
}

adb uninstall "$package" >/dev/null 2>&1 || true
adb install -g "$apk" >/dev/null
ok "installed $(basename "$apk") ($(adb shell dumpsys package "$package" | tr -d '\r' | sed -n 's/^ *versionName=//p' | head -1))"
adb logcat -c
adb shell am start -W -n "$package/.LauncherActivity" >/dev/null

frame_line() { adb logcat -d -s GoldenFist:I | tr -d '\r' | grep -m1 'launcher: first frame drawn'; }
if wait_for 120 frame_line >/dev/null; then
    line=$(frame_line)
    ok "first frame: ${line#*launcher: }"
else
    fail "no first frame in 120 s (logcat: GoldenFist 'launcher: first frame drawn')"
    line=
fi
pid=$(adb shell pidof "$package" | tr -d '\r')
[ -n "$pid" ] || fail "the launcher's process is not running"

# Alive: the same process for SECONDS.
alive=0
for _ in $(seq "$seconds"); do
    sleep 1
    [ -n "$pid" ] && [ "$(adb shell pidof "$package" | tr -d '\r')" = "$pid" ] || break
    alive=$((alive + 1))
done
if [ -n "$pid" ] && [ "$alive" = "$seconds" ]; then ok "alive for $seconds s (process $pid)"; else fail "the launcher's process $pid ended or changed after $alive s"; fi

# The screen: not one colour (a screenshot as raw pixels: a header of 12 or 16 bytes, then RGBA).
adb exec-out screencap -p > "$out/launcher.png"
adb exec-out screencap > "$out/screen.raw"
said=$(python3 -I - "$out/screen.raw" <<'EOF'
import collections, struct, sys
data = open(sys.argv[1], "rb").read()
width, height = struct.unpack_from("<II", data)
pixels = memoryview(data)[len(data) - width * height * 4:]
counts = collections.Counter(bytes(pixels[i:i + 3]) for i in range(0, len(pixels), 4 * 7))
most = counts.most_common(1)[0][1] / sum(counts.values())
print("%dx%d %d %.3f" % (width, height, len(counts), most))
EOF
)
rm -f "$out/screen.raw"
read -r size colours share <<<"$said"
if [ "$colours" -ge 32 ] && python3 -c "import sys; sys.exit(0 if $share < 0.95 else 1)"; then
    ok "screenshot $size: $colours colours, the commonest on $(python3 -c "print(round($share * 100))") % (launcher.png)"
else
    fail "screenshot $size looks blank: $colours colours, the commonest on $(python3 -c "print(round($share * 100))") %"
fi

# The GPU check's report (files/logs/gpu-check.txt), with a verdict.
report() { app_file files/logs/gpu-check.txt | grep -q -E 'Verdict: |cannot run|The check could not run'; }
if wait_for 120 report; then
    app_file files/logs/gpu-check.txt > "$out/gpu-check.txt"
    ok "GPU check: $(grep -m1 -E 'Verdict: |cannot run|could not run' "$out/gpu-check.txt"); $(grep -m1 '^The game takes:' "$out/gpu-check.txt" || echo 'no driver chosen')"
    # (Each device's line for Settings > Display > Ray tracing, in the form the launcher reads.)
    if grep -q '^Device: ' "$out/gpu-check.txt"; then
        if grep -q -E '^Ray tracing on .+: (yes|no, it lacks .+)$' "$out/gpu-check.txt" &&
            grep -q '^Vulkan driver in Settings: auto$' "$out/gpu-check.txt"; then
            ok "GPU check: $(grep -m1 '^Ray tracing on ' "$out/gpu-check.txt")"
        else
            fail "the GPU check does not say whether ray tracing can run, and for which driver"
        fi
    fi
else
    app_file files/logs/gpu-check.txt > "$out/gpu-check.txt" || true
    fail "the GPU check wrote no report with a verdict in 120 s"
fi

# A phone's defaults.
case $line in
    *"fighters' detail reduced, on-screen gamepad auto, Vulkan driver auto"*) ok "defaults: fighters' detail Reduced, on-screen gamepad Automatic, Vulkan driver Automatic" ;;
    *) fail "defaults: the launcher started with '${line#*drawn; }', not reduced / auto / auto" ;;
esac
display() { app_file files/home/config/ttt2/display.ini | grep -q '^fighter_detail'; }
if wait_for 30 display; then
    app_file files/home/config/ttt2/display.ini > "$out/display.ini"
    detail=$(sed -n 's/^fighter_detail *= *\([a-z]*\).*/\1/p' "$out/display.ini")
    if [ "$detail" = reduced ]; then ok "display.ini (the first graphics settings): fighter_detail = reduced"; else fail "display.ini: fighter_detail = $detail"; fi
else
    fail "the launcher wrote no display.ini with fighter_detail after the GPU check"
fi
if app_file files/home/config/ttt2/game.ini | grep -q '^touch_gamepad'; then
    fail "game.ini has a touch_gamepad line on a first start"
fi

# No crash of the app's.
adb logcat -d > "$out/logcat.txt" 2>&1 || true
adb logcat -d -b crash > "$out/crash.txt" 2>&1 || true
if grep -q "$package" "$out/crash.txt"; then fail "logcat's crash buffer names the app (crash.txt)"; else ok "no crash"; fi
app_file cache/ttt2/launcher.log > "$out/launcher.log" || true
adb shell am force-stop "$package" || true

if [ "$failed" != 0 ]; then
    echo "smoke test FAILED (what it saw: $out)"
    exit 1
fi
echo "smoke test passed (what it saw: $out)"
