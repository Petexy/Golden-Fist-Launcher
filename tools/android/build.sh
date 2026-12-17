#!/bin/bash
# The game for Android, for one ABI: a plain executable that `adb shell` runs, and the same game as the app loads it
# (libttt2.so; the app itself: tools/android/apk.sh). First the libraries it needs, from pinned sources each checked
# by its SHA-256, then the runtime and, when given, the code cafe-recomp generated from the player's own game.
# Nothing of the game is in this repository: the generated code is made on the PC from the player's .wua (a host
# build's wua_extract and recomp/cafe-recomp, see --help).
#
# usage: tools/android/build.sh ABI DEPS BUILD [GENERATED]
#   ABI        x86_64 (the emulator) or arm64-v8a (devices)
#   DEPS       folder for the downloads and the libraries built for each ABI (outside the repository)
#   BUILD      the CMake build folder of this ABI: always the app's helpers BUILD/libttt2check.so (the GPU check),
#              libttt2spawn.so (the build's start), on arm64-v8a libttt2driver.so (Turnip through libadrenotools)
#              and libadrenotools' hooks (libmain_hook.so, libhook_impl.so, libfile_redirect_hook.so,
#              libgsl_alloc_hook.so)
#   GENERATED  cafe-recomp's output folder: the game program BUILD/ttt2 and the app's game BUILD/libttt2.so (and
#              BUILD/ttt2-stripped, BUILD/libttt2-stripped.so without debug information) are built from it;
#              without it only the runtime is
# Environment: ANDROID_NDK_HOME (default: $ANDROID_HOME/ndk/30.0.16248370), JOBS (default: the processors),
# KIT=1: also the kit with which the device builds the game itself (BUILD/launcher/kit and
# BUILD/launcher/kit-tools: launcher/builder/android_kit.cmake; tools/android/sysroot.sh completes it).
# LAUNCHER=1: also the launcher as the app loads it (BUILD/libttt2launcher.so: launcher/app/android.cmake) and the
# fighters' importer it starts (BUILD/libttt2-fighters.so: launcher/fighters).
# TESTS=1 (with LAUNCHER=1): also the tests (the PC's tests/ and the launcher's), built for this ABI; ctest runs them
# on the device or emulator that ANDROID_SERIAL names, each through tools/android/test_on_device.sh. All but those
# tools/android/tests-excluded.txt names (each with why it cannot run there):
#   tools/android/run_tests.sh BUILD emulator-5554
set -euo pipefail

if [ $# -lt 3 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    cat <<'EOF'
First, once per checkout, the pinned sources every build of this repository needs (third_party/):
  python3 tools/setup_deps.py
The generated code, from the player's .wua, with a Linux build of this repository (cmake -B build-host; ninja):
  build-host/wua_extract extract-analysis GAME.wua work/
  build-host/recomp/cafe-recomp work/*/code/Tekken.rpx GENERATED
Running it headless on a device or the emulator (x86_64: start the emulator with -qemu -cpu host, whose
processor has x86-64-v3; its data partition needs room for the .wua). Name the device in every adb command
(SERIAL from `adb devices -l`; the emulator's is emulator-PORT): with two attached, a bare adb stops, and with
one it may be the wrong one.
  adb -s SERIAL push GAME.wua BUILD/ttt2-stripped /data/local/tmp/
  adb -s SERIAL shell 'cd /data/local/tmp && mkdir -p home && HOME=$PWD/home XDG_CONFIG_HOME=$PWD/home/config \
      XDG_DATA_HOME=$PWD/home/data XDG_CACHE_HOME=$PWD/home/cache TTT2_GPU=null SDL_AUDIO_DRIVER=dummy \
      ./ttt2-stripped GAME.wua'
EOF
    exit 2
fi
abi=$1
repo=$(cd "$(dirname "$0")/../.." && pwd)
# (Checked first: the libraries below take minutes, and CMake would stop on these only after them.)
if [ ! -f "$repo/third_party/ZArchive/CMakeLists.txt" ] || [ ! -f "$repo/third_party/addrlib/src/addrinterface.cpp" ]; then
    echo "error: $repo/third_party/ lacks ZArchive or addrlib: run \`python3 tools/setup_deps.py\` there first" >&2
    exit 1
fi
if [ "${TESTS:-0}" = 1 ] && [ "${LAUNCHER:-0}" != 1 ]; then
    echo "error: TESTS=1 needs LAUNCHER=1 (the tests link the launcher's libraries)" >&2
    exit 1
fi
deps=$(mkdir -p "$2" && cd "$2" && pwd)
build=$(mkdir -p "$3" && cd "$3" && pwd)
generated=${4:+$(cd "$4" && pwd)}

ndk_version=30.0.16248370
ndk=${ANDROID_NDK_HOME:-${ANDROID_HOME:-}/ndk/$ndk_version}
[ -f "$ndk/build/cmake/android.toolchain.cmake" ] || { echo "no NDK at '$ndk' (set ANDROID_NDK_HOME)" >&2; exit 1; }
# Android 13: the port's lowest (Vulkan 1.3 on new devices, backtrace() in the C library).
api=33
# Phones' ARM64 processors cannot order memory as x86-64 does (Apple's can, under Asahi Linux): the generated code
# keeps x86-64's order itself (TTT2_ORDERED_MEMORY, runtime/src/host/memory_order.h).
ordered=OFF
case $abi in
    x86_64) openssl_target=android-x86_64 ;;
    arm64-v8a) openssl_target=android-arm64 ordered=ON ;;
    *) echo "unknown ABI '$abi' (x86_64 or arm64-v8a)" >&2; exit 1 ;;
esac
jobs=${JOBS:-$(nproc)}
toolchain=$ndk/toolchains/llvm/prebuilt/linux-x86_64
prefix=$deps/$abi/prefix
mkdir -p "$deps/download" "$deps/source" "$deps/$abi/build" "$prefix"

# name, version, URL, SHA-256 (the upstream release archives)
sources=(
    "zstd 1.5.7 https://github.com/facebook/zstd/archive/refs/tags/v1.5.7.tar.gz 37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3"
    "openssl 3.5.10 https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz 809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03"
    "SDL3 3.4.18 https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz 9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3"
    # (ARM64: Turnip for the app on Adreno GPUs, BSD-2-Clause; commits, as these have no releases.)
    "adrenotools 8fae8ce254df https://github.com/bylaws/libadrenotools/archive/8fae8ce254dfc1344527e05301e43f37dea2df80.tar.gz ceffce971676d4cfdf348a082df06fc92a1dca6d95bea892a480d63f200961cb"
    "linkernsbypass aa3975893d83 https://github.com/bylaws/liblinkernsbypass/archive/aa3975893d83ef1bc84c321ec60c65fbf1287887.tar.gz da1128c8aa771c4d24766b53a47822d0717baa5c536ca8491220402942b80638"
)

# fetch NAME: its source folder, downloaded and unpacked once, into $fetched. Called directly (never inside $(...),
# where a failure would not stop this script): any failure stops it here, saying what to do.
fetch() {
    local entry name version url sha folder archive got
    for entry in "${sources[@]}"; do
        read -r name version url sha <<<"$entry"
        [ "$name" = "$1" ] || continue
        folder=$deps/source/$name-$version
        if [ ! -f "$folder/.unpacked" ]; then
            archive=$deps/download/$name-$version.tar.gz
            if [ ! -f "$archive" ] || ! echo "$sha  $archive" | sha256sum -c --status; then
                echo "== downloading $name $version" >&2
                rm -f "$archive.part"
                if ! curl -fL --retry 3 -o "$archive.part" "$url" >&2; then
                    rm -f "$archive.part"
                    echo "error: downloading $name $version failed ($url): check the network, then run this again" >&2
                    exit 1
                fi
                got=$(sha256sum "$archive.part" | cut -d' ' -f1)
                if [ "$got" != "$sha" ]; then
                    mv -f "$archive.part" "$archive.wrong"
                    echo "error: the download of $name $version ($url) is not the pinned one:" >&2
                    echo "  its SHA-256 is $got, the pin is $sha" >&2
                    echo "  (kept as $archive.wrong, not used; nothing was built from it)" >&2
                    exit 1
                fi
                mv "$archive.part" "$archive"
            fi
            rm -rf "$folder" && mkdir -p "$folder"
            tar -xf "$archive" -C "$folder" --strip-components=1 ||
                { echo "error: unpacking $archive failed" >&2; exit 1; }
            touch "$folder/.unpacked"
        fi
        fetched=$folder
        return 0
    done
    echo "error: no source '$1' in this script" >&2
    exit 1
}

cmake_android=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$abi"
               -DANDROID_PLATFORM=android-$api -DCMAKE_BUILD_TYPE=Release)

# zstd (ZArchive reads the .wua with it): static.
if [ ! -f "$prefix/lib/libzstd.a" ]; then
    echo "== zstd for $abi" >&2
    fetch zstd
    cmake -S "$fetched/build/cmake" -B "$deps/$abi/build/zstd" "${cmake_android[@]}" \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF -DZSTD_BUILD_SHARED=OFF \
        -DZSTD_BUILD_STATIC=ON >/dev/null
    cmake --build "$deps/$abi/build/zstd" -j "$jobs"
    cmake --install "$deps/$abi/build/zstd" >/dev/null
fi

# OpenSSL's libcrypto (hashes): static, no programs.
if [ ! -f "$prefix/lib/libcrypto.a" ]; then
    echo "== OpenSSL for $abi" >&2
    fetch openssl
    openssl_source=$fetched
    rm -rf "$deps/$abi/build/openssl" && mkdir -p "$deps/$abi/build/openssl"
    (
        cd "$deps/$abi/build/openssl"
        export ANDROID_NDK_ROOT=$ndk PATH=$toolchain/bin:$PATH
        "$openssl_source/Configure" "$openssl_target" -D__ANDROID_API__=$api --prefix="$prefix" --libdir=lib \
            no-shared no-tests no-apps no-docs no-module >/dev/null
        make -j "$jobs" build_libs >/dev/null
        make install_dev >/dev/null
    )
fi

# SDL 3: static (the program is linked whole; an APK will load it as its own library later).
if [ ! -f "$prefix/lib/libSDL3.a" ]; then
    echo "== SDL 3 for $abi" >&2
    fetch SDL3
    cmake -S "$fetched" -B "$deps/$abi/build/SDL3" "${cmake_android[@]}" -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF >/dev/null
    cmake --build "$deps/$abi/build/SDL3" -j "$jobs"
    cmake --install "$deps/$abi/build/SDL3" >/dev/null
fi

# shaderc (GLSL to SPIR-V at run time) from the NDK's own sources, with the NDK's ndk-build: a copy, so that nothing
# is written into the NDK.
if [ ! -f "$prefix/lib/libshaderc_combined.a" ]; then
    echo "== shaderc (the NDK's) for $abi" >&2
    shaderc=$deps/source/shaderc-ndk-$ndk_version
    if [ ! -f "$shaderc/.copied" ]; then
        rm -rf "$shaderc" && cp -a "$ndk/sources/third_party/shaderc" "$shaderc" && touch "$shaderc/.copied"
    fi
    out=$deps/$abi/build/shaderc
    "$ndk/ndk-build" -C "$shaderc" NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=Android.mk APP_STL=c++_static \
        APP_ABI="$abi" APP_PLATFORM=android-$api NDK_OUT="$out/obj" NDK_LIBS_OUT="$out/libs" -j "$jobs" \
        libshaderc_combined >/dev/null
    mkdir -p "$prefix/include/shaderc" "$prefix/lib"
    cp "$shaderc"/libshaderc/include/shaderc/*.h "$prefix/include/shaderc/"
    cp "$out/libs/c++_static/$abi/libshaderc.a" "$prefix/lib/libshaderc_combined.a"
fi

# libadrenotools with its submodule liblinkernsbypass in place (the app's Turnip on Adreno GPUs: ARM64 only).
adrenotools=
if [ "$abi" = arm64-v8a ]; then
    fetch linkernsbypass
    linkernsbypass=$fetched
    fetch adrenotools
    adrenotools=$fetched
    if [ ! -f "$adrenotools/lib/linkernsbypass/CMakeLists.txt" ]; then
        rm -rf "$adrenotools/lib/linkernsbypass" && cp -a "$linkernsbypass" "$adrenotools/lib/linkernsbypass"
    fi
fi

# The runtime (and the game program when GENERATED is given). zlib and Vulkan are the NDK's.
echo "== the runtime${generated:+ and the game program} for $abi" >&2
tests=(-DTTT2_ANDROID_TESTS=OFF -UCMAKE_CROSSCOMPILING_EMULATOR)
[ "${TESTS:-0}" = 1 ] &&
    tests=(-DTTT2_ANDROID_TESTS=ON -DCMAKE_CROSSCOMPILING_EMULATOR="$repo/tools/android/test_on_device.sh")
# (pkg-config, which CMake's FindOpenSSL asks, must see only these libraries, never the PC's own.)
PKG_CONFIG_LIBDIR=$prefix/lib/pkgconfig PKG_CONFIG_PATH= \
cmake -S "$repo" -B "$build" "${cmake_android[@]}" -DCMAKE_FIND_ROOT_PATH="$prefix" \
    -DOPENSSL_ROOT_DIR="$prefix" -DOPENSSL_USE_STATIC_LIBS=ON -DSDL3_DIR="$prefix/lib/cmake/SDL3" \
    -DTTT2_GENERATED_DIR="$generated" -DTTT2_ORDERED_MEMORY=$ordered -DTTT2_ANDROID_KIT=${KIT:-0} \
    -DTTT2_ANDROID_LAUNCHER=${LAUNCHER:-0} -DTTT2_ADRENOTOOLS_DIR="$adrenotools" \
    "${tests[@]}" >/dev/null
if [ "${KIT:-0}" = 1 ]; then
    cmake --build "$build" -j "$jobs" --target ttt2_kit
    echo "== the kit: $build/launcher/kit and $build/launcher/kit-tools" >&2
fi
if [ "${LAUNCHER:-0}" = 1 ]; then
    cmake --build "$build" -j "$jobs" --target ttt2launcher ttt2-fighters
    "$toolchain/bin/llvm-strip" --strip-unneeded -o "$build/libttt2launcher-stripped.so" "$build/libttt2launcher.so"
    "$toolchain/bin/llvm-strip" --strip-unneeded "$build/libttt2-fighters.so"
    echo "== the launcher: $build/libttt2launcher.so (and -stripped), the fighters' importer $build/libttt2-fighters.so" >&2
fi
if [ -n "$generated" ]; then
    cmake --build "$build" -j "$jobs" --target ttt2 ttt2_app ttt2check
    # (Copies without the debug information, a sixth of the size, for adb push.)
    "$toolchain/bin/llvm-strip" --strip-debug -o "$build/ttt2-stripped" "$build/ttt2"
    "$toolchain/bin/llvm-strip" --strip-debug -o "$build/libttt2-stripped.so" "$build/libttt2.so"
    echo "== $build/ttt2, $build/libttt2.so (and the -stripped copies), $build/libttt2check.so" >&2
else
    cmake --build "$build" -j "$jobs" --target cafe_runtime ttt2check
    echo "== $build/libttt2check.so" >&2
fi
# The app's own helpers: the build's spawn, and on ARM64 the driver choice with libadrenotools' hooks.
helpers=(ttt2spawn)
[ -n "$adrenotools" ] && helpers+=(ttt2driver main_hook file_redirect_hook gsl_alloc_hook hook_impl)
cmake --build "$build" -j "$jobs" --target "${helpers[@]}"
for helper in ttt2check "${helpers[@]}"; do
    "$toolchain/bin/llvm-strip" --strip-unneeded "$build/lib$helper.so"
done
if [ "${TESTS:-0}" = 1 ]; then
    # (Everything else of the build: the tests' programs among it.)
    cmake --build "$build" -j "$jobs"
    echo "== the tests: $(ctest --test-dir "$build" -N | sed -n 's/^Total Tests: //p') (ctest --test-dir $build)" >&2
fi
