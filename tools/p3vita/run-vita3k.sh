#!/usr/bin/env bash
# Runs one route on an installed VPK in the headless Vita3K, with the arguments and the OUT folder of run-linux.sh, for playthrough.py:
#
#   run-vita3k.sh -b VPK -o OUT -r ROUTE [-s CARD] [-t SECONDS] [-d DISPLAY] [VAR=VAL...]
#
# OUT gets route.flat, save/ (the memory card after the run), orpheus.log (a link to the live log while the game runs), shots/, orpheus.ini, vita3k.log and rc. The VPK
# is installed when it is newer than the last one this script installed. rc is the N of the route's `exit N`, 124 when the run took SECONDS (default
# 7200), 1 when the game ended without an `exit`.
#
# Environment: P3VITA_ISO (required), P3VITA_INI (a file that becomes the game's orpheus.ini), P3VITA_VITA3K (the root of vita3k-headless.sh, default ~/.cache/p3vita/vita3k), VITA3K_APPRUN.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
iso="${P3VITA_ISO:?set P3VITA_ISO to the retail ISO}"
export P3VITA_VITA3K="${P3VITA_VITA3K:-$HOME/.cache/p3vita/vita3k}"
vpk= out= route= card= limit=7200
while getopts 'b:o:r:s:t:d:' opt; do
    case "$opt" in
        b) vpk="$OPTARG" ;; o) out="$OPTARG" ;; r) route="$OPTARG" ;; s) card="$OPTARG" ;; t) limit="$OPTARG" ;; d) export P3VITA_DISPLAY="$OPTARG" ;;
        *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[[ -f "$vpk" && -n "$out" && -f "$route" ]] || { echo "usage: $0 -b VPK -o OUT -r ROUTE [-s CARD] [-t SECONDS] [-d DISPLAY] [VAR=VAL...]" >&2; exit 2; }

mkdir -p "$out"
out="$(cd "$out" && pwd)"
data="$P3VITA_VITA3K/pref/ux0/data/Orpheus/Persona3FES"
device=ux0:data/Orpheus/Persona3FES
stamp="$P3VITA_VITA3K/playthrough-vpk"
if [[ ! -f "$stamp" || "$vpk" -nt "$stamp" || "$(<"$stamp")" != "$(realpath "$vpk")" ]]; then
    "$here/vita3k-headless.sh" install "$vpk" 2>>"$out/harness.log"
    realpath "$vpk" >"$stamp"
fi
mkdir -p "$P3VITA_VITA3K/pref/ur0/data" "$data"
ln -sf "$iso" "$data/p3fes.iso"
printf '[game]\niso = %s/p3fes.iso\n' "$device" >"$data/orpheus.ini"
[[ -z "${P3VITA_INI:-}" ]] || cp "$P3VITA_INI" "$data/orpheus.ini"
rm -rf "$data/shots" "$data/save" "$data/orpheus.log" "$data/heartbeat.log"
mkdir -p "$data/shots" "$data/save/mc0"
[[ -z "$card" ]] || cp -r "$card/." "$data/save/"
python3 "$here/../p3/routes/flatten.py" "$route" "$data/route.flat"
cp "$data/route.flat" "$out/"
# tty: playthrough.py reads the story's steps from the game's own prints, which the Vita build leaves out
printf '%s\n' "P4PC_INPUT_SCRIPT=$device/route.flat" "P4PC_SAVE_DIR=$device/save" P4PC_TRAP_CONTINUE=1 P4PC_INPUT_STATE_LOG=1 P4PC_DIAG=1 P3VITA_DIAG=tty "$@" \
    "P4PC_CAPTURE_PNG=$device/shots/shot_%d.png" >"$data/env.txt"

keep() {
    rm -rf "$out/orpheus.log" "$out/shots" "$out/save"
    cp "$data/orpheus.log" "$out/" 2>/dev/null || touch "$out/orpheus.log"
    cp -r "$data/shots" "$data/save" "$out/"
    cp "$data/orpheus.ini" "$P3VITA_VITA3K/vita3k.log" "$out/" 2>/dev/null || true
}
ln -sfn "$data/orpheus.log" "$out/orpheus.log"
rm -rf "$out/shots"
ln -sfn "$data/shots" "$out/shots"
trap '"$here/vita3k-headless.sh" stop 2>>"$out/harness.log" || true; keep' EXIT
started=$SECONDS
"$here/vita3k-headless.sh" exit -t "$limit" >"$out/tty.log" 2>>"$out/harness.log" || true
rc="$(grep -a -m1 -o '\[input_script\] exit [0-9]*' "$data/orpheus.log" | grep -o '[0-9]*$' || true)"
[[ -n "$rc" ]] || { rc=1; ((SECONDS - started < limit)) || rc=124; }
echo "$rc" >"$out/rc"
exit "$rc"
