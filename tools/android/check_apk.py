#!/usr/bin/env python3
"""Checks an APK tools/android/apk.sh made, as CI does after building it (.github/workflows/build.yml):

- its signature (apksigner verify; APK Signature Scheme v2 or later, no v1);
- what Android reads of it (aapt2 dump badging): the package, versionCode = the commits counted (git rev-list --count
  HEAD), versionName = the launcher's version and the commit, min and target SDK = apk.sh's, the ABIs = those given;
- its entries: exactly the native libraries apk.sh puts in for each ABI (the launcher, the importer, the GPU check,
  the build's start; with --turnip Turnip and libadrenotools' hooks; with --kit the build's programs and the kit),
  the kit's zip and version, the NOTICE, classes.dex and the resources, and nothing of the game: no game program
  (libttt2.so), no file of the kinds a game or its update holds (.rpx, .rpl, .wua, models, textures, sounds,
  movies, the title's folders), in the APK or in a kit;
- zipalign -c (4 bytes, uncompressed .so files on 16 KB pages);
- every ELF file's LOAD segments aligned to 16 KB at least (Android 15's devices with 16 KB pages refuse a library
  aligned to 4 KB), and built for the ABI's processor;
- its size under --max-mb.

usage: tools/android/check_apk.py APK --abi ABI [--abi ABI]... [--kit] [--turnip] [--max-mb N] [--version-code N]
Environment: ANDROID_HOME (the SDK, with apk.sh's build-tools). Exit 0 when all hold, 1 with what failed.
"""

import argparse
import io
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parent.parent.parent
PACKAGE = "io.github.petexy.goldenfist"
PAGE = 16384
MACHINES = {"arm64-v8a": 183, "x86_64": 62}  # ELF e_machine: EM_AARCH64, EM_X86_64
BASE_LIBS = ["libttt2launcher.so", "libttt2-fighters.so", "libttt2check.so", "libttt2spawn.so"]
TURNIP_LIBS = ["libttt2driver.so", "libmain_hook.so", "libhook_impl.so", "libfile_redirect_hook.so",
               "libgsl_alloc_hook.so", "libvulkan_freedreno.so"]
KIT_LIBS = ["libttt2-build.so", "libcafe-recomp.so", "libclang-ld-lld.so"]
# What a game, its update or anything taken from them would be: the .gitignore's kinds and the title's folders.
GAME_NAME = re.compile(
    r"(^|/)(code|content|meta)/|\.(rpx|rpl|wua|wud|wux|btsnd|bfma|h264|nud|nut|bfres|tkmvst|bntx|szs|sarc|bars|"
    r"bfstm|bfsar|bxstm|mp4|webm)$|(^|/)libttt2\.so$", re.IGNORECASE)


def sh(*args):
    done = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return done.returncode, done.stdout


def apk_sh_value(name):
    text = (ROOT / "tools/android/apk.sh").read_text()
    found = re.search(r"^%s=(\S+)$" % re.escape(name), text, re.MULTILINE)
    if not found:
        sys.exit("check_apk.py: tools/android/apk.sh has no %s" % name)
    return found.group(1)


def elf_problems(name, data, abi):
    """What is wrong with one ELF file's machine and LOAD segments, as words; [] for none."""
    if data[:4] != b"\x7fELF":
        return []
    if data[4] != 2 or data[5] != 1:
        return ["%s: not a 64-bit little-endian ELF file" % name]
    machine = struct.unpack_from("<H", data, 18)[0]
    problems = []
    if machine != MACHINES[abi]:
        problems.append("%s: machine %d, not %s's %d" % (name, machine, abi, MACHINES[abi]))
    phoff, = struct.unpack_from("<Q", data, 32)
    phentsize, phnum = struct.unpack_from("<HH", data, 54)
    loads = 0
    for i in range(phnum):
        p_type, _, p_offset, p_vaddr, _, _, _, p_align = struct.unpack_from("<IIQQQQQQ", data, phoff + i * phentsize)
        if p_type != 1:  # PT_LOAD
            continue
        loads += 1
        if p_align < PAGE:
            problems.append("%s: LOAD segment %d aligned to %d bytes, not 16 KB" % (name, i, p_align))
        elif p_offset % PAGE != p_vaddr % PAGE:
            problems.append("%s: LOAD segment %d's offset 0x%x and address 0x%x differ modulo 16 KB"
                            % (name, i, p_offset, p_vaddr))
    if loads == 0:
        problems.append("%s: no LOAD segment" % name)
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("apk", type=Path)
    parser.add_argument("--abi", action="append", required=True, choices=sorted(MACHINES))
    parser.add_argument("--kit", action="store_true", help="the build's programs and the kit (apk.sh's STAGE)")
    parser.add_argument("--turnip", action="store_true", help="arm64-v8a: Turnip and libadrenotools (TURNIP)")
    parser.add_argument("--max-mb", type=float, default=100, help="the largest size allowed, in MiB (default 100)")
    parser.add_argument("--version-code", type=int, help="default: git rev-list --count HEAD of this repository")
    o = parser.parse_args()

    sdk = os.environ.get("ANDROID_HOME")
    if not sdk:
        sys.exit("check_apk.py: set ANDROID_HOME to the Android SDK")
    tools = Path(sdk) / "build-tools" / apk_sh_value("build_tools_version")
    failed = []

    def check(ok, what):
        print("%s %s" % ("ok  " if ok else "FAIL", what))
        if not ok:
            failed.append(what)

    # The signature.
    code, said = sh(str(tools / "apksigner"), "verify", "--verbose", str(o.apk))
    said = "\n".join(line for line in said.splitlines() if not line.startswith("WARNING: "))
    check(code == 0 and re.search(r"^Verified using v[234] scheme .*: true$", said, re.MULTILINE) is not None,
          "apksigner verify: signed (v2 or later)%s" % ("" if code == 0 else ":\n" + said))
    check(re.search(r"^Verified using v1 scheme .*: false$", said, re.MULTILINE) is not None,
          "no v1 (JAR) signature, as apk.sh signs")

    # What Android reads of it.
    code, badging = sh(str(tools / "aapt2"), "dump", "badging", str(o.apk))
    check(code == 0, "aapt2 dump badging%s" % ("" if code == 0 else ":\n" + badging))
    field = lambda pattern: (re.search(pattern, badging, re.MULTILINE) or [None, None])[1]
    if o.version_code is None:
        code, count = sh("git", "-C", str(ROOT), "rev-list", "--count", "HEAD")
        o.version_code = int(count) if code == 0 else 1
    version = re.search(r"^set\(TTT2_LAUNCHER_VERSION ([0-9.]+)\)$",
                        (ROOT / "launcher/builder/CMakeLists.txt").read_text(), re.MULTILINE)[1]
    check(field(r"^package: name='([^']*)'") == PACKAGE, "package %s (%s)" % (PACKAGE, field(r"^package: name='([^']*)'")))
    check(field(r"versionCode='([0-9]+)'") == str(o.version_code),
          "versionCode %s = the commits counted (%s)" % (field(r"versionCode='([0-9]+)'"), o.version_code))
    name = field(r"versionName='([^']*)'") or ""
    check(re.fullmatch(re.escape(version) + r" \(([0-9a-f]{10}|unknown)\)", name) is not None,
          "versionName '%s' = %s (commit)" % (name, version))
    check(field(r"^(?:sdkVersion|minSdkVersion):'([0-9]+)'") == apk_sh_value("min_sdk"),
          "minSdkVersion %s (apk.sh: %s)" % (field(r"^(?:sdkVersion|minSdkVersion):'([0-9]+)'"), apk_sh_value("min_sdk")))
    check(field(r"^targetSdkVersion:'([0-9]+)'") == apk_sh_value("target_sdk"),
          "targetSdkVersion %s (apk.sh: %s)" % (field(r"^targetSdkVersion:'([0-9]+)'"), apk_sh_value("target_sdk")))
    abis = sorted(re.findall(r"'([^']+)'", field(r"^native-code: (.*)$") or ""))
    check(abis == sorted(o.abi), "native code %s" % " ".join(abis))
    check(re.search(r"^launchable-activity: name='%s\.LauncherActivity'" % re.escape(PACKAGE), badging, re.MULTILINE)
          is not None, "the launcher is the launchable activity")

    # Its entries.
    with zipfile.ZipFile(o.apk) as z:
        infos = z.infolist()
        names = [i.filename for i in infos]
        libs = sorted(n for n in names if n.startswith("lib/"))
        want = []
        for abi in o.abi:
            for lib in BASE_LIBS + (TURNIP_LIBS if o.turnip and abi == "arm64-v8a" else []) + (KIT_LIBS if o.kit else []):
                want.append("lib/%s/%s" % (abi, lib))
        check(libs == sorted(want), "native libraries: exactly apk.sh's (%d)%s" % (len(libs), "" if libs == sorted(want)
              else ": missing %s, not expected %s" % (sorted(set(want) - set(libs)), sorted(set(libs) - set(want)))))
        kits = sorted(n for n in names if n.startswith("assets/kit/"))
        want_kits = sorted("assets/kit/%s.%s" % (abi, kind) for abi in o.abi for kind in ("zip", "version")) if o.kit else []
        check(kits == want_kits, "the kit: %s" % (" ".join(kits) or "none"))
        for required in ("classes.dex", "AndroidManifest.xml", "resources.arsc", "assets/NOTICE.txt"):
            check(required in names, required)
        others = [n for n in names if not (n.startswith(("lib/", "assets/kit/", "res/", "META-INF/")) or n in
                  ("classes.dex", "AndroidManifest.xml", "resources.arsc", "assets/NOTICE.txt"))]
        check(not others, "no other entries%s" % (": " + " ".join(others) if others else ""))
        game = [n for n in names if GAME_NAME.search(n)]
        elf = []
        for kit in kits:
            if kit.endswith(".zip"):
                with zipfile.ZipFile(io.BytesIO(z.read(kit))) as k:
                    inner = k.namelist()
                    game += ["%s:%s" % (kit, n) for n in inner if GAME_NAME.search(n)]
                    # (A kit holds the game's runtime as archives and objects to link with, and the sources of no
                    # generated code: cafe-recomp makes those on the device from the player's .wua.)
                    game += ["%s:%s" % (kit, n) for n in inner if re.search(r"(^|/)(sub_|generated_)[^/]*\.(cpp|c|h)$", n)]
        check(not game, "nothing of the game%s" % (": " + " ".join(game[:20]) if game else ""))
        notice = z.read("assets/NOTICE.txt").decode("utf-8", "replace")
        check("MIT" in notice and "Golden Fist Launcher" in notice, "NOTICE names the app's own licence")
        if o.turnip:
            check("Mesa" in notice and "libadrenotools" in notice, "NOTICE names Mesa and libadrenotools")
        if o.kit:
            check("LLVM" in notice, "NOTICE names LLVM (the kit's toolchain)")

        # 16 KB pages and the processor, for every ELF file in the APK.
        problems = []
        for info in infos:
            if not info.filename.startswith("lib/"):
                continue
            abi = info.filename.split("/")[1]
            data = z.read(info)
            if data[:4] == b"\x7fELF":
                elf.append(info.filename)
                problems += elf_problems(info.filename, data, abi)
            else:
                problems.append("%s: not an ELF file" % info.filename)
        check(not problems, "%d ELF files: 16 KB LOAD alignment, built for their ABI%s"
              % (len(elf), "".join("\n       " + p for p in problems)))
        stored = [i.filename for i in infos if i.filename.endswith(".so") and i.compress_type == zipfile.ZIP_STORED]
        check(not stored, "native libraries compressed (extractNativeLibs: unpacked at installation)%s"
              % (": stored " + " ".join(stored) if stored else ""))

    code, said = sh(str(tools / "zipalign"), "-c", "-P", "16", "4", str(o.apk))
    check(code == 0, "zipalign -c -P 16 4%s" % ("" if code == 0 else ":\n" + said[-2000:]))
    size = o.apk.stat().st_size
    check(size < o.max_mb * 1024 * 1024, "size %.1f MiB < %g MiB" % (size / 1048576, o.max_mb))

    if failed:
        print("\n%d check(s) failed for %s" % (len(failed), o.apk))
        return 1
    print("\nall checks hold for %s" % o.apk)
    return 0


if __name__ == "__main__":
    sys.exit(main())
