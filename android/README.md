# The Android app

Golden Fist Launcher for Android: a launcher page, the game in a process of its own, and a GPU check. Android 13
(API level 33) or newer, arm64-v8a (phones) and x86_64 (the emulator). Played with a controller; the launcher also
works by touch ([By touch](../docs/LAUNCHER.md#by-touch): a tap on a setting's row picks it, its choices change it).

The app carries no part of the game and no fighters. The player chooses their own `.wua` in the app, and the game
program (`libttt2.so`) is built from it: for now on a PC (`tools/android/build.sh`) and imported in the launcher
("Import a game program built on a PC"), later on the phone itself. From a PC with adb it can also be put into the
app's own folder on the phone's shared storage, which the launcher takes it from (no root, no `run-as`, which some
phones' systems refuse):

```
adb push libttt2.so /sdcard/Android/data/io.github.petexy.goldenfist/files/libttt2.so
```

## Building

```
tools/android/build.sh arm64-v8a DEPS BUILD-arm64 [GENERATED]   # and/or x86_64
tools/android/apk.sh DEPS OUT arm64-v8a=BUILD-arm64 [x86_64=BUILD-x86_64]
```

`build.sh` fetches the pinned libraries (each checked by its SHA-256) and builds the GPU check
(`BUILD/libttt2check.so`) and, with `GENERATED`, the game (`BUILD/libttt2.so`). `apk.sh` makes
`OUT/golden-fist-launcher-debug.apk`, signed with a debug key it makes once in `OUT` (never in the repository).
Both scripts print their usage with `--help`.

## How it is made, and why

- **A script, no Gradle.** The app has no dependencies beyond SDL's Java part, so the SDK's own tools are enough
  (aapt2, javac, d8, zipalign, apksigner): nothing more to download and pin, and the entries go in a fixed order with
  fixed times, so the same inputs make the same unsigned APK.
- **SDL 3's Java part from the pinned SDL source** (the one `build.sh` fetches): the Java and native halves of SDL
  must be the same version, and the native half is in `libttt2.so`.
- **The game in its own process** (`android:process=":game"`). The runtime starts once per process (its threads,
  guest memory, statics), so the process ends when the game does; a crash there leaves the launcher standing.
- **The game as a shared object loaded from the app's storage.** An app may not start programs from its own files,
  but it may load a library from them: `GameActivity` makes `files/game/libttt2.so` read-only first (Android 14
  refuses code an app could still change) and `System.load`s it; SDL then calls its `SDL_main`. The library exports
  only `SDL_main`, `JNI_OnLoad` and SDL's `Java_*` functions (`runtime/src/android/app.map`). On Android the
  builder's kit links the same way (`launcher/builder/kit_ini.cmake`); a PC's link is unchanged.
- **The `.wua` is never copied.** The system's document picker (`ACTION_OPEN_DOCUMENT`) gives the app a lasting
  read permission; the game gets the open file as `/proc/self/fd/N` and reads it in place
  (`runtime/src/android/descriptor_stream.h`). No storage permission, no 15 GB copy.
- **Paths:** `HOME`, `XDG_CONFIG_HOME`, `XDG_DATA_HOME` in the app's files, `XDG_CACHE_HOME` in its cache: the
  game's `game.ini`, saves and shader cache stay inside the app. `files/env.txt` (lines `NAME=value`) adds
  variables for tests.
- **Sound, controllers, window:** SDL 3 (AAudio; Android's controllers). Landscape either way up, turning with the
  phone (the game turns its image for the screen itself, so the display hardware shows it without the GPU's help;
  docs/ARCHITECTURE.md); immersive fullscreen into the cut-outs;
  the screen kept on. Back once shows a hint, twice within two seconds leaves the game; a controller's buttons are
  always the game's. In the background the game keeps no surface and holds still (no vertical blanks for its main
  loop, no sound frames: it costs no processor time there); back in front it makes a new surface and goes on.
- **GPU check** (`runtime/src/android/gpu_check.cpp`, its own process so that a driver crash ends only it): the
  driver, its Vulkan version, each feature the renderer needs, the ways around what is missing, and a verdict. The
  game's own log says which ways it took. It ends with the game's first system calls (the memory-order `prctl`,
  the fast-cores `sched_setattr`), made the game's way: every process of an app runs under Android's system-call
  filter, so the check shows they are allowed. It is exported (it only shows a report), so
  `adb shell am start -n io.github.petexy.goldenfist/.GpuCheckActivity` runs it even on a locked phone; its lines go
  to logcat (tag `GoldenFist`).
- **Vulkan drivers the player installs** (Settings > Launcher > Install a driver…; [Vulkan
  driver](../docs/LAUNCHER.md#vulkan-driver)): `DriverStore.java` copies the picked package (libadrenotools'
  format: a `.zip` with `meta.json` and the driver's `.so` files, or one `.so`) into `files/drivers/ID/` (ID: the
  start of the library's SHA-256), its libraries read-only, and has the `:check` process open it through
  libadrenotools (`DriverStore.openCustom`, `runtime/src/android/driver.cpp`) and run the GPU check on it; only a
  driver that answered there with the game's verdict is offered (`driver.txt`, `state = ok`). As the game starts,
  `GameActivity.chooseDriver` opens it again and makes a device with what the game needs. If that fails, or the
  process ends there (a mark in `files/logs` left behind), or the game stops before its first frame (no swapchain
  line in its log), the game takes Automatic, `android.ini` is set back to `auto`, and the game (a toast) and the
  launcher say why (`files/drivers/fallback.txt`). A driver that made no swapchain, in a game the player left, only
  sets the setting back. Each driver keeps its own pipeline cache (`pipelines-KEY.bin` beside `pipelines.bin`,
  swapped as the driver changes), so Prepare shaders makes the pipelines for the driver the game will take. The
  game's log names the driver (`ttt2: Vulkan: from custom driver "NAME" (...)`).
- **A game program from elsewhere** (the Import button's picker, or the shared-storage folder above) is checked
  before it replaces the one there: a 64-bit shared object for this phone's processor, and whole (its section table
  ends within the file: a copy cut short is refused). The folder is looked at while the launcher is shown, and a file
  only taken once it has stayed the same for two seconds (adb writes it in place).
- **Logs the player can share:** the game writes `files/logs/game.log` (the one before is `game-previous.log`),
  naming among other things each controller and whether SDL knows its buttons; the launcher shows the last run's
  last lines and shares the log through the system's share sheet or saves it into a folder the player picks. Its
  lines also go to logcat as they are written (tag `ttt2`: `adb logcat -s ttt2`), for phones whose app storage adb
  cannot read (no root, `run-as` refused by the system).
- **Prepare shaders before playing** (Settings > Display, on by default, as on the PC): Play first runs the game
  program's `--precompile` in the app's `:shaders` process (`ShadersService`, its lines in `files/logs/shaders.log`
  and its end in `shaders.status`, followed by the launcher's "Preparing shaders" task; bound by the launcher while
  it is in front, so that the system gives it the cores the launcher has, not a background process's), then the
  game. It makes the
  pipelines of the shaders' record the game keeps in its data (`files/home/data/ttt2/shaders.rec`, which "Clear
  cache" leaves; docs/ARCHITECTURE.md) into the caches: after a game update or an emptied cache the first play does
  not stop for them. Off, the game makes them in the background as it starts.

## What the APK holds, and its licences

| Piece | Licence |
|---|---|
| Our Java, resources, icon and the GPU check (`libttt2check.so`) | MIT (this repository) |
| SDL 3's Java part (`org.libsdl.app`, compiled into `classes.dex`) | zlib |
| LLVM's libc++ in `libttt2check.so` (static, from the NDK) | Apache-2.0 WITH LLVM-exception |

The game program the player builds (never in the APK) also holds SDL 3 (zlib), zstd (BSD-3-Clause), OpenSSL's
libcrypto (Apache-2.0), shaderc with glslang and SPIRV-Tools (Apache-2.0, BSD-3-Clause and others), ZArchive (MIT-0),
AMD's address library (MIT) and the NDK's libc++ (Apache-2.0 WITH LLVM-exception); it uses the system's zlib and
Vulkan loader. `THIRD_PARTY_NOTICES.md` lists them with the rest of the project's.

## Tests without hands

`tools/android/padtool.c` is a controller made with Linux's uinput (an Xbox 360 pad to the system) that presses a
route's buttons, waiting for the game's log to reach each anchor (`TTT2_TRACE_ENTRIES=1` in `files/env.txt`). It
runs as root (the emulator's `adb root`); build it with the NDK's clang, as its header says. Each line of its log
starts with the time of day, to match a screen recording (`adb shell screenrecord`). A route written for a run
without a controller needs one menu step more with one: the title offers VS Battle once a second device (the
keyboard counts) is there, and the Offline menu's cursor stops on it.
