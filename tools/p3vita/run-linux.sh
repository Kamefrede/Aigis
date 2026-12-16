#!/usr/bin/env bash
# Runs one route on the Linux p3pc, hidden on its own Xvfb display, and leaves everything the run wrote in OUT:
#
#   run-linux.sh -b P3PC -o OUT -r ROUTE [-s CARD] [-t SECONDS] [-d DISPLAY] [VAR=VAL...]
#
# OUT gets route.flat (the route, flattened), save/ (the memory card: a copy of CARD, a directory holding mc0/), orpheus.log (stdout and
# stderr), shot_<name>.png (the route's `shot` steps and P4PC_CAPTURE_FRAMES), audio.txt (P4PC_AUDIO_HASH) and rc (the exit code). The run has no
# settings file (P4PC_CONFIG=none), continues past traps (P4PC_TRAP_CONTINUE=1: they are counted from the log), prints the state words and the
# perf lines (P4PC_INPUT_STATE_LOG=1, P4PC_DIAG=1) and is killed after SECONDS (default 600; exit 124). VAR=VAL adds or overrides a variable.
# Exits with the game's code: 0 the route's `exit 0`, 4 an input-script timeout.
#
# Environment: P3VITA_ISO (the retail ISO, required), P3VITA_DISPLAY (the Xvfb display, default :93; -d overrides it).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
iso="${P3VITA_ISO:?set P3VITA_ISO to the retail ISO}"
bin= out= route= card= limit=600 display="${P3VITA_DISPLAY:-:93}"
while getopts 'b:o:r:s:t:d:' opt; do
    case "$opt" in
        b) bin="$OPTARG" ;; o) out="$OPTARG" ;; r) route="$OPTARG" ;; s) card="$OPTARG" ;; t) limit="$OPTARG" ;; d) display="$OPTARG" ;;
        *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[[ -x "$bin" && -n "$out" && -f "$route" ]] || { echo "usage: $0 -b P3PC -o OUT -r ROUTE [-s CARD] [-t SECONDS] [-d DISPLAY] [VAR=VAL...]" >&2; exit 2; }
# Xvfb -displayfd fails under WSLg, which owns /tmp/.X11-unix, so the display number is fixed.
[[ ! -e "/tmp/.X${display#:}-lock" ]] || { echo "display $display is taken (another run?)" >&2; exit 2; }

mkdir -p "$out"
out="$(cd "$out" && pwd)"
rm -rf "$out/save" "$out"/shot_*.png "$out/audio.txt"
mkdir -p "$out/save/mc0"
[[ -z "$card" ]] || cp -r "$card/." "$out/save/"
python3 "$here/../p3/routes/flatten.py" "$route" "$out/route.flat"

Xvfb "$display" -screen 0 1280x960x24 -nolisten tcp >/dev/null 2>&1 &
xvfb=$!
trap 'kill "$xvfb" 2>/dev/null || true' EXIT
for _ in $(seq 50); do
    DISPLAY="$display" timeout 2 xdotool getdisplaygeometry >/dev/null 2>&1 && break
    sleep 0.1
done

rc=0
(cd "$out" && env DISPLAY="$display" XDG_DATA_HOME="$out/xdg" SDL_AUDIODRIVER=dummy P4PC_CONFIG=none P4PC_ISO="$iso" \
    P4PC_SAVE_DIR="$out/save" P4PC_INPUT_SCRIPT="$out/route.flat" P4PC_TRAP_CONTINUE=1 P4PC_INPUT_STATE_LOG=1 P4PC_DIAG=1 \
    P4PC_CAPTURE_PNG="$out/shot_%d.png" P4PC_AUDIO_HASH="$out/audio.txt" "$@" \
    timeout -k 10 "$limit" "$bin" >"$out/orpheus.log" 2>&1) || rc=$?
echo "$rc" >"$out/rc"
exit "$rc"
