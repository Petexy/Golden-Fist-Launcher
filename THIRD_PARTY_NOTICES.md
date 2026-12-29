# Third-party notices

This repository's own code is under the MIT License (`LICENSE`). Parts of the launcher and of the game program are made
with the works below, under their own licenses; the files committed here keep their license texts unchanged. The
license texts of what is built into the release programs are in `licenses/` and beside the fonts, as their authors
wrote them. `Golden_Fist_Launcher-x86_64.exe` carries all files of this repository; the AppImage has this file,
`LICENSE` and those texts in `usr/share/licenses/ttt2-launcher/`, at the same paths (`--appimage-extract` unpacks it).

## In the repository

| Work | Where | License | Upstream (pinned commit) |
|---|---|---|---|
| stb_truetype.h, stb_image_write.h (Sean Barrett) | `launcher/ui/third_party/` | public domain or MIT (the reader's choice; text at the end of each file and in `licenses/stb.txt`) | https://github.com/nothings/stb (`6b5799bae8a1fe3792691ef4b72ae26434c3e799`) |
| nanosvg.h, nanosvgrast.h (Mikko Mononen) | `launcher/ui/third_party/` | zlib (text at the start of each file and in `licenses/nanosvg.txt`) | https://github.com/memononen/nanosvg (`239e102ec2c691f2902e20ace2ed36ee4a35cfe6`) |
| Barlow, Barlow Condensed (The Barlow Project Authors) | `launcher/ui/fonts/Barlow`, `launcher/ui/fonts/BarlowCondensed` | SIL Open Font License 1.1 (`OFL.txt` beside the fonts) | https://github.com/jpt/barlow (`dc2940e2e04ef4ec96c07e23e0f02aefbddd343b`) |
| JetBrains Mono (The JetBrains Mono Project Authors) | `launcher/ui/fonts/JetBrainsMono`; Bold's letters as pixels in `runtime/src/gpu/nr_panel_font.inc` | SIL Open Font License 1.1 (`OFL.txt` beside the fonts) | https://github.com/JetBrains/JetBrainsMono (`19371302b95d218af43299bce79ddbddd0bc364d`) |
| Fira Sans, Fira Sans Condensed (The Mozilla Foundation and Telefonica S.A.), cut to their Cyrillic letters | `launcher/ui/fonts/FiraSans` | SIL Open Font License 1.1 (`OFL.txt` beside the fonts) | https://github.com/google/fonts (`def3b65c3d785d3b917af277975636915b2ad0a1`, `ofl/firasans`, `ofl/firasanscondensed`) |
| AMD FidelityFX SDK 1.1.4: the FSR 3.1.4 upscaler, FSR 3 frame generation, its Vulkan backend, FFX API layer and GLSL shaders (Advanced Micro Devices), with our changes (`runtime/third_party/fidelityfx-sdk-1.1.4.patch`) | `runtime/third_party/fidelityfx-sdk-1.1.4` | MIT (`LICENSE.txt` there and `licenses/FidelityFX-SDK.txt`) | https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK (`c6efa6bf7f2027b3ec94f28578bb5965eabb9e55`, tag v1.1.4) |
| AMD FSR SDK 2.4.0's FFX API headers (Advanced Micro Devices) | `runtime/third_party/fidelityfx-api-2.4.0` | MIT (text at the start of each file) | https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK (`7539ae8b6568ad29ed78a753404351daf3b5cca7`, tag v2.4.0) |
| Snapdragon Game Super Resolution 1's shader (Qualcomm Innovation Center) | `runtime/third_party/snapdragon-gsr` | BSD 3-Clause (`LICENSE` there and `licenses/Snapdragon-GSR.txt`) | https://github.com/SnapdragonGameStudios/snapdragon-gsr (`d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e`) |

The fonts and these libraries are built into the launcher program; the FidelityFX files into the game program on
computers (Android's has no FSR), Snapdragon GSR 1's shader into every system's. File checksums: `launcher/ui/third_party/README.md`, `launcher/ui/fonts/README.md`,
`runtime/third_party/fidelityfx-sdk-1.1.4/README.md`, `runtime/third_party/fidelityfx-api-2.4.0/README.md`, `runtime/third_party/snapdragon-gsr/README.md`.

## SDL 3 in the release programs

The launcher in the AppImage and `Golden_Fist_Launcher-x86_64.exe` have SDL 3.4.18 built in
(`dependencies.launcher.lock.json`). SDL (Sam Lantinga and contributors) is under the zlib license
(`licenses/SDL/LICENSE.txt`); so are most parts others wrote for it, under their own names in its source files
(Valve's controller code, Gareth McCaughan's qsort, Andreas Schiffler's SDL_rotate.c and more). These parts of it have
licenses of their own:

| Part of SDL | License | Text | In |
|---|---|---|---|
| yuv2rgb (Adrien Descamps) | BSD 3-Clause | `licenses/SDL/yuv2rgb.txt` | both |
| HIDAPI (Alan Ott, Signal 11 Software; the libusb/hidapi team) | the original HIDAPI license (one of the three its user chooses from) | `licenses/SDL/hidapi.txt` | both |
| stb_image.h (Sean Barrett) | public domain or MIT (the reader's choice) | `licenses/stb.txt` | both |
| miniz.h (Rich Geldreich); the bsearch, strtok, CRC, MurmurHash, date and half-float code; the debug text font | public domain or CC0 | none needed | both |
| imKStoUCS.c (Jamey Sharp, Josh Triplett, Red Hat, Oracle) | MIT | `licenses/SDL/imKStoUCS.txt` | the AppImage |
| edid-parse.c (Red Hat) | MIT | `licenses/SDL/edid.txt` | the AppImage |
| xsettings-client.c (Red Hat, Igalia) | permission notice (HPND) | `licenses/SDL/xsettings-client.txt` | the AppImage |
| xdg-user-dirs' lookup functions in the Unix SDL_sysfilesystem.c (Red Hat) | MIT | `licenses/SDL/xdg-user-dirs.txt` | the AppImage |
| code made from the Wayland protocol files (their authors) | MIT (text-input: HPND) | `licenses/SDL/wayland-protocols.txt` (each file's own notice; pointer-gestures has none) | the AppImage |

## Also in the AppImage

| Work | Where | License | Text |
|---|---|---|---|
| ZArchive (Exzap) | the kit: the builder, and the game program built with it | MIT-0 (its sha_256.c, from amosnier/sha-2: Unlicense or 0BSD) | `licenses/ZArchive.txt` |
| AMD's address library (Advanced Micro Devices; decaf-emu/addrlib) | the kit: the game program built with it | MIT | `licenses/addrlib.txt` |
| AMD FidelityFX SDK 1.1.4's FSR 3.1 and frame generation, and SDK 2.4.0's FFX API headers (Advanced Micro Devices) | the kit: the game program built with it | MIT | `licenses/FidelityFX-SDK.txt` |
| Snapdragon Game Super Resolution 1's shader (Qualcomm Innovation Center) | the kit: the game program built with it | BSD 3-Clause | `licenses/Snapdragon-GSR.txt` |
| MinGW-w64's runtime | the kit's `t7helper.exe` and `t8helper.exe` | its own and others it lists | `licenses/mingw-w64/COPYING.MinGW-w64-runtime.txt` |
| AppImage type 2 runtime (probonopd), built from commit `fedfad51acc2860b2916a1eef32ba4a500ff31ef`, the ARM64 AppImage's from `dd6cebedcbddde9c82f89b011e8e1d40b6e43868` (each runtime names its own) | the AppImage's first part (`runtime_sha256` in `launcher/appimage/make_appimage.sh`) | MIT | `licenses/appimage-runtime/type2-runtime.txt` |
| libfuse 3.15.0, changed by the runtime's `patches/libfuse/mount.c.diff` | in that runtime | LGPL 2.1 | `licenses/appimage-runtime/libfuse-LGPL2.txt` |
| squashfuse 0.5.2 (Dave Vasilevsky, Phillip Lougher) | in that runtime | BSD 2-Clause | `licenses/appimage-runtime/squashfuse.txt` |
| zstd 1.5.6 (Meta Platforms) | in that runtime | BSD 3-Clause (or GPL 2) | `licenses/appimage-runtime/zstd.txt` |
| zlib 1.3.2, in the ARM64 one 1.3.1 (Jean-loup Gailly and Mark Adler) | in that runtime | zlib | `licenses/appimage-runtime/zlib.txt` |
| mimalloc (Microsoft, Daan Leijen) | in that runtime | MIT | `licenses/appimage-runtime/mimalloc.txt` |
| musl (Rich Felker and contributors) | in that runtime | MIT | `licenses/appimage-runtime/musl.txt` |

What adding fighters runs (`tools/linux/importer_tools.sh`) is in `usr/lib/ttt2`, each part under its own license; the
texts are in `licenses/importer-tools/` there:

| Work | Where | License | Text |
|---|---|---|---|
| CPython 3.14.11 (Python Software Foundation), built by python-build-standalone 20261215 (Gregory Szorc, Astral) | `python` | PSF License 2 | `python/cpython.txt` |
| OpenSSL 3; bzip2; expat; libffi; liblzma; mpdecimal; zlib, zlib-ng; zstd | in that Python | Apache-2.0; bzip2's; MIT; MIT; 0BSD; BSD 2-Clause; zlib; BSD 3-Clause (or GPL 2) | `python/` |
| numpy 2.5.4 (NumPy Developers), its x86-64 and ARM64 wheels from PyPI | `python`'s packages | BSD 3-Clause; in it OpenBLAS (BSD 3-Clause), LAPACK (BSD 3-Clause) and, on x86-64, GCC's libgfortran (GPL 3 with the GCC Runtime Library Exception 3.1) and libquadmath (LGPL 2.1 or newer), as libraries of their own in `numpy.libs` | `numpy/` |
| Pillow 13.0.0 (Jeffrey A. Clark and contributors), its wheels from PyPI | `python`'s packages | MIT-CMU; in it libjpeg-turbo, libtiff, OpenJPEG, libpng and others | `pillow/LICENSE` |
| gamescope 3.17.4 (Valve), changed by `tools/linux/gamescope.patch` | `tools` | BSD 2-Clause | `gamescope/gamescope.txt` |
| wlroots 0.20.2; Wayland 1.26.0 and its protocols 1.50; libdrm 2.4.134; pixman 0.46.4; libxkbcommon 1.13.3; libdisplay-info 0.4.0; LuaJIT; libffi; the X.Org client libraries (libX11, libxcb and others, Debian 12's) | in that gamescope | MIT, and the X.Org authors' notices of the same kind | `gamescope/` |
| vkroots; Vulkan-Headers; SPIRV-Headers; GLM; stb; sol2; ReShade's compiler (Patrick Mours); AMD FidelityFX FSR 1; NVIDIA Image Scaling; Snapdragon GSR 1 | in that gamescope | Apache-2.0 or MIT; Apache-2.0 or MIT; MIT; MIT; public domain or MIT; MIT; BSD 3-Clause; MIT; MIT; BSD 3-Clause | `gamescope/` |

The sources of the LGPL and GPL libraries in numpy's wheel are GCC's (https://gcc.gnu.org; the wheel's own text names
them), and each is a file of its own there, which can be replaced.

The runtime is used as its project publishes it. Its source, the libfuse patch and the scripts that build it with these
libraries (zstd, zlib, mimalloc and musl are Alpine Linux 3.21's):
https://github.com/AppImage/type2-runtime/tree/fedfad51acc2860b2916a1eef32ba4a500ff31ef, for the ARM64 one
https://github.com/AppImage/type2-runtime/tree/dd6cebedcbddde9c82f89b011e8e1d40b6e43868

## Also in Golden_Fist_Launcher-x86_64.exe

| Work | License | Text |
|---|---|---|
| MinGW-w64's runtime | its own and others it lists | `licenses/mingw-w64/COPYING.MinGW-w64-runtime.txt` |
| winpthreads (the mingw-w64 project, Lockless) | MIT, parts BSD 3-Clause | `licenses/mingw-w64/winpthreads.txt` |
| GCC's libstdc++ and libgcc | GPL 3 with the GCC Runtime Library Exception 3.1 | https://www.gnu.org/licenses/gcc-exception-3.1.html |

## In the Android app (APK)

`tools/android/apk.sh` makes it; nothing of the game is in it (`android/README.md`).

| Work | Where | License |
|---|---|---|
| SDL 3.4.18's Java part (`org.libsdl.app`; Sam Lantinga and contributors) | `classes.dex`, from the SDL source `tools/android/build.sh` fetches | zlib (`licenses/SDL/LICENSE.txt`) |
| LLVM's libc++ and libc++abi (the Android NDK's, built in statically) | `lib/*/libttt2check.so` | Apache-2.0 with the LLVM exception |

The game program a player builds for Android (`tools/android/build.sh`, never shipped) has SDL 3 (zlib), zstd (BSD
3-Clause), OpenSSL's libcrypto (Apache-2.0), the NDK's shaderc with SPIRV-Tools and glslang (Apache-2.0, BSD 3-Clause
and others), ZArchive (MIT-0), AMD's address library (MIT), Snapdragon GSR 1's shader (BSD 3-Clause) and libc++ (Apache-2.0 with
the LLVM exception) built in;
that script fetches each pinned to its SHA-256 (shaderc: the NDK's own source).

## Fetched when building

| Work | License | Pinned in | Used by |
|---|---|---|---|
| SDL 3.4.18 (Sam Lantinga and contributors) | zlib | `dependencies.launcher.lock.json` (`tools/setup_deps.py --launcher`) | the launcher's release programs (built in) |
| SDL 3.4.18's `SDL3.dll` | zlib | `tools/windows-bootstrap.lock.json`, `tools/setup_windows_runtime.ps1` (`SDL3-devel-3.4.18-mingw.zip`) | the game on Windows, and the launcher a Windows setup builds (the DLL beside them) |
| ZArchive | MIT-0 | `dependencies.lock.json` | the builder, the game and `wua_extract` |
| AMD's address library (decaf-emu/addrlib) | MIT | `dependencies.lock.json` | the game |
| Vulkan-Headers | Apache-2.0 or MIT | `dependencies.windows.lock.json` | the game on Windows |
| shaderc, with SPIRV-Tools (both Apache-2.0), glslang (BSD 3-Clause and others, its `LICENSE.txt`) and SPIRV-Headers (MIT) | as named | `dependencies.windows.lock.json` | the game on Windows (`libshaderc_shared.dll`) |
| zlib 1.3.1, zstd 1.5.7 | zlib; BSD 3-Clause | `CMakeLists.txt` | the game and its tools on Windows |
| volk (Arseny Kapoulkine), vulkan-sdk-1.4.335.0 | MIT | `runtime/CMakeLists.txt` | the game on Windows and Android (built in) |
| Mesa 26.3.2's Turnip Vulkan driver, with our change (`tools/android/turnip-linear-buffers.patch`) | MIT for the most part, parts Apache-2.0, BSD 3-Clause, BSL-1.0 (Mesa's `docs/license.rst`, `licenses/`) | `tools/android/turnip.sh` | the game on Adreno phones, loaded beside it (not built in) |
| LLVM's clang and lld (one program, `libclang-ld-lld.so`) and the build kit's libraries | Apache-2.0 with the LLVM exception; the kit's libraries under their own (the kit's `NOTICE`) | `tools/android/toolchain.sh`, `tools/android/sysroot.sh` | building the game on Android phones (in the APK) |
| llvm-mingw's libc++ and libunwind (Apache-2.0 with the LLVM exception) and winpthreads (MIT, parts BSD 3-Clause) | as named | `tools/windows-bootstrap.lock.json` | the programs built on a Windows PC (built in, or as DLLs beside the game) |
| AMD FidelityFX SDK 2.4.0's signed `amd_fidelityfx_loader_vk.dll` and `amd_fidelityfx_upscaler_vk.dll` (FSR 4; Advanced Micro Devices) | AMD's binary licence (the SDK's `docs/license.md`, downloaded beside them) | `tools/windows-bootstrap.lock.json` (`fsr4`, the SDK's `v2.4.0` tag on GitHub); on Linux `tools/characters/ttt2char/fsr4.lock.json` (the same pins) | the game on Windows when Upscaling is FSR 4: Set Up Game and Update put them in the data folder's `fsr4`; on x86-64 Linux the launcher's Get FSR 4 does, on the player's request (never in this project or a release) |
| ffx-vk-linux (DuIslingr; its `portable` branch with six files of its pull request #1 by MilqueAndToast), built with SPIRV-Tools (Apache-2.0) and SPIRV-Headers (MIT) inside it | MIT (its `LICENSE`, downloaded and put beside the library as `ffx-vk-linux-LICENSE`) | `tools/characters/ttt2char/fsr4.lock.json` (commits and SHA-256 on GitHub) | the game on x86-64 Linux when Upscaling is FSR 4: the launcher's Get FSR 4 downloads its source and builds it on the player's PC, on request; this project contains none of its code and no release ships it (it runs AMD's Windows DLLs above in a Linux program) |
| DLSSNR-AMD (mochizuki0323; with the third-party parts its `THIRD_PARTY.md` names) | MIT (its `LICENSE` and `THIRD_PARTY.md`, put beside the plugin as `DLSSNR-AMD-LICENSE` and `DLSSNR-AMD-THIRD_PARTY.md`) | `tools/characters/ttt2char/dlss5.lock.json` (commit and SHA-256 on GitLab) | the game on RDNA 4 (AMD Radeon RX 9000 series) when Neural Rendering is on: the launcher's Get Neural Rendering downloads its source and builds this project's plugin (`plugins/nr`) with it on the player's PC, on request; this project contains none of its code and no release ships it. The network's files are made there from the player's own `nvngx_dlssnr.dll` (NVIDIA's, under NVIDIA's licence), of which this project has nothing |
| OpenDLSS-NR (© 2026 maan) | MIT (its `LICENSE`) | `plugins/nr-nvidia/opendlss-nr.diff` (built against upstream OpenDLSS-NR `9d08f41`) | optional Linux NVIDIA Ada+ plugin (`plugins/nr-nvidia`), built separately by the user against OpenDLSS-NR; this project contains none of its code and no release ships it. The network's files are extracted by the user from their own `nvngx_dlssnr.dll` (NVIDIA's, under NVIDIA's licence), of which this project has nothing |
| glslang 16.5.0 (Khronos Group) | BSD 3-Clause and others (its `LICENSE.txt`) | `tools/characters/ttt2char/dlss5.lock.json` | Get Neural Rendering on Linux: compiles the shaders on the player's PC, then is removed (on Windows it is built from the source named above) |

The AppImage's (and the `.tar.gz`'s) kit has its own compiler and the libraries the game is linked with; its `NOTICE`
(`usr/lib/ttt2/kit/NOTICE`) names each with its version and license and holds the texts. They are LLVM's Clang, LLD,
libc++, libunwind and compiler-rt (Apache-2.0 with the LLVM exception; `tools/linux/toolchain.sh`), Debian 12's glibc
headers, start files and libraries to link with (LGPL-2.1-or-later) and Linux kernel headers (GPL-2.0 with the
Linux-syscall-note; `tools/linux/debian.lock.json`), and SDL 3, shaderc, OpenSSL 3.5.10, zstd and zlib
(`tools/linux/kit.sh`). In a launcher built from source,
the game program and the kit's programs link the system's SDL3 (zlib), shaderc (Apache-2.0), the Vulkan
loader (Apache-2.0), OpenSSL (Apache-2.0), zstd (BSD) and zlib; see `README.md` (License).
