#!/bin/bash
# Mesa's Turnip (Vulkan for Qualcomm's Adreno GPUs, the open-source driver) for Android on ARM64, built with the NDK
# from a pinned Mesa release (checked by its SHA-256). Phones with an Adreno GPU can run the game through it when
# their own driver lacks what the renderer needs (Vulkan 1.3, BC textures, ...): the program takes it from
# TTT2_VULKAN_DRIVER=<path of libvulkan_freedreno.so> (runtime/src/gpu/vulkan/loader.cpp); an app hands it over
# through libadrenotools. Mesa is MIT-licensed (its docs/license.rst): the library may ship with an app; it is never
# put in this repository.
#
# usage: tools/android/turnip.sh WORK
#   WORK  folder for the download, the build and the result: WORK/libvulkan_freedreno.so (outside the repository)
# Environment: ANDROID_NDK_HOME (default: $ANDROID_HOME/ndk/30.0.16248370), JOBS (default: the processors).
# Needs on the PC: meson, ninja, Python 3 with mako and PyYAML, bison, flex.
set -euo pipefail

if [ $# -lt 1 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
work=$(mkdir -p "$1" && cd "$1" && pwd)

ndk_version=30.0.16248370
ndk=${ANDROID_NDK_HOME:-${ANDROID_HOME:-}/ndk/$ndk_version}
[ -f "$ndk/build/cmake/android.toolchain.cmake" ] || { echo "no NDK at '$ndk' (set ANDROID_NDK_HOME)" >&2; exit 1; }
for tool in meson ninja bison flex python3; do
    command -v "$tool" >/dev/null || { echo "$tool is needed (see --help)" >&2; exit 1; }
done
python3 -c 'import mako, yaml' 2>/dev/null || { echo "Python's mako and yaml (PyYAML) are needed" >&2; exit 1; }
# Android 13, the port's lowest.
api=33
jobs=${JOBS:-$(nproc)}
toolchain=$ndk/toolchains/llvm/prebuilt/linux-x86_64

# The release archive and its SHA-256 (the archive's signature, mesa-26.3.2.tar.xz.sig, is good from Mesa's release
# manager Dylan Baker, key 71C4B75620BC75708B4BDB254C95FAAB3EB073EC).
version=26.3.2
url=https://archive.mesa3d.org/mesa-$version.tar.xz
sha=a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d

archive=$work/download/mesa-$version.tar.xz
source=$work/source/mesa-$version
build=$work/build/mesa-$version-android$api-arm64
mkdir -p "$work/download" "$work/source" "$work/build"
if [ ! -f "$archive" ] || ! echo "$sha  $archive" | sha256sum -c --status; then
    echo "== downloading Mesa $version" >&2
    if ! curl -fL --retry 3 -o "$archive.part" "$url" >&2; then
        echo "error: downloading Mesa $version failed ($url): check the network" >&2
        exit 1
    fi
    if ! echo "$sha  $archive.part" | sha256sum -c --status; then
        echo "error: $url: wrong SHA-256 ($(sha256sum "$archive.part" | cut -d' ' -f1), expected $sha); kept as $archive.wrong" >&2
        mv "$archive.part" "$archive.wrong"
        exit 1
    fi
    mv "$archive.part" "$archive"
fi
if [ ! -f "$source/.unpacked" ]; then
    rm -rf "$source" && mkdir -p "$source"
    tar -xf "$archive" -C "$source" --strip-components=1
    touch "$source/.unpacked"
fi

# Meson's description of the NDK's compilers for ARM64 Android.
cross=$work/build/android$api-arm64.cross
cat > "$cross" <<EOF
[binaries]
c = ['$toolchain/bin/clang', '--target=aarch64-linux-android$api']
cpp = ['$toolchain/bin/clang++', '--target=aarch64-linux-android$api']
ar = '$toolchain/bin/llvm-ar'
strip = '$toolchain/bin/llvm-strip'
c_ld = 'lld'
cpp_ld = 'lld'

[built-in options]
cpp_link_args = ['-static-libstdc++']

[properties]
needs_exe_wrapper = true

[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'
EOF

# Turnip alone (no OpenGL, no other driver), for Qualcomm's kernel driver (kgsl) as Android has it, against Mesa's
# own stand-ins for Android's platform libraries (android-stub: the real ones are on the phone), with the C++ library
# inside (no libc++_shared.so to ship beside it). Nothing is downloaded by Meson itself (--wrap-mode=nodownload).
# Like every Android Vulkan driver it shows the system's loader one symbol, HMI (Android's driver interface).
# Without android-strict: that option only hides extensions Android's conformance tests do not list (Mesa's
# vk_instance.c, vk_physical_device.c, vk_device.c; Turnip has no other use of it), and one of them is
# VK_EXT_map_memory_placed, with which the driver maps guest memory in place itself (as on ARM64 Linux) where the
# strict build has the game move the mapping (measured on an Adreno 618). The game loads the driver itself: the
# system's conformance rules are not in play.
options=(--cross-file "$cross" --wrap-mode=nodownload
         -Dbuildtype=release -Db_ndebug=true
         -Dplatforms=android -Dplatform-sdk-version=$api -Dandroid-stub=true -Dandroid-strict=false
         -Dandroid-libbacktrace=disabled -Dandroid-libperfetto=disabled
         -Dgallium-drivers= -Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl -Dvulkan-layers= -Dtools=
         -Dopengl=false -Degl=disabled -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Dgbm=disabled
         -Dllvm=disabled -Dzstd=disabled -Dexpat=disabled -Dxmlconfig=disabled -Dvalgrind=disabled
         -Dlibunwind=disabled -Dlmsensors=disabled -Dbuild-tests=false -Dperfetto=false -Dvideo-codecs=)
# (A build folder set up otherwise, by an earlier version of this script, is set up again.)
setup="$(cat "$cross"; printf '%s\n' "${options[@]}")"
if [ ! -f "$build/build.ninja" ] || [ "$(cat "$build/.ttt2-setup" 2>/dev/null)" != "$setup" ]; then
    echo "== configuring Turnip" >&2
    rm -rf "$build"
    meson setup "$build" "$source" "${options[@]}" >&2
    printf '%s' "$setup" > "$build/.ttt2-setup"
fi
echo "== building Turnip" >&2
ninja -C "$build" -j "$jobs" src/freedreno/vulkan/libvulkan_freedreno.so >&2
"$toolchain/bin/llvm-strip" --strip-unneeded -o "$work/libvulkan_freedreno.so" "$build/src/freedreno/vulkan/libvulkan_freedreno.so"
echo "== $work/libvulkan_freedreno.so (Mesa $version)" >&2
