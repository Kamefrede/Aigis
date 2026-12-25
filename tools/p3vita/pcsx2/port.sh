#!/usr/bin/env bash
# The port's side of the comparison: plays a route on a VPK in Vita3K at 4:3 and leaves its shot_NAME.png in OUT.
#
#   port.sh VPK TITLE_ID CARD ROUTE OUT [SECONDS]
#
# Environment: P3VITA_ISO, P3VITA_VITA3K_SEED, and the variables of tools/p3vita/vita3k-headless.sh (P3VITA_VITA3K, P3VITA_DISPLAY, VITA3K_APPRUN).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
vpk="$1" card="$3" route="$4" out="$5" limit="${6:-250}"
export P3VITA_TITLE_ID="$2" P3VITA_VITA3K="${P3VITA_VITA3K:-$HOME/.cache/p3vita/vita3k-pictures}"
data="$P3VITA_VITA3K/pref/ux0/data/Orpheus/Persona3FES" vita=ux0:data/Orpheus/Persona3FES
"$here/../vita3k-headless.sh" install "$vpk"
rm -rf "$data/save" "$data/shots"
mkdir -p "$P3VITA_VITA3K/pref/ur0/data" "$data/save" "$data/shots" "$out"
cp "$P3VITA_VITA3K_SEED/pref/ur0/data/libshacccg.suprx" "$P3VITA_VITA3K/pref/ur0/data/"
ln -sf "$P3VITA_ISO" "$data/p3fes.iso"
printf '[game]\niso = %s/p3fes.iso\n' "$vita" >"$data/orpheus.ini"
cp -r "$card/." "$data/save/"
python3 "$here/../../p3/routes/flatten.py" "$route" "$data/route.flat"
printf '%s\n' "P4PC_INPUT_SCRIPT=$vita/route.flat" "P4PC_SAVE_DIR=$vita/save" "P4PC_TURBO=${P4PC_TURBO:-2}" P4PC_ASPECT=4:3 P4PC_TRAP_CONTINUE=1 \
    "P4PC_CAPTURE_PNG=$vita/shots/shot_%d.png" >"$data/env.txt"
"$here/../vita3k-headless.sh" exit -t "$limit" >"$out/tty.log" 2>"$out/harness.log" || true
cp "$data/orpheus.log" "$data"/shots/*.png "$out/" || true
grep -a '\[input_script\] exit\|INPUT_SCRIPT FAIL' "$out/orpheus.log" || echo "the route did not end within $limit s" >&2
