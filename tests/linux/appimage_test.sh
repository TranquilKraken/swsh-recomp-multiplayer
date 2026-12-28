#!/bin/bash
# Tries the AppImage the way Recomp Launcher uses it: unpacked in a folder with a space in its name, APPIMAGE not set, its data
# in RECOMPLAUNCHER_DATA. A stand-in for the game (make_test_game.py) is set up without a window, recompiled with what the
# AppImage brings, and started. What it can't tell: how the real game runs.
# Usage: tests/linux/appimage_test.sh <AppImage>     (needs Xvfb and a Vulkan driver, e.g. mesa-vulkan-drivers' llvmpipe)
set -uo pipefail
IMAGE=$(readlink -f "$1")
HERE=$(readlink -f "$(dirname "$0")")
WORK=$(mktemp -d)
trap 'kill "${XVFB:-}" 2>/dev/null; rm -rf "$WORK"' EXIT
unset APPIMAGE APPDIR DISPLAY WAYLAND_DISPLAY SteamDeck RECOMPLAUNCHER_MODE RECOMPLAUNCHER_PAD
export RECOMPLAUNCHER=1 RECOMPLAUNCHER_DATA="$WORK/the game/recompdata"
mkdir -p "$WORK/the game" "$WORK/empty" "$WORK/packed"
cd "$WORK/the game" && "$IMAGE" --appimage-extract >/dev/null || exit 1
RUN="$WORK/the game/squashfs-root/AppRun"
touch "$WORK/packed/game.xci"
python3 "$HERE/make_test_game.py" "$WORK/sword" &
python3 "$HERE/make_test_game.py" "$WORK/shield" 01008DB008C2C000 &
python3 "$HERE/make_test_game.py" "$WORK/other" 0100000000010000 &
wait

failed=0
check() {  # name, expected exit status, a regular expression for the last line, command...
    local name=$1 status=$2 want=$3 out got; shift 3
    out=$("$@" 2>/dev/null </dev/null); got=$?
    if [ $got = "$status" ] && [[ $(tail -1 <<<"$out") =~ $want ]]; then echo "ok   $name"
    else echo "FAIL $name: exit $got, last line: $(tail -1 <<<"$out")"; failed=1; fi
}
has() { if grep -qaE "$2" "$RECOMPLAUNCHER_DATA/lasrecomp.log"; then echo "ok   $1"; else echo "FAIL $1"; tail -20 "$RECOMPLAUNCHER_DATA/lasrecomp.log"; failed=1; fi; }

check "a folder without the game is refused" 1 '^wrong-input game No game files' "$RUN" --prepare "--game=$WORK/empty"
check "packed files are refused" 1 '^wrong-input game Those are packed' "$RUN" --prepare "--game=$WORK/packed"
check "another game is refused" 1 "^wrong-input game That's not" "$RUN" --prepare "--game=$WORK/other"
check "no folder and nothing set up" 2 '^--prepare needs' "$RUN" --prepare
check "the game is set up and recompiled" 0 '^progress 1 Ready' "$RUN" --prepare "--game=$WORK/sword"
check "a second time there is nothing to do" 0 '^progress 1 Already built' "$RUN" --prepare "--game=$WORK/sword"
rm -rf "$WORK/sword"
check "nor without the player's copy" 0 '^progress 1 Already built' "$RUN" --prepare
echo another > "$RECOMPLAUNCHER_DATA/extracted/lasgame.so.id"
check "after an update it recompiles from what it kept" 0 '^progress 1 Ready' "$RUN" --prepare

Xvfb -displayfd 3 -screen 0 1280x800x24 3>"$WORK/display" 2>/dev/null & XVFB=$!
for _ in $(seq 50); do [ -s "$WORK/display" ] && break; sleep 0.1; done
export DISPLAY=:$(cat "$WORK/display")
check "Play starts it and it ends by itself" 0 '' env SteamDeck=1 timeout 60 "$RUN" --play
has "its code ran (vector arithmetic, a system call)" '^\[guest\] OKB'
has "a Steam Deck's defaults" 'controller layout: Xbox'
has "the log is written to its last line" '^ExitProcess'
check "another copy replaces it" 0 '^progress 1 Ready' "$RUN" --prepare "--game=$WORK/shield"
rm -rf "$RECOMPLAUNCHER_DATA/extracted"
check "Play with nothing set up opens the start screen" 0 '' \
    env LARECOMP_LAUNCHER_SHOT=10 "LARECOMP_SHOT_PATH=$WORK/start.png" timeout 60 "$RUN" --play
if [ -s "$WORK/start.png" ]; then echo "ok   which draws"; else echo "FAIL which draws"; failed=1; fi
left=$(find "$WORK/the game" -maxdepth 1 -mindepth 1 ! -name squashfs-root ! -name recompdata)
if [ -z "$left" ]; then echo "ok   nothing written outside its data folder"; else echo "FAIL written outside: $left"; failed=1; fi
exit $failed
