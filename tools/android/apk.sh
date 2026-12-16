#!/bin/bash
# The Android app (APK), debug-signed: the launcher (the PC's, BUILD/libttt2launcher-stripped.so), the game's
# activity (SDL 3's Java part from the pinned SDL source tools/android/build.sh fetched), the GPU check, the build of
# the game on the device (the toolchain stage's programs and kit) and, on ARM64, Turnip with libadrenotools. The game
# itself is never in it: the player builds it on the device from their own .wua.
# The Android SDK's own tools only, no Gradle: aapt2, javac (the JDK's, against the platform's android.jar), d8,
# zipalign, apksigner; the entries in a fixed order with fixed times, so the same inputs make the same unsigned APK.
#
# usage: tools/android/apk.sh DEPS OUT ABI=BUILD[,STAGE]...
#   DEPS       tools/android/build.sh's DEPS folder (SDL 3's source in it, and libadrenotools' for the NOTICE)
#   OUT        folder for the APK (OUT/golden-fist-launcher-debug.apk), its intermediate files and the debug key
#              (OUT/debug.keystore, made once; never in the repository)
#   ABI=BUILD  an ABI (x86_64, arm64-v8a) and its build.sh BUILD folder (made with LAUNCHER=1), once or more
#   STAGE      the ABI's toolchain stage (STAGE/tools: libttt2-build.so, libcafe-recomp.so, libclang-ld-lld.so;
#              STAGE/kit: the kit; tools/android/toolchain.sh + sysroot.sh): without it the app cannot build the game
# Environment: ANDROID_HOME (the SDK, with build-tools 37.0.0 and platforms/android-37.0), JAVA_HOME (a JDK with
# javac and keytool, 17 or newer); TURNIP: tools/android/turnip.sh's WORK folder (arm64-v8a: Turnip in the app).
# APK_KEYSTORE, APK_KEYSTORE_PASS_FILE and APK_KEY_ALIAS, all three: signed with that key instead (the app's own,
# an existing keystore; the password read from the file, never on a command line: tools/android/sign_apk.sh); unset,
# with OUT/debug.keystore. APK_DEBUGGABLE=0: not debuggable (default 1, as every hand-over so far: `adb shell
# run-as` reads the app's files, tools/android/smoke_apk.sh too).
set -euo pipefail

if [ $# -lt 3 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
repo=$(cd "$(dirname "$0")/../.." && pwd)
deps=$(cd "$1" && pwd)
out=$(mkdir -p "$2" && cd "$2" && pwd)
shift 2

build_tools_version=37.0.0
platform=android-37.0
min_sdk=33
target_sdk=35
sdk=${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}
tools=$sdk/build-tools/$build_tools_version
android_jar=$sdk/platforms/$platform/android.jar
for f in "$tools/aapt2" "$tools/d8" "$tools/zipalign" "$tools/apksigner" "$tools/core-lambda-stubs.jar" "$android_jar"; do
    [ -e "$f" ] || { echo "error: $f is missing (SDK build-tools $build_tools_version, platform $platform)" >&2; exit 1; }
done
java_home=${JAVA_HOME:?set JAVA_HOME to a JDK}
export JAVA_HOME=$java_home PATH=$java_home/bin:$PATH
# SDL's version: build.sh's pin (its native part is in each BUILD's libttt2.so: the two must match).
sdl_version=$(sed -n 's/^ *"SDL3 \([0-9.]*\) .*/\1/p' "$repo/tools/android/build.sh")
sdl=$deps/source/SDL3-$sdl_version
[ -f "$sdl/.unpacked" ] || { echo "error: no SDL $sdl_version source in $deps (run tools/android/build.sh first)" >&2; exit 1; }

version=$(sed -n 's/^set(TTT2_LAUNCHER_VERSION \([0-9.]*\))$/\1/p' "$repo/launcher/builder/CMakeLists.txt")
commit=$(git -C "$repo" rev-parse --short=10 HEAD 2>/dev/null || echo unknown)
version_code=$(git -C "$repo" rev-list --count HEAD 2>/dev/null || echo 1)
case ${APK_DEBUGGABLE:-1} in
    1) debuggable=(--debug-mode) ;;
    0) debuggable=() ;;
    *) echo "error: APK_DEBUGGABLE is 1 or 0, not '$APK_DEBUGGABLE'" >&2; exit 1 ;;
esac
own_key=0
if [ -n "${APK_KEYSTORE:-}${APK_KEYSTORE_PASS_FILE:-}${APK_KEY_ALIAS:-}" ]; then
    [ -n "${APK_KEYSTORE:-}" ] && [ -n "${APK_KEYSTORE_PASS_FILE:-}" ] && [ -n "${APK_KEY_ALIAS:-}" ] ||
        { echo "error: APK_KEYSTORE, APK_KEYSTORE_PASS_FILE and APK_KEY_ALIAS go together" >&2; exit 1; }
    [ -f "$APK_KEYSTORE" ] && [ -f "$APK_KEYSTORE_PASS_FILE" ] ||
        { echo "error: no file $APK_KEYSTORE (APK_KEYSTORE) or $APK_KEYSTORE_PASS_FILE (APK_KEYSTORE_PASS_FILE)" >&2; exit 1; }
    own_key=1
fi

work=$out/work
rm -rf "$work" && mkdir -p "$work/res" "$work/gen" "$work/classes" "$work/dex"

# Resources: the repository's, and the icon drawn from the launcher's own SVG at each density (without
# rsvg-convert, a plain square of the launcher's red: the app still builds).
cp -r "$repo/android/res/." "$work/res/"
icon_svg=$repo/launcher/app/io.github.petexy.TekkenTag2UltimateEdition.svg
for entry in mdpi:48 hdpi:72 xhdpi:96 xxhdpi:144 xxxhdpi:192; do
    density=${entry%%:*} size=${entry##*:}
    mkdir -p "$work/res/mipmap-$density"
    if command -v rsvg-convert >/dev/null; then
        rsvg-convert -w "$size" -h "$size" -o "$work/res/mipmap-$density/ic_launcher.png" "$icon_svg"
    else
        python3 - "$work/res/mipmap-$density/ic_launcher.png" "$size" <<'EOF'
import struct, sys, zlib
path, n = sys.argv[1], int(sys.argv[2])
rows = b"".join(b"\0" + bytes((0xB0, 0x12, 0x2B)) * n for _ in range(n))
chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 2, 0, 0, 0))
                       + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
EOF
    fi
done

echo "== resources and manifest" >&2
"$tools/aapt2" compile --dir "$work/res" -o "$work/resources.zip"
"$tools/aapt2" link -I "$android_jar" --manifest "$repo/android/AndroidManifest.xml" \
    --min-sdk-version $min_sdk --target-sdk-version $target_sdk \
    --version-code "$version_code" --version-name "$version ($commit)" ${debuggable[@]+"${debuggable[@]}"} \
    --java "$work/gen" -o "$work/base.apk" "$work/resources.zip"

echo "== Java (the app's and SDL $sdl_version's)" >&2
find "$repo/android/java" "$sdl/android-project/app/src/main/java" "$work/gen" -name '*.java' | sort > "$work/sources.txt"
# Java 8 classes against Android's own API (android.jar as the boot class path): nothing of the JDK's is used.
# (The build-tools' core-lambda-stubs.jar: what javac needs for lambdas, which d8 then turns into classes.)
javac -source 8 -target 8 -bootclasspath "$android_jar:$tools/core-lambda-stubs.jar" -Xlint:-options -encoding UTF-8 -nowarn \
    -d "$work/classes" @"$work/sources.txt"
find "$work/classes" -name '*.class' | sort > "$work/classes.txt"
"$tools/d8" --release --min-api $min_sdk --lib "$android_jar" --output "$work/dex" @"$work/classes.txt"

echo "== the APK" >&2
entries=()
notice=$work/NOTICE.txt
{
    echo "Golden Fist Launcher $version ($commit): the licences of what this app holds."
    echo; echo "== The Golden Fist Launcher (MIT)"; cat "$repo/LICENSE"
} > "$notice"
add_notice() { # TITLE FILE
    [ -f "$2" ] || { echo "error: no licence file $2 for $1" >&2; exit 1; }
    { echo; echo "== $1"; cat "$2"; } >> "$notice"
}
kit_noticed=
for pair in "$@"; do
    abi=${pair%%=*} rest=${pair#*=}
    build=${rest%%,*} stage=
    [ "$rest" != "$build" ] && stage=${rest#*,}
    case $abi in x86_64|arm64-v8a) ;; *) echo "error: unknown ABI '$abi'" >&2; exit 1 ;; esac
    for lib in libttt2launcher-stripped.so libttt2-fighters.so libttt2check.so libttt2spawn.so; do
        [ -f "$build/$lib" ] || { echo "error: no $build/$lib (LAUNCHER=1 tools/android/build.sh $abi)" >&2; exit 1; }
    done
    entries+=("lib/$abi/libttt2launcher.so=$build/libttt2launcher-stripped.so"
              "lib/$abi/libttt2-fighters.so=$build/libttt2-fighters.so"
              "lib/$abi/libttt2check.so=$build/libttt2check.so" "lib/$abi/libttt2spawn.so=$build/libttt2spawn.so")
    if [ "$abi" = arm64-v8a ] && [ -n "${TURNIP:-}" ]; then
        for lib in libttt2driver.so libmain_hook.so libhook_impl.so libfile_redirect_hook.so libgsl_alloc_hook.so; do
            [ -f "$build/$lib" ] || { echo "error: no $build/$lib (tools/android/build.sh arm64-v8a)" >&2; exit 1; }
            entries+=("lib/$abi/$lib=$build/$lib")
        done
        entries+=("lib/$abi/libvulkan_freedreno.so=$TURNIP/libvulkan_freedreno.so")
        mesa=$(ls -d "$TURNIP"/source/mesa-* | head -1)
        add_notice "Mesa's Turnip, libvulkan_freedreno.so ($(basename "$mesa"); MIT and others: its docs/license.rst)" \
            "$mesa/docs/license.rst"
        add_notice "libadrenotools (BSD-2-Clause)" "$(ls -d "$deps"/source/adrenotools-* | head -1)/LICENSE"
        add_notice "liblinkernsbypass (BSD-2-Clause)" "$(ls -d "$deps"/source/linkernsbypass-* | head -1)/LICENSE"
    fi
    if [ -n "$stage" ]; then
        for tool in libttt2-build.so libcafe-recomp.so libclang-ld-lld.so; do
            [ -f "$stage/tools/$tool" ] || { echo "error: no $stage/tools/$tool" >&2; exit 1; }
            entries+=("lib/$abi/$tool=$stage/tools/$tool")
        done
        kit_version=$(tr -d '\n' < "$stage/kit/VERSION")
        echo "== the kit for $abi: $kit_version" >&2
        (cd "$stage/kit" && find . -type f | LC_ALL=C sort | sed 's|^\./||') > "$work/kit-$abi.list"
        python3 -c '
import sys, zipfile
root, names, target = sys.argv[1:]
with zipfile.ZipFile(target, "w") as z:
    for name in open(names).read().split("\n"):
        if name:
            info = zipfile.ZipInfo(name, date_time=(1981, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, open(root + "/" + name, "rb").read(), compresslevel=9)
' "$stage/kit" "$work/kit-$abi.list" "$work/kit-$abi.zip"
        printf '%s\n' "$kit_version" > "$work/kit-$abi.version"
        entries+=("assets/kit/$abi.zip=$work/kit-$abi.zip" "assets/kit/$abi.version=$work/kit-$abi.version")
        if [ -z "$kit_noticed" ]; then
            add_notice "The build kit and its toolchain (LLVM's clang and lld, the libraries the game is linked with)" \
                "$stage/kit/NOTICE"
            kit_noticed=1
        fi
    fi
done
entries+=("assets/NOTICE.txt=$notice")
# Every entry in name order with one fixed time, compressed (the libraries are unpacked at installation:
# extractNativeLibs); the kit's zip stored as it is.
python3 - "$work/base.apk" "$work/unaligned.apk" "classes.dex=$work/dex/classes.dex" "${entries[@]}" <<'EOF'
import sys, zipfile
base, target, extra = sys.argv[1], sys.argv[2], sys.argv[3:]
entries = {}
with zipfile.ZipFile(base) as z:
    for info in z.infolist():
        entries[info.filename] = (z.read(info), info.compress_type)
for pair in extra:
    name, path = pair.split("=", 1)
    entries[name] = (open(path, "rb").read(), zipfile.ZIP_STORED if name.endswith(".zip") else zipfile.ZIP_DEFLATED)
with zipfile.ZipFile(target, "w") as z:
    for name in sorted(entries):
        data, kind = entries[name]
        info = zipfile.ZipInfo(name, date_time=(1981, 1, 1, 0, 0, 0))
        info.compress_type = kind
        info.external_attr = 0o644 << 16
        z.writestr(info, data, compresslevel=9 if kind == zipfile.ZIP_DEFLATED else None)
EOF
"$tools/zipalign" -P 16 -f 4 "$work/unaligned.apk" "$work/aligned.apk"

apk=$out/golden-fist-launcher-debug.apk
if [ "$own_key" = 1 ]; then
    "$repo/tools/android/sign_apk.sh" "$work/aligned.apk" "$apk"
else
    key=$out/debug.keystore
    if [ ! -f "$key" ]; then
        keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias debug -keyalg RSA -keysize 2048 \
            -validity 10000 -dname "CN=Golden Fist Launcher debug" >/dev/null 2>&1
    fi
    # (apksigner's JDK warns about its own native code at length: those lines only are left out.)
    apksigner() { "$tools/apksigner" "$@" 2> >(grep -v '^WARNING: \|^$' >&2); }
    apksigner sign --ks "$key" --ks-pass pass:android --key-pass pass:android --ks-key-alias debug \
        --v1-signing-enabled false --out "$apk" "$work/aligned.apk"
    apksigner verify "$apk"
fi
"$tools/zipalign" -c -P 16 4 "$apk"
echo "== $apk ($version, $commit; $(sha256sum "$work/unaligned.apk" | cut -c1-16) unsigned)" >&2
