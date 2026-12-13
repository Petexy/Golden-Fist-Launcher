#!/bin/bash
# Completes the Android kit (tools/android/build.sh with KIT=1 makes BUILD/launcher/kit) with what the device's
# compiler and linker need to build the game program there, and nothing more:
#   KIT/sysroot/  bionic's headers, start files (crt*.o) and library stubs, and LLVM's C++ library (libc++'s headers,
#                 libc++_static.a, libc++abi.a): the NDK's own, which the kit's runtime archives were compiled against
#   KIT/clang/    the compiler's own headers (from tools/android/toolchain.sh's clang: they belong to the compiler)
#                 and runtime (compiler-rt's builtins, libunwind: the NDK's, as for every NDK program)
#   KIT/NOTICE    where each piece comes from, its license, and the license texts
# The headers are those that compiling the generated code (it includes only cafe/generated.h and cafe/ppc_ops.h)
# and ttt2-build's probe opens, with the kit's own compile lines (kit.ini, each memory order): the compiler lists them.
# The libraries are those kit.ini's link lines name (-l...), the C library and the C++ library.
#
# usage: tools/android/sysroot.sh ABI KIT TOOLCHAIN
#   ABI        arm64-v8a or x86_64, as the kit's
#   KIT        the kit (BUILD/launcher/kit)
#   TOOLCHAIN  tools/android/toolchain.sh's OUT for this ABI (its clang/include)
# Environment: ANDROID_NDK_HOME (default: $ANDROID_HOME/ndk/30.0.16248370).
set -euo pipefail

if [ $# -ne 3 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
abi=$1
kit=$(cd "$2" && pwd)
toolchain=$(cd "$3" && pwd)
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

# NOTICE.
{
    cat <<EOF
The kit with which this app builds the game program on the device holds these pieces of other projects.
None is under the GPL. Nothing of them is changed but that the archives (.a) are without their debug
information (llvm-strip --strip-debug).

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

================================================================================
Apache License 2.0 with LLVM Exceptions (LLVM's LICENSE.TXT)
================================================================================
EOF
    cat "$toolchain/LICENSE.TXT"
    cat <<'EOF'

================================================================================
The Android NDK sysroot's NOTICE (bionic and the system libraries' stubs)
================================================================================
EOF
    cat "$sysroot/NOTICE"
} >"$kit/NOTICE"

echo "== $kit: $copied headers, $(find "$kit/sysroot/usr/lib" "$kit/clang/lib" -type f | wc -l) library files, NOTICE" >&2
du -sh "$kit/sysroot" "$kit/clang" "$kit/NOTICE" >&2
