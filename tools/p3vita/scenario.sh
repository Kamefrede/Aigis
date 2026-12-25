#!/usr/bin/env bash
# Loads a game save, reaches one scene in seconds, measures it for a fixed number of flips and prints a summary of at most 40 lines
# (docs/platform/testing.md "Scenarios"):
#
#   tools/p3vita/scenario.sh NAME [--vita] [--record]
#   tools/p3vita/scenario.sh --list
#
# The run goes under P4PC_TURBO=2 (no draws) to the route's `measure` step, then draws every frame, unpaced, until the route's `exit 0`.
# Unpaced, the frame times are CPU costs. P4PC_MEASURE_PACED=1 in the environment (P3VITA_SCENARIO_ENV for --vita) plays the measured part at
# the game's own 30 Hz on the host clock instead, as a player sees it.
# PASS needs the route's `exit 0` after `measure` (every state word on the way held), no TRAP line and a clean exit. The fps per area and the
# costs count only the flips after `measure`. The route's `shot` steps are compared with the scenario's reference shots; --record makes this
# run's shots the reference. --vita runs the VPK in the headless Vita3K on the host GPU (tools/p3vita/vita3k-headless.sh) instead of the Linux
# build. The Vita build has no GPU driver yet (BUILDING.md): its frames go to the counting sink and its shots have no pixels. The game is killed after 10 minutes.
#
# Environment: P3VITA_CACHE (default ~/.cache/p3vita), P3VITA_SAVES (the saves of tools/p3vita/make-saves.sh, default $P3VITA_CACHE/saves),
# P3VITA_SCENARIO_REF (the reference shots, default $P3VITA_CACHE/scenario-ref), P3VITA_SCENARIO_RUNS (the runs, default
# $P3VITA_CACHE/work/scenarios), P3VITA_LINUX_BUILD / P3VITA_VITA_BUILD (the build directories, default $P3VITA_CACHE/build-linux and
# build-vita), P3VITA_ISO (the retail ISO, required),
# P3VITA_DISPLAY (the run's Xvfb display, default :93 for a Linux run and :97 for --vita; give parallel runs one each) and the
# variables of vita3k-headless.sh (P3VITA_VITA3K: its root, default $P3VITA_CACHE/vita3k). P3VITA_SCENARIO_ENV adds NAME=VALUE lines, space separated, to a
# --vita run's env.txt (P3VITA_DIAG and the like, docs/platform/diagnostics.md).
# P3VITA_SCENARIO_LIMIT: the seconds after which a run is killed, default 600 (rooftop needs more in Vita3K on a busy PC).
set -euo pipefail
# Bash reads a script as it runs it: an edit to this file during a 10-minute run used to resume it mid-line ("log: unbound variable").
# The braces make bash read the whole script first.
{

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
routes="$repo/tools/p3/routes"
cache="${P3VITA_CACHE:-$HOME/.cache/p3vita}"
saves="${P3VITA_SAVES:-$cache/saves}"
refs="${P3VITA_SCENARIO_REF:-$cache/scenario-ref}"
runs="${P3VITA_SCENARIO_RUNS:-$cache/work/scenarios}"
iso="${P3VITA_ISO:?set P3VITA_ISO to the retail ISO}"
limit="${P3VITA_SCENARIO_LIMIT:-600}"

# NAME|SAVE (a directory of $saves, - for none)|what the scene is|the environment lines it needs, space separated (test hooks). The route is tools/p3/routes/scenario-NAME.route.
scenarios=(
    "title|-|the title menu (title/menus), from boot"
    "dorm|dorm-4-18-evening|the 1F lounge of the dorm, 4/18 Evening (field)"
    "tartarus|tartarus-entrance-4-20|the tutorial floor, Thebel 2F, 4/20 Dark Hour (Tartarus)"
    "battle|tartarus-entrance-4-20|the tutorial floor's first fight, start to end (battle)"
    "party|tartarus-entrance-4-20|PARTY CONTROL: Yukari and Junpei commanded in the tutorial fight (docs/platform/settings.md)|P4PC_PARTY_CONTROL=1"
    "sheet|dorm-4-7-evening|the 1F lounge of the dorm, 4/7 Evening, and the sign-in sheet's menu (the flip 21429 checkpoint, #63)"
    "rooftop|dorm-4-7-evening|the first fight, two Cowardly Maya on the roof, 4/9 Dark Hour, start to end (the flip 45994 checkpoint, #63)"
    "town|dorm-4-21-evening|Paulownia Mall, 4/21 Evening, through the dorm's door and the Town Map (town)"
    "date94|entrance-1-31|the late-game Adamah fight: the wheel and a Morning Star cast (the destination-alpha study, #94)"
    "boss|tartarus-entrance-4-30|the Thebel 5F guardian (3 Venus Eagles), 4/30 Dark Hour, its first 900 flips (boss battle)"
    "fullmoon|dorm-5-8-evening|the High Priestess on the monorail, 5/9 Dark Hour, her whole fight (the first full-moon boss)"
    "june|dorm-6-6-evening|the Emperor and the Empress, 6/8 full moon, by a party kept standing (debug-assisted)"
    "movie|-|the opening movie, from boot: a picture 300 and 900 flips in, then skipped (movies)"
    "nyx|gf-15756-Save0-1-31|the Nyx Avatar on Thebel 2F, five turns (test hook)|P4PC_TEST_ENCOUNTER=0x1ad"
    "spells|gf-15756-Save0-1-31|the five dearest spells on three giants, Thebel 2F (test hooks)|P4PC_TEST_ENCOUNTER=0x2ce P4PC_TEST_SKILLS=0x119,0x116,0x60,0x171,0x11a"
    "takaya|gf-15756-Save0-1-31|Takaya on Thebel 2F, five turns (test hook)|P4PC_TEST_ENCOUNTER=0x1ab"
    "answer|gf-18286-SaveG0-3-31|The Answer's guardian 0x1f5 in the Abyss, two turns (test hook)|P4PC_TEST_ENCOUNTER=0x1f5"
    "kyoto|gf-15539-Save8-11-19|the hot spring of the Kyoto inn, 11/19 Evening, until he is caught (field)"
    "longplay|dorm-5-11-evening|27 days from 5/11, 71,000 flips: set P3VITA_SCENARIO_LIMIT (the hardware session's long play)"
)

usage() { echo "usage: $0 NAME [--vita] [--record] | --list" >&2; exit 2; }

name= vita= record=
for arg in "$@"; do
    case "$arg" in
        --vita) vita=1 ;;
        --record) record=1 ;;
        --list) printf '%s\n' "${scenarios[@]}" | awk -F'|' '{ printf "%-15s %-24s %s\n", $1, $2, $3 }'; exit 0 ;;
        -*) usage ;;
        *) [[ -z "$name" ]] || usage; name="$arg" ;;
    esac
done
[[ -n "$name" ]] || usage
save= hooks=()
for row in "${scenarios[@]}"; do
    IFS='|' read -r n s _ lines <<<"$row"
    [[ "$n" != "$name" ]] || { save="$s"; read -ra hooks <<<"$lines"; }
done
route="$routes/scenario-$name.route"
[[ -n "$save" ]] || { echo "no scenario $name (--list)" >&2; exit 2; }
# The game's settings a scenario needs on both platforms. The movie's tick clock (docs/platform/movies.md) steps the movie per flip, so
# Linux and Vita3K shoot the same pictures at their different speeds.
scenario_env=(${hooks[@]+"${hooks[@]}"})
[[ "$name" != movie ]] || scenario_env+=(P4PC_MOVIE_CLOCK=tick)
card=
if [[ "$save" != - ]]; then
    card="$saves/$save"
    [[ -d "$card/mc0" ]] || { echo "no save $card: make it with tools/p3vita/make-saves.sh $save" >&2; exit 2; }
fi
platform=linux
[[ -z "$vita" ]] || platform=vita
out="$runs/$name-$platform-$(date +%Y%m%d-%H%M%S)-$$"
ref="$refs/$name/$platform"
mkdir -p "$out"
source "$here/options.sh"

run_linux() {
    local build="${P3VITA_LINUX_BUILD:-$cache/build-linux}"
    linux_options
    "$here/build.sh" "$build" "${options[@]}" -- p3pc >"$out/build.log" 2>&1 || { echo "build failed: $out/build.log" >&2; exit 1; }
    "$here/run-linux.sh" -b "$build/p3pc" -o "$out" -r "$route" ${card:+-s "$card"} -t "$limit" P4PC_TURBO=2 ${scenario_env[@]+"${scenario_env[@]}"} || true
}

run_vita() {
    local build="${P3VITA_VITA_BUILD:-$cache/build-vita}" harness="$here/vita3k-headless.sh"
    local root="${P3VITA_VITA3K:-$cache/vita3k}" d=ux0:data/Orpheus/Persona3FES
    local data="$root/pref/$d" ffmpeg
    export VITASDK="${VITASDK:-/usr/local/vitasdk}" PATH="${VITASDK:-/usr/local/vitasdk}/bin:$PATH" P3VITA_VITA3K="$root"
    data="$root/pref/ux0/data/Orpheus/Persona3FES"
    ffmpeg="$(P3VITA_CACHE="$cache" "$here/build-ffmpeg.sh")"
    vita_options "$ffmpeg"
    "$here/build.sh" "$build" "${options[@]}" >"$out/build.log" 2>&1 || { echo "build failed: $out/build.log" >&2; exit 1; }
    [[ -f "$build/p3pc.vpk" ]] || { echo "no $build/p3pc.vpk: the build made no VPK" >&2; exit 2; }
    "$harness" install "$build/p3pc.vpk" 2>>"$out/vita3k-harness.log"
    mkdir -p "$root/pref/ur0/data" "$data"
    ln -sf "$iso" "$data/p3fes.iso"
    printf '[game]\niso = %s/p3fes.iso\n' "$d" >"$data/orpheus.ini"
    rm -rf "$data/shots" "$data/save" "$data/audio.txt" "$data/orpheus.log" "$data/heartbeat.log"
    mkdir -p "$data/shots" "$data/save/mc0"
    [[ -z "$card" ]] || cp -r "$card/." "$data/save/"
    python3 "$routes/flatten.py" "$route" "$data/route.flat"
    cp "$data/route.flat" "$out/"
    printf '%s\n' "P4PC_INPUT_SCRIPT=$d/route.flat" "P4PC_SAVE_DIR=$d/save" P4PC_TURBO=2 P4PC_TRAP_CONTINUE=1 P4PC_INPUT_STATE_LOG=1 P4PC_DIAG=1 \
        "P4PC_AUDIO_HASH=$d/audio.txt" "P4PC_CAPTURE_PNG=$d/shots/shot_%d.png" ${scenario_env[@]+"${scenario_env[@]}"} ${P3VITA_SCENARIO_ENV:-} >"$data/env.txt"
    local started=$SECONDS
    "$harness" exit -t "$limit" >"$out/tty.log" 2>>"$out/vita3k-harness.log" || true
    wall=$((SECONDS - started))
    cp "$root/vita3k.log" "$out/" 2>/dev/null || true
    cp "$data/orpheus.log" "$out/orpheus.log" 2>/dev/null || touch "$out/orpheus.log"
    cp "$data/audio.txt" "$out/" 2>/dev/null || true
    cp "$data"/shots/shot_*.png "$out/" 2>/dev/null || true
    cp "$data"/heartbeat.log "$out/" 2>/dev/null || true
}

wall=
if [[ -n "$vita" ]]; then run_vita; else run_linux; fi

log="$out/orpheus.log"
scene="$out/scene.log"
sed -n '/^p4diag: window restarted/,$p' "$log" >"$scene"
measured="$(grep -a -m1 -o 'p4diag: window restarted t=[0-9.]*' "$log" | sed 's/.*t=//' || true)"
exited="$(grep -a -m1 -o '\[input_script\] exit [0-9]* at flip=[0-9]*' "$log" || true)"
fail="$(grep -a -m1 'INPUT_SCRIPT FAIL' "$log" | cut -c1-150 || true)"
traps="$(grep -a -c 'p4pc: TRAP ' "$log" || true)"
clean="$(grep -a -c 'p4diag: clean exit' "$log" || true)"

verdict=PASS
reasons=()
[[ -n "$measured" ]] || reasons+=("the scene was not reached (no measure step)")
[[ "$exited" == *"exit 0 "* ]] || reasons+=("no exit 0 from the route${fail:+: $fail}")
[[ "$traps" == 0 ]] || reasons+=("$traps TRAP lines")
[[ "$clean" != 0 ]] || reasons+=("no clean exit (killed after ${limit}s or crashed)")
((${#reasons[@]} == 0)) || verdict=FAIL

shots=""
if [[ -n "$record" ]]; then
    rm -rf "$ref"
    mkdir -p "$ref"
    cp "$out"/shot_*.png "$ref/" 2>/dev/null || true
    shots="recorded $(find "$ref" -name 'shot_*.png' | wc -l) reference shots in $ref"
elif [[ -d "$ref" ]]; then
    shots="$(python3 "$here/shots-cmp.py" "$ref" "$out" 2>&1 | grep -v '^audio:' || true)"
else
    shots="no reference shots in $ref: run once with --record"
fi

{
    echo "scenario $name ($platform): $verdict"
    for reason in "${reasons[@]}"; do echo "  - $reason"; done
    echo "scene reached after ${measured:-?} s of game time; ${exited:-no exit}${wall:+; Vita3K ran ${wall} s}"
    echo "--- fps per area after the scene was reached"
    if [[ -n "$measured" ]] && python3 "$here/perf-areas.py" "$scene" >"$out/areas.txt" 2>&1; then
        head -12 "$out/areas.txt"
    else
        echo "no perf lines after the scene was reached"
    fi
    echo "--- costs after the scene was reached (p4diag perf lines)"
    awk '/^p4diag: perf /{
            for (i = 1; i <= NF; i++) { split($i, kv, "="); v = kv[2] + 0
                if (kv[1] == "n") n += v; else if (kv[1] == "slow") slow += v; else if (kv[1] == "hitch") hitch += v
                else if (kv[1] == "max" && v > max) max = v; else if (kv[1] == "p95" && v > p95) p95 = v }
         } END { printf "flips %d  slow (>=42 ms) %d  hitches (>=100 ms) %d  worst p95 %d ms  max %d ms\n", n, slow, hitch, p95, max }' "$scene"
    echo "traps $traps"
    echo "--- shots against the reference"
    echo "$shots" | head -10
    echo "--- logs"
    echo "run $out (orpheus.log, scene.log, shot_*.png, route.flat)"
} | tee "$out/summary.txt"
[[ "$verdict" == PASS ]]
exit
}
