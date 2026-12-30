# Golden Fist Launcher

Golden Fist Launcher (called Ultimate Launcher up to 0.8.0) installs, updates and starts Tekken Tag Tournament 2 and
adds fighters to it, in one window, on Linux, on Windows and on Android phones. This page describes its screens, what it
needs on your PC, how it updates itself, the Windows launcher's own parts and the Android app's. How to build it yourself: [Building from
source](BUILDING.md#building-the-launcher).

## Contents

- [The three screens](#the-three-screens)
  - [By touch](#by-touch)
- [On Linux](#on-linux)
  - [Home](#home)
  - [Settings](#settings)
  - [Fighters](#fighters)
  - [Fighters on another computer](#fighters-on-another-computer)
  - [What it needs](#what-it-needs)
  - [The AppImage](#the-appimage)
  - [Updates](#updates)
- [On Windows](#on-windows)
  - [Starting from a release](#starting-from-a-release)
  - [Updates on Windows](#updates-on-windows)
  - [Test builds](#test-builds)
  - [Starting from a downloaded project ZIP](#starting-from-a-downloaded-project-zip)
  - [The first setup](#the-first-setup)
  - [AMD's FSR 4 files](#amds-fsr-4-files)
  - [FSR 4 on Linux: Get FSR 4](#fsr-4-on-linux-get-fsr-4)
  - [Neural Rendering (DLSS 5)](#neural-rendering-dlss-5)
  - [The launcher Set Up Game builds](#the-launcher-set-up-game-builds)
  - [Windows' own parts](#windows-own-parts)
  - [Folders and logs](#folders-and-logs)
- [On Android](#on-android)
  - [Vulkan driver](#vulkan-driver)
- [Languages](#languages)
- [Known limits](#known-limits)

## The three screens

`ttt2-launcher` (**Golden Fist Launcher**) does the installing and
the adding of fighters in a window, without a terminal, with the keyboard, the
mouse or a controller, on three screens: **Home**, **Fighters** and **Settings**.

Nothing of the game is in the launcher: the game program is built on your PC
by the launcher's kit (`build/launcher/kit`: `ttt2-build`, `cafe-recomp` and
the runtime), in a few minutes. The AppImage's kit has its own compiler; one you
build yourself uses your PC's. On Android the app carries the kit and its own
compiler too, and builds the game on the phone (up to an hour).

### By touch

On a phone, or on any touch screen (a Steam Deck's, a laptop's), a tap on a button, a tab, a fighter or a check box
does what a click does. One thing differs from the mouse: **a tap on a setting's row only picks it**, so that the blue
side says what it does and shows its choices; tap a choice there, or an arrow on the row, to change it. (A click on the
row takes its next choice, as Enter does.) A key's row in Settings > Keyboard is the same: choosing its key needs a
keyboard, whose Enter starts it. The choices on the blue side take mouse clicks too.

A finger that moves scrolls the page under it and never presses what it began on. A second tap right after a first
one, at the same place, only counts on what the first one tapped: it never presses what the first tap brought there (a
new screen's fighter, a dialog's button). By touch, Home, Fighters and Settings open as they did the first time, at their top; with keys
or a controller they come back to where you left them.

## On Linux

### Home

**Install** on Home takes your `.wua` and a folder (chosen in the launcher's own
file browser, or the system's picker), checks the PC (or phone), builds the game program for it from
the archive and installs the game with its menu entry, as `ttt2 --install`
does; then Home has **Play** and **Uninstall** (saves and added characters are kept unless you
tick them; of a save folder you chose with `TTT2_SAVE_DIR`, only the game's
own saves go). An install stopped once it has begun copying the game keeps the files copied so far: its end says
so, and Home offers **Resume** to finish it. While anything can be updated, the big button is **UPDATE** in Play's
place: it brings the launcher (the AppImage), the game program (when the launcher's version differs from
the program's) and the added fighters up to date, one after another; Play stays below it, unless
the game is of an older version than the launcher. While the game runs, however it was started, Play, UPDATE and
Uninstall wait for it to end. What the game writes when Play starts it goes
to `~/.cache/ttt2/game.log` (of its last start); when it stops with an error,
its last lines are shown on Home, below the game's name: attach that file to a report.

### Settings

**Settings** has four pages (on Windows a fifth, **Folders**):

- **Game**: the name the game shows for you in place of Player (typed on the keyboard, or with a controller on keys
  the launcher shows), the language the game shows its texts and menus in (English, French, German, Italian, Spanish
  or Russian: those the European Wii U game has; or Polish, the port's own translation), whether Jin, Devil Jin and
  Angel Jin transform instead of tagging (off by default; [Playing](PLAYING.md#jin-devil-jin-and-angel-jin)),
  whether fighters wait the Wii U version's two frames before acting on a button (Input delay), and whether buttons
  are drawn over the game to play by touch (On-screen gamepad: Automatic, Always or Off;
  [Playing](PLAYING.md#on-screen-gamepad)).
- **Display**: whether the game starts fullscreen, the resolution it draws at (on a computer from 640 × 360 up to 5120
  × 2880), whether an upscaler makes the picture larger (Upscaling: Off, FSR 3 or FSR 4; on ARM64 Linux Off,
  Snapdragon GSR 1, GSR 2 or FSR 3; on a phone Off, Snapdragon GSR 1 or GSR 2) and to what size (Upscale to) and how sharp
  (Sharpening), whether rays light the fights (Ray tracing: Off, Low or High; off), Neural Rendering (DLSS 5; off; for RDNA 4 cards, the AMD Radeon RX 9000 series), whether its picture
  fills a screen that is not 16:9 (Picture), how many frames a second it shows (Frame rate) and how the extra ones are made (Extra frames), how much detail the fighters you added are drawn with
  (Added fighters' detail: Reduced, Standard or Improved; with Improved it says how many of them have no improved
  models yet and need an Update), whether Arctic Dream has its deep snow (Deep snow), whether the fighters you pick
  stand on the select and VS screens as 3D models (3D Fighters on Select; on), and whether its
  shaders are compiled in the background and prepared before it starts. On a phone, Graphics chooses the resolution
  and 120 fps together (Low, Medium or High), only High turns the deep snow on; Upscaling and Ray tracing are choices of
  their own, which no Graphics changes. The game uses what is chosen here when it starts. Its own OPTIONS have most of
  these settings too, and [change them while it runs](PLAYING.md#in-the-games-own-options); this page shows such a change
  within a second.
- **Upscaling**: the game draws at Resolution's size and the upscaler makes the picture at Upscale to's size, which is
  also the window's. Upscale to offers Automatic (the display's size) and only the sizes at least as large as
  Resolution; while Upscaling is Off it is greyed and says so. Raising Resolution past it moves it up in the same
  change, with a note. With upscaling on, Resolution's Automatic draws at half of the target (960 × 540 for 1920 ×
  1080). Sharpening is FSR's own: Off, 25 %, 50 % (the default), 75 % or 100 %; with Snapdragon GSR it is greyed and
  says so. The higher frame rates work with it: each drawn extra frame is upscaled too, so at 120 fps upscaling costs
  the graphics card twice as much. FSR 3 works on any graphics card. FSR 4 is offered on x86-64 computers; it needs an
  AMD Radeon RX 9000 or 7000 (RX 6000 too) and AMD's own files, [which Set Up Game and Update download on
  Windows](#amds-fsr-4-files) and [Get FSR 4 gets on Linux](#fsr-4-on-linux-get-fsr-4); on any other card, or without
  them, the game uses FSR 3 and its log says why. Snapdragon GSR 1 and GSR 2 (Qualcomm's) are offered on ARM64 Linux and
  on phones and work on any graphics chip. GSR 2 gathers detail over several pictures, as FSR does, for far less time:
  smooth edges, and the one to choose for a small Resolution. GSR 1 costs the least, but it has only one picture and
  sharpens the steps in its edges too. On a phone, Automatic is the screen's size, 1920 × 1080 at most.
- **Frame rate**: 60 (the default on a computer), 120, 180 or 240 fps; on a phone 60 or 120. The game itself always
  runs at 60; above that it shows extra frames between its own. 120 needs a display of 100 Hz or more, 180 one of 150 Hz
  and 240 one of 200 Hz: on a slower one the game shows the highest of the lower rates that fits, and the row says what
  that is. A display slower than the rate (180 fps at 165 Hz) cannot show every picture, which the row says too. A
  settings file from before 0.11.0 keeps its choice: its 120 fps on reads as 120, off as 60.
- **Extra frames** on a computer: how the frames between the game's own are made. Drawn, the default, draws the stage
  again for each of them: the sharpest picture and a smooth camera and stage, but the fighters themselves stay at 60
  steps a second, and it costs performance: more work for the graphics card and the processor the higher the frame rate.
  Generated makes them from the finished pictures with AMD's FSR 3 frame generation, whatever Upscaling is set to: the fighters move smoothly too, but
  the picture is softer, and fast limbs, hits and effects can show ghosts. It spares the processor. On the graphics card
  measured (a Radeon RX 9060 XT) it costs less than drawing at 240 fps with upscaling, more at 120 fps without it, about
  the same at 120 fps with FSR 4; on integrated graphics it costs far more. At 60 fps the row is greyed and says so; on
  a graphics card that is too slow for it or lacks what it needs, the game draws the frames and
  its log says why.
- <a id="ray-tracing"></a>**Ray tracing** on an x86-64 computer whose graphics card has it, and as an experiment [on
  phones](#ray-tracing-on-a-phone) whose graphics chip has it: rays from the lamps, fires
  and sky each stage shows light the fight, in place of the game's own light, with real shadows and with colours that
  reach the fighters. Every stage has it, and so have the characters' intros, where the wall of lights behind them shines on them; menus keep the game's light. It is made while the fight loads: the VS screen can stay a little longer for it, 10 seconds at most. Off unless you turn it
  on; High also traces the light of more lamps and the shade where things meet, Low is a little faster. The launcher asks
  the installed game whether this PC's card can when Settings opens, and greys the row with the reason where it cannot;
  a game that cannot after all keeps its own light and says why in its log. It is hard work for the graphics card: with
  FSR 3, a Radeon RX 9060 XT holds 60 fps at 2560 × 1440 on Linux, so turn Upscaling on with it. It was made and tested
  on that card: other cards and Windows are untested, and on Windows the row is marked Experimental.
- **Neural Rendering (DLSS 5)** on an x86-64 computer with an RDNA 4 card (AMD Radeon RX 9000 series): the
  network of NVIDIA's DLSS 5 reworks the fight's picture; off unless you turn it on. The row is greyed with the reason
  where the game says this PC cannot run it (another graphics card, a driver that is too old) and until [Get Neural
  Rendering](#neural-rendering-dlss-5), the row under it, has made its files. It is a community project's work and not
  AMD's or NVIDIA's, needs your own `nvngx_dlssnr.dll`, and is experimental on Windows, which its row says there. With it
  the game draws 60 pictures a second; above that, extra frames must be Generated: while they are Drawn the game stays at
  60, which the rows say.
- **Keyboard**: the game's keys ([Playing](PLAYING.md#keyboard)).
- **Launcher**: the launcher's own language ([Languages](#languages)), sounds, motion, button prompts and text size.

Where the game keeps these settings: [Settings](PLAYING.md#settings).

### Fighters

**Fighters** shows where Steam has Tekken 7 and Tekken 8, or why one cannot be used, and a group for each game's
fighters (the installed game's first), with **Add** per fighter and **Add All**; each game's DLC fighters are in a
group of their own, with those your Steam account owns and **Add All Owned**. Above the groups, one **Add All Owned**
adds every fighter that can be added now from both games: their own and the DLC fighters your account owns. Tekken
8's fighters are added without Tekken 7 or any of its fighters. **Remove** takes one out again. A
Tekken 8 fighter whose moves could not be saved from Tekken 8 (a game update its helper does not know yet, or
nothing to run it hidden) is added with Heihachi's moves, says so and why, and is offered as an update once
their own can be saved (the creatures and wings only their own moves summon come with that update). What all added fighters share is made from each one's own game, so while one game is
uninstalled its fighters stay in the game but no other can be added: the launcher says so, and offers to
remove that game's fighters all at once. Tekken 3's group (Gon) appears below them: its header chooses the
Tekken 3 disc image he is made from and, optionally, his 3DS game's image for his look (the launcher checks each file
once it is chosen and remembers both). What adding a fighter does and needs: [Adding fighters](ADDING_FIGHTERS.md).

### Fighters on another computer

A computer that cannot have Tekken 7 or Tekken 8 (no Steam there, an ARM64 computer) can have the added fighters all
the same: they are added on your PC with the games and moved in one file. The other computer needs Golden Fist Launcher
and the installed game, nothing else.

1. On the PC with the games: **Fighters** > **Export to a File**. Every added fighter that can go into a file is
   ticked; untick those you do not want, choose **Export** and a folder (a USB drive, a shared folder). The file is
   `golden-fist-<date>.fighters` there; another file of that name is never replaced.
2. Take the file to the other computer. 24 fighters without extra outfits are about 1.1 GB.
3. There: **Fighters** > **Import from a File**, and the file. The launcher checks it and shows who is in it; ticked
   are those who are new or newer there, and a fighter who cannot be imported says why. **Import** puts them in, then
   makes the select screen's pictures again, which takes a minute or two.

**Cancel** keeps the fighters imported so far, whole, and everybody who was there before. A fighter keeps their place on
the select screen on every computer: when another fighter already has that place, the launcher says whom to remove
first. Importing needs neither Steam nor Tekken 7 or 8; adding fighters from the games stays on the same screen
wherever they are there.

> [!WARNING]
> The file holds files made from your own games, as the packs do: it is for your own computers only. Never upload or
> share it.

**Updates.** A new version can have newer packs of some fighters, and making those takes the game the fighter comes
from. Where that game cannot be used, the launcher does not offer an update: it says **New export needed**, on
**Home** (whom, and what to do), on **Fighters** and in the fighter's own detail. Update them on the PC with the games,
export them again there and import that file here. Until then they stay in the game as they are; only when the pack
format itself changed does the game leave them out, and the launcher says that too. It says the same right after
importing a file whose fighters are older than the launcher's, and before updating the launcher when the new version is
known to have newer packs. Home's **UPDATE** leaves these fighters out. Exporting a fighter who is not up to date says
so: update first, since the other computer cannot.

On an ARM64 computer a file is the way that always works. Adding fighters from the games is on the same screen there too
and takes what Steam's games take on such a computer: a translator for x86-64 programs (FEX, with muvm on Fedora Asahi
Remix), with which the importer also runs Tekken 8's own unpacking code. Each game must be able to start there, since
the importer has it save its fighters' movesets once; whether it does is up to Steam and Proton on ARM64, and that step
has not been tried there yet.

### What it needs

The AppImage (and the `.tar.gz`) brings what builds the game program: Clang and
LLD, the C and C++ libraries' development files, and SDL 3, shaderc, OpenSSL,
zstd and zlib, which are linked into the game. Your PC needs no compiler and
none of those libraries, only the Vulkan loader and driver that every game
needs; so it works on image-based systems too, whose package manager cannot
add to the system (SteamOS, Fedora Atomic and Bazzite, openSUSE MicroOS and
Aeon). The launcher checks the processor and free space first. That compiler
is used on every system, so that every player's game is built by the one it is
tested with; to use another (Clang, or GCC 15 or newer), start the launcher
with `TTT2_COMPILER` naming it: it compiles, and the launcher's links.
`usr/lib/ttt2/kit/bin/ttt2-build install GAME FOLDER`, in the unpacked
`.tar.gz`, does the same in a terminal; `ttt2-build check` alone only checks
that this PC can build the game program. A game that is up to date is offered
no update: to build it again with another compiler, or with the launcher's own
again, delete the file `.ttt2-build` in the game's folder, and Home shows
**UPDATE**.

A launcher you build yourself has a kit for your own PC's Clang (or GCC 15+)
and SDL 3, shaderc, Vulkan, OpenSSL 3, zstd and zlib libraries; it shows the
command that installs what is missing. **Get FSR 4** and **Get Neural
Rendering** still build their parts with your PC's own CMake and compiler: on
an image-based system those must come from a toolbox or distrobox container.

On a 64-bit ARM PC it does the same, and the game
program it builds is an ARM64 one. The game relies on x86-64's memory order:
the order in which its threads see each other's data. Where the kernel can
switch that on for a program (Asahi Linux on Apple silicon), the game program
asks for it when it starts; elsewhere `ttt2-build` compiles the game's code so
that it keeps the order itself. The check's log says which (`memory order:`).

### The AppImage

The launcher in the AppImage has SDL 3 built in and needs nothing of the system but
glibc 2.39 and GCC 14's libstdc++ or newer (Ubuntu 24.04, Debian 13, Fedora
40 and newer releases, and rolling distributions). There is one for x86-64
(`Golden_Fist_Launcher-x86_64.AppImage`) and one for 64-bit ARM
(`Golden_Fist_Launcher-aarch64.AppImage`), each for any processor of its kind;
each updates itself to the same one of a newer release. It opens the display's
and sound's libraries when it starts, and so does the game program it builds,
which needs no more than glibc and the Vulkan loader. How the AppImage is made: [Building from source](BUILDING.md#the-appimage).

What adding fighters runs is in it too, for systems where nothing can be installed (SteamOS, Bazzite, Fedora
Silverblue): Python with numpy and Pillow, and gamescope, which runs Tekken 7 and Tekken 8 hidden. Your own gamescope
and `pactl` are used first where you have them; without `pactl` the launcher makes the silent sound output itself,
through the system's `libpulse.so.0`. The gamescope in the AppImage needs three things of the system: Xwayland (when
it is missing, the Fighters screen says so), the graphics card's Vulkan driver and Vulkan's loader. The Python in it
reads none of your own Python packages or settings; to use another one, start the launcher with `TTT2_PYTHON` naming it.

### Updates

The AppImage updates itself. When it starts, and when its window is back in
front after six hours, it asks GitHub for this repository's newest release; when
that is newer, a notice on Home says so, with **What's New** (the release's
page), and Home's **UPDATE** gets it before the game program and the fighters
(before the game is installed, the notice's own **Update** does). It downloads
the new AppImage (with curl or wget), checks it, puts it in place of the
AppImage you started and opens it; a new one that ends before it shows its
window is replaced by the old one again. Each launcher checks that a new one is the release's version before it
replaces anything ([Releases](BUILDING.md#releases)).

Both launchers also know what `main` has that their build lacks, before a
release brings it: each knows the commit it was built from (Git's, when it is
built; the Windows `.exe` keeps it in its files) and asks GitHub
what `main` has beyond it (`tools/characters/launcher.py main`). Fighters `main`
gives a newer pack show **Newer on main**; it
comes with the next release. (No notice counts `main`'s changes: a
release's own pull request is merged after its build.) A build of commits never
pushed shows nothing.

## On Windows

The Windows launcher is the same program as the Linux one ([On Linux](#on-linux)), with the same
three screens: **Home** (Play, or UPDATE while the launcher, the game program or
an added fighter can be updated), **Fighters** (the characters as the shared
importer finds them: Tekken 7, Tekken 8 and Steam; Add, Update and Remove per
fighter, Add All, the DLC with what Steam says you own) and **Settings**
(the same Game, Display, Keyboard and Launcher pages as on Linux, the keys written to keyboard.ini as there, and
**Folders**). A task shows
its progress and Cancel at the bottom of the window, an update on Home; one that failed has Details there, which
opens its whole reason and its log on Home (Try Again starts the same task again, Close goes back).

### Starting from a release

For Windows 10/11, x64:

1. Download `Golden_Fist_Launcher-x86_64.exe` from the newest release and put it
   in a folder of yours (not Program Files: it replaces itself when it updates).
2. Double-click it. The first start unpacks the launcher's files into
   `%LOCALAPPDATA%\TTT2Ultimate\launcher` and gets its private Python ready
   in the launcher's window (**Getting the launcher ready**); later starts open
   the launcher at once. (When that
   path has letters beyond plain ASCII, as a user name such as José gives it,
   the files go to `%PUBLIC%\TTT2Ultimate\launcher` instead: see
   [the project ZIP's start](#starting-from-a-downloaded-project-zip) for why such letters break a build.)
3. Continue with **Set Up** as in [step 3 of the project ZIP's start](#starting-from-a-downloaded-project-zip). The tools, the build
   and the generated code stay in that folder too (plan its 30 GB on that drive).

The `.exe` is not code-signed, so Windows Defender may flag a new release by guess: see
[The Windows launcher](BUILDING.md#the-windows-launcher).

### Updates on Windows

The release launcher updates itself. With a newer release known, a notice on
**Home** says so, with **What's New** (the release's page), and Home's big
button is **UPDATE**: it updates the launcher, which then goes on with the game
program, built again on this PC with the new version's changes, and with your
added fighters. (Before the game is set up, the notice's own **Update** updates
the launcher alone.) The launcher's part downloads the new `.exe` beside the one
you started, checks it (its size, GitHub's SHA-256, that it is a 64-bit Windows
launcher and its files are of that version), puts it in that one's place and
opens it: it unpacks its files over the old ones, keeping everything else there.
Anything failing, or Cancel, leaves the `.exe` as it was. Fighters `main` gives
a newer pack show **Newer on main**, as in the Linux launcher ([Updates](#updates)).

When Set Up Game or UPDATE fails, the launcher names the checks that failed or
the build's first error; **More** on Home opens the whole log (**Open Latest
Log**).

### Test builds

A test build (an `.exe` made on a branch other than `main`, for testers) follows
its branch instead: when the branch has newer commits, the notice says so with
**Update**, which downloads the newest commit's files from GitHub, puts them in
place of the ones the `.exe` unpacked and opens the launcher again: a fix pushed
to the branch reaches testers without a new `.exe`. Changes to the launcher's
own program need a new test build; Update then says so and changes nothing. A
game built from older files then gets **UPDATE** on Home. One stopped half-way
is unpacked again from the `.exe` when it is next started.

### Starting from a downloaded project ZIP

For Windows 10/11, x64, without the release `.exe`:

1. Download this branch as a ZIP and **Extract All** into a writable folder
   whose path has only plain letters and is short, such as `C:\TTT2`: not in
   OneDrive (30 GB would be synced). The first start and Set Up Game refuse
   a path with letters such as à: CMake runs some build steps through batch
   files it writes in UTF-8, which `cmd.exe` reads in the console's code
   page, so such a letter turns into others and the step finds no folder.
2. Double-click **Start Golden Fist Launcher.cmd** in that folder. The first start
   downloads and verifies a private Python runtime, then builds the launcher
   from the folder's files, once (a few minutes; a small window shows how far
   it is): with the C compiler, CMake, Ninja and SDL 3 that Set Up Game uses
   (SHA-256 or version pinned, downloaded where missing into `local\` and
   `third_party\windows\` as Set Up Game does, and shared with it), in
   `%LOCALAPPDATA%\TTT2Ultimate\launcher-build`. Later
   starts open the launcher at once; it is built again only when its files
   change. When it cannot be built, that window says why, with **Open log**
   (`local\launcher-build.log`) and **Try again**; the release's
   `Golden_Fist_Launcher-x86_64.exe` needs no build. No Python installation,
   Git installation, terminal commands or second project download are needed.
3. Choose **Set Up** on Home, then your own European Wii U Tekken Tag Tournament 2 `.wua` containing
   update v16 and an installation folder in the launcher's file browser (Windows'
   own pickers are one button away there), and confirm with **Set Up Game**.
4. Leave setup running while it downloads missing tools, prepares libraries,
   checks your game executable, builds and installs the Windows game.
5. Choose **Play** when setup completes. To add fighters, open Steam, close Tekken 7 and Tekken 8,
   open **Fighters**, and choose a fighter and **Add**, or **Add All**. Tekken 8's
   fighters require Tekken 8.

### The first setup

The first setup needs internet, a graphics driver with Vulkan 1.3 (it says so
before building when this PC's has none: the newest one from the graphics
card's maker brings it, except for cards too old for the game), an x86-64-v3 CPU and
substantial free disk space for the tools, generated build and game.
On a processor that lacks part of x86-64-v3 (AVX2, FMA and what came with them:
Intel's before Haswell, AMD's before Excavator) the launcher names what is
missing before it downloads or builds anything. A newer processor can look so
too: in a virtual machine that does not pass its features on, or with AVX
switched off in Windows or the PC's firmware settings.
It can take a while; keep the extracted project folder for future updates.
Downloads are private to ignored `local/` folders. Python, LLVM-MinGW and MinGit
archives are SHA-256 pinned; Python packages are version pinned. Existing
project files are reused; the game and its assets are never downloaded.
Setup logs remain under the selected data folder. The game archive is kept.

### AMD's FSR 4 files

Set Up Game, Update and More > Build also get AMD's FSR 4 files, as AMD
signed them, from the FidelityFX SDK 2.4.0 on GitHub: `amd_fidelityfx_loader_vk.dll`
(39 KB) and `amd_fidelityfx_upscaler_vk.dll` (36 MB), with AMD's licence for them
(`license.md`) beside them, in the data folder's `fsr4`
(`%LOCALAPPDATA%\TTT2Ultimate\fsr4`). Each is pinned to its SHA-256 in
`tools/windows-bootstrap.lock.json` (`fsr4`) and checked; one that is there and
right is not downloaded again. They are never part of this project or a
release. When they cannot be downloaded, the setup says why and goes on: the
game uses FSR 3 in place of FSR 4 until a later Update gets them. The game
loads them only when Settings > Display > Upscaling is FSR 4. There is nothing
more to do for it on Windows, so Settings has no Get or Remove row for FSR 4 there.

### FSR 4 on Linux: Get FSR 4

AMD makes FSR 4 for Vulkan only for Windows (the two DLLs above). On x86-64
Linux the game runs them through [ffx-vk-linux](https://github.com/DuIslingr/ffx-vk-linux),
a library from outside this project (MIT) that loads AMD's unchanged Windows
DLLs into a Linux program. With Settings > Display > Upscaling on FSR 4, a
**Get FSR 4** row follows it: it downloads ffx-vk-linux (its `portable`
branch with the RDNA 4 fixes of its pull request #1), the SPIRV-Tools it
builds with, AMD's two DLLs and AMD's licence, checks every file against
`tools/characters/ttt2char/fsr4.lock.json`, builds the library with the PC's
own compiler and CMake (about 40 MB downloaded, under a minute), and puts it
with AMD's files in `~/.local/share/ttt2/fsr4` (`bridge.ini` there records
what was built). Nothing of it is part of this project or a release. The
building needs CMake 3.20 or newer, Ninja (or Make), pkg-config and the
headers of OpenSSL, libdrm and Vulkan; when one is missing, the task says
which and the command that installs them, for example
`sudo pacman -S --needed cmake ninja pkgconf openssl libdrm vulkan-headers vulkan-icd-loader`
(Arch), `sudo apt install cmake ninja-build pkg-config libssl-dev libdrm-dev libvulkan-dev`
(Debian, Ubuntu), `sudo dnf install cmake ninja-build pkgconf-pkg-config openssl-devel libdrm-devel vulkan-loader-devel vulkan-headers`
(Fedora), `sudo zypper install cmake ninja pkg-config libopenssl-devel libdrm-devel vulkan-devel vulkan-headers`
(openSUSE). Downloads stay in `~/.cache/ttt2/fsr4/downloads` for the next
time; Cancel stops it and changes nothing. Once the files are there the row
says where and reads **Get FSR 4 Again**; a newer launcher that pins another
version shows **Update FSR 4**. **Remove FSR 4**, under it and there as long as
the files are, whatever Upscaling is on, deletes them and the downloads after a
question; Upscaling keeps its choice. The game checks AMD's files and the library
before it loads them, and uses FSR 3 (saying why in its log) without them.

The game can do all this itself: choosing FSR 4 in its [OPTIONS >
GRAPHICS](PLAYING.md#in-the-games-own-options) without the files starts the
launcher's Get FSR 4 without a window (`ttt2-launcher --get-fsr4`), with half
of the processors so that the game runs on undisturbed. For that the launcher
writes where it is to `~/.config/ttt2/launcher-program` at each start.

### Neural Rendering (DLSS 5)

DLSS 5 is NVIDIA's neural rendering. [DLSSNR-AMD](https://gitlab.com/mochizuki0323/DLSSNR-AMD), a community project
(MIT), runs its network on RDNA 4 cards (AMD Radeon RX 9000 series); neither AMD nor NVIDIA makes or supports that.
Nothing of it and nothing of NVIDIA's is part of this project or a release. The network itself is in `nvngx_dlssnr.dll`,
which comes with games that have DLSS 5: you need your own copy, version **310.9.16** or **310.8.0** (no other works).
NVIDIA licenses that file for use with its own graphics cards.

**What it needs**: an x86-64 computer, an RDNA 4 card (AMD Radeon RX 9000 series) with Mesa 26.2 or newer (Linux) or AMD
Software 25.10.2 or newer (Windows, where it is experimental: it has not been tried with AMD's own driver there yet).
Other cards are not supported. The launcher asks the installed game whether this PC can run it when Settings opens
(`--dlss5-check`), in the background. A Radeon RX 9060 XT just holds 60 fps with it at 2560 × 1440 on Linux; where the
graphics card is too slow, the game leaves parts of it out for that run, and says so in its log.

**Get Neural Rendering** (Settings > Display, under Neural Rendering) opens the file browser for your
`nvngx_dlssnr.dll`, checks it, and only then downloads the pinned source of DLSSNR-AMD (2.4 MB, from GitLab) and on
Linux the shader compiler glslang (7.8 MB, from GitHub), checks both against
`tools/characters/ttt2char/dlss5.lock.json`, builds the game's plugin (`plugins/nr`) and the engine's shaders on your
PC, and has the engine's own extractor make the network's files from your DLL, which is only read. Everything goes into
the data folder's `dlss5` at once at the end (`~/.local/share/ttt2/dlss5`, `%LOCALAPPDATA%\TTT2Ultimate\dlss5`, about
270 MB); `dlss5.json` there lists every file with its SHA-256, which the game checks at each start. Last, the installed
game gets the graphics driver ready for it (`--dlss5-prepare`: half a minute on Linux, longer on Windows), so that its
first start does not have to. Cancel stops it; up to that last step it changes nothing.

- **Linux** builds it with the PC's own CMake 3.20 or newer, Ninja (or Make), C++ compiler and Vulkan headers; when one
  is missing, the task says which and the command that installs them, for example `sudo pacman -S --needed cmake ninja
  clang vulkan-headers vulkan-icd-loader`.
- **Windows** builds it with the tools and libraries Set Up Game prepared, glslang among them; when they are not
  complete, the task says so. Its log is with the other setup logs.

After an update of the launcher and the game the plugin may have to be built again: the row then reads **Update Neural
Rendering**, which keeps the network's files and does not ask for the DLL. When the game stops while it is starting it
(a driver that crashes, say), it leaves Neural Rendering off from then on; the switch shows it off with the reason, and
turning it on tries again. The downloads kept for the next time are in `~/.cache/ttt2/dlss5` (Windows: `local\dlss5` in
the launcher's folder).

**Remove Neural Rendering**, the row under it, is there as long as any of its files are, also when they are damaged or
this PC cannot run it any more (another graphics card, say). It says how much space it frees and asks first. Then it
turns Neural Rendering off and deletes what Get Neural Rendering made: the files in the `dlss5` folder, the downloads,
and what the game prepared for it (`~/.cache/ttt2/nr`, `%LOCALAPPDATA%\TTT2Ultimate\cache\nr`). It does not touch your own
`nvngx_dlssnr.dll`, and it leaves files in those folders that the launcher did not make. While the game or a task runs
it is greyed. When a file is in use, the launcher says which; close what uses it and choose Remove again.

### The launcher Set Up Game builds

Set Up Game also builds the launcher there: `build-windows-tools/launcher/ttt2-launcher.exe`
(SDL3.dll beside it), from the same sources as the release `.exe` and the program
the ZIP's first start makes (those are built with other compilers and C++ libraries:
the release `.exe` with MinGW-w64's GCC, Set Up Game and the ZIP with LLVM-MinGW).
The launcher of releases up to 0.8.0 that an older Set Up Game left at
`build-windows-tools/ttt2-launcher.exe` is removed by the next Set Up Game. The ZIP startup path obtains a private Python automatically (its Tk
draws only the first start's progress window); developer launches can also use an
installed Python 3 (`python launcher/windows/main.py` builds and starts the
launcher as the ZIP's first start does). Setup obtains numpy and Pillow. Set
`TTT2_PYTHON` to a Python executable to override automatic discovery.

### Windows' own parts

Windows'
own parts stay: Set Up, **More** on Home (Build / Rebuild, Install from Wii U
Source, Update Installed Game, Set Up Again…, the logs) and **Folders** in
Settings. It calls the existing Windows
build scripts, native installer, and shared character importer, and needs nothing
beyond the private Python it gets itself. Set Up Game prepares the build tools automatically from the extracted project.
Keep the project folder for rebuilds. The compiled launcher executable can also
be opened from its build folder after setup.

### Folders and logs

It detects the existing development archive, extracted title, fighter packs,
saves, and CMake toolchain. To change them, use **Settings** > **Folders**
(**Browse…** or **Default** for each), then **Save Folders**.
Development configuration is saved in ignored `local/windows-launcher.json`;
other layouts use `%LOCALAPPDATA%/TTT2Ultimate/launcher.json`. The data folder must
end in `TTT2Ultimate` so runtime settings and launcher settings use the same place.
Explicit fighter/save paths are passed to both the game and importer. Packs
marked **Update ready** still load: this compares revisions from the shared
importer and never automatically rebuilds anything.

Task/game logs are saved under the selected data folder's `logs/` directory;
the launcher's own messages are in `local/launcher.log` of its files' folder (the
release's in `%LOCALAPPDATA%`, the project ZIP's), or beside the executable when
it was not started with one. The window does not close while a task runs.
Import cancellation requests cleanup and
keeps completed extraction data. Only the release `.exe` updates itself (a
project ZIP is updated as a whole); the Linux uninstall is not part of the
Windows launcher.

## On Android

The Android app is the same launcher, its screens and their routes ([By touch](#by-touch) for a finger); how it is
built and how its parts fit: [the Android app](../android/README.md). Its own rows are in Settings > Launcher.

### Vulkan driver

**Settings > Launcher > Vulkan driver** chooses what draws the game; the game takes it when it starts:

- **Automatic** (the default): Mesa's Turnip, which comes with the app, on the Adreno GPUs it runs, else the phone's
  own driver.
- **The phone's own**: always the phone's driver.
- **A driver you installed**, by its name: for a newer Turnip that came out after the app, or one made for your GPU.
  It is someone else's code, which you choose to run.

**Install a driver…** below it opens Android's file picker. It takes the package emulators take
([libadrenotools](https://github.com/bylaws/libadrenotools)' custom drivers, as
[AdrenoToolsDrivers](https://github.com/K11MCH1/AdrenoToolsDrivers/releases) and
[freedreno_turnip-CI](https://github.com/whitebelyash/freedreno_turnip-CI) publish them): a `.zip` with the driver's
`.so` (Qualcomm's packages have several) and a `meta.json`:

```json
{"schemaVersion": 1, "name": "Turnip (Mesa 26.2.8)", "description": "...", "author": "...", "packageVersion": "1",
 "vendor": "Mesa", "driverVersion": "Mesa 26.2.8", "minApi": 28, "libraryName": "libvulkan_freedreno.so"}
```

`libraryName` is the library the app opens; `minApi` the oldest Android it needs (as an API level). A driver's `.so`
alone is taken too. The app copies the package into its own files and refuses what is not a 64-bit ARM library, a
package without the library it names, one for a newer Android, or one installed already. Then it tries the driver
in a process of its own (a crash there ends only that process): it must open with a Vulkan device and pass the GPU
check's verdict. The row then says the device, its Vulkan version and the driver's version
("Turnip (Mesa 26.2.8): checked on Turnip Adreno (TM) 618 · Vulkan 1.3.354 · turnip Mesa driver Mesa 26.2.8"), and the
driver is offered in Vulkan driver; a refused one is not kept, and the row says why. `tools/android/turnip.sh` builds
Turnip from another Mesa release (`MESA_VERSION`, `MESA_SHA256`) and writes it as such a package.

When the game starts with a driver you installed and it does not start there (it fails, or ends the game's or the
shaders' process), the game runs on Automatic, Vulkan driver is set back to Automatic, the game says which driver
failed and the launcher says why. One that starts but makes no picture (Android's Vulkan loader makes the swapchain
from the driver's answers, and it cannot, whichever way the game asks) ends the game at once; the launcher starts it
again on Automatic. Where Automatic or the phone's own driver makes no picture, the game ends too, and the launcher says
so and to choose another driver. **Remove
{name}** (one row per driver, pressed twice) takes a driver out of the app; if the
game takes it, Vulkan driver goes back to Automatic. Pipelines are kept for each driver apart: Prepare shaders before
playing makes them for the driver chosen (another driver's are of no use to it), and a driver chosen again finds its
own. The GPU check checks the driver chosen, and runs again by itself when you choose another or the app is updated; where
it says that the game cannot run, Home says so and why before you install the game. On
Linux and Windows the game uses the PC's own driver: there is no such row.

### Ray tracing on a phone

**Settings > Display > Ray tracing** (Off, Low or High) is there on phones too, marked Experimental: the fights lit by rays
from each stage's own lamps, fires and sky, [as on a computer](#ray-tracing). It is off unless you turn it on, and no
Graphics setting turns it on.

- **It needs a phone whose Vulkan driver offers ray queries** (`VK_KHR_ray_query`), for example one with an Adreno 740, an
  Adreno 750 or an Adreno of the 800 series. The app's GPU check finds out, for the driver the game takes; where that one
  cannot, the row is greyed and says what is missing. Another driver may have it: choose it in [Vulkan
  driver](#vulkan-driver) and the row follows. While the check runs, the row says so.
- **It is slow.** The light was made for a computer's graphics card, and it is very hard work even for the fastest phones:
  expect far fewer frames a second, a hot phone and a battery that empties quickly. On a Snapdragon 8 Gen 3 (Adreno 750)
  a practice fight on Winter Palace ran at about 12 fps at 1280 × 720 on Low, and at 12 to 14 from 960 × 540. Try Low
  first, and lower the Resolution.
- An installed game that another version of the app built does not know the setting: update the game first.

If the picture looks wrong, turn it off, and [tell us](https://github.com/Petexy/Golden-Fist-Launcher/issues) with the GPU
check and the game's log (both have a Share row in Settings > Launcher).

## Languages

The launcher shows its texts in English, French, German, Italian, Spanish, Russian or Polish: **Settings > Launcher >
Language**, each named in its own language. **System** (the default) is your system's language when the launcher has
it, else English (Linux: `LANGUAGE`, `LC_ALL`, `LC_MESSAGES`, `LANG`, in that order; Windows: the display language).
It changes at once and is kept in `launcher.ini` (`language=`, beside `display.ini`). The game's own language is the
other setting, Settings > Game > Language. What the launcher writes to its logs and to a terminal stays English, and
so do messages the system or another program gives it (a folder that cannot be read, a compiler's error), names, and
key names such as Enter and Esc.

Every text has a key and its English, which is the source: the English is in the code where the text is used, as
`tr("home.play", "Play")` or, for a text that changes with a number, `trn("fighters.added", n, "{n} fighter added",
"{n} fighters added")`. The Python programs the launcher starts (the Windows setup and updates, the importer's
progress lines) do the same with `launcher/i18n/launcher_texts.py`, in the language the launcher passes them
(`TTT2_TEXT_LANGUAGE`). `launcher/i18n/en.txt` lists every key with its English; it is made from the code:

```sh
python3 launcher/i18n/extract.py            # en.txt anew, after a text was added or changed
python3 launcher/i18n/extract.py --check    # what the tests run: en.txt is current, every catalog fits it
python3 launcher/i18n/extract.py --json     # every text with where it is used
```

Each other language is a catalog, `launcher/i18n/<code>.txt` (UTF-8), built into the launcher:

```
# comments and blank lines
home.play = Spielen
fighters.added[one] = {n} Kämpfer hinzugefügt
fighters.added[other] = {n} Kämpfer hinzugefügt
```

One text per line: its key, `=`, the text. `{name}` is a value the launcher puts in (a number, a name, a folder),
by name and in any order the sentence needs; `{{` and `}}` are braces; `\n` is a new line, `\\` a backslash and
`\s` a space at a text's start or end. A text that changes with a number has one line per plural form the
language has, as CLDR counts them: English and German `one` and `other`; French, Italian and Spanish `one`, `many`
and `other`; Russian and Polish `one`, `few`, `many` and `other` (`one` is also 21, 31 ... in Russian, so it says
`{n}` too). A key a catalog lacks shows in English. The check fails on a key `en.txt` does not have, on other
placeholders than the English, on a plural text without each of the language's forms, and on a line it cannot read.

To try a catalog without building: `TTT2_LAUNCHER_I18N_DIR=<folder with code.txt files>` makes the launcher read the
catalogs there instead of its own, and `TTT2_LAUNCHER_LANGUAGE=<code>` starts it in that language without changing
Settings. `TTT2_LAUNCHER_LANGUAGE=qps` is the test language: every English text marked with brackets, its letters
accented and a third longer, to see on the screen a text that does not go through the catalog (it shows plain) or
does not fit.

To add a language: its code and own name in `kLanguages` (`launcher/core/i18n.h`; the game's languages are in
`runtime/src/host/game_settings.h`), its plural rules in `plural_category()` (`launcher/core/i18n.cpp`),
`launcher_texts.py` and `extract.py`'s `PLURALS` and `LANGUAGES`, an empty `launcher/i18n/<code>.txt` in
`TTT2_LAUNCHER_CATALOGS` (`launcher/core/CMakeLists.txt`: the catalogs built in), and the letters it needs in the
fonts: Barlow has Latin letters, Fira Sans Cyrillic ([fonts](../launcher/ui/fonts/README.md)); a script neither has
needs a font of its own beside them.

## Known limits

The launcher draws text without shaping or bidirectional ordering: every character is drawn on its own, left to
right. Names in scripts that need either (Arabic, Hebrew, Devanagari ...), such as a folder's, still measure and
draw without breaking the rest of a line, but not as those scripts are written.
