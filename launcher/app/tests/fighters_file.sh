#!/usr/bin/env bash
# Fighters exported to a file and imported from it (Fighters: Import from a File, Export to a File), offscreen,
# against the stubs of tests/stub (never the real importer or game), each run in a scratch home of its own below WORK:
#
#   fighters_file.sh LAUNCHER STUB WORK PYTHON
#
# The launcher checks every frame itself, as in screens.sh ("@audit failed ..."). On top:
# - from the list to the end (the browser, the page, its check boxes, its first row) by pointer, Enter and the pad;
# - Back by every route; nothing ticked; Cancel; a failed import's Try Again; a file that cannot be used;
# - import before all else on 64-bit ARM, and there where the list is not (no Steam, no answer of the importer);
# - the notice of fighters that need a new export on Home, in the list and in their panel;
# - the page at several sizes and text sizes.
set -u
LAUNCHER=$1 STUB=$2 WORK=$3 PYTHON=$4
rm -rf "$WORK" && mkdir -p "$WORK"
failures=0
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
    printf '#!/usr/bin/env bash\nexit 0\n' > "$g/Tekken Tag Tournament 2"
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
        "${vars[@]}" timeout 240 "$LAUNCHER" "$@" > "$h/out.txt" 2>&1
    echo $? > "$h/code.txt"
}
has() { grep -q -- "$2" "$1/out.txt" || fail "$1: no '$2' in its output: $(tail -n 5 "$1/out.txt")"; }
hasnt() { grep -q -- "$2" "$1/out.txt" && fail "$1: '$2' in its output: $(grep -m 2 -- "$2" "$1/out.txt")"; }
# clean HOME: exit 0, no audit problem, no failed step
clean() {
    local h=$1
    [ "$(cat "$h/code.txt")" = 0 ] || fail "$h: exit code $(cat "$h/code.txt"): $(tail -n 5 "$h/out.txt")"
    grep -q '@audit failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@audit failed' "$h/out.txt")"
    grep -q '@test .* failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@test .* failed' "$h/out.txt")"
}

# Fighters in a file (a stand-in of one in Downloads: JSON, which the stub importer reads). Kazumi is not added here:
# ticked by herself; Josie is, with an older pack in the file: ticked by the player; Reina cannot be imported.
fighters_home() {
    local h
    h=$(home "$1")
    mkdir -p "$h/Downloads"
    printf '%s' '{"fighters": ["kazumi", "josie", "reina"], "older": ["josie"],
        "cannot": {"reina": "Their place is taken by another fighter here."}}' > "$h/Downloads/pc.fighters"
    echo "$h"
}
# file_run HOME CASE ACTIONS [VAR=value...]: at 1280x800, what the stub importer did in HOME/stub-state.json.log
file_run() {
    local h=$1 case=$2 actions=$3
    shift 3
    run "$h" "$case" "TTT2_STUB_STATE=$h/stub-state.json" "$@" "TTT2_LAUNCHER_TEST_ACTIONS=$actions;quit" -- --size 1280x800
}
# did HOME PATTERN COUNT: so many of the stub importer's runs had these arguments
did() {
    local n
    n=$(grep -c -- "$2" "$1/stub-state.json.log" 2> /dev/null)
    [ "${n:-0}" = "$3" ] || fail "$1: ${n:-0} runs with '$2', not $3: $(cat "$1/stub-state.json.log" 2> /dev/null)"
}
# The whole way by pointer, Enter and the pad: the file chosen (the browser on it already), Josie ticked too, imported;
# then all of them exported to Downloads but Josie. The focus ends on what opened each page.
for how in "click click" "key press:Return" "pad pad:south"; do
    set -- $how
    if [ "$1" = click ]; then
        in="click:import-file;ids;click:pe:1;click:transfer:josie;click:transfer-start"
        out="click:export-file;click:transfer:josie;click:transfer-start;ids;click:pk/choose-here"
    else
        in="focus:import-file;$2;ids;focused;$2;focused;focus:transfer:josie;$2;focus:transfer-start;$2"
        out="focus:export-file;$2;focused;focus:transfer:josie;$2;focus:transfer-start;$2;ids;focused;$2"
    fi
    h=$(fighters_home "file-$1")
    file_run "$h" installed "tab:fighters;$in;focused;$out;focused"
    clean "$h"
    has "$h" '@picker fighters'
    has "$h" '@picker export'
    did "$h" "^kazumi josie --import $h/Downloads/pc.fighters --game " 1
    did "$h" " --export $h/Downloads --launcher-version " 1
    grep -q '@test focused ok focus import-file' "$h/out.txt" || fail "$h: an import ends with another focus"
    grep '@test focused' "$h/out.txt" | tail -n 1 | grep -q 'focus export-file' || fail "$h: an export ends with another focus"
    "$PYTHON" -I -c 'import json, sys
names = json.load(open(sys.argv[1]))["fighters"]
sys.exit("josie" in names or "kazumi" not in names or len(names) < 3)' "$h/Downloads/golden-fist-stub.fighters" ||
        fail "$h: exported $(cat "$h/Downloads/golden-fist-stub.fighters" 2> /dev/null)"
done
has "$WORK/file-key" '@test focused ok focus pe:1'
has "$WORK/file-key" '@test focused ok focus transfer-start'
has "$WORK/file-key" '@test focused ok focus pk/here'

# Back closes the page (Escape, B, its own button), from its first row or a check box, then the next one leaves Fighters;
# nothing was imported or exported.
i=0
for way in "import press:Escape" "export pad:east" "import click:transfer-close" "export focus:transfer-close;press:Return" \
    "import focus:transfer-all;pad:east"; do
    set -- $way
    i=$((i + 1))
    h=$(fighters_home "file-back-$i")
    open="focus:$1-file;press:Return"
    [ "$1" = import ] && open+=";press:Return"
    file_run "$h" installed "tab:fighters;$open;focused;$2;focused;ids;press:Escape;focused"
    clean "$h"
    has "$h" '@test focused ok focus transfer-start'
    has "$h" "@test focused ok focus $1-file"
    grep '^@ids' "$h/out.txt" | grep -q ' tile:josie' || fail "$h: the list did not come back"
    grep '@test focused' "$h/out.txt" | tail -n 1 | grep -q 'focus update-everything' || fail "$h: the second Back did not go to Home"
    [ -e "$h/stub-state.json.log" ] && fail "$h: something ran: $(cat "$h/stub-state.json.log")"
done

# Nothing ticked: the first row says why; All fighters ticks and unticks every one that can come. Reina's row says why
# she cannot.
h=$(fighters_home file-none)
file_run "$h" installed "tab:fighters;focus:import-file;press:Return;press:Return;focus:transfer:kazumi;press:Return;focus:transfer-start;press:Return;focus:transfer:reina;press:Return;focus:transfer-all;press:Return;focus:transfer-start;press:Return"
clean "$h"
[ "$(grep -c '@cue refuse' "$h/out.txt")" = 2 ] || fail "$h: $(grep -c '@cue refuse' "$h/out.txt") refusals, not 2"
did "$h" "^kazumi josie --import " 1

# Cancel while it runs (the strip's button as the test presses it): nothing said done, the stub stopped before its end.
for what in import export; do
    h=$(fighters_home "file-cancel-$what")
    open="focus:$what-file;press:Return"
    [ $what = import ] && open+=";press:Return"
    then="press:Return"
    [ $what = export ] && then+=";press:Return"
    file_run "$h" installed "tab:fighters;$open;$then;focused" TTT2_STUB_STEP_SECONDS=1 TTT2_LAUNCHER_TEST_CANCEL=0.1
    clean "$h"
    hasnt "$h" '@cue task-done'
    hasnt "$h" '@cue task-failed'
    has "$h" "@test focused ok focus $what-file"
    [ -e "$h/stub-state.json.log" ] && fail "$h: it was not cancelled"
done

# A failed import: its Details and Try Again (the same file and fighters once more), then its Close.
h=$(fighters_home file-fails)
file_run "$h" installed "tab:fighters;focus:import-file;press:Return;press:Return;press:Return;click:strip/details;ids;click:task/again;focused" \
    "TTT2_STUB_IMPORT_FAIL=Kazumi's pack is damaged: try the file again."
[ "$(cat "$h/code.txt")" = 0 ] || fail "$h: exit code $(cat "$h/code.txt")"
grep -q '@audit failed' "$h/out.txt" && fail "$h: $(grep -m 3 '@audit failed' "$h/out.txt")"
did "$h" "^kazumi --import $h/Downloads/pc.fighters" 2

# A file that cannot be used: its why, no row that starts it, another one to choose (in the browser again).
h=$(fighters_home file-broken)
echo 'not a file of fighters' > "$h/Downloads/pc.fighters"
file_run "$h" installed "tab:fighters;focus:import-file;press:Return;press:Return;focused;ids;in-view:tv/n0;press:Return;ids;press:Escape;focused"
clean "$h"
[ "$(grep -c '@test focused ok focus transfer-file' "$h/out.txt")" = 2 ] || fail "$h: the focus is not on Choose Another File"
grep '^@ids' "$h/out.txt" | grep -q ' transfer-start' && fail "$h: a file that cannot be used can be imported"
has "$h" '@picker fighters' # (Choose Another File)

# 64-bit ARM: Import from a File is the first thing on Fighters; with no list at all (the importer's answer failed, no
# Tekken 7, no Steam) it is there on every computer, and with no game installed it says why not.
h=$(fighters_home file-first)
file_run "$h" installed "tab:fighters;focused;pad:south;pad:south;pad:south" TTT2_LAUNCHER_TEST_FILE_FIRST=1
clean "$h"
has "$h" '@test focused ok focus import-file'
did "$h" "^kazumi --import " 1
for case in status-fails no-steam tekken8-only; do
    h=$(fighters_home "file-$case")
    file_run "$h" "$case" "tab:fighters;ids;click:import-file;ids"
    clean "$h"
    grep '^@ids' "$h/out.txt" | grep -q ' import-file' || fail "$h: no Import from a File"
    has "$h" '@picker fighters'
done
h=$(fighters_home file-no-game)
rm -rf "$h/Games" "$h/.config/ttt2/installed"
file_run "$h" not-installed "tab:fighters;click:import-file;ids"
clean "$h"
has "$h" '@cue refuse'
hasnt "$h" '@picker'

# Fighters that need a new export: said on Home, above the list, and in their panel, whose only button is Remove; Update
# is not offered for them (Home's slab is Play again: Josie was the only one to update).
h=$(fighters_home reexport)
file_run "$h" installed \
    "in-view:home/reexport;focused;tab:fighters;focus:fx:reexport;in-view:rv/about;focus:tile:josie;press:Return;focused;ids" \
    TTT2_STUB_REEXPORT=josie
clean "$h"
has "$h" '@test focused ok focus play'
has "$h" '@test focused ok focus fighter:josie'
grep '^@ids' "$h/out.txt" | grep -q ' remove:josie' && fail "$h: Remove twice in the panel"

# The page and the notice at several window, scale and text sizes: every frame audited.
page="in-view:home/kick;tab:fighters;focus:fx:reexport;focus:import-file;press:Return;press:Return;press:Down;press:Right"
page+=";press:Down;press:Down;press:Down;press:Down;press:Up;press:Escape;focus:export-file;press:Return;press:Down;press:Down"
page+=";press:Down;press:Escape;quit"
for spec in "1920x1080 1 100" "2560x1440 2 100" "1280x800 1 150" "960x640 1 125"; do
    read -r size scale text <<< "$spec"
    h=$(fighters_home "file-$size-$text")
    printf 'text_size=%s\n' "$text" > "$h/.config/ttt2/launcher.ini"
    run "$h" installed TTT2_STUB_REEXPORT=josie,reina "TTT2_LAUNCHER_TEST_ACTIONS=$page" -- --size "$size" --scale "$scale"
    clean "$h"
    [ "$(grep -c '@test .* ok' "$h/out.txt")" = 21 ] || fail "$h: the walk stopped early"
done

if [ "$failures" -gt 0 ]; then
    echo "$failures failed (outputs in $WORK/*/out.txt)" >&2
    exit 1
fi
echo "launcher fighters in a file: all passed"
