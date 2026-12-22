#!/bin/bash
# Completes the Android kit (tools/android/build.sh with KIT=1 makes BUILD/launcher/kit) with what the device's
# compiler and linker need to build the game program there, and nothing more:
#   KIT/sysroot/  bionic's headers, start files (crt*.o) and library stubs, and LLVM's C++ library (libc++'s headers,
#                 libc++_static.a, libc++abi.a): the NDK's own, which the kit's runtime archives were compiled against
#   KIT/clang/    the compiler's own headers (from tools/android/toolchain.sh's clang: they belong to the compiler)
#                 and runtime (compiler-rt's builtins, libunwind: the NDK's, as for every NDK program)
#   KIT/NOTICE    where each piece of the kit comes from (these and the game's libraries in KIT/lib), its license,
#                 and the license texts
# The headers are those that compiling the generated code (it includes only cafe/generated.h and cafe/ppc_ops.h)
# and ttt2-build's probe opens, with the kit's own compile lines (kit.ini, each memory order): the compiler lists them.
# The libraries are those kit.ini's link lines name (-l...), the C library and the C++ library.
#
# usage: tools/android/sysroot.sh ABI KIT TOOLCHAIN DEPS
#   ABI        arm64-v8a or x86_64, as the kit's
#   KIT        the kit (BUILD/launcher/kit)
#   TOOLCHAIN  tools/android/toolchain.sh's OUT for this ABI (its clang/include)
#   DEPS       folder for the license texts it downloads (pinned, each checked by its SHA-256), e.g. toolchain.sh's
# Environment: ANDROID_NDK_HOME (default: $ANDROID_HOME/ndk/30.0.16248370).
set -euo pipefail

if [ $# -ne 4 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
abi=$1
kit=$(cd "$2" && pwd)
toolchain=$(cd "$3" && pwd)
deps=$(mkdir -p "$4" && cd "$4" && pwd)
repo=$(cd "$(dirname "$0")/../.." && pwd)
ndk_version=30.0.16248370
ndk=${ANDROID_NDK_HOME:-${ANDROID_HOME:-}/ndk/$ndk_version}
prebuilt=$ndk/toolchains/llvm/prebuilt/linux-x86_64
[ -x "$prebuilt/bin/clang++" ] || { echo "no NDK at '$ndk' (set ANDROID_NDK_HOME)" >&2; exit 1; }
case $abi in
    arm64-v8a) triple=aarch64-linux-android arch=aarch64 ;;
    x86_64) triple=x86_64-linux-android arch=x86_64 ;;
    *) echo "unknown ABI '$abi' (arm64-v8a or x86_64)" >&2; exit 1 ;;
esac
api=33
[ -f "$kit/kit.ini" ] && [ -d "$kit/include/cafe" ] || { echo "error: $kit is no kit (no kit.ini or include/cafe)" >&2; exit 1; }
[ -d "$toolchain/clang/include" ] && [ -f "$toolchain/LICENSE.TXT" ] ||
    { echo "error: $toolchain has no clang/include or LICENSE.TXT (tools/android/toolchain.sh)" >&2; exit 1; }
sysroot=$prebuilt/sysroot
resource=$("$prebuilt/bin/clang++" -print-resource-dir)

# kit.ini's value of KEY, ${KIT} standing for the NDK's sysroot and resource directory.
ini() {
    sed -n "s/^$1 = //p" "$kit/kit.ini" | sed "s|\${KIT}/sysroot|$sysroot|g; s|\${KIT}/clang|$resource|g; s|\${KIT}|$kit|g"
}
compile=$(ini compile)
[ -n "$compile" ] || { echo "error: $kit/kit.ini has no compile line" >&2; exit 1; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
{
    for header in "$kit"/include/cafe/*.h; do echo "#include \"cafe/$(basename "$header")\""; done
    echo '#include <cmath>'
    echo '#include <string>'
    echo '#include <thread>'
} >"$work/all.cpp"
: >"$work/headers"
for ordered in "" $(ini ordered) $(ini ordered_ldapr); do
    # shellcheck disable=SC2086 # (kit.ini's words)
    "$prebuilt/bin/clang++" $compile $ordered -M -MF "$work/deps" -o /dev/null "$work/all.cpp"
    tr ' \\' '\n\n' <"$work/deps" | grep -v '^$\|:$' >>"$work/headers"
done
sort -u -o "$work/headers" "$work/headers"

rm -rf "$kit/sysroot" "$kit/clang"
mkdir -p "$kit/sysroot" "$kit/clang/include"
copied=0
while read -r header; do
    header=$(realpath -m "$header")
    case $header in
        "$(realpath "$sysroot")"/*) relative=${header#"$(realpath "$sysroot")"/}; from=$header; to=$kit/sysroot/$relative ;;
        "$(realpath "$resource")"/include/*)
            relative=${header#"$(realpath "$resource")"/include/}
            from=$toolchain/clang/include/$relative; to=$kit/clang/include/$relative ;;
        "$kit"/include/* | "$work"/*) continue ;;
        *) echo "error: the kit's code opens $header, which is neither the NDK's nor the compiler's" >&2; exit 1 ;;
    esac
    [ -f "$from" ] || { echo "error: $from is missing (the toolchain's clang has no $relative?)" >&2; exit 1; }
    mkdir -p "$(dirname "$to")"
    cp "$from" "$to"
    copied=$((copied + 1))
done <"$work/headers"
# The compiler's own headers that those include in turn (the NDK's clang and the toolchain's are both LLVM 21, but
# may differ): by name, as long as any are added.
while :; do
    added=0
    for name in $(grep -ho '#\s*include\(_next\)\?\s*<[^>]*>' -r "$kit/clang/include" | sed 's/.*<\(.*\)>/\1/' | sort -u); do
        if [ -f "$toolchain/clang/include/$name" ] && [ ! -f "$kit/clang/include/$name" ]; then
            mkdir -p "$(dirname "$kit/clang/include/$name")"
            cp "$toolchain/clang/include/$name" "$kit/clang/include/$name"
            added=$((added + 1))
        fi
    done
    [ "$added" = 0 ] && break
    copied=$((copied + added))
done

# Libraries: the start files, the stubs of the libraries the link lines name, the C library, LLVM's C++ library
# (libc++.a is a linker script naming libc++_static.a and libc++abi.a), compiler-rt's builtins and libunwind; the
# archives without their debug information (a fifth of libc++_static.a's size; the code is the same).
lib=$kit/sysroot/usr/lib/$triple
mkdir -p "$lib/$api" "$kit/clang/lib/linux/$arch"
for file in crtbegin_dynamic.o crtend_android.o crtbegin_so.o crtend_so.o libc.so libdl.so libm.so libc++.a; do
    cp "$sysroot/usr/lib/$triple/$api/$file" "$lib/$api/"
done
# (Archives only: some .a are linker scripts, as libatomic.a.)
strip_debug() {
    if [ "$(head -c 7 "$1")" = '!<arch>' ]; then
        "$prebuilt/bin/llvm-strip" --strip-debug -o "$2/$(basename "$1")" "$1"
    else
        cp "$1" "$2/"
    fi
}
strip_debug "$sysroot/usr/lib/$triple/libc++_static.a" "$lib"
strip_debug "$sysroot/usr/lib/$triple/libc++abi.a" "$lib"
for name in $(ini link; ini flags); do
    case $name in
        -l*) name=${name#-l} ;;
        *) continue ;;
    esac
    if [ -f "$sysroot/usr/lib/$triple/$api/lib$name.so" ]; then
        cp "$sysroot/usr/lib/$triple/$api/lib$name.so" "$lib/$api/"
    elif [ -f "$resource/lib/linux/$arch/lib$name.a" ]; then
        strip_debug "$resource/lib/linux/$arch/lib$name.a" "$kit/clang/lib/linux/$arch"
    elif [ ! -f "$lib/$api/lib$name.so" ]; then
        echo "error: the kit links -l$name, which neither the NDK's sysroot nor its compiler has" >&2
        exit 1
    fi
done
strip_debug "$resource/lib/linux/libclang_rt.builtins-$arch-android.a" "$kit/clang/lib/linux"
strip_debug "$resource/lib/linux/$arch/libunwind.a" "$kit/clang/lib/linux/$arch"

# The license texts of the game's libraries the kit holds (KIT/lib) that are not in the repository's licenses/: each
# project's own file at the version tools/android/build.sh builds (OpenSSL, zstd) or the NDK's shaderc is (its
# CHANGES files name them; a newer NDK stops here until these pins follow it).
shaderc_source=$ndk/sources/third_party/shaderc
pin() { sed -n "s/^ *\"$1 \([0-9.]*\) .*/\1/p" "$repo/tools/android/build.sh"; }
openssl_version=$(pin openssl) zstd_version=$(pin zstd) sdl_version=$(pin SDL3)
shaderc_version=v2022.3 glslang_version=11.11.0 spirv_tools_version=v2022.4
spirv_headers_revision=85a1ed200d50660786c1a88d9166e871123cce39 # (SPIRV-Tools v2022.4's DEPS)
grep -q "^$shaderc_version " "$shaderc_source/CHANGES" &&
    grep -q "^## $glslang_version " "$shaderc_source/third_party/glslang/CHANGES.md" &&
    grep -q "^$spirv_tools_version " "$shaderc_source/third_party/spirv-tools/CHANGES" ||
    { echo "error: the NDK's shaderc is not shaderc $shaderc_version, glslang $glslang_version, SPIRV-Tools $spirv_tools_version: update the license pins" >&2; exit 1; }
[ "$openssl_version" = 3.5.10 ] && [ "$zstd_version" = 1.5.7 ] ||
    { echo "error: build.sh builds OpenSSL $openssl_version and zstd $zstd_version: update the license pins" >&2; exit 1; }
mkdir -p "$deps/download/licenses"
fetch() { # NAME URL SHA-256
    local file=$deps/download/licenses/$1
    if [ ! -f "$file" ] || ! echo "$3  $file" | sha256sum -c --status; then
        rm -f "$file.part"
        curl -fsSL --retry 3 -o "$file.part" "$2" || { rm -f "$file.part"; echo "error: cannot download $2" >&2; exit 1; }
        echo "$3  $file.part" | sha256sum -c --status || { rm -f "$file.part"; echo "error: $2 is not the file pinned" >&2; exit 1; }
        mv "$file.part" "$file"
    fi
}
fetch openssl-LICENSE.txt https://raw.githubusercontent.com/openssl/openssl/openssl-$openssl_version/LICENSE.txt \
    7d5450cb2d142651b8afa315b5f238efc805dad827d91ba367d8516bc9d49e7a
fetch zstd-LICENSE https://raw.githubusercontent.com/facebook/zstd/v$zstd_version/LICENSE \
    7055266497633c9025b777c78eb7235af13922117480ed5c674677adc381c9d8
fetch shaderc-LICENSE https://raw.githubusercontent.com/google/shaderc/$shaderc_version/LICENSE \
    c71d239df91726fc519c6eb72d318ec65820627232b2f796219e87dcf35d0ab4
fetch glslang-LICENSE.txt https://raw.githubusercontent.com/KhronosGroup/glslang/$glslang_version/LICENSE.txt \
    adb783e734e906d1f46db5df29991dbde84bdb0ceab502ac2febb44fe3c2b5f4
fetch SPIRV-Tools-LICENSE https://raw.githubusercontent.com/KhronosGroup/SPIRV-Tools/$spirv_tools_version/LICENSE \
    cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30
fetch SPIRV-Headers-LICENSE https://raw.githubusercontent.com/KhronosGroup/SPIRV-Headers/$spirv_headers_revision/LICENSE \
    9b243f6f0bf44e295ff411a0f7b7642d1d0dff7cdc42507e9f7206f439e51b5a
# Every archive in KIT/lib must be one this NOTICE names.
for archive in "$kit"/lib/*.a; do
    case $(basename "$archive") in
        libttt2_runtime.a|libcafe_latte.a|libcafe_rpx.a|libcafe_title.a|libSDL3.a|libcrypto.a|libzstd.a|libzarchive.a|\
        libamd_addrlib.a|libshaderc_combined.a|libttt2_upscale.a|libttt2_gsr1.a|libttt2_gsr_shaders.a) ;;
        *) echo "error: the kit holds $(basename "$archive"), which its NOTICE does not name: add it" >&2; exit 1 ;;
    esac
done
section() { # TITLE FILE...
    printf '\n================================================================================\n%s\n' "$1"
    printf '================================================================================\n'
    shift
    cat "$@"
}

# NOTICE.
{
    cat <<EOF
The kit with which this app builds the game on the device holds these pieces of other projects. Nothing of
them is changed but that the archives (.a) are without their debug information (llvm-strip --strip-debug).
None is under the GPL, but for one file in glslang (in lib/libshaderc_combined.a): its parser made by GNU
Bison, which the Bison exception (in glslang's LICENSE.txt below) lets any program carry under the program's
own terms.

clang and lld (the program libclang-ld-lld.so beside the app's other programs)
  Built from LLVM's release source (tools/android/toolchain.sh: llvm-project, its version and SHA-256 there).
  License: Apache License 2.0 with LLVM Exceptions (text below).
clang's own headers (clang/include)
  From the same LLVM source (clang/lib/Headers). License: Apache License 2.0 with LLVM Exceptions.
LLVM's C++ library: libc++'s headers (sysroot/usr/include/c++/v1), libc++_static.a, libc++abi.a; compiler-rt's
builtins (clang/lib/linux/libclang_rt.builtins-$arch-android.a); libunwind (clang/lib/linux/$arch/libunwind.a)
  From the Android NDK $ndk_version (its LLVM, the one the kit's runtime was compiled with).
  License: Apache License 2.0 with LLVM Exceptions (text below).
Bionic, Android's C library: its headers (sysroot/usr/include, but c++/v1), start files (crt*.o) and the stubs
of the system's libraries the program links (sysroot/usr/lib/$triple/$api/*.so: symbols only, no code)
  From the Android NDK $ndk_version's sysroot. Licenses: BSD-style and Apache License 2.0, as the NDK sysroot's
  NOTICE says (included below). The Linux kernel's user-space headers among them (linux/, asm/, asm-generic/)
  are generated by bionic from the kernel's and hold only constants, structures and macros (bionic's
  libc/kernel/README.md).

The game's libraries (lib/: the game is linked with them on the device)
lib/libttt2_runtime.a, libcafe_latte.a, libcafe_rpx.a, libcafe_title.a, libttt2_upscale.a, libttt2_gsr1.a,
lib/app.map, lib/generated_stub.o, include/cafe/
  This project's own (Golden Fist Launcher). License: MIT (text below).
lib/libSDL3.a
  SDL $sdl_version (Sam Lantinga and contributors). License: zlib (text below); parts others wrote for it under
  their own: HIDAPI (its original license, one of the three its user chooses from), yuv2rgb (BSD 3-Clause),
  stb_image (public domain or MIT, the reader's choice), and public-domain parts (miniz and others); texts below.
lib/libcrypto.a
  OpenSSL $openssl_version's libcrypto (The OpenSSL Project Authors). License: Apache License 2.0 (text below).
lib/libzstd.a
  zstd $zstd_version (Meta Platforms). License: BSD 3-Clause (zstd is offered under BSD or GPL 2: used under
  the BSD license; text below).
lib/libzarchive.a
  ZArchive (Exzap). License: MIT-0; its sha_256.c (amosnier/sha-2): Unlicense or 0BSD (text below).
lib/libamd_addrlib.a
  AMD's address library (Advanced Micro Devices; decaf-emu/addrlib). License: MIT (text below).
lib/libttt2_gsr_shaders.a
  Snapdragon Game Super Resolution 1's shader (Qualcomm Innovation Center). License: BSD 3-Clause (text below).
lib/libshaderc_combined.a
  The Android NDK $ndk_version's shaderc $shaderc_version (Apache License 2.0) with SPIRV-Tools
  $spirv_tools_version (Apache License 2.0), SPIRV-Headers (Khronos, MIT-style) and glslang $glslang_version (BSD
  3-Clause and the other licenses its LICENSE.txt lists; its Bison-made parser: GPL 3 with the Bison exception).
  Texts below (each project's own file at that version).
EOF
    section "Apache License 2.0 with LLVM Exceptions (LLVM's LICENSE.TXT)" "$toolchain/LICENSE.TXT"
    section "The Android NDK sysroot's NOTICE (bionic and the system libraries' stubs)" "$sysroot/NOTICE"
    section "MIT License (this project's LICENSE)" "$repo/LICENSE"
    section "SDL: zlib license (LICENSE.txt)" "$repo/licenses/SDL/LICENSE.txt"
    section "SDL's HIDAPI" "$repo/licenses/SDL/hidapi.txt"
    section "SDL's yuv2rgb" "$repo/licenses/SDL/yuv2rgb.txt"
    section "SDL's stb_image (stb)" "$repo/licenses/stb.txt"
    section "OpenSSL: Apache License 2.0 (LICENSE.txt)" "$deps/download/licenses/openssl-LICENSE.txt"
    section "zstd: BSD 3-Clause (LICENSE)" "$deps/download/licenses/zstd-LICENSE"
    section "ZArchive" "$repo/licenses/ZArchive.txt"
    section "AMD's address library" "$repo/licenses/addrlib.txt"
    section "Snapdragon Game Super Resolution: BSD 3-Clause (LICENSE)" "$repo/licenses/Snapdragon-GSR.txt"
    section "shaderc (LICENSE)" "$deps/download/licenses/shaderc-LICENSE"
    section "SPIRV-Tools (LICENSE)" "$deps/download/licenses/SPIRV-Tools-LICENSE"
    section "SPIRV-Headers (LICENSE)" "$deps/download/licenses/SPIRV-Headers-LICENSE"
    section "glslang (LICENSE.txt)" "$deps/download/licenses/glslang-LICENSE.txt"
} >"$kit/NOTICE"

echo "== $kit: $copied headers, $(find "$kit/sysroot/usr/lib" "$kit/clang/lib" -type f | wc -l) library files, NOTICE" >&2
du -sh "$kit/sysroot" "$kit/clang" "$kit/NOTICE" >&2
