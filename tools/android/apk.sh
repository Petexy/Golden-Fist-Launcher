#!/bin/bash
# The Android app (APK), debug-signed: the launcher, the game's activity (SDL 3's Java part from the pinned SDL
# source tools/android/build.sh fetched) and the GPU check (BUILD/libttt2check.so of each ABI). The game itself is
# never in it: the player builds it from their own .wua (BUILD/libttt2.so for now, imported in the launcher).
# The Android SDK's own tools only, no Gradle: aapt2, javac (the JDK's, against the platform's android.jar), d8,
# zipalign, apksigner; the entries in a fixed order with fixed times, so the same inputs make the same unsigned APK.
#
# usage: tools/android/apk.sh DEPS OUT ABI=BUILD...
#   DEPS       tools/android/build.sh's DEPS folder (SDL 3's source in it)
#   OUT        folder for the APK (OUT/golden-fist-launcher-debug.apk), its intermediate files and the debug key
#              (OUT/debug.keystore, made once; never in the repository)
#   ABI=BUILD  an ABI (x86_64, arm64-v8a) and its build.sh BUILD folder, once or more
# Environment: ANDROID_HOME (the SDK, with build-tools 37.0.0 and platforms/android-37.0), JAVA_HOME (a JDK with
# javac and keytool, 17 or newer).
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
    --version-code "$version_code" --version-name "$version ($commit)" --debug-mode \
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
libs=()
for pair in "$@"; do
    abi=${pair%%=*} build=${pair#*=}
    case $abi in x86_64|arm64-v8a) ;; *) echo "error: unknown ABI '$abi'" >&2; exit 1 ;; esac
    [ -f "$build/libttt2check.so" ] || { echo "error: no $build/libttt2check.so (tools/android/build.sh $abi)" >&2; exit 1; }
    libs+=("lib/$abi/libttt2check.so=$build/libttt2check.so")
done
# Every entry in name order with one fixed time; the libraries stored (loaded from the APK in place, page-aligned
# by zipalign), the rest compressed.
python3 - "$work/base.apk" "$work/unaligned.apk" "classes.dex=$work/dex/classes.dex" "${libs[@]}" <<'EOF'
import sys, zipfile
base, target, extra = sys.argv[1], sys.argv[2], sys.argv[3:]
entries = {}
with zipfile.ZipFile(base) as z:
    for info in z.infolist():
        entries[info.filename] = (z.read(info), info.compress_type)
for pair in extra:
    name, path = pair.split("=", 1)
    entries[name] = (open(path, "rb").read(), zipfile.ZIP_STORED if name.endswith(".so") else zipfile.ZIP_DEFLATED)
with zipfile.ZipFile(target, "w") as z:
    for name in sorted(entries):
        data, kind = entries[name]
        info = zipfile.ZipInfo(name, date_time=(1981, 1, 1, 0, 0, 0))
        info.compress_type = kind
        info.external_attr = 0o644 << 16
        z.writestr(info, data, compresslevel=9 if kind == zipfile.ZIP_DEFLATED else None)
EOF
"$tools/zipalign" -P 16 -f 4 "$work/unaligned.apk" "$work/aligned.apk"

key=$out/debug.keystore
if [ ! -f "$key" ]; then
    keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias debug -keyalg RSA -keysize 2048 \
        -validity 10000 -dname "CN=Golden Fist Launcher debug" >/dev/null 2>&1
fi
apk=$out/golden-fist-launcher-debug.apk
# (apksigner's JDK warns about its own native code at length: those lines only are left out.)
apksigner() { "$tools/apksigner" "$@" 2> >(grep -v '^WARNING: \|^$' >&2); }
apksigner sign --ks "$key" --ks-pass pass:android --key-pass pass:android --ks-key-alias debug \
    --v1-signing-enabled false --out "$apk" "$work/aligned.apk"
apksigner verify "$apk"
"$tools/zipalign" -c -P 16 4 "$apk"
echo "== $apk ($version, $commit; $(sha256sum "$work/unaligned.apk" | cut -c1-16) unsigned)" >&2
