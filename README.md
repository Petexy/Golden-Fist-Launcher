<p align="center">
  <img src="launcher/app/io.github.petexy.TekkenTag2UltimateEdition.svg" width="128" height="128" alt="Golden Fist Launcher's icon: a golden fist in a storm of electricity">
</p>

<h1 align="center">Golden Fist Launcher</h1>

<p align="center">
  <b>Tekken Tag Tournament 2 Wii U Edition as a native game for PCs and Android phones, with the fighters of Tekken 7 and Tekken 8.</b>
</p>

<p align="center">
  <a href="https://github.com/Petexy/Golden-Fist-Launcher/releases/latest"><img src="https://img.shields.io/github/v/release/Petexy/Golden-Fist-Launcher?label=release" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/Petexy/Golden-Fist-Launcher" alt="License: MIT"></a>
  <a href="https://github.com/Petexy/Golden-Fist-Launcher/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/Petexy/Golden-Fist-Launcher/build.yml?branch=main&label=CI" alt="CI status"></a>
</p>

<p align="center">
  <a href="#download">Download</a> ·
  <a href="#quick-start">Quick start</a> ·
  <a href="#features">Features</a> ·
  <a href="#documentation">Documentation</a>
</p>

Golden Fist Launcher (called Ultimate Launcher up to 0.8.0) builds, installs, updates and starts an unofficial native
port of **Tekken Tag Tournament 2 Wii U Edition**, made from **your own copy** of the game, on Linux PCs (x86-64 and
64-bit ARM), Windows PCs and Android phones.
It also adds fighters from **Tekken 7** and **Tekken 8** to the roster, made from your own Steam games, and Gon from
your own **Tekken 3**.

The port is not an emulator: the game's code is translated to C++ ahead of time and runs as a native program, with
its graphics on Vulkan, at up to 240 frames per second and 5K ([how it works](docs/HOW_IT_WORKS.md)).

> [!IMPORTANT]
> **No game files are included.** This repository holds only original tools
> and runtime code; you need your own copy of the game
> ([see below](#what-you-need)). The C++ generated from the game, programs built
> from it, an install folder, character packs, and captures or dumps made with the
> debugging options all contain the game's code or assets: do not share or upload
> them, and do not attach them to issues.
>
> This project is not affiliated with or endorsed by Bandai Namco
> Entertainment or Nintendo. TEKKEN, Tekken Tag Tournament and Wii U are
> trademarks of their respective owners.

## Screenshots

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/images/1-select.jpg" alt="The character select screen with every added fighter">
      <br><sub>Character select with every added fighter</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/images/2-reina-kazumi-framedata.jpg" alt="Practice: Reina against Kazumi with the frame data panels">
      <br><sub>Practice: Reina vs Kazumi with frame data</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/images/3-azazel-true-ogre.jpg" alt="Azazel against True Ogre">
      <br><sub>Azazel vs True Ogre</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/images/4-akuma-eliza.jpg" alt="Practice: Akuma against Eliza">
      <br><sub>Practice: Akuma vs Eliza</sub>
    </td>
  </tr>
</table>

## Features

### The game, native on your PC or phone

- **No emulation**: the intro, the menus, character select, arcade mode and versus matches, with sound and saves, run
  as native code; the Wii U's system libraries are rewritten as the port's own code.
- **Up to 240 frames per second** if you turn it on and your display is fast enough, with the game's logic still at 60,
  and **even frame pacing** on 120 Hz and 240 Hz displays.
- **Higher resolutions**: up to 4x the original 720p (5120x2880), chosen for your display by default.
- **No black bars** on ultrawide, 16:10 and phone screens: the fights fill the screen, the HUD stays 16:9 in the
  middle.
- **Upscaling**, an option, off by default: the fight is drawn at a lower resolution and the picture made at your
  screen's size, with AMD's FSR 3 (any graphics card) or FSR 4 (Radeon RX 6000 to 9000) on computers and with Snapdragon
  GSR 1 and 2 on phones and ARM64 handhelds ([more](docs/LAUNCHER.md#settings)).
- **Ray tracing** for graphics cards that have it, an option, off by default: rays from each stage's own lamps, fires and
  sky light the fights. Made and tested on a Radeon RX 9060 XT on Linux, experimental on Windows
  ([more](docs/LAUNCHER.md#ray-tracing)). Fast phones whose driver offers ray queries (for example Adreno 740, 750 and the
  800 series) can try it too: experimental there, and slow ([on a phone](docs/LAUNCHER.md#ray-tracing-on-a-phone)).
- **Neural Rendering (DLSS 5)** for RDNA 4 (AMD Radeon RX 9000 series), an option, off by default: more natural light
  and depth in the fights, made by the network in your own copy of NVIDIA's `nvngx_dlssnr.dll`, which the launcher sets
  up with a community project's engine. Tested on Linux, experimental on Windows
  ([what it needs](docs/LAUNCHER.md#neural-rendering-dlss-5)).
- **No forced input delay**: the two frames the Wii U game waits after each button press are gone (a setting puts
  them back).
- **Linux on 64-bit ARM** too, such as Apple silicon Macs with Asahi Linux: the launcher builds the game for that
  processor, as on an x86-64 PC.
- **Android phones** (Android 13 or newer, 64-bit): the app builds the game on the phone from your own copy and
  brings a Vulkan driver for Adreno graphics chips; play with a controller or with the on-screen gamepad.

### 25 new fighters

- **17 from Tekken 7**: Kazumi, Lucky Chloe, Eliza, Claudio, Akuma, Gigas, Josie, Katarina, Master Raven, Shaheen,
  Fahkumram, Leroy, Lidia, Kunimitsu II, Negan, Geese Howard and Noctis.
- **7 from Tekken 8**: Reina, Azucena, Miary Zo, Victor Chevalier, Clive Rosfield, Azazel (at his full giant size)
  and Angel Jin, from its story mode.
- **1 from Tekken 3**: Gon, made from your Tekken 3 disc image, optionally with his look from his 3DS game.
- Their own models, moves, voices, effects, command lists and subtitles, and a cell of their own on the select
  screen, which grows a new row when it fills up. No fighter is replaced.
- **Made for tag**: tag-outs, tag throws, Tag Assaults and Tag Crashes, and bound moves (Tekken 7's fighters bound as
  in the Tekken 7 Bound Mod).
- **Outfits**: Tekken 7's preset outfits, and CUSTOMIZE for all of them: Tekken Tag Tournament 2's own clothes, hats,
  hairstyles, glasses, accessories and effects, fitted to their bodies, with colours, PAINT and item moves. Noctis and
  the fighters with the most unusual bodies go without the clothes, some also without hats.

### Training like in Tekken 8

- **Frame data** panels in Practice: damage, hit level, startup, frame advantage, counter hits, punishes, distance.
- **Input history**, a **position reset** (3 + Select), fighters coloured by frame advantage.
- **3D hitboxes**, a **view from above**, **slow motion** and a **full gauge** for Akuma, Eliza and Geese, in the
  pause menu's ULTIMATE SETTINGS.

### More to play

- **Deep snow in Arctic Dream** that the fighters' steps and falls push through, which the Wii U game never shows.
- **The fighters you pick stand on the select and VS screens in 3D**, with their taunt (an option, on by default).
- **Graphics settings in the game's own OPTIONS**: upscaling, resolution, frame rate, ray tracing and more, changed
  while the game runs.
- **Solo Ghost Battle**: a new Offline mode, Ghost Battle fought one on one.
- **Jin, Devil Jin and Angel Jin transform** instead of tagging, as quickly as a tag, when two of them are a team
  (an option, off by default).
- **Local multiplayer**: every keyboard or gamepad that presses Start joins as a player of its own in VS Battle,
  Team Battle and Pair Play, up to five.
- **PAINT without a Wii U GamePad**: with the mouse, a touch screen, or a controller's stick.
- **Seven languages**: English, French, German, Italian, Spanish and Russian, plus Polish, the port's own translation;
  and your own name in place of "Player".

### Controls

- **Keyboard and any gamepad**: keys you choose in the launcher (they change at once, even while the game runs).
- **Buttons as on a computer**: menus confirm with the bottom face button, and the button icons follow your
  controller (PlayStation-style or neutral). Nintendo controllers keep the Wii U's way.
- **Handhelds' built-in controllers**, also those that Linux shows as an emulated Steam Deck controller, and an
  **on-screen gamepad** for touch screens (an option).

### Golden Fist Launcher

- **One window for everything**: install, play, update, add fighters and change settings, with the keyboard, the mouse
  or a controller.
- **Linux, Windows, the Steam Deck and Android**: an AppImage for x86-64 and one for 64-bit ARM and a Windows `.exe`,
  all updating themselves, and an app for Android phones.
- **One button to update**: the launcher, the game program and your added fighters, in one go.
- **Fighters on your other computers**: export the added fighters to a file and import them where Tekken 7 and 8 are
  not installed ([how](docs/LAUNCHER.md#fighters-on-another-computer)).
- **In your language**: the launcher in English, French, German, Italian, Spanish, Russian or Polish (Settings >
  Launcher > Language; your system's by default).

## Download

Get the newest version from the **[latest release](https://github.com/Petexy/Golden-Fist-Launcher/releases/latest)**:

| System | File | How |
| --- | --- | --- |
| Linux | `Golden_Fist_Launcher-x86_64.AppImage` | Make it executable and start it. It needs glibc 2.39 or newer and brings all it builds the game with. Where AppImages don't start (no FUSE), take the `.tar.gz` of the same name: a folder to unpack. |
| Linux on 64-bit ARM | `Golden_Fist_Launcher-aarch64.AppImage` | The same for ARM64 PCs, such as Apple silicon Macs with Asahi Linux (`uname -m` says `aarch64`). |
| Android | `Golden_Fist_Launcher-android-arm64.apk` | Install it on a phone with Android 13 or newer (allow installs from your browser or file manager). The app builds the game on the phone from your `.wua`; added fighters come in a file exported on your PC. |
| Windows 10/11 (x64) | `Golden_Fist_Launcher-x86_64.exe` | Put it in a folder of your own (not Program Files: it replaces itself when it updates) and double-click it. |
| Steam Deck | `Golden_Fist_Launcher-x86_64.AppImage` | In Desktop Mode, as on Linux. SteamOS can't install packages, and needs none: the compiler and the game's libraries are in the AppImage. |

The `.exe` is not code-signed, so Windows Defender may flag a new release by guess. More about each launcher:
[Golden Fist Launcher](docs/LAUNCHER.md).

## What you need

- **Your own Tekken Tag Tournament 2 Wii U Edition**: the European release with update v16, dumped from your
  console as a `.wua` archive, which is what the launcher installs from (Cemu can create one from an installed
  title). Other versions have different code and are not supported
  ([how to check yours](docs/PLAYING.md#your-copy-of-the-game)).
- **A PC or an Android phone.** A PC needs an x86-64-v3 processor (AVX2 and FMA: Intel Haswell, AMD Excavator or newer) or, on Linux, a 64-bit
  ARM one, a Vulkan 1.3 graphics driver, and room for the installed game (16 GB) and its build (on Windows, with the tools, plan about 30 GB).
  - **Linux**: nothing to install, on image-based systems (SteamOS, Bazzite, Fedora Silverblue) too: the AppImage
    brings the compiler that builds the game program on your PC and the libraries the game uses. Only the optional
    Get FSR 4 and Get Neural Rendering build with your PC's own tools ([details](docs/LAUNCHER.md#what-it-needs)).
  - **Windows**: nothing to install; the first setup downloads the tools it needs.
  - **Android**: Android 13 or newer on a 64-bit (arm64) phone with a Vulkan driver; for Adreno graphics chips the app
    brings its own (Turnip). The app carries everything it needs to build the game; the game then plays from your
    `.wua` where it is, without a copy.
- **For the added fighters (optional)**: Tekken 7 and/or Tekken 8 for PC on Steam, started once from Steam, with
  Steam running. Only fighters your Steam account owns are added. On Linux the AppImage brings the programs this takes
  (Python 3 and gamescope; [details](docs/ADDING_FIGHTERS.md#what-you-need)); on a 64-bit ARM computer or an Android phone, import them from a
  file exported on an x86-64 PC ([how](docs/LAUNCHER.md#fighters-on-another-computer)). For Gon: your Tekken 3 (Europe) disc image, and optionally a
  decrypted image of his 3DS game ([details](docs/ADDING_FIGHTERS.md#gon-from-tekken-3)).

## Quick start

1. Start the launcher you [downloaded](#download) (on Android, install the APK and open Golden Fist Launcher).
2. On **Home**, choose **Install** (**Set Up** on Windows), pick your `.wua` and a folder for the game, and confirm.
3. Wait while the launcher checks your PC or phone, builds the game program from your copy and installs it. This
   takes a few minutes on a PC (the first Windows setup takes longer) and up to an hour on a phone.
4. Press **Play**.
5. To add fighters: start Steam, close Tekken 7 and Tekken 8, open **Fighters**, and choose **Add** on a fighter or
   **Add All Owned**. On a 64-bit ARM computer or a phone, use **Import from a File** with a file exported on your PC
   instead.
6. In **Settings**, set your name, the game's language, the resolution, the frame rate and your keys.

When a new version is out, Home's big button becomes **UPDATE**: it brings the launcher, the game program and your
added fighters up to date.

## Status

Playable from boot through arcade mode; arcade mode has been played through by hand. Tested on Linux with an AMD
GPU (RADV) under KDE Plasma (Wayland), on 64-bit ARM on an Apple M1 with Asahi Linux, and on an Android phone. Only
the European version with update 16 is supported (other versions have different code).

Not done yet:

- the Wii U GamePad's screen and speaker;
- online play;
- the software keyboard and error viewer screens;
- audio effects the game does not seem to use;
- for the added fighters, Rage Arts, power crush armour and some weapons
  ([the full list](docs/ADDING_FIGHTERS.md#what-they-bring-and-what-is-left-out)).

Found a bug? [Open an issue](https://github.com/Petexy/Golden-Fist-Launcher/issues) and attach the game's log
(`~/.cache/ttt2/game.log` on Linux; on Windows, `game-latest.log` in **More** > **Open Logs Folder** on Home; on
Android, share it from the launcher, which shows the last run's log), never game files.

## Documentation

| Page | What's in it |
| --- | --- |
| [Playing](docs/PLAYING.md) | Your copy of the game, starting it without the launcher, picture, controls, the on-screen gamepad, local multiplayer, Jin's transformation, settings files, environment variables |
| [Practice](docs/PRACTICE.md) | Frame data panels, ULTIMATE SETTINGS (hitboxes, top camera, slow motion, full gauge), command history, position reset |
| [Golden Fist Launcher](docs/LAUNCHER.md) | The three screens, moving fighters to another computer, what the launcher needs, the AppImage, updates, the Windows launcher, the Android app, folders and logs |
| [The Android app](android/README.md) | How the app is made, what the APK holds and its licences, building and testing it |
| [Adding fighters](docs/ADDING_FIGHTERS.md) | Who can join, what you need, the importer, character packs, every fighter's bound moves |
| [Building from source](docs/BUILDING.md) | Requirements (x86-64 and ARM64), building the game program and the launcher, release programs, tests |
| [How it works](docs/HOW_IT_WORKS.md) | Static recompilation, the source tree, changing the game |
| [Architecture](docs/ARCHITECTURE.md) | The full design notes, measurements and milestones |
| [Changelog](CHANGELOG.md) | What changed in each release |
| [Third-party notices](THIRD_PARTY_NOTICES.md) | The works the programs are built with, and their licenses |

## Building from source

Players don't need to: the launcher builds the game program on their own PC or phone. To work on the project, fetch the pinned
dependencies with `python3 tools/setup_deps.py` and build with CMake, Ninja and Clang; every step, the release
programs and the tests are in [Building from source](docs/BUILDING.md).

## Changelog

What changed for players in each release is in [CHANGELOG.md](CHANGELOG.md); downloads and checksums are on the
[Releases](https://github.com/Petexy/Golden-Fist-Launcher/releases) page.

## License

This repository's code is under the [MIT License](LICENSE). It does not cover
the game, or anything generated from it.

Fetched by `tools/setup_deps.py`, under their own licenses:
[ZArchive](https://github.com/Exzap/ZArchive) (MIT-0) and AMD's address
library ([decaf-emu/addrlib](https://github.com/decaf-emu/addrlib), MIT,
built into the `ttt2` program). The game's upscalers, AMD's FSR 3 (MIT) and
Qualcomm's Snapdragon GSR 1 and 2 (BSD 3-Clause), are in `runtime/third_party`. The port also links SDL3 (zlib), shaderc
(Apache-2.0), the Vulkan loader (Apache-2.0; on Windows and Android volk, MIT,
in its place), OpenSSL (Apache-2.0), zstd (BSD) and zlib.

The launcher's new interface is made with SDL 3 (zlib; fetched by
`tools/setup_deps.py --launcher` and built into its release programs),
stb_truetype and stb_image_write (public domain or MIT), nanosvg (zlib) and
the Barlow, Barlow Condensed and JetBrains Mono fonts (SIL Open Font License
1.1), which are in `launcher/ui` with their licenses: see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

The Android app also carries LLVM's clang and lld with the libraries the game is linked with, to build the game
on the phone, and Mesa's Turnip Vulkan driver for Adreno graphics chips, each under its own license (the app's
`NOTICE.txt` holds every license text). The Linux AppImages and `.tar.gz` files carry LLVM's clang and lld with the
game's libraries too, and to build with them the GNU C Library's development files (LGPL-2.1 or later) and Linux kernel
headers (GPL-2.0 with the Linux-syscall-note): `usr/lib/ttt2/kit/NOTICE` in them has each one's license.

## Acknowledgements

- [Cemu](https://github.com/cemu-project/Cemu) and
  [decaf-emu](https://github.com/decaf-emu/decaf-emu), whose reverse
  engineering of the Wii U's system libraries and GPU documented much of the
  behaviour reimplemented here (structure layouts, register values, formats,
  GX2's surface layout rules). This repository's code is its own.
- [Dolphin](https://github.com/dolphin-emu/dolphin), whose hardware-tested
  PowerPC interpreter is the reference the instruction tests compare
  against, and whose hardware research measured the processor's estimate
  tables.
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) and
  [N64Recomp](https://github.com/N64Recomp/N64Recomp), for showing how far
  function-level static recompilation can go.
- [TKMovesets2](https://github.com/Kiloutre/TKMovesets) and
  [TekkenMovesetExtractor](https://github.com/Kiloutre/TekkenMovesetExtractor),
  whose research documented the Tekken 7 and Tekken Tag Tournament 2 moveset layouts, their
  animations and what their requirement and property ids mean, which the
  character importer builds on (its movesets are in TKMovesets2's .tkmvst
  layout, which it can also read); the Tekken 7 Bound Mod, whose choice of
  bound moves the added Tekken 7 fighters have;
  [UE Viewer](https://github.com/gildor2/UEViewer) and
  [CUE4Parse](https://github.com/FabianFG/CUE4Parse), for Tekken 7's Unreal
  Engine 4.14 packages. The importer's code is its own.
- [Excentrian](https://github.com/Excentrian), who designed the title
  screen's "ULTIMATE EDITION" subtitle
  ([#9](https://github.com/Petexy/Golden-Fist-Launcher/issues/9)):
  the port letters it after that design, its M and A from Excentrian's
  outlines.
