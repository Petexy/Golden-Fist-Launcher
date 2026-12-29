#!/usr/bin/env bash
# Fighters and Settings as they move and as they are used, offscreen, against the stubs of tests/stub (never the
# real importer or game), each run in a scratch home of its own below WORK:
#
#   screens.sh LAUNCHER STUB WORK PYTHON
#
# Every frame of every run is checked by the launcher itself ("@audit failed ...": everything painted keeps the
# gutter from its half's seam, inside its plate; once settled the focus frame is on the focused item; no id is
# declared twice in a frame and nothing pressed goes unhandled: either would be a button that does nothing). On top:
# - frame sequences with no input after a tab or section change, at several sizes and scales;
# - Settings' sections and Fighters at 1280x800, 1920x1080, 2560x1440, each at scale 1, 1.25, 1.5 and 2 where
#   that leaves the window's minimum of 960x600 points;
# - a fighter tile's drill-in lock by keys, pad and pointer (the pointer crosses the locked tiles without
#   taking the focus; a click on a tile unlocks onto it; the blue buttons take clicks);
# - the blue side shows the focused fighter only (no second fighter's name);
# - the same walk with Text size 125 and 150 % at 1280x800 and 960x640;
# - the Steam Controller's double reports (each button is the pad's AND a key Steam types, in either order) on a
#   tile, Back in a drill-in and on a page, a dialog's opening: one action each;
# - choosing a key (a key, Esc, the 10 s countdown) and the Steam Controller's double report on a key row
#   (its A is the pad button AND an Enter typed by Steam, in either order: one press, the Enter is not taken as the
#   key, the pad's report is not B);
# - typing the player's name (Settings > Game): the keyboard's text and keys (Enter keeps it, Esc does not, a
#   character it refuses), the on-screen keys with a pad (B, X, Y, Start), the Steam Controller's A on the row and on
#   a key (one press: never Done), a tab change while typing (the name as it was), game.ini as written;
# - the Language row below it: Left and Right change it on the row, the pad's A takes the next one, language:
#   sets one, each written in game.ini;
# - Tekken 3's fighter: each button that chooses his disc image or 3DS image (group header, his panel) opens the
#   browser for it, by pointer, Enter and the pad;
# - a click on the locked crimson side (a fighter's tile drilled in) on a button: it does what it says at once;
# - Settings > Keyboard with both its notes; Enter on the task's details log (things that once did nothing);
# - adding and removing a character with the stub importer, and Cancel while it runs; an add begun while Home keeps
#   an update's end closes that end (Home's own page after it);
# - "Stop and quit?" while an add runs (its percent the strip's), the focus after an add or remove ends (never on
#   Remove), a failed remove's Details (its whole reason and log) by every route;
# - Remove asks first (Keep focused; Escape, B and Keep keep them; Remove removes them once), by pointer, Enter and
#   the pad, drilled in or not; a drill-in from a tile never lands on Remove; the quit question during a task keeps
#   the drill-in; Forget 3DS Image leaves the focus on Choose 3DS Image..., never on Remove; Gon's look switch on one
#   line with his whole panel in view at 1280x800, during a task too;
# - a game that ends with an error: why, in view on Home on a phone's screen, whichever button has the focus.
# (Fighters in a file: fighters_file.sh.)
set -u
LAUNCHER=$1 STUB=$2 WORK=$3 PYTHON=$4
rm -rf "$WORK" && mkdir -p "$WORK"
failures=0
as_user=() # (a run that needs a folder's mode to count: see Settings > Keyboard's notes)
fail() {
    echo "FAILED: $*" >&2
    failures=$((failures + 1))
}

# home NAME: a scratch home with the game installed (by this kit)
home() {
    local h=$WORK/$1
    mkdir -p "$h/.config/ttt2" "$h/run" "$h/Games" && chmod 700 "$h/run"
    local g="$h/Games/Tekken Tag Tournament 2"
    mkdir -p "$g"
    # (Asked about DLSS 5 it says $TTT2_STUB_DLSS5, one line of JSON as the game's: nothing without it.)
    printf '#!/usr/bin/env bash\n[ "${1:-}" = --dlss5-check ] && echo "${TTT2_STUB_DLSS5:-}"\nexit 0\n' > "$g/Tekken Tag Tournament 2"
    chmod +x "$g/Tekken Tag Tournament 2"
    echo "$g" > "$h/.config/ttt2/installed"
    touch "$g/.ttt2-install"
    echo "kit $(head -n1 "$STUB/kit/VERSION")" > "$g/.ttt2-build"
    echo "$h"
}

# run HOME CASE [VAR=value...] -- [arguments]: the launcher's output in HOME/out.txt (no session bus, no sound)
run() {
    local h=$1 case=$2
    shift 2
    local vars=()
    while [ $# -gt 0 ] && [ "$1" != "--" ]; do
        vars+=("$1")
        shift
    done
    [ "${1:-}" = "--" ] && shift
    env -u DISPLAY -u WAYLAND_DISPLAY -u APPIMAGE -u APPDIR -u TTT2_LAUNCHER_TEST_ACTIONS -u DBUS_SESSION_BUS_ADDRESS \
        HOME="$h" XDG_CONFIG_HOME="$h/.config" XDG_DATA_HOME="$h/.local/share" XDG_CACHE_HOME="$h/.cache" \
        XDG_RUNTIME_DIR="$h/run" TTT2_SAVE_DIR="$h/saves" SDL_AUDIO_DRIVER=dummy \
        TTT2_KIT="$STUB/kit" TTT2_IMPORTER="$STUB/importer" TTT2_PYTHON="$PYTHON" \
        TTT2_STUB_CASE="$STUB/../../../model/tests/golden/$case/case.json" \
        TTT2_LAUNCHER_RELEASES="file://$h/no-release.json" TTT2_LAUNCHER_TEST_CUES=1 \
        "${vars[@]}" "${as_user[@]}" timeout 240 "$LAUNCHER" "$@" > "$h/out.txt" 2>&1
    echo $? > "$h/code.txt"
}
has() { grep -q -- "$2" "$1/out.txt" || fail "$1: no '$2' in its output: $(tail -n 5 "$1/out.txt")"; }
hasnt() { grep -q -- "$2" "$1/out.txt" && fail "$1: '$2' in its output: $(grep -m 2 -- "$2" "$1/out.txt")"; }
# clean HOME [FRAMES]: exit 0, no audit problem, no failed step; FRAMES: that many "@frames ... ok", none failed.
clean() {
    local h=$1
    [ "$(cat "$h/code.txt")" = 0 ] || fail "$h: exit code $(cat "$h/code.txt"): $(tail -n 5 "$h/out.txt")"
    grep -q '@audit failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@audit failed' "$h/out.txt")"
    grep -q '@test .* failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@test .* failed' "$h/out.txt")"
    if [ -n "${2:-}" ]; then
        grep -q '@frames .* failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@frames .* failed' "$h/out.txt")"
        local n
        n=$(grep -c '@frames .* ok' "$h/out.txt")
        [ "$n" = "$2" ] || fail "$h: $n frames ok of $2"
    fi
}

# No input after a tab or section change: every frame laid out for the drawn seam, the focus frame on its item.
for spec in "1280x800 1 tab:fighters" "2560x1440 1.5 tab:settings;press:c" "1920x1080 1.25 tab:settings;press:c;press:c" \
    "2560x1440 2 tab:fighters;tab:settings" "2560x1440 1.25 tab:settings;tab:fighters" \
    "1920x1080 1 tab:settings;press:z"; do
    read -r size scale actions <<< "$spec"
    name=f1-$size-$scale-$(echo "$actions" | tr -c 'a-z0-9\n' '-')
    h=$(home "$name")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=$actions" -- --frames "$h/frames" --size "$size" --scale "$scale"
    clean "$h" 7
done

# Each Settings section, its rows walked, and Fighters, at every size and scale (every frame audited).
# (Game first: its name typed on the keyboard and with a pad down to the last keys, then left as it was.)
walk="tab:settings;press:Down;press:Right;press:Left;press:Up;press:Return;type:Zorbax;pad:down;pad:down;pad:down"
walk+=";pad:down;pad:east;press:c;press:Down;press:Down;press:Right;press:Left;press:c;press:Down;press:Right;press:c"
walk+=";press:Down;press:Down;press:Right;press:Left;press:c;tab:fighters;press:Down;press:Right;press:Down;press:Down;quit"
# (Only the windows a player can have: at least 960x600 points, the window's minimum.)
for size in 1280x800 1920x1080 2560x1440; do
    for scale in 1 1.25 1.5 2; do
        awk -v s="$size" -v k="$scale" 'BEGIN { split(s, d, "x"); exit !(d[1] / k >= 960 && d[2] / k >= 600) }' ||
            continue
        h=$(home "f5-$size-$scale")
        run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=$walk" -- --size "$size" --scale "$scale"
        clean "$h"
        [ "$(grep -c '@test .* ok' "$h/out.txt")" -ge 32 ] || fail "f5-$size-$scale: the walk stopped early"
    done
done
# The same walk with a larger Text size at the Steam Deck's 1280x800 and at 960x640: laid out for at
# least the Deck's 1280x800 at 150 % (853x533 points, ui_scale's tests), every frame audited.
for size in 1280x800 960x640; do
    for text in 125 150; do
        h=$(home "text-$size-$text")
        printf 'text_size=%s\n' "$text" > "$h/.config/ttt2/launcher.ini"
        run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=$walk" -- --size "$size"
        clean "$h"
        [ "$(grep -c '@test .* ok' "$h/out.txt")" -ge 32 ] || fail "text-$size-$text: the walk stopped early"
    done
done

# Accept on a tile gives the focus to its blue actions and locks the tiles until Back or a click on them.
h=$(home f4-keys)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:josie;press:Return" -- --frames "$h/frames" \
    --size 1920x1080 --scale 1.5
clean "$h" 7
has "$h" '@cue drill-in'
has "$h" '@frames idle ok (focus fighter:josie,'
h=$(home f4-pad)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:josie;pad:south;pad:east" -- --frames "$h/frames"
clean "$h" 7
has "$h" '@cue drill-out'
has "$h" '@frames idle ok (focus tile:josie,'
h=$(home f4-pointer)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;click:tile:josie;hover:tile:kazumi;hover:tile:reina" -- \
    --frames "$h/frames" --size 2560x1440 --scale 2
clean "$h" 7
has "$h" '@frames idle ok (focus fighter:josie,'
[ "$(sed -n '/@cue drill-in/,$p' "$h/out.txt" | grep -c '@cue move')" = 0 ] ||
    fail "f4-pointer: the pointer moved the focus on the locked tiles"
h=$(home f4-unlock)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;click:tile:josie;click:tile:kazumi" -- --frames "$h/frames"
clean "$h" 7
has "$h" '@cue drill-out'
has "$h" '@frames idle ok (focus tile:kazumi,'
h=$(home f4-blue-click)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;click:tile:kazumi;click:outfits:kazumi;wait:0.6" -- \
    --frames "$h/frames"
clean "$h" 7
has "$h" '@frames idle ok (focus outfits:kazumi,'
hasnt "$h" '@cue drill-out'

# A finger (a touch screen's, as SDL gives it: tap:, double-tap:, drag:). A tap on a Settings selector's row reads
# about it (the focus, its blue side) and never changes it; its choices on the blue side and the row's arrows do; the
# mouse's click is as ever (the next choice). The choices take mouse clicks too.
picture_of() { sed -n 's/^picture = \([^ ]*\).*/\1/p' "$1/.config/ttt2/display.ini" 2>/dev/null; }
h=$(home touch-row)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:frame-rate;wait:0.4;tap:picture;tap:picture;wait:0.5;focused;quit"
clean "$h"
has "$h" '@test focused ok focus picture'
hasnt "$h" '@cue toggle'
[ "$(picture_of "$h")" != 16:9 ] || fail "touch-row: a tap on Picture's row changed it"
for way in "touch-chip tap:sv/chips/1" "touch-arrow tap:picture@30" "mouse-chip click:sv/chips/1" \
    "mouse-row click:picture"; do
    read -r name step <<< "$way"
    h=$(home "$name")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:picture;wait:0.4;$step;wait:0.5;quit"
    clean "$h"
    has "$h" '@cue toggle'
    [ "$(picture_of "$h")" = 16:9 ] || fail "$name: Picture is '$(picture_of "$h")' after $step, not 16:9"
done
# The choice it has already: nothing changes.
h=$(home touch-chip-same)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:picture;wait:0.4;tap:sv/chips/0;wait:0.5;quit"
clean "$h"
hasnt "$h" '@cue toggle'
# Its arrows stay where they are whatever it shows: the right one tapped twice, Fill -> 16:9 -> Fill.
h=$(home touch-arrow-twice)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:picture;wait:0.4;tap:picture@30;wait:0.5;tap:picture@30;wait:0.5;quit"
clean "$h"
[ "$(grep -c '@cue toggle' "$h/out.txt")" = 2 ] || fail "touch-arrow-twice: $(grep -c '@cue toggle' "$h/out.txt") changes"
[ "$(picture_of "$h")" = fill ] || fail "touch-arrow-twice: Picture is '$(picture_of "$h")'"
# Upscaling (computers): Upscale to stays greyed while upscaling is off, and every way of changing it says why
# (Enter, the pad's A, Left and Right, a click on the row or an arrow, a finger on an arrow, a choice on the blue side):
# a refusal, nothing written. On, the same ways change it; its choices are only the sizes from Resolution's up, and
# Resolution raised past it moves it up (said on the blue side).
display_value() { sed -n "s/^$2 = \([^ ]*\).*/\1/p" "$1/.config/ttt2/display.ini" 2>/dev/null; }
for way in "greyed-enter press:Return" "greyed-pad pad:south" "greyed-right press:Right" "greyed-left press:Left" \
    "greyed-click click:upscale-to" "greyed-arrow tap:upscale-to@30" "greyed-chip click:sv/chips/2" \
    "greyed-tap-chip tap:sv/chips/2"; do
    read -r name step <<< "$way"
    h=$(home "$name")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:upscale-to;wait:0.4;$step;wait:0.5;focused;quit"
    clean "$h"
    has "$h" '@cue refuse'
    has "$h" '@toast Upscale to: Upscaling is off.'
    hasnt "$h" '@cue toggle'
    [ -z "$(display_value "$h" upscale_to)" ] || fail "$name: a greyed Upscale to was written"
done
first=fsr3 # (what Right on Off chooses; ARM64: Snapdragon GSR 1 comes first)
[ "$(uname -m)" = aarch64 ] && first=gsr1
for way in "upscale-right press:Right 1280x720" "upscale-left press:Left 5120x2880" "upscale-enter press:Return 1280x720" \
    "upscale-pad pad:south 1280x720" "upscale-click click:upscale-to 1280x720" "upscale-arrow tap:upscale-to@30 1280x720" \
    "upscale-chip tap:sv/chips/3 2560x1440"; do
    read -r name step want <<< "$way"
    h=$(home "$name")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:upscaler;wait:0.4;press:Right;focus:upscale-to;wait:0.4;$step;wait:0.5;quit"
    clean "$h"
    hasnt "$h" '@cue refuse'
    [ "$(display_value "$h" upscaler)" = "$first" ] ||
        fail "$name: Upscaling is '$(display_value "$h" upscaler)', not $first"
    [ "$(display_value "$h" upscale_to)" = "$want" ] ||
        fail "$name: Upscale to is '$(display_value "$h" upscale_to)' after $step, not $want"
done
# The test actions, as the row: a target below Resolution is not offered; raised past it, the target moves up.
h=$(home upscale-actions)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=upscale-to:1920x1080;upscaler:fsr3;resolution:1920x1080;upscale-to:1280x720;upscale-to:1920x1080;resolution:2560x1440;tap:sec:display;focus:resolution;wait:0.4;focused;quit"
grep -q '@audit failed' "$h/out.txt" && fail "upscale-actions: $(grep -m 3 '@audit failed' "$h/out.txt")"
has "$h" '@test upscale-to:1920x1080 failed Upscaling is off.'
has "$h" '@test upscaler:fsr3 ok .*upscaler fsr3, upscale to auto'
has "$h" '@test upscale-to:1280x720 failed no upscale-to 1280x720 offered'
has "$h" '@test resolution:2560x1440 ok .*resolution 2560x1440, .*upscale to 2560x1440'
has "$h" '@test focused ok focus resolution'
[ "$(display_value "$h" upscale_to)" = 2560x1440 ] || fail "upscale-actions: Upscale to did not move up"
# Sharpening (under Upscale to, greyed with it) and Frame rate (60 fps until the player chooses more): every way changes
# them, to the next choice or the last one.
for way in "right press:Right 75 120" "left press:Left 25 240" "enter press:Return 75 120" "pad pad:south 75 120" \
    "click click:ROW 75 120" "arrow tap:ROW@30 75 120" "chip tap:sv/chips/3 75 240" "mouse-chip click:sv/chips/3 75 240"; do
    read -r name step sharp rate <<< "$way"
    h=$(home "sharp-$name")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=upscaler:fsr3;tap:sec:display;focus:sharpness;wait:0.4;${step/ROW/sharpness};wait:0.5;quit"
    clean "$h"
    hasnt "$h" '@cue refuse'
    [ "$(display_value "$h" sharpness)" = "$sharp" ] ||
        fail "sharp-$name: Sharpening is '$(display_value "$h" sharpness)' after $step, not $sharp"
    h=$(home "sharp-$name-off")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:sharpness;wait:0.4;${step/ROW/sharpness};wait:0.5;quit"
    clean "$h"
    has "$h" '@cue refuse'
    has "$h" '@toast Sharpening: Upscaling is off.'
    [ -z "$(display_value "$h" sharpness)" ] || fail "sharp-$name-off: a greyed Sharpening was written"
    h=$(home "rate-$name")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;focus:frame-rate;wait:0.4;${step/ROW/frame-rate};wait:0.5;quit"
    clean "$h"
    hasnt "$h" '@cue refuse'
    [ "$(display_value "$h" frame_rate)" = "$rate" ] ||
        fail "rate-$name: Frame rate is '$(display_value "$h" frame_rate)' after $step, not $rate"
done
# The choice a file from before frame_rate has is kept when another setting is saved.
for old in "yes 120" "no 60"; do
    read -r value rate <<< "$old"
    h=$(home "old-rate-$value")
    printf 'interpolation = %s\n' "$value" > "$h/.config/ttt2/display.ini"
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=fullscreen:yes;quit"
    has "$h" "@test fullscreen:yes ok .*fullscreen yes, .*frame rate $rate,"
    [ "$(display_value "$h" frame_rate) $(display_value "$h" interpolation)" = "$rate $value" ] ||
        fail "old-rate-$value: saved as $(display_value "$h" frame_rate), interpolation $(display_value "$h" interpolation)"
done
# Extra frames (under Frame rate): the same ways change it; greyed at 60 fps, refused with its reason.
for way in "extra-right press:Right" "extra-left press:Left" "extra-enter press:Return" "extra-pad pad:south" \
    "extra-click click:extra-frames" "extra-arrow tap:extra-frames@30" "extra-chip tap:sv/chips/1"; do
    read -r name step <<< "$way"
    h=$(home "$name")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=frame-rate:120;tap:sec:display;focus:extra-frames;wait:0.4;$step;wait:0.5;quit"
    clean "$h"
    hasnt "$h" '@cue refuse'
    [ "$(display_value "$h" extra_frames)" = fsr ] || fail "$name: Extra frames is '$(display_value "$h" extra_frames)' after $step, not fsr"
    h=$(home "$name-off")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=fullscreen:yes;tap:sec:display;focus:extra-frames;wait:0.4;$step;wait:0.5;quit"
    clean "$h"
    has "$h" '@cue refuse'
    has "$h" '@toast Extra frames: At 60 fps there are no extra frames.'
    [ "$(display_value "$h" extra_frames)" = drawn ] || fail "$name-off: a greyed Extra frames was written"
done
h=$(home extra-actions)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=frame-rate:180;extra-frames:fsr;frame-rate:60;extra-frames:drawn;quit"
has "$h" '@test extra-frames:fsr ok .*extra frames fsr'
has "$h" '@test extra-frames:drawn failed At 60 fps there are no extra frames.'
# Get FSR 4 (x86-64 Linux with Upscaling on FSR 4): its own row under Upscaling, used by every route (Enter, the pad's
# A, a click, a finger's tap, the test action), runs the stub worker, which leaves the files the launcher then sees as
# its own (the row: Get FSR 4 Again); a failure says why (the packages to install), and nothing is left behind.
if [ "$(uname -m)" = x86_64 ]; then
    for way in "fsr4-enter press:Return" "fsr4-pad pad:south" "fsr4-click click:get-fsr4" "fsr4-tap tap:get-fsr4"; do
        read -r name step <<< "$way"
        h=$(home "$name")
        run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=upscaler:fsr4;tab:settings;tap:sec:display;focus:get-fsr4;wait:0.4;$step;wait:2;focused;quit"
        clean "$h"
        has "$h" '@cue task-done'
        has "$h" '@test focused ok focus get-fsr4'
        [ -f "$h/.local/share/ttt2/fsr4/bridge.ini" ] || fail "$name: Get FSR 4's worker did not run"
    done
    h=$(home fsr4-actions)
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=upscaler:fsr4;get-fsr4;quit"
    grep -q '@audit failed' "$h/out.txt" && fail "fsr4-actions: $(grep -m 3 '@audit failed' "$h/out.txt")"
    has "$h" '@test get-fsr4 ok FSR 4 is ready'
    [ -f "$h/.local/share/ttt2/fsr4/bridge.ini" ] || fail "fsr4-actions: no files"
    h=$(home fsr4-fails)
    run "$h" installed TTT2_STUB_FSR4_FAIL="Building FSR 4 needs CMake 3.20 or newer. Install them with: sudo pacman -S --needed cmake" \
        "TTT2_LAUNCHER_TEST_ACTIONS=upscaler:fsr4;get-fsr4;quit"
    has "$h" '@test get-fsr4 failed Getting FSR 4 failed: Building FSR 4 needs CMake 3.20 or newer. Install them with: sudo pacman -S --needed cmake'
    [ -e "$h/.local/share/ttt2/fsr4" ] && fail "fsr4-fails: files left behind"
fi

# Ray tracing (x86-64): greyed with its reason where the game says this PC's card cannot; where it can, though Neural
# Rendering cannot run there, every route changes it, and display.ini has it.
if [ "$(uname -m)" = x86_64 ]; then
    said='{"dlss5": 1, "ok": false, "reason": "vendor", "gpu": "Card", "driver": "1", "need": "", "folder": "missing", "text": "", "rays":'
    h=$(home rays-cannot)
    run "$h" installed "TTT2_STUB_DLSS5=$said 0, \"rays_lack\": \"VK_KHR_ray_query\"}" \
        "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;focus:ray-tracing;wait:0.4;press:Return;wait:0.4;quit"
    clean "$h"
    has "$h" '@toast Ray tracing: Ray tracing does not work on this PC: Card or its driver lacks VK_KHR_ray_query.'
    [ -z "$(display_value "$h" ray_tracing)" ] || fail "rays-cannot: written"
    for way in "rays-enter low press:Return" "rays-right low press:Right" "rays-pad low pad:south" "rays-click low click:ray-tracing" \
        "rays-chip high click:sv/chips/2" "rays-touch high tap:sv/chips/2"; do
        read -r name want step <<< "$way"
        h=$(home "$name")
        run "$h" installed "TTT2_STUB_DLSS5=$said 1, \"rays_lack\": \"\"}" \
            "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;focus:ray-tracing;wait:0.4;$step;wait:0.5;quit"
        clean "$h"
        [ "$(display_value "$h" ray_tracing)" = "$want" ] || fail "$name: Ray tracing is '$(display_value "$h" ray_tracing)' after $step, not $want"
    done
fi

# DLSS 5 (x86-64): greyed with its reason where the game says this PC cannot, or its files are missing; Get Neural Rendering by
# every route opens the browser for the player's DLL, whose choice runs the stub worker with it; then the switch turns it
# on by every route. A failure says why; an older plugin is updated without the browser; the game's marker file shows it
# off with the reason, and switching it on again takes the file away.
if [ "$(uname -m)" = x86_64 ]; then
    can='{"dlss5": 1, "ok": true, "reason": "ok", "gpu": "AMD Radeon RX 9060 XT", "driver": "Mesa 26.3.1", "need": "", "folder": "missing", "text": ""}'
    cannot='{"dlss5": 1, "ok": false, "reason": "architecture", "gpu": "AMD Radeon RX 7800 XT", "driver": "Mesa 26.3.1", "need": "", "folder": "missing", "text": ""}'
    h=$(home dlss5-cannot)
    run "$h" installed "TTT2_STUB_DLSS5=$cannot" "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;focus:dlss5;wait:0.4;press:Return;wait:0.4;ids;quit"
    clean "$h"
    has "$h" '@toast Neural Rendering (DLSS 5): Neural Rendering is not supported on this PC: it needs an RDNA 4 card (AMD Radeon RX 9000 series), and this PC has AMD Radeon RX 7800 XT.'
    hasnt "$h" 'get-dlss5'
    [ -z "$(display_value "$h" dlss5)" ] || fail "dlss5-cannot: written"
    for way in "dlss5-enter press:Return" "dlss5-pad pad:south" "dlss5-click click:ROW" "dlss5-tap tap:ROW@30"; do
        read -r name step <<< "$way"
        h=$(home "$name")
        mkdir -p "$h/Downloads" && echo MZ > "$h/Downloads/nvngx_dlssnr.dll" && echo x > "$h/Downloads/a.txt"
        run "$h" installed "TTT2_STUB_DLSS5=$can" "TTT2_STUB_DLSS5_LOG=$h/dlss5.log" \
            "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;focus:dlss5;wait:0.4;${step/ROW/dlss5};wait:0.4;focus:get-dlss5;wait:0.4;${step/ROW/get-dlss5};wait:0.8;press:Return;wait:2;focused;focus:dlss5;wait:0.4;${step/ROW/dlss5};wait:0.5;quit"
        clean "$h"
        has "$h" '@toast Neural Rendering (DLSS 5): Its files are not on this PC yet: Get Neural Rendering, below, makes them.'
        has "$h" '@cue task-done'
        has "$h" '@test focused ok focus get-dlss5'
        [ "$(cat "$h/dlss5.log")" = "--progress --dll $h/Downloads/nvngx_dlssnr.dll --game $h/Games/Tekken Tag Tournament 2/Tekken Tag Tournament 2" ] || fail "$name: its worker got '$(cat "$h/dlss5.log")'"
        [ "$(display_value "$h" dlss5)" = on ] || fail "$name: Neural Rendering is '$(display_value "$h" dlss5)' after $step"
    done
    h=$(home dlss5-actions)
    run "$h" installed "TTT2_STUB_DLSS5=$can" "TTT2_STUB_DLSS5_LOG=$h/dlss5.log" \
        "TTT2_LAUNCHER_TEST_ACTIONS=dlss5:on;get-dlss5:$h/x.dll;get-dlss5;dlss5:on;frame-rate:120;dlss5:off;quit"
    has "$h" '@test dlss5:on failed '
    has "$h" '@test get-dlss5:.* ok Neural Rendering is ready'
    has "$h" '@test dlss5:on ok .*Neural Rendering on'
    has "$h" '@test dlss5:off ok .*Neural Rendering off'
    [ "$(tail -n 1 "$h/dlss5.log")" = "--progress --game $h/Games/Tekken Tag Tournament 2/Tekken Tag Tournament 2" ] || fail "dlss5-actions: the update asked for the DLL: $(tail -n 1 "$h/dlss5.log")"
    echo x > "$h/.local/share/ttt2/dlss5/starting.txt"
    sed -i 's/^dlss5 = off/dlss5 = on /' "$h/.config/ttt2/display.ini"
    run "$h" installed "TTT2_STUB_DLSS5=$can" "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;focus:dlss5;wait:0.4;press:Return;wait:0.5;quit"
    clean "$h"
    [ -e "$h/.local/share/ttt2/dlss5/starting.txt" ] && fail "dlss5-actions: the marker file stayed"
    [ "$(display_value "$h" dlss5)" = on ] || fail "dlss5-actions: not on again"
    h=$(home dlss5-fails)
    run "$h" installed "TTT2_STUB_DLSS5=$can" TTT2_STUB_DLSS5_FAIL="Neural Rendering needs version 310.9.16 or 310.8.0 of nvngx_dlssnr.dll: the file you chose (x.dll) is another version or another file." \
        "TTT2_LAUNCHER_TEST_ACTIONS=get-dlss5:$h/x.dll;quit"
    has "$h" 'failed Getting Neural Rendering failed: Neural Rendering needs version 310.9.16 or 310.8.0 of nvngx_dlssnr.dll: '
    [ -e "$h/.local/share/ttt2/dlss5" ] && fail "dlss5-fails: files left behind"

    # Remove Neural Rendering and Remove FSR 4 by every route, with their question (Cancel focused): what Get made and
    # the caches go, Neural Rendering is off, Upscaling stays, the focus is on Get; the player's own files stay.
    # Cancel, Escape and B keep everything.
    made() { # HOME: both got, Neural Rendering on, caches as Get and the game leave them, one file of the player's
        run "$1" installed "TTT2_STUB_DLSS5=$can" "TTT2_LAUNCHER_TEST_ACTIONS=upscaler:fsr4;get-fsr4;get-dlss5:$1/x.dll;tab:settings;tap:sec:display;wait:0.6;dlss5:on;quit"
        mkdir -p "$1/.cache/ttt2/dlss5/downloads" "$1/.cache/ttt2/fsr4/build-abcd1234/x" "$1/.cache/ttt2/nr/engine"
        echo x > "$1/.cache/ttt2/dlss5/downloads/34bbefc099f8ffd2-dlssnr-amd.tar.gz"
        echo x > "$1/.cache/ttt2/fsr4/build-abcd1234/x/a.o"
        ln -s "$1/.local/share/ttt2/dlss5/model" "$1/.cache/ttt2/nr/engine/model"
        echo x > "$1/.cache/ttt2/pipelines.bin"
        [ "$(display_value "$1" dlss5)" = on ] || fail "$name: Neural Rendering was not on"
    }
    for way in "remove-enter press:Return" "remove-pad pad:south" "remove-click click:ROW" "remove-tap tap:ROW"; do
        read -r name step <<< "$way"
        h=$(home "$name")
        made "$h"
        echo mine > "$h/.local/share/ttt2/fsr4/mine.txt"
        run "$h" installed "TTT2_STUB_DLSS5=$can" \
            "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;focus:remove-dlss5;wait:0.4;${step/ROW/remove-dlss5};wait:0.5;focused;focus:remove-made-confirm;wait:0.3;${step/ROW/remove-made-confirm};wait:1;focused;focus:remove-fsr4;wait:0.4;${step/ROW/remove-fsr4};wait:0.5;focus:remove-made-confirm;wait:0.3;${step/ROW/remove-made-confirm};wait:1;focused;quit"
        clean "$h"
        has "$h" '@cue task-done'
        [ "$(grep -o '@test focused ok focus [a-z0-9-]*' "$h/out.txt" | sed 's/.* //' | tr '\n' ' ')" = "remove-made-cancel get-dlss5 get-fsr4 " ] || fail "$name: the focus: $(grep '@test focused' "$h/out.txt")"
        [ -e "$h/.local/share/ttt2/dlss5" ] && fail "$name: Neural Rendering's files are still there"
        [ "$(ls "$h/.local/share/ttt2/fsr4")" = mine.txt ] || fail "$name: in fsr4: $(ls "$h/.local/share/ttt2/fsr4")"
        for left in dlss5 fsr4 nr; do [ -e "$h/.cache/ttt2/$left" ] && fail "$name: ~/.cache/ttt2/$left is still there"; done
        [ -e "$h/.cache/ttt2/pipelines.bin" ] || fail "$name: the game's own cache is gone"
        [ "$(display_value "$h" dlss5)" = off ] || fail "$name: Neural Rendering is still on"
        [ "$(display_value "$h" upscaler)" = fsr4 ] || fail "$name: Upscaling was changed"
    done
    for way in "remove-cancel press:Return" "remove-escape press:Escape" "remove-b pad:east" "remove-no click:remove-made-cancel"; do
        read -r name step <<< "$way"
        h=$(home "$name")
        made "$h"
        run "$h" installed "TTT2_STUB_DLSS5=$can" \
            "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;focus:remove-dlss5;wait:0.4;press:Return;wait:0.5;$step;wait:0.8;focused;quit"
        clean "$h"
        has "$h" '@test focused ok focus remove-dlss5'
        [ -e "$h/.local/share/ttt2/dlss5/dlss5.json" ] || fail "$name: the files are gone"
        [ "$(display_value "$h" dlss5)" = on ] || fail "$name: switched off"
    done
    # On a PC that cannot run it (another card now), with its files damaged, and by the test actions.
    h=$(home remove-actions)
    made "$h"
    echo '{"files": [' > "$h/.local/share/ttt2/dlss5/dlss5.json"
    run "$h" installed "TTT2_STUB_DLSS5=$cannot" "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:display;wait:0.6;ids;remove-dlss5;remove-dlss5;upscaler:off;remove-fsr4;wait:0.4;ids;quit"
    grep -q '@audit failed' "$h/out.txt" && fail "remove-actions: $(grep -m 3 '@audit failed' "$h/out.txt")"
    has "$h" '@ids .*remove-dlss5'
    has "$h" '@test remove-dlss5 ok Neural Rendering is removed'
    has "$h" '@test remove-dlss5 failed nothing to remove'
    has "$h" '@test remove-fsr4 ok FSR 4 is removed'
    [ -e "$h/.local/share/ttt2/dlss5" ] || [ -e "$h/.local/share/ttt2/fsr4" ] && fail "remove-actions: files left"
fi

# A key row: a tap reads about it (choosing its key takes a keyboard, whose Enter starts it); the mouse's click starts it.
h=$(home touch-key)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:keyboard;tap:key:face_right;wait:0.5;focused;quit"
clean "$h"
has "$h" '@test focused ok focus key:face_right'
hasnt "$h" '@capture start'
h=$(home mouse-key)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:sec:keyboard;click:key:face_right;wait:0.5;quit"
clean "$h"
has "$h" '@capture start key:face_right'
# Typing the name (the crimson side locked): a tap on Language leaves the typing onto it, and does not change it.
h=$(home touch-unlock)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;tap:player-name;wait:0.5;tap:language;wait:0.5;focused;quit"
clean "$h"
has "$h" '@cue drill-out'
has "$h" '@test focused ok focus language'
hasnt "$h" '@cue toggle'
grep -q '^language' "$h/.config/ttt2/game.ini" 2>/dev/null && fail "touch-unlock: the tap changed Language"
# Settings by touch opens at its top (the section tabs where they were: a key's focus far down the list once
# scrolled them away and put a row under the finger); keys come back to where they were.
# (The rows down to Prepare shaders: three more on x86-64, Ray tracing, DLSS 5 and Get Neural
# Rendering, once the game was asked about them.)
downs="press:Down;press:Down;press:Down;press:Down;press:Down;press:Down;press:Down;press:Down;press:Down;press:Down;press:Down;press:Down"
[ "$(uname -m)" = x86_64 ] && downs+=";press:Down;press:Down;press:Down"
for how in touch keys; do
    h=$(home "reopen-$how")
    printf 'text_size=150\n' > "$h/.config/ttt2/launcher.ini"
    back="tap:tab:home;tap:tab:settings"
    [ "$how" = keys ] && back="press:e;press:q"
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;wait:0.6;$downs;$back;focused;in-view:sec:display;quit"
    clean_but_view() { grep -q '@audit failed' "$1/out.txt" && fail "$1: $(grep -m 3 '@audit failed' "$1/out.txt")"; }
    clean_but_view "$h"
    if [ "$how" = touch ]; then
        has "$h" '@test focused ok focus fullscreen'
        has "$h" '@test in-view:sec:display ok'
    else
        has "$h" '@test focused ok focus precompile-shaders'
    fi
done
# A drag scrolls: it never taps the tile it began on, never toggles the box it began on; a tap does.
h=$(home touch-drag)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;drag:tile:josie@-80;wait:0.5;tap:tile:kazumi;wait:0.6;drag:outfits:kazumi@60;wait:0.5;focused;tap:outfits:kazumi;wait:0.5;quit"
clean "$h"
[ "$(grep -c '@cue drill-in' "$h/out.txt")" = 1 ] || fail "touch-drag: a drag opened a tile"
[ "$(grep -c '@cue toggle' "$h/out.txt")" = 1 ] || fail "touch-drag: $(grep -c '@cue toggle' "$h/out.txt") toggles, not the tap's one"
has "$h" '@test focused ok focus fighter:kazumi'
# A double tap's second tap is only for what the first one tapped: Home's Fighters row tapped twice opens Fighters,
# and the tile now under the finger is not opened.
h=$(home touch-double)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=double-tap:fighters;wait:0.6;quit"
clean "$h"
has "$h" '@cue tab'
hasnt "$h" '@cue drill-in'

# The Steam Controller's A and B, each a pad button AND a key Steam types, in either order (the key first: the pad's
# report comes at the next poll, after the key's frame): one Accept or Back wherever it lands, never a second one on
# what the first opened.
for how in steam steam-key; do
    h=$(home "$how-drill-in")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:josie;$how:south;wait:0.5" -- --frames "$h/frames"
    clean "$h" 7
    [ "$(sed -n '/@cue drill-in/,$p' "$h/out.txt" | grep -v '@cue move' | grep -c '@cue')" = 1 ] ||
        fail "$how-drill-in: $(grep '@cue' "$h/out.txt" | grep -v move | tr '\n' '|')"
    has "$h" '@frames idle ok (focus fighter:josie,'
    h=$(home "$how-drill-out")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:josie;pad:south;wait:0.4;$how:east;wait:0.5" -- \
        --frames "$h/frames"
    clean "$h" 7
    [ "$(sed -n '/@cue drill-out/,$p' "$h/out.txt" | grep -v '@cue move' | grep -c '@cue')" = 1 ] ||
        fail "$how-drill-out: $(grep '@cue' "$h/out.txt" | grep -v move | tr '\n' '|')"
    has "$h" '@frames idle ok (focus tile:josie,'
    h=$(home "$how-back-tab")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;$how:east;wait:0.5" -- --frames "$h/frames"
    clean "$h" 7
    [ "$(grep -c '@cue tab' "$h/out.txt")" = 2 ] || fail "$how-back-tab: $(grep -c '@cue tab' "$h/out.txt") tab changes"
    # (Back on Home's slab: UPDATE, the installed case has a fighter to update.)
    has "$h" '@frames idle ok (focus update-everything,'
    h=$(home "$how-dialog")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=focus:uninstall;$how:south;wait:0.6" -- --frames "$h/frames"
    clean "$h" 7
    [ "$(grep -c '@cue accept' "$h/out.txt")" = 1 ] || fail "$how-dialog: the dialog's button was pressed too"
    has "$h" '@frames idle ok (focus uninstall-cancel,'
done

# Choosing a key.
h=$(home keys-take)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;press:c;press:Return;press:j;quit"
clean "$h"
has "$h" '@capture start key:dpad_up'
has "$h" '@capture end D-pad Up is J'
grep -q '^dpad_up *= *13' "$h/.config/ttt2/keyboard.ini" || fail "keys-take: keyboard.ini has $(grep dpad_up "$h/.config/ttt2/keyboard.ini")"
h=$(home keys-esc)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;press:c;press:Return;press:Escape;quit"
clean "$h"
has "$h" '@capture end cancelled with Esc'
h=$(home keys-timeout)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;press:c;press:Return;wait:10.6;quit"
clean "$h"
has "$h" '@capture end no key was taken yet'
# The Steam Controller's A on a key row: the pad's press starts choosing; the Enter Steam types for it 4 ms later is
# not taken as the key (and starts nothing else); B then stops choosing with D-pad Up still W.
h=$(home keys-steam)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;press:c;steam:south;wait:0.5;pad:east;quit"
clean "$h"
has "$h" '@capture start key:dpad_up'
has "$h" '@capture end no key was taken yet'
[ "$(grep -c '@capture start' "$h/out.txt")" = 1 ] || fail "keys-steam: one A started choosing more than once"
hasnt "$h" 'is Return'
# The other order: the Enter Steam types arrives first and starts choosing; the pad's report of the same
# A, read at the next poll 30 ms later, is not the pad's B: choosing goes on, the next key is taken.
h=$(home keys-steam-key)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;press:c;steam-key:south;wait:0.5;press:j;quit"
clean "$h"
has "$h" '@capture start key:dpad_up'
has "$h" '@capture end D-pad Up is J'
[ "$(grep -c '@capture' "$h/out.txt")" = 2 ] || fail "keys-steam-key: $(grep '@capture' "$h/out.txt" | tr '\n' '|')"
hasnt "$h" '@cue back'
# A key it refuses (F11 stays with the game): its note, a refusal cue, choosing goes on until a key it takes.
h=$(home keys-refuse)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;press:c;press:Return;press:F11;press:j;quit"
clean "$h"
has "$h" '@cue refuse'
has "$h" '@capture end D-pad Up is J'

# Typing the player's name (Settings > Game, its row first). The keyboard: its text, Backspace, a character it
# refuses (said, a refusal cue, typing goes on), Enter keeps the name in game.ini.
name_is() {
    grep -q "^player_name = $2\$" "$1/.config/ttt2/game.ini" ||
        fail "$1: game.ini has $(grep player_name "$1/.config/ttt2/game.ini" 2>/dev/null || echo 'no name')"
}
h=$(home name-keys)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:Return;type:Zorbax;press:BackSpace;type:é;type:Q;press:Return;quit"
clean "$h"
has "$h" '@name start'
has "$h" '@cue refuse'
has "$h" '@name end game.ini: player name ZorbaQ'
name_is "$h" ZorbaQ
# Esc, and a tab changed while typing: the name as it was.
h=$(home name-esc)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=player-name:Kept;press:Return;type:Other;press:Escape;press:Return;type:Gone;tab:home;wait:0.3;quit"
clean "$h"
# (Esc says the name kept; Home leaves Settings, typing ends with it.)
has "$h" '@name end kept: game.ini: player name Kept'
[ "$(grep -c '@name end' "$h/out.txt")" = 2 ] ||
    fail "name-esc: $(grep '@name' "$h/out.txt" | tr '\n' '|')"
name_is "$h" Kept
# A pad on the on-screen keys: A types (a capital first), X deletes, Y types a space, Start keeps the name.
h=$(home name-pad)
run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;pad:south;pad:south;pad:west;pad:right;pad:south;pad:north;pad:south;pad:start;quit"
clean "$h"
has "$h" '@name end game.ini: player name W w'
name_is "$h" "W w"
# The Steam Controller's A (its pad's A AND an Enter Steam types, in either order), on the row and on a key: one
# press each, the Enter never taken as Done (the name goes on being typed).
for how in steam steam-key; do
    h=$(home "name-$how")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;$how:south;wait:0.5;$how:south;wait:0.5;type:x;pad:start;quit"
    clean "$h"
    [ "$(grep -c '@name start' "$h/out.txt")" = 1 ] || fail "name-$how: $(grep '@name' "$h/out.txt" | tr '\n' '|')"
    name_is "$h" Qx
done
# The Language row (Settings > Game, below Player name): Right and Left change it on the row, the pad's A takes the
# next one, language: sets one, each saved in game.ini (fr, de, fr, it, es, then it).
h=$(home language)
run "$h" installed \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:Down;press:Right;press:Right;press:Left;language:IT;pad:south;press:Left;quit"
clean "$h"
has "$h" '@test language:IT ok'
grep -q '^language = it$' "$h/.config/ttt2/game.ini" ||
    fail "language: game.ini has $(grep language "$h/.config/ttt2/game.ini" 2>/dev/null || echo 'no language')"

# Tekken 3's fighter, no disc image chosen yet: every button that chooses one of his copies opens the browser for it,
# the TEKKEN 3 group header's and his own panel's, by pointer, Enter and the pad. (The panel's button once had the
# header's id: an id declared twice in a frame does nothing the second time, and the panel's did nothing.)
t3=$WORK/tekken3-case.json
"$PYTHON" -I - "$STUB/../../../model/tests/golden/installed/case.json" "$t3" <<'PY'
import json, sys
case = json.load(open(sys.argv[1]))
case['status']['fighters'].append({
    'name': 'gon', 'display': 'Gon', 'code': 'gon', 'game': 'tekken3', 'dlc': None, 'installed': False,
    'outdated': False, 'newer': False, 'update': False, 'moveset_saved': True, 'outfits': 0, 'outfits_added': False,
    'needs_game': False, 'look': None, 'look_update': False})
case['status']['tekken3'] = {'found': False, 'path': None, 'error': 'No disc image chosen', 'kind': 'none',
                             'title': None}
case['status']['look3ds'] = {'found': False, 'path': None, 'error': 'No 3DS game image chosen', 'kind': 'none',
                             'title': 'A 3DS game'}
json.dump(case, open(sys.argv[2], 'w'))
PY
i=0
for way in "tekken3 focus:choose-tekken3;click:choose-tekken3" "tekken3 focus:choose-tekken3;press:Return" \
    "3ds focus:choose-3ds;click:choose-3ds" "3ds focus:choose-3ds;pad:south" \
    "tekken3 focus:tile:gon;click:tile:gon;click:fv/choose-tekken3" \
    "tekken3 focus:tile:gon;press:Return;press:Return" "tekken3 focus:tile:gon;pad:south;pad:south" \
    "tekken3 focus:tile:gon;click:tile:gon;click:choose-tekken3" "3ds focus:tile:gon;press:Return;click:choose-3ds"; do
    set -- $way
    i=$((i + 1))
    h=$(home "tekken3-$i")
    run "$h" installed "TTT2_STUB_CASE=$t3" "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;$2;ids;quit" -- --size 1280x800
    clean "$h"
    has "$h" "@picker $1"
done

# Both of his images read, Gon added with his 3DS look: his panel's look switch updates him at once with the other
# look (one import, --look tekken3; launcher.ini keeps look3ds_use=no), by pointer and by the pad drilled in; his
# panel's own Forget 3DS Image (Enter, drilled in) forgets it without an import; Choose 3DS Image opens its browser,
# and closing it leaves the list where it was: his tile in view (the list once came back at its top).
t3look=$WORK/tekken3-look-case.json
"$PYTHON" -I - "$t3" "$t3look" <<'PY'
import json, sys
case = json.load(open(sys.argv[1]))
next(f for f in case['status']['fighters'] if f['name'] == 'gon').update(installed=True, look='3ds')
case['status']['tekken3'] = {'found': True, 'path': '/games/t3.cue', 'error': None, 'kind': None, 'title': 'Tekken 3'}
case['status']['look3ds'] = {'found': True, 'path': '/games/gon.3ds', 'error': None, 'kind': None,
                             'title': 'A 3DS game'}
json.dump(case, open(sys.argv[2], 'w'))
PY
i=0
# (Forget 3DS Image goes with the image: the focus then on Choose 3DS Image..., where it was; once it fell on Remove.)
for way in "flip focus:tile:gon;click:look:tekken3" "flip focus:tile:gon;pad:south;focus:look:tekken3;pad:south" \
    "forget focus:tile:gon;press:Return;focus:fv/forget-3ds;press:Return" "forget focus:tile:gon;click:fv/forget-3ds" \
    "forget focus:tile:gon;focus:fv/forget-3ds;pad:south" "choose focus:tile:gon;click:fv/choose-3ds" \
    "back focus:tile:gon;click:fv/choose-3ds;press:Escape;rows:tile:gon:0"; do
    set -- $way
    i=$((i + 1))
    h=$(home "tekken3-look-$i")
    printf 'tekken3_copy=/games/t3.cue\nlook3ds_copy=/games/gon.3ds\n' > "$h/.config/ttt2/launcher.ini"
    run "$h" installed "TTT2_STUB_CASE=$t3look" "TTT2_STUB_STATE=$h/stub-state.json" \
        "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;$2;focused;ids;quit" -- --size 1280x800
    clean "$h"
    imports=$(cat "$h/stub-state.json.log" 2> /dev/null | wc -l)
    case $1 in
    flip)
        [ "$imports" = 1 ] || fail "$h: $imports imports, not one"
        grep -qs -- '--look tekken3' "$h/stub-state.json.log" || fail "$h: not imported with --look tekken3"
        grep -qx 'look3ds_use=no' "$h/.config/ttt2/launcher.ini" || fail "$h: launcher.ini kept no look3ds_use=no" ;;
    forget)
        [ "$imports" = 0 ] || fail "$h: forgetting the 3DS image imported"
        grep -q 'look3ds_copy' "$h/.config/ttt2/launcher.ini" && fail "$h: launcher.ini still names the 3DS image"
        has "$h" "@test focused ok focus fv/choose-3ds" ;;
    choose) has "$h" "@picker 3ds" ;;
    back) has "$h" "@test rows:tile:gon:0 ok 1 in view" ;;
    esac
done

# Things pressed that once did nothing: Settings > Keyboard's two notes (a key given to two inputs, a folder that
# cannot be written: both once had one id, the second did nothing), Enter on the task's details log (its own: it opens
# the log's file where there is one).
# (Root, as in CI's container, writes in a folder whatever its mode: the launcher runs without that right.)
h=$(home knotes)
printf 'dpad_up = 7\ndpad_right = 7\n' > "$h/.config/ttt2/keyboard.ini"
chmod 555 "$h/.config/ttt2"
drop=-dac_override,-dac_read_search
if [ "$(id -u)" = 0 ] && setpriv --inh-caps=$drop --bounding-set=$drop true 2> /dev/null; then
    as_user=(setpriv --inh-caps=$drop --bounding-set=$drop --)
fi
if [ "$(id -u)" = 0 ] && [ ${#as_user[@]} = 0 ]; then
    echo "SKIPPED: Settings > Keyboard's two notes (root, and setpriv cannot drop its right to write anywhere)" >&2
else
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:settings;press:c;press:c;click:key:face_top;press:p;quit"
    clean "$h"
    # (The key chosen was not saved: the note that says so was there, beside the one about the key given twice.)
    grep -q 'face_top' "$h/.config/ttt2/keyboard.ini" && fail "$h: keyboard.ini was written: its note was not tested"
    grep -q 'dpad_right = 7' "$h/.config/ttt2/keyboard.ini" || fail "$h: keyboard.ini lost its key given twice"
fi
as_user=()
chmod 755 "$h/.config/ttt2"
h=$(home details-log)
echo "kit $(head -n1 "$STUB/kit/VERSION" | sed 's/-.*//')-111111111111" > "$h/Games/Tekken Tag Tournament 2/.ttt2-build"
run "$h" installed \
    "TTT2_LAUNCHER_TEST_ACTIONS=update-everything;focus:details;press:Return;focus:task/log;press:Return;pad:south;quit"
clean "$h"
has "$h" '@test update-everything ok'

# Adding and removing with the stub importer: the fighter's own progress, the task strip; Cancel.
h=$(home add)
run "$h" installed TTT2_STUB_STEP_SECONDS=0.3 "TTT2_LAUNCHER_TEST_SHOTS=$h/shots" \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:kazumi;add:kazumi;remove:lucky_chloe;quit"
clean "$h"
has "$h" '@test add:kazumi ok'
has "$h" '@test remove:lucky_chloe ok'
# An add that begins while Home keeps an update's end (not closed: Fighters reached by a tab): that end's screen
# closes, and back on Home its own page shows, its first item focused (it once showed the add's end in the update's
# frame: the builder's steps with the add's, Play and Next).
h=$(home kept-end)
echo "kit $(head -n1 "$STUB/kit/VERSION" | sed 's/-.*//')-111111111111" > "$h/Games/Tekken Tag Tournament 2/.ttt2-build"
run "$h" installed \
    "TTT2_LAUNCHER_TEST_ACTIONS=update;in-view:task/close;tab:fighters;add:kazumi;tab:home;in-view:play;focused;quit"
clean "$h"
has "$h" '@test update ok'
has "$h" '@test in-view:task/close ok'
has "$h" '@test add:kazumi ok'
has "$h" '@test in-view:play ok'
hasnt "$h" '@test focused ok focus task'
h=$(home add-cancel)
run "$h" installed TTT2_STUB_STEP_SECONDS=1 TTT2_LAUNCHER_TEST_CANCEL=0 \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;add-all:tekken7;quit"
has "$h" '@test add-all:tekken7 failed'
grep -q '@audit failed' "$h/out.txt" && fail "add-cancel: $(grep -m 3 '@audit failed' "$h/out.txt")"

# "Stop and quit?" while an add runs: its percent is the running task's, the task strip's number (it once counted the
# game builder's steps over the import's log: 87 % at the start).
h=$(home quit-percent)
run "$h" installed TTT2_STUB_STEP_SECONDS=3 TTT2_LAUNCHER_TEST_QUIT_AT=0.15 \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;add:kazumi;quit"
clean "$h"
has "$h" '@test quit-while-running asks'
read -r dialog strip <<< "$(sed -n 's/^@quit-percent dialog=\([0-9]*\) strip=\([0-9]*\)$/\1 \2/p' "$h/out.txt")"
[ -n "${dialog:-}" ] && [ "$dialog" = "$strip" ] && [ "$dialog" -lt 60 ] ||
    fail "$h: the question's percent is not the strip's: $(grep -m 1 '@quit-percent' "$h/out.txt")"

# An add or remove that ended: the focus is never left on Remove (the panel's main button becomes it), by pointer,
# Enter and the pad, drilled in or not: their tile has it.
i=0
# (A remove asks first: its Remove pressed by the same route.)
for way in "kazumi focus:tile:kazumi;click:fighter:kazumi" "kazumi focus:tile:kazumi;press:Return;press:Return" \
    "kazumi focus:tile:kazumi;pad:south;pad:south" \
    "lucky_chloe focus:tile:lucky_chloe;click:fighter:lucky_chloe;click:remove-confirm" \
    "lucky_chloe focus:tile:lucky_chloe;pad:south;focus:fighter:lucky_chloe;pad:south;pad:right;pad:south" \
    "josie focus:tile:josie;press:Return;focus:remove:josie;press:Return;press:Right;press:Return"; do
    set -- $way
    i=$((i + 1))
    h=$(home "ended-focus-$i")
    run "$h" installed "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;$2;focused;quit" -- --size 1280x800
    clean "$h"
    has "$h" "@test focused ok focus tile:$1"
done

# A remove that failed: its whole reason and its log, from the task strip's Details (pointer, Enter, the pad, and after
# one started from the drilled-in panel), on Home's task screen; Close goes back to Fighters.
long="Cannot remove the characters: the folder /games/example/Tekken Tag Tournament 2/game is not an installed game"
long+=" built by this launcher (no game program and no content in it). Choose the game's folder again on Home, or"
long+=" install it again, then try once more: nothing was changed."
i=0
for way in "click:strip/details" "focus:strip/details;press:Return" "focus:strip/details;pad:south" \
    "focus:tile:lucky_chloe;press:Return;focus:fighter:lucky_chloe;press:Return;press:Right;press:Return;focus:strip/details;pad:south"; do
    i=$((i + 1))
    h=$(home "failed-details-$i")
    start="focus:tile:lucky_chloe;remove:lucky_chloe;"
    case $way in focus:tile:*) start= ;; esac
    run "$h" installed "TTT2_STUB_IMPORT_FAIL=$long" \
        "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;${start}$way;focused;ids;press:Return;focused;quit" -- --size 1280x800
    [ "$(cat "$h/code.txt")" = 0 ] || fail "$h: exit code $(cat "$h/code.txt")"
    grep -q '@audit failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@audit failed' "$h/out.txt")"
    grep -q '@test focused ok focus task/close' "$h/out.txt" || fail "$h: Details did not open the task screen"
    grep '^@ids' "$h/out.txt" | grep -q ' task/log' || fail "$h: no log on the task screen"
    grep '^@ids' "$h/out.txt" | grep -q ' task/again' || fail "$h: no Try Again for the remove"
    [ "$(grep -c '@test focused ok' "$h/out.txt")" = 2 ] || fail "$h: the walk stopped early"
    # (Close: Fighters again, the strip gone with the task, the focus back where it was before the strip.)
    grep '@test focused ok' "$h/out.txt" | tail -n 1 | grep -q 'focus tile:lucky_chloe$' ||
        fail "$h: Close left the focus on $(grep '@test focused ok' "$h/out.txt" | tail -n 1)"
done
# Its Try Again (pointer, Enter, the pad): the same remove once more, back on Fighters; Close by pointer goes back too.
i=0
for way in "click:task/again" "focus:task/again;press:Return" "focus:task/again;pad:south" "click:task/close"; do
    i=$((i + 1))
    h=$(home "failed-again-$i")
    run "$h" installed "TTT2_STUB_IMPORT_FAIL=$long" "TTT2_STUB_STATE=$h/stub-state.json" \
        "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:lucky_chloe;remove:lucky_chloe;click:strip/details;$way;focused;quit" \
        -- --size 1280x800
    [ "$(cat "$h/code.txt")" = 0 ] || fail "$h: exit code $(cat "$h/code.txt")"
    grep -q '@audit failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@audit failed' "$h/out.txt")"
    runs=$(grep -c -- '--remove' "$h/stub-state.json.log" 2> /dev/null)
    case $way in *again*) want=2 ;; *) want=1 ;; esac
    [ "$runs" = "$want" ] || fail "$h: $runs removes, not $want"
    has "$h" '@test focused ok focus tile:lucky_chloe'
done

# "Stop and quit?" during Home's UPDATE of an older install (the builder's steps): the same number as the task strip
# and Home's (Home once gave each of the builder's steps an equal share: 47 % against the strip's 25 %).
h=$(home quit-percent-update)
echo "kit $(head -n1 "$STUB/kit/VERSION" | sed 's/-.*//')-111111111111" > "$h/Games/Tekken Tag Tournament 2/.ttt2-build"
run "$h" installed TTT2_STUB_STEP_SECONDS=0.3 TTT2_LAUNCHER_TEST_QUIT_AT=0.3 \
    "TTT2_LAUNCHER_TEST_ACTIONS=update-everything;quit"
clean "$h"
read -r dialog strip <<< "$(sed -n 's/^@quit-percent dialog=\([0-9]*\) strip=\([0-9]*\)$/\1 \2/p' "$h/out.txt")"
[ -n "${dialog:-}" ] && [ "$dialog" = "$strip" ] ||
    fail "$h: the question's percent is not the strip's: $(grep -m 1 '@quit-percent' "$h/out.txt" || echo none)"

# Remove asks first: "Remove Josie Rizal?" with Keep focused; Keep (pointer), Escape and B keep them, the focus back on
# Remove (drilled in: still drilled in, B then goes back to the tile); its Remove removes them once. By pointer, Enter
# and the pad, drilled in or not.
i=0
for way in "1 focus:tile:josie;click:remove:josie;focused;click:remove-keep;focused;click:remove:josie;click:remove-confirm" \
    "1 focus:tile:josie;focus:remove:josie;press:Return;focused;press:Escape;focused;press:Return;press:Right;press:Return" \
    "1 focus:tile:josie;focus:remove:josie;pad:south;focused;pad:east;focused;pad:south;pad:right;pad:south" \
    "1 focus:tile:josie;press:Return;focus:remove:josie;press:Return;focused;press:Escape;focused;press:Return;press:Right;press:Return" \
    "0 focus:tile:josie;pad:south;focus:remove:josie;pad:south;focused;pad:east;focused;pad:east"; do
    set -- $way
    i=$((i + 1))
    h=$(home "remove-asks-$i")
    run "$h" installed "TTT2_STUB_STATE=$h/stub-state.json" "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;$2;focused;quit" \
        -- --size 1280x800
    clean "$h"
    runs=$(grep -c -- '--remove' "$h/stub-state.json.log" 2> /dev/null)
    [ "${runs:-0}" = "$1" ] || fail "$h: ${runs:-0} removes, not $1"
    seen=$(grep '@test focused ok' "$h/out.txt" | sed 's/.*focus //' | tr '\n' ' ')
    [ "$seen" = "remove-keep remove:josie tile:josie " ] || fail "$h: the focus went $seen"
done
# A drill-in from a tile never lands on Remove while anything else is there: Lucky Chloe (up to date: her row's main
# button removes her) gets her Outfits, Gon (up to date, both images) his look switch on the look he has.
installed=$STUB/../../../model/tests/golden/installed/case.json
i=0
for way in "outfits:lucky_chloe $installed focus:tile:lucky_chloe;press:Return" \
    "outfits:lucky_chloe $installed focus:tile:lucky_chloe;pad:south" "look:3ds $t3look focus:tile:gon;pad:south" \
    "look:3ds $t3look focus:tile:gon;press:Return"; do
    set -- $way
    i=$((i + 1))
    h=$(home "drill-target-$i")
    printf 'tekken3_copy=/games/t3.cue\nlook3ds_copy=/games/gon.3ds\n' > "$h/.config/ttt2/launcher.ini"
    run "$h" installed "TTT2_STUB_CASE=$2" "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;$3;focused;quit" -- --size 1280x800
    clean "$h"
    has "$h" "@test focused ok focus $1"
done
# The quit question while a task runs keeps a drill-in: Keep Running, then B goes back to the tile (it once went
# Home). (Steps of 3 s: the update still runs when the question has been shown and answered.)
h=$(home quit-keeps-drill)
printf 'tekken3_copy=/games/t3.cue\nlook3ds_copy=/games/gon.3ds\n' > "$h/.config/ttt2/launcher.ini"
run "$h" installed "TTT2_STUB_CASE=$t3look" "TTT2_STUB_STATE=$h/stub-state.json" TTT2_STUB_STEP_SECONDS=3 \
    TTT2_LAUNCHER_TEST_QUIT_AT=0.3 \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:gon;pad:south;focus:look:tekken3;pad:south;pad:east;focused;quit" \
    -- --size 1280x800
clean "$h"
has "$h" '@test quit-while-running asks'
has "$h" '@test focused ok focus tile:gon'

# A task that ends while the quit question is open: the question goes (it would say a finished task is not finished),
# nothing quits, and the focus is on the tile, not on the panel's main button (Remove once he is added).
h=$(home quit-task-ends)
run "$h" installed TTT2_STUB_STEP_SECONDS=0.05 TTT2_LAUNCHER_TEST_QUIT_AT=0.3 \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:kazumi;click:fighter:kazumi;wait:1;focused;ids;quit" \
    -- --size 1280x800
clean "$h"
has "$h" '@test quit-asked yes'
has "$h" '@test focused ok focus tile:kazumi'
hasnt "$h" 'keep-running'

# Gon's panel with his portrait (a made-up one: a plain card of the select portrait's size) at the default 1280x800,
# as the player starts (added with his 3DS look, only the disc image chosen: UPDATE READY): his look switch on one
# line (it once broke in two, 3DS under Tekken 3), his whole panel in view without scrolling, his name to his Remove,
# the focus on his tile and drilled in (the seam leans: another width). And while an update runs with both images
# chosen (Change and Forget 3DS Image too): nothing comes near the seam (every frame audited) and it all stays in view.
packs=$WORK/packs
mkdir -p "$packs/gon/art"
printf '# Gon, from a test\ncode = gon\n' > "$packs/gon/character.ini"
"$PYTHON" -I - "$packs/gon/art/portrait_1p.nut" <<'PY'
import struct, sys
w, h = 356, 612
blocks = ((w + 3) // 4) * ((h + 3) // 4)
data = struct.pack('<HHI', 0x7bef, 0x2945, 0x55555555) * blocks
tex = struct.pack('>IIIH', 0x50 + len(data), 0, len(data), 0x50) + b'\0' * 5 + bytes([0]) + struct.pack('>HH', w, h)
tex += b'\0' * (0x50 - len(tex))
open(sys.argv[1], 'wb').write(b'NTP3' + struct.pack('>HH', 2, 1) + b'\0' * 8 + tex + data)
PY
t3ready=$WORK/tekken3-ready-case.json
t3both=$WORK/tekken3-both-case.json
"$PYTHON" -I - "$t3look" "$t3ready" "$t3both" "$packs" <<'PY'
import json, sys
case = json.load(open(sys.argv[1]))
case['status']['packs_folder'] = sys.argv[4]
gon = next(f for f in case['status']['fighters'] if f['name'] == 'gon')
gon.update(update=True, look_update=True)
json.dump(case, open(sys.argv[3], 'w'))
case['status']['look3ds'] = {'found': False, 'path': None, 'error': 'No 3DS game image chosen', 'kind': 'none',
                             'title': 'A 3DS game'}
json.dump(case, open(sys.argv[2], 'w'))
PY
whole="same-line:look:tekken3,look:3ds;in-view:fv/label;in-view:fv/first;in-view:fv/portrait;in-view:remove:gon"
h=$(home gon-panel)
printf 'tekken3_copy=/games/t3.cue\n' > "$h/.config/ttt2/launcher.ini"
run "$h" installed "TTT2_STUB_CASE=$t3ready" \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:gon;$whole;press:Return;focused;$whole;quit" -- --size 1280x800
clean "$h"
has "$h" '@test focused ok focus fighter:gon'
[ "$(grep -c '@test same-line:look:tekken3,look:3ds ok' "$h/out.txt")" = 2 ] || fail "$h: the look switch is not on one line"
h=$(home gon-panel-task)
printf 'tekken3_copy=/games/t3.cue\nlook3ds_copy=/games/gon.3ds\n' > "$h/.config/ttt2/launcher.ini"
run "$h" installed "TTT2_STUB_CASE=$t3both" "TTT2_STUB_STATE=$h/stub-state.json" TTT2_STUB_STEP_SECONDS=0.3 \
    TTT2_LAUNCHER_TEST_RUNNING_CHECKS="$whole;in-view:fv/progress;in-view:fv/forget-3ds" \
    "TTT2_LAUNCHER_TEST_ACTIONS=tab:fighters;focus:tile:gon;press:Return;press:Return;quit" -- --size 1280x800
clean "$h"
hasnt "$h" '@while-running .* failed'
[ "$(grep -c '@while-running .* ok' "$h/out.txt")" = 7 ] || fail "$h: $(grep '@while-running' "$h/out.txt" | tr '\n' '|')"

# A game that ends with an error: why is in view on Home, on a phone's screen too, with Play and with UPDATE there.
for case in installed appimage-current; do
    h=$(home "game-error-$case")
    g="$h/Games/Tekken Tag Tournament 2"
    cat > "$g/Tekken Tag Tournament 2" <<'SH'
#!/usr/bin/env bash
case "${1:-}" in --dlss5-check|--precompile) exit 0 ;; esac
printf 'ttt2: GPU: the name of one\nttt2: Vulkan: what it lacks\n' >&2
exit 70
SH
    mkdir -p "$g/game"
    run "$h" "$case" "PATH=$g:$PATH" "TTT2_LAUNCHER_TEST_ACTIONS=play;in-view:home/error0;quit" -- --size 1600x720 --scale 1.4
    has "$h" '@test play failed The game stopped with an error (exit code 70)'
    has "$h" '@test in-view:home/error0 ok'
    hasnt "$h" '@audit failed'
done

if [ "$failures" -gt 0 ]; then
    echo "$failures failed (outputs in $WORK/*/out.txt)" >&2
    exit 1
fi
echo "launcher screens: all passed"
