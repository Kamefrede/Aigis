#!/usr/bin/env bash
# Changes every setting of Config as a player does, saves, starts the game again and checks that each one is kept:
#
#   settings-test.sh linux P3PC OUT [DISPLAY]
#   settings-test.sh vita VPK OUT [DISPLAY]        in the headless Vita3K
#
# OUT/walk and OUT/walk-restart hold the two runs (cfg-walk.route, cfg-walk-restart.route: their pictures show each state). The routes assert the game's own
# seven options, this script the two of orpheus.ini. Environment: that of run-linux.sh or run-vita3k.sh, and P3VITA_SAVES (the saves of make-saves.sh).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
routes="$here/../p3/routes"
saves="${P3VITA_SAVES:-$HOME/.cache/p3vita/saves}"
[[ $# -ge 3 && ("$1" == linux || "$1" == vita) ]] || { echo "usage: $0 linux P3PC OUT [DISPLAY] | vita VPK OUT [DISPLAY]" >&2; exit 2; }
platform="$1" game="$2" out="$3" display="${4:-:93}"
mkdir -p "$out"
out="$(cd "$out" && pwd)"

run() { # NAME CARD INI: plays cfg-NAME.route into OUT/NAME, whose orpheus.ini starts as INI
    local dir="$out/$1" route="$routes/cfg-$1.route"
    mkdir -p "$dir"
    if [[ "$platform" == linux ]]; then
        cp "$3" "$dir/orpheus.ini"
        ROUTE_PARAMS="TO_VOLUME=5 TO_PARTY=2 TO_CONFIRM=4" "$here/run-linux.sh" -b "$game" -o "$dir" -r "$route" -s "$2" -t 240 -d "$display" \
            P4PC_TURBO=2 P4PC_SETTINGS_TEST=1 P4PC_CONFIG="$dir/orpheus.ini"
    else
        P3VITA_INI="$3" "$here/run-vita3k.sh" -b "$game" -o "$dir" -r "$route" -s "$2" -t 240 -d "$display" P4PC_TURBO=1 P4PC_SETTINGS_TEST=1
    fi || { echo "FAIL $1: exit $?"; grep -a -m1 'INPUT_SCRIPT FAIL' "$dir/orpheus.log" || true; exit 1; }
    ! grep -a 'p4pc: TRAP ' "$dir/orpheus.log" || { echo "FAIL $1: a trap"; exit 1; }
}

kept() { # NAME: the two settings of orpheus.ini
    grep -qx 'volume = 85' "$out/$1/orpheus.ini" && grep -qx 'party_control = 1' "$out/$1/orpheus.ini" || { echo "FAIL $1: orpheus.ini"; cat "$out/$1/orpheus.ini"; exit 1; }
}

printf '[audio]\nvolume = 100\n' >"$out/first.ini"
run walk "$saves/dorm-5-11-evening" "$out/first.ini"
kept walk
run walk-restart "$out/walk/save" "$out/walk/orpheus.ini"
kept walk-restart
echo "settings-test ($platform): every setting is kept, pictures in $out"
