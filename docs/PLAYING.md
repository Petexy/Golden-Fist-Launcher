# Playing

Everything about the game itself: which copy you need, how to start it, its controls and settings, and what the
port does differently from the Wii U game. [Golden Fist Launcher](LAUNCHER.md) sets most of this up for you;
Practice mode's additions have a page of their own: [Practice](PRACTICE.md).

## Contents

- [Your copy of the game](#your-copy-of-the-game)
- [Starting the game without the launcher](#starting-the-game-without-the-launcher)
- [Picture and frame rate](#picture-and-frame-rate)
- [Controls](#controls)
  - [Keyboard](#keyboard)
  - [Gamepads](#gamepads)
  - [Icons and menus](#icons-and-menus)
  - [On-screen gamepad](#on-screen-gamepad)
- [Local multiplayer](#local-multiplayer)
- [Input delay](#input-delay)
- [Jin, Devil Jin and Angel Jin](#jin-devil-jin-and-angel-jin)
- [Solo Ghost Battle](#solo-ghost-battle)
- [Settings](#settings)
  - [Display settings](#display-settings)
  - [Your name and the language](#your-name-and-the-language)
  - [Environment variables](#environment-variables)

## Your copy of the game

You need **TEKKEN TAG TOURNAMENT 2 Wii U EDITION**, European release, with
update v16, as a `.wua` archive (Cemu can create one from an installed title;
the update may be merged into the game's folder or stored beside it), or as
a folder with the game's `code/`, `content/` and `meta/` and the update's
files over them. The launcher's **Install** (**Set Up** on Windows) takes the
`.wua`; a folder works when you
[start the game without the launcher](#starting-the-game-without-the-launcher).

| Property | Value |
| --- | --- |
| Product code | WUP-P-AKNP |
| Title ID | `000500001010F800` (update `0005000E1010F800`) |
| Version | 16 |
| `code/Tekken.rpx` SHA-256 | `fc0270465d384386f67804e48716e30bfbe85a5a1004e3a6bfe3ac75f9de5019` |

`cafe-recomp` refuses any other `Tekken.rpx`, and the port and its installer
refuse a game whose executable is not the one they were built from.

## Starting the game without the launcher

The launcher installs and starts the game for you. With a game program you built yourself
([Building from source](BUILDING.md)), run the game straight from its archive (or from a game folder):

```bash
build/ttt2 "/path/to/TEKKEN TAG 2 Wii U EDITION (EU).wua"
```

Or install it, as any other program is installed: choose the archive and the install folder in file dialogs, or
give them as `--install GAME FOLDER`. This copies the game (16 GB) and the
program into that folder (a folder that is not empty gets a
`Tekken Tag Tournament 2` folder inside it) and adds **Tekken Tag Tournament
2** to the application menu (`--no-launcher` leaves that out). Then start it
from the menu, or run `ttt2` without arguments; the `.wua` is no longer
needed.

```bash
build/ttt2 --install
build/ttt2 --update      # after a rebuild: copies the new program into the install
```

Saves go to `~/.local/share/ttt2/save` and compiled shaders to
`~/.cache/ttt2`. F11 toggles fullscreen while the game runs (whether it
starts fullscreen is a [setting](#display-settings)).

## Picture and frame rate

- **Up to 240 frames per second**, when you turn it on (Settings > Display >
  Frame rate: 60, the default on a PC, 120, 180 or 240; phones have 60 and
  120): between each two frames the game renders, the port shows one to
  three more, drawn from the same frame with the camera and the objects of
  the stage on their way. 120 needs a display of 100 Hz or more, 180 one of
  150 Hz, 240 one of 200 Hz; on a slower one the game shows the highest rate
  that fits.
  The game's logic, physics and hitboxes stay at 60 Hz. When the GPU cannot
  draw the extra frames in time (a weaker graphics chip, or other programs
  keeping it busy), they are left out and the game holds 60 rather than
  slowing down; it tries them again every few seconds. On a computer, Settings > Display > Extra frames
  can have AMD's FSR 3 frame generation make them from the finished pictures
  instead: the fighters then move smoothly too (drawn extra frames move only
  the camera and the stage), but the picture is softer and hits can show
  ghosts. Drawn ones cost more the higher the frame rate; generated ones
  spare the processor, and the graphics card at 240 with upscaling, but at
  120 without upscaling the graphics card works harder for them.
- **Higher resolutions**: up to 4x the original 720p; by default the
  smallest scale that covers your main display (2x, 2560x1440, on 1080p and
  1440p displays; 3x on 4K), or the one chosen in the launcher's Settings
  (1280x720, 1920x1080, 2560x1440, 3840x2160 or 5120x2880).
- **No black bars** on screens that are not 16:9 (ultrawide 21:9 and 32:9,
  16:10 laptops and the Steam Deck, phones): the fights and every screen
  with a 3D scene behind it fill the screen, showing more of the stage to
  the sides (or above and below on 16:10), while the HUD and the menus stay
  16:9 in the middle. Screens that are only 2D (the Offline menu,
  character select, VS) stretch their background picture across the
  screen, their menus and texts 16:9 in the middle; movies keep their bars.
  The fight itself is exactly the same. The
  launcher's Settings > Display > Picture (Fill the screen or 16:9) turns
  it off. The game stages its scenes for 16:9, so a very wide screen
  (32:9) sometimes shows what 16:9 leaves out at the sides: after a Tag
  Throw the partner going out backflips away and is taken off the stage
  while still in sight there (on 21:9, only for a frame or two at the
  edge).
- **Even frame pacing** on 120 Hz and 240 Hz displays (with
  `VK_KHR_present_wait2`): the game's clock follows the display's
  refreshes, so every image stays on screen equally long.
- **No growing delay under a frame limit**: where the screen shows fewer
  pictures a second than the game makes (Steam's frame limit at 60 in Game
  Mode, on handhelds such as the AYN Thor), the odd picture it has no time
  for is left out instead of waiting in a queue, so the time from a button
  to the screen stays as short as at the start.

## Controls

### Keyboard

| Wii U GamePad | Keyboard |
| --- | --- |
| D-pad up / left / down / right | W / A / S / D |
| Top face button (the Wii U's X) | I |
| Left face button (the Wii U's Y) | J |
| Bottom face button (the Wii U's B) | K |
| Right face button (the Wii U's A) | L |
| L / R | H / ; |
| ZL / ZR | U / O |
| + (Start) / − (Select) | Enter / Backspace |
| HOME | Home |
| Left stick up / left / down / right | ↑ / ← / ↓ / → |

The face buttons go by their place on the pad, not by their letters, which
differ between controllers (an Xbox-style pad's bottom button is its A):
I / J K L on the keyboard make the same diamond as the pad's buttons, so
with the game's own button setup J is left punch, I right punch, K left
kick and L right kick. Keys go by position, as on a US QWERTY keyboard.

These are the defaults: the launcher's **Settings** > **Keyboard**
changes them, at once, also while the game runs, and **Restore Defaults**
there brings them back. They are kept in `~/.config/ttt2/keyboard.ini`
(`$XDG_CONFIG_HOME/ttt2/`), one `input = key` per line, which can be edited
by hand too ([its format](ARCHITECTURE.md#running-the-port)); F11,
Escape and the Windows keys cannot be given to a button, and the game prints
what it read when it starts.

### Gamepads

Gamepads work through SDL by button position, as on the Wii U: the right
face button is A, the bottom one B, the top one X and the left one Y, and
fights use them that way. In menus the bottom button (B, by default K on the
keyboard) confirms and the right one goes back, except with a Nintendo
controller, which confirms with its A as on the Wii U. The icons follow the
last controller used (the keyboard counts as a neutral one).

The built-in controllers of Linux handhelds work too, also those that the
system shows only as an emulated Steam Deck controller (handhelds whose
InputPlumber controller type is "Steam Deck"), in the game and in the
launcher, with or without Steam. Such a controller counts as a
device from its first press: one that nobody presses does not make a second
player (VS Battle and Pair Play stay off for one player alone).

### Icons and menus

**Controls and icons as on a computer**: menus confirm with the bottom face
button and go back with the right one, as on the other consoles (Nintendo
controllers keep the Wii U's way). Button icons follow the controller in
use: PlayStation controllers get PlayStation-style icons, any other
neutral ones that show each face button by its place on the pad. The
game's texts show the icons where they named the Wii U's buttons, and the
title screen's logo says "Ultimate Edition" where it said "Wii U
Edition", in the same brush lettering. All of it is made by the port
from the Wii U game's own files.

### On-screen gamepad

On a phone (and on a computer's touch screen, if you turn it on) the game
can be played by touch: buttons drawn over the picture, see-through, the
same size in millimetres on every screen. On the left a d-pad: the finger
that lands on it steers wherever it slides, and lifting it is neutral. On
the right the Wii U GamePad's face buttons in their places: 1 (left
punch) left, 2 (right punch) top, 3 (left kick) bottom, 4 (right kick)
right, so the bottom one confirms in menus. A touch between two
neighbours, on the short bar that joins them, presses both (1+2, 2+4,
3+4, 1+3), and one between 2 and R gives 2+Tag (R is Tag in the game's
own Controller Setup). What you hold lights up. L and R sit
above, − and + at the bottom in the middle. In PAINT the d-pad steps
aside and L moves down beside −, off the paint tools (pick a tool by
touching it); a finger that lands on no button paints as before.

The launcher's **Settings** > **Game** > **On-screen gamepad** chooses
**Automatic** (a phone's default: shown until a controller's button is
pressed, back at the next touch), **Always** or **Off** (a computer's
default).

## Local multiplayer

In VS Battle, Team Battle and Pair Play every
keyboard or gamepad that presses Start joins as a player of its own, up
to five, and the player entry screen pictures the keyboard, PlayStation,
Xbox-style or Nintendo controller each player holds, drawn in the game's
style. Everywhere else every device plays as the one player.

For one player, the keyboard and all gamepads control the game together,
so any of them can be picked up at any time. VS Battle and Pair Play can be
chosen once two devices are connected (the keyboard and a gamepad, or two
gamepads). VS Battle, Team Battle and Pair Play start on the player entry
screen ("Press the controller's +"):
there each player presses Start (Enter on the keyboard) on their own
device, the first one joining as the Wii U's GamePad and the others as Pro
Controllers, and from then on each device plays only for its player, as
on the console. Back in the menus every device controls the game together
again.

## Input delay

**No forced input delay**: the Wii U game waits two frames (33 ms) after
reading a button before acting on it, in every mode (Cemu's "Reduce input
lag" graphic pack removes it too). The port leaves that wait out; the
launcher's Settings can put it back. Practice's own Input Delay setting
works either way.

## Jin, Devil Jin and Angel Jin

They are one man, so a team of two of them need not tag. With **Transform
instead of tagging** (the launcher's Settings > Game, off by default), Tag
transforms the one into the other, in the same frames as a tag: a hit in the
first 10 stops it, the new form can be hit from frame 26, attacks from 31,
guards and moves from 46. Up-back and Tag, which transforms Jin and
Devil Jin in the Wii U game too (25 frames slower than a tag), becomes as
quick. The lightning stays, but no shock wave holds the opponent any more: at
this speed that would be a free combo after every transformation.

The attacks that let a team tag while they are still going on (Devil Jin's
f, n, d, d/f+2, with Tag pressed right after it) transform just as early: the
attack plays on as it always does, and the new form is free on the frame the
partner would be, 25 after the hit for that one. It stands where the old form
stood, while a partner runs in from behind. The throws that let a partner go
on with the juggle do the same.

Nor are there ever two of him on the screen. These keep a normal team's
frames and damage:

- Tag Assault: where the partner would come in, he changes form on the spot and
  goes on with the combo, and changes back, again on the spot, with the first
  form's next move or when the partner would have left. A normal team's first
  fighter stands a step further back by then.
- The Tag Throw (2+Tag) is one throw by one man: he catches the opponent,
  punches, changes form, and the new form strikes him away and runs after him
  (Devil Jin and Angel Jin with the straight punch of their f, F+2).
- The Tag Crash (2+Tag on the ground, in Rage): Devil Jin and Angel Jin rise
  as with 3+4 there, and Jin dives down at the opponent. Jin changes form where
  he lies, and the new form flies up and away from the opponent. This one does
  not strike the opponent by itself, but it can attack out of the air (1, 2, 3
  and 1+2) from frame 26, where a partner is free on 61.
- Tags from the ground and out of a tech roll: the old form is seen until the
  new one comes past.

With Angel Jin in the team, the intro and the Continue screen show the fighter
in charge alone, and after a win he turns into the other form, as the Wii U
game does with Jin and Devil Jin. That does not depend on the setting. Every
other team stays what it is.

## Solo Ghost Battle

A new Offline mode, below GHOST BATTLE: Ghost
Battle fought one on one. The player picks one fighter (no Tag or Solo
choice) and every ghost fights alone, with its own name, rank, record
and recorded play; wins, ranks and rewards count as Ghost Battle's.

## Settings

### Display settings

The launcher's **Settings** also choose how the game starts: fullscreen or
in a window, the resolution it draws at (Automatic, the default, is enough
to cover your main display), how many frames per second it shows (60, the
default on a PC, 120, 180 or 240) and whether fighters wait the
Wii U game's two frames before acting on a button (off by default), and
whether the picture fills a screen that is not 16:9 (Picture: Fill the
screen, the default, or 16:9 with black bars), and how much detail the
[fighters you added](ADDING_FIGHTERS.md) are drawn with (Added fighters'
detail: Standard, the default on a PC; Reduced, the default on a phone:
lighter models, leaving out only detail that cannot be seen, for phones
whose graphics chip is the limit; or Improved: sharper, with larger textures
and finer models, which takes more graphics memory and disk space; their
moves and hits stay exactly the same), and whether Arctic Dream has its deep snow, which the fighters' steps
and falls push through (Deep snow: on by default on a PC; off on a phone,
where only the High graphics turn it on; off, the stage keeps the flat snow
of the Wii U game), and whether the fighters you pick stand on the select
and VS screens as 3D models, with their taunt (3D Fighters on Select: on by
default; off, the screens show their pictures only, as on the Wii U). Two
more are about the short stops the first time something is shown, while
its shader is made for your graphics card (once per PC, and again after a
graphics driver update): "Shaders in the background" lets the game go on
meanwhile, so the new thing may appear a few frames late instead, and
"Prepare shaders before playing" makes Play first prepare every shader the
game has already used on this PC (it cannot know the ones it has never
shown). The first is off by default, the second on. They
are kept in `~/.config/ttt2/display.ini` (`$XDG_CONFIG_HOME/ttt2/`), which
can be edited by hand too:

```ini
fullscreen = no             # yes or no
resolution = auto           # auto, 640x360, 854x480, 960x540, 1280x720, 1920x1080, 2560x1440, 3840x2160 or 5120x2880
upscaler = off              # off, gsr1 or gsr2 (Snapdragon GSR 1 and 2), bilinear (a smooth stretch), fsr3 or fsr4 (AMD FSR: computers)
upscale_to = auto           # the size it makes: auto (the display's), 1280x720 ... 5120x2880
sharpness = 50              # 0 to 100: how much FSR sharpens its picture, in percent (FSR only)
frame_rate = 60             # 60, 120, 180 or 240 frames per second (phones: 60 or 120)
extra_frames = drawn        # the frames between: drawn, or fsr: made by AMD FSR 3 frame generation (computers)
input_delay = no            # yes: two frames between a button press and the game acting on it, as on the Wii U
async_shaders = no          # yes: shaders compile in the background; new things may appear a few frames late
precompile_shaders = yes    # yes: the launcher prepares the shaders seen on this PC before the game starts (also after a game update)
picture = fill              # fill: on a screen that is not 16:9 the game fills it, HUD and menus 16:9 in the middle; 16:9: black bars
fighter_detail = standard   # how added fighters are drawn: reduced: lighter models that look the same (phones), standard, or improved: sharper, with more graphics memory
deep_snow = yes             # yes: Arctic Dream's deep snow, which the fighters push through; no: the stage's flat snow (phones: no)
select_models = yes         # yes: picked fighters stand on the select and VS screens as 3D models, with their taunt; no: their pictures only
dlss5 = off                 # on: Neural Rendering (DLSS 5), on RDNA 4 (AMD Radeon RX 9000 series) once the launcher has got it (computers)
ray_tracing = off           # off, low or high: the fights lit by rays from each stage's own lamps, where the graphics card or a phone's chip has ray tracing
```

The game reads it when it starts, so a change made here or in the launcher
applies the next time; what you change [in the game's own
OPTIONS](#in-the-games-own-options) applies at once and is saved here. (Up to
0.11.0 `fighter_detail`'s `standard` was called `full`, which still works. The
file also has a line `interpolation = yes` or `no`: what versions before
0.11.0, which have no `frame_rate`, read as 120 or 60. A file with that line
alone keeps its choice.) The
window opens at the chosen resolution when that fits on the desktop,
otherwise smaller (the picture is scaled to the window or the screen).
Uninstalling keeps it, as it keeps `keyboard.ini`. The [environment
variables](#environment-variables) win over it.

### In the game's own OPTIONS

The main menu's **OPTIONS** has these settings too, and changes them while the
game runs:

- **GRAPHICS**, a screen of its own: Upscaling, Upscale to, Sharpening, Frame
  rate, Extra frames, Ray tracing, Neural Rendering (DLSS 5), Added fighters'
  detail and Deep snow.
- **DISPLAY SETTINGS**, below the title's own HUD SETTING, MOTION BLUR and
  PLAY STYLE: Fullscreen, Resolution, Picture and 3D Fighters on Select.

Left and right change a value. A moment after the last press it is in use and
saved in `display.ini`, so the launcher shows it too; the picture may stand
still for part of a second. Ray tracing, Added fighters' detail and Deep snow
show in the next fight, 3D Fighters on Select on the next select screen.
Added fighters' detail to or from Improved counts from the next start of the
game, as the line under it says.
DEFAULT, the last row, puts back the defaults of its
screen. A value in green is the default, yellow another.

A grey row cannot be changed as things are, and the line under its name says
why when you go there: Upscale to and Sharpening while Upscaling is off, Extra
frames at 60 FPS, Ray tracing or Neural Rendering on a graphics card that
cannot run it. That line also says when your display is too slow for the
chosen frame rate, and why FSR 3 runs in FSR 4's place: a graphics card FSR 4
is not made for (an NVIDIA or Intel one, say), a driver that lacks something,
or files that are not there yet. Neural Rendering goes off and on at once
if the game was started with it (turned on, the picture stands still for about
a second in the next fight); if not, turning it on counts from the next start.

On Linux the game gets FSR 4 by itself: choose it, and the launcher's [Get FSR
4](LAUNCHER.md#fsr-4-on-linux-get-fsr-4) runs in the background, without its
window (about 40 MB to download, then a short build; the launcher need not be
open, but it must have been started once since it was last moved). The line
shows how far it is, FSR 3 runs meanwhile, and FSR 4 takes over when it is
ready, after the fight if you are in one. Choosing another upscaler stops it.
If this PC lacks the programs the build needs, the line sends you to the
launcher, which names them. On Windows, Set Up Game and Update get FSR 4.
Neural Rendering needs a file of yours: that stays the launcher's part.

On a phone, and on ARM64 Linux, the rows that the launcher
does not have there are left out here as well.

### Your name and the language

The name the game shows for you, in place of its own (Player in English),
the language of the game's texts and menus, whether
[Jin's teams transform](#jin-devil-jin-and-angel-jin) and the
[on-screen gamepad](#on-screen-gamepad) are kept beside it in
`game.ini`, which the launcher's **Settings** > **Game** write; by hand:

```ini
player_name = Mira Q        # up to 16 characters; empty or missing: the game's own name
language = fr               # en, fr, de, it, es, ru or pl (any case); empty, missing or another: English
tag_transforms = yes        # Jin, Devil Jin and Angel Jin transform into each other instead of tagging; missing: no
touch_gamepad = auto        # the on-screen gamepad: auto, always or off; missing: auto on Android, off on a PC
```

The game reads it when it starts too. A character it cannot show (anything
but the letters A to Z, digits, spaces and an English keyboard's punctuation)
becomes `?`, and a longer name is cut to 16 characters.

English, French, German, Italian, Spanish and Russian are the texts the European Wii U game has (in Russian, the
port translates the few it lacks, those only the Wii U version shows); Polish is the port's own translation
([how the languages work](ARCHITECTURE.md#language)).

### Environment variables

| Environment variable | Effect |
| --- | --- |
| `TTT2_SCALE=1/1.5/2/3/4` | render scale: 1280x720 times this (default from `display.ini`, else from the display; Android also 0.5 and 0.75) |
| `TTT2_FPS=60/120/180/240` | frames shown per second, whatever the display (default `display.ini`'s frame_rate, as far as the display is fast enough) |
| `TTT2_UPSCALE_SHARPNESS=0..1` | how much FSR sharpens its picture (default from `display.ini`: 0.5) |
| `TTT2_EXTRA_FRAMES=drawn/fsr` | the frames between the game's 60: drawn, or made by AMD FSR 3 frame generation (default from `display.ini`: drawn; computers) |
| `TTT2_FULLSCREEN=1` | start fullscreen (another value: in a window) |
| `TTT2_PICTURE=fill/16:9` | on a screen that is not 16:9: the game's picture fills it, or stays 16:9 with black bars (default from `display.ini`: fill) |
| `TTT2_FIGHTER_DETAIL=standard/reduced/improved` | added fighters drawn with all their polygons, without those that can go within 1 mm of their shape, or from the improved models of those that have them (default from `display.ini`: standard) |
| `TTT2_DEEP_SNOW=0/1` | Arctic Dream without or with its deep snow (default from `display.ini`: with it; phones: without) |
| `TTT2_SELECT_MODELS=0/1` | the select screen with the picked fighters' pictures only, or with the fighters as 3D models (default from `display.ini`: with them) |
| `TTT2_DLSS5=0/1` | without or with [Neural Rendering (DLSS 5)](LAUNCHER.md#neural-rendering-dlss-5) (default from `display.ini`: without; computers with RDNA 4, the AMD Radeon RX 9000 series) |
| `TTT2_RT_LIGHT=0/1/2` | without [ray tracing](LAUNCHER.md#ray-tracing), or with it, low or high (default from `display.ini`: without; graphics cards and phones' chips with ray tracing) |
| `TTT2_INPUT_DELAY=0..15` | frames between a button press and the game acting on it (the Wii U game's own: 2; default from `display.ini`: 0) |
| `TTT2_AUDIO=0` | no sound |
| `TTT2_AUDIO_VOLUME=0..100` | volume in percent (default 100) |
| `TTT2_SAVE_DIR=<folder>` | where saves go |
| `TTT2_CONTROLLER=playstation/nintendo/xbox` | icons and menu buttons for this kind of controller, whichever is used |
| `TTT2_CHARACTERS=<folder>` | where character packs are (default `$XDG_DATA_HOME/ttt2/characters`, else `~/.local/share/ttt2/characters`) |

Debugging variables are listed in
[`docs/ARCHITECTURE.md`](ARCHITECTURE.md#running-the-port).
