#!/usr/bin/env bash
# Makes the game saves the scenarios start from (tools/p3vita/scenario.sh), by playing the repo's routes on the Linux build:
#
#   tools/p3vita/make-saves.sh [NAME...]        the named saves (default: all), each from its parent save; a missing parent is made first
#   tools/p3vita/make-saves.sh --list
#
# Each save is a memory card directory, $P3VITA_SAVES/NAME/mc0/BASLUS-21621Save0 (slot 1), made by one route from New Game or from the save
# before it in the chain. The routes run under P4PC_TURBO=2 (no draws). Rebuild the set after a change to the game's logic: an old save can
# hold a state the new code would not reach. The saves are game data: never commit them.
#
# Environment: P3VITA_CACHE (default ~/.cache/p3vita), P3VITA_SAVES (default $P3VITA_CACHE/saves), P3VITA_SCENARIO_RUNS (the runs' logs go
# to its saves/ folder, default $P3VITA_CACHE/work/scenarios), P3VITA_LINUX_BUILD (default $P3VITA_CACHE/build-linux), P3VITA_ISO, P3VITA_DISPLAY (the Xvfb display, default :93).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
routes="$here/../p3/routes"
cache="${P3VITA_CACHE:-$HOME/.cache/p3vita}"
saves="${P3VITA_SAVES:-$cache/saves}"
runs="${P3VITA_SCENARIO_RUNS:-$cache/work/scenarios}/saves"
build="${P3VITA_LINUX_BUILD:-$cache/build-linux}"

# NAME|PARENT (- for New Game)|ROUTE of tools/p3/routes|the game's limit in seconds|ROUTE_PARAMS of the route (optional)
# W=240: the wait before the 4/30 guardian's first command that wins the fight on 24931f4 (0 and 140 lose it; lib/forced_night.route).
chain=(
    "dorm-4-7-evening|-|save-lounge-4-7.route|300"
    "dorm-4-18-evening|-|save-lounge-4-18.route|300"
    "tartarus-entrance-4-20|dorm-4-18-evening|save-entrance-4-20.route|300"
    "tartarus-entrance-4-20-return|tartarus-entrance-4-20|save-entrance-4-20-return.route|300"
    "dorm-4-21-evening|tartarus-entrance-4-20-return|save-lounge-4-21.route|300"
    "dorm-4-25-evening|dorm-4-21-evening|save-lounge-4-25.route|300"
    "tartarus-entrance-4-30|dorm-4-25-evening|save-entrance-4-30.route|300"
    "dorm-5-1-evening|dorm-4-25-evening|save-lounge-5-1.route|300|W=240"
    "dorm-5-8-evening|dorm-5-1-evening|save-lounge-5-8.route|300"
    "dorm-5-11-evening|dorm-5-8-evening|save-lounge-5-11.route|900|BOSS=debug_win W=200"
    "dorm-6-6-evening|dorm-5-11-evening|save-lounge-6-6.route|900"
    "dorm-6-9-evening|dorm-6-6-evening|save-lounge-6-9-debug.route|900"
    "dorm-7-6-evening|dorm-6-9-evening|save-lounge-7-6.route|900"
)

row_of() {
    local row
    for row in "${chain[@]}"; do
        [[ "${row%%|*}" == "$1" ]] && { echo "$row"; return 0; }
    done
    echo "no save $1 (--list)" >&2
    return 1
}

make_save() {
    local name="$1" row parent route limit params started out
    row="$(row_of "$name")"
    IFS='|' read -r _ parent route limit params <<<"$row"
    if [[ "$parent" != - && ! -d "$saves/$parent/mc0" ]]; then
        make_save "$parent"
    fi
    out="$runs/$name"
    started=$SECONDS
    if ! ROUTE_PARAMS="$params" "$here/run-linux.sh" -b "$build/p3pc" -o "$out" -r "$routes/$route" ${parent:+$([[ "$parent" == - ]] || echo "-s $saves/$parent")} \
        -t "$limit" P4PC_TURBO=2; then
        echo "$name: FAILED (exit $(<"$out/rc")), see $out/orpheus.log" >&2
        grep -a -m1 'INPUT_SCRIPT FAIL' "$out/orpheus.log" >&2 || true
        exit 1
    fi
    rm -rf "$saves/$name"
    mkdir -p "$saves/$name"
    cp -r "$out/save/mc0" "$saves/$name/"
    echo "$name: made from ${parent/#-/New Game} by $route in $((SECONDS - started)) s -> $saves/$name"
}

if [[ "${1:-}" == --list ]]; then
    printf '%s\n' "${chain[@]}" | awk -F'|' '{ printf "%-30s from %-30s %s\n", $1, $2 == "-" ? "New Game" : $2, $3 }'
    exit 0
fi
names=("$@")
if ((${#names[@]} == 0)); then
    for row in "${chain[@]}"; do names+=("${row%%|*}"); done
fi
for name in "${names[@]}"; do row_of "$name" >/dev/null; done

source "$here/options.sh"
linux_options
"$here/build.sh" "$build" "${options[@]}" -- p3pc >/dev/null || { echo "the Linux build failed" >&2; exit 1; }
for name in "${names[@]}"; do
    make_save "$name"
done
