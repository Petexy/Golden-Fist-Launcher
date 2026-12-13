#!/bin/bash
# The compiler and linker that build the game program ON an Android device: clang and lld from a pinned LLVM release
# (its source checked by SHA-256), cross-built with the NDK for one ABI. Only what building the game needs: the two
# programs as ONE multi-call executable (LLVM's driver build: they share LLVM's libraries), the device's own target
# only, no plugins, no compression libraries, the C++ library linked in statically, debug information stripped.
#
# usage: tools/android/toolchain.sh ABI DEPS OUT
#   ABI   arm64-v8a (devices: AArch64 target) or x86_64 (the emulator: X86 target)
#   DEPS  folder for the download, the source and the build folders (outside the repository; ~4 GB per ABI)
#   OUT   where the result goes:
#           OUT/libclang-ld-lld.so   clang and lld in one program (an APK may run programs only from its native
#                                    library folder, under such names). Which one it is depends on argv[0]: run it
#                                    as "clang++" (argv[0]; the file is the program) for the C++ compiler; by its
#                                    own name it is lld with the GNU (ELF) flavour, which is how clang starts it
#                                    with -fuse-ld=lld --ld-path=<this file>.
#           OUT/clang/include/       clang's own headers (its "resource directory"), for -resource-dir
#           OUT/LICENSE.TXT          LLVM's license (tools/android/sysroot.sh puts it into the kit's NOTICE)
# Nothing here knows any path of the PC it was built on: the caller names the sysroot (--sysroot), the resource
# directory (-resource-dir) and the linker (--ld-path); tools/android/sysroot.sh makes the sysroot.
# Environment: ANDROID_NDK_HOME (default $ANDROID_HOME/ndk/30.0.16248370), JOBS (default: the processors),
# LINK_JOBS (links at a time, default 2: each takes ~2 GB), HOST_CC/HOST_CXX (the PC's compiler for LLVM's own
# table generators, default cc/c++).
set -euo pipefail

if [ $# -ne 3 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
abi=$1
deps=$(mkdir -p "$2" && cd "$2" && pwd)
out=$(mkdir -p "$3" && cd "$3" && pwd)

ndk_version=30.0.16248370
ndk=${ANDROID_NDK_HOME:-${ANDROID_HOME:-}/ndk/$ndk_version}
[ -f "$ndk/build/cmake/android.toolchain.cmake" ] || { echo "no NDK at '$ndk' (set ANDROID_NDK_HOME)" >&2; exit 1; }
api=33
case $abi in
    arm64-v8a) target=AArch64 triple=aarch64-linux-android$api ;;
    x86_64) target=X86 triple=x86_64-linux-android$api ;;
    *) echo "unknown ABI '$abi' (arm64-v8a or x86_64)" >&2; exit 1 ;;
esac
jobs=${JOBS:-$(nproc)}
link_jobs=${LINK_JOBS:-2}

# LLVM 21: the major version of the NDK r30's own clang (21.0.0), with whose libc++ headers and libraries the kit's
# runtime archives are built (tools/android/sysroot.sh ships those). The archive is the release's own; its SHA-256
# is the one GitHub lists for it, and its .sig verifies with the release manager's key from
# https://releases.llvm.org/release-keys.asc (checked 2026-12-13).
llvm_version=21.1.8
llvm_url=https://github.com/llvm/llvm-project/releases/download/llvmorg-$llvm_version/llvm-project-$llvm_version.src.tar.xz
llvm_sha=4633a23617fa31a3ea51242586ea7fb1da7140e426bd62fc164261fe036aa142
source=$deps/source/llvm-project-$llvm_version.src
if [ ! -f "$source/.unpacked" ]; then
    archive=$deps/download/llvm-project-$llvm_version.src.tar.xz
    mkdir -p "$deps/download" "$deps/source"
    if [ ! -f "$archive" ] || ! echo "$llvm_sha  $archive" | sha256sum -c --status; then
        echo "== downloading LLVM $llvm_version" >&2
        rm -f "$archive.part"
        if ! curl -fL --retry 3 -o "$archive.part" "$llvm_url" >&2; then
            rm -f "$archive.part"
            echo "error: downloading LLVM $llvm_version failed ($llvm_url): check the network, then run this again" >&2
            exit 1
        fi
        got=$(sha256sum "$archive.part" | cut -d' ' -f1)
        if [ "$got" != "$llvm_sha" ]; then
            mv -f "$archive.part" "$archive.wrong"
            echo "error: the download of LLVM $llvm_version is not the pinned one: its SHA-256 is $got," >&2
            echo "  the pin is $llvm_sha (kept as $archive.wrong, not used)" >&2
            exit 1
        fi
        mv "$archive.part" "$archive"
    fi
    rm -rf "$source"
    tar -xf "$archive" -C "$deps/source" || { echo "error: unpacking $archive failed" >&2; exit 1; }
    touch "$source/.unpacked"
fi

# LLVM's table generators run on the PC while LLVM is built: once, for every ABI.
host=$deps/llvm-host
if [ ! -x "$host/bin/clang-tblgen" ] || [ ! -x "$host/bin/llvm-tblgen" ] || [ ! -x "$host/bin/llvm-min-tblgen" ]; then
    echo "== LLVM's table generators for the PC" >&2
    cmake -S "$source/llvm" -B "$host" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER="${HOST_CC:-cc}" -DCMAKE_CXX_COMPILER="${HOST_CXX:-c++}" \
        -DLLVM_ENABLE_PROJECTS=clang -DLLVM_TARGETS_TO_BUILD="AArch64;X86" -DLLVM_INCLUDE_TESTS=OFF \
        -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF \
        -DLLVM_ENABLE_LIBXML2=OFF >/dev/null
    cmake --build "$host" -j "$jobs" --target llvm-tblgen llvm-min-tblgen clang-tblgen
fi

# clang and lld for the device. LLVM_DISTRIBUTION_COMPONENTS names what goes into the multi-call program (the
# other tools stay separate programs, never built: only the targets below are).
build=$deps/llvm-$abi
echo "== clang and lld for $abi" >&2
cmake -S "$source/llvm" -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$abi" \
    -DANDROID_PLATFORM=android-$api -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
    -DLLVM_NATIVE_TOOL_DIR="$host/bin" -DLLVM_HOST_TRIPLE="$triple" -DLLVM_DEFAULT_TARGET_TRIPLE="$triple" \
    -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD="$target" \
    -DLLVM_TOOL_LLVM_DRIVER_BUILD=ON -DLLVM_DISTRIBUTION_COMPONENTS="clang;lld;llvm-driver" \
    -DLLVM_PARALLEL_LINK_JOBS="$link_jobs" \
    -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_LIBEDIT=OFF \
    -DLLVM_ENABLE_LIBPFM=OFF -DLLVM_ENABLE_CURL=OFF -DLLVM_ENABLE_HTTPLIB=OFF -DLLVM_ENABLE_PLUGINS=OFF \
    -DLLVM_ENABLE_BINDINGS=OFF -DLLVM_ENABLE_ASSERTIONS=OFF \
    -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_DOCS=OFF \
    -DLLVM_BUILD_UTILS=OFF -DCLANG_PLUGIN_SUPPORT=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF \
    -DCLANG_ENABLE_OBJC_REWRITER=OFF -DCLANG_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_DOCS=OFF >/dev/null
cmake --build "$build" -j "$jobs" --target llvm-driver clang-resource-headers

# The result: stripped, under the name an APK may hold it by.
rm -rf "$out/clang"
mkdir -p "$out/clang"
"$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-all -o "$out/libclang-ld-lld.so" "$build/bin/llvm"
cp -a "$build/lib/clang/${llvm_version%%.*}/include" "$out/clang/include"
cp "$source/llvm/LICENSE.TXT" "$out/LICENSE.TXT"
echo "== $out/libclang-ld-lld.so ($(du -h "$out/libclang-ld-lld.so" | cut -f1)) and $out/clang/include" >&2
