#!/usr/bin/env bash
# The new renderer's hardware session: each scene and DATE route once on a real PS Vita at stock clocks, through run-vita-hw.sh, then one
# table (session-table.py). Saves come from make-saves.sh; each run's save is uploaded beside the ISO first, as scenario.sh copies it.
#
#   tools/p3vita/hw-suite/prototype-session.sh OUT [RUN...]
#
#   OUT   a new PC directory: one SCENE-ROUTE folder a run (run-vita-hw.sh's evidence) and table.txt
#   RUN   SCENE-ROUTE, default all: date94-stencil date94-native battle-stencil town-stencil
#
# Every run writes P4PC_DIAG=1 (perf lines), P3VITA_DIAG=gpu,gpuslow,pmu,heartbeat,powertick (no auto-suspend on a long route), 16:9 at 960x544 and P4PC_GXM_DATE=stencil|native. Install the VPK
# first (P3VITA_HW_VPK=... P3VITA_HW_INSTALL_ONLY=1 tools/p3vita/run-vita-hw.sh OUT x). A crash or timeout is a row, not a stop.
# The route reaches its scene under P4PC_TURBO=2 and, with P4PC_MEASURE_PACED=1, plays from its `measure` step at the game's own 30 Hz on the
# Vita's clock, as a player sees it: the frame times then say whether the scene holds 30 fps. P3VITA_HW_UNPACED=1 measures unpaced instead.
# Environment: as run-vita-hw.sh (VITA_AGENT_USE, ...); P3VITA_SAVES (default ~/.cache/p3vita/saves); P3VITA_HW_UNPACED; P3VITA_HW_ENV (more
# env.txt lines, space-separated, written after the session's own: a later line of a name wins, so P4PC_TURBO=0 there plays in real time).
set -euo pipefail

[[ $# -ge 1 ]] || { sed -n '2,17p' "$0" >&2; exit 2; }
out="$1"; shift
runs=("$@")
(( ${#runs[@]} )) || runs=(date94-stencil date94-native battle-stencil town-stencil)
pacing=(P4PC_MEASURE_PACED=1)
[[ "${P3VITA_HW_UNPACED:-}" != 1 ]] || pacing=()
read -ra extra <<<"${P3VITA_HW_ENV:-}"
here="$(cd "$(dirname "$0")/.." && pwd)"
saves="${P3VITA_SAVES:-$HOME/.cache/p3vita/saves}"
agent="${VITA_AGENT_USE:-$HOME/tools/vita-agent-use}/vita-agent"
export VITA_AGENT_CONFIG_DIR="${VITA_AGENT_CONFIG_DIR:-$HOME/.config/vita-agent-use}"
data=ux0:data/Orpheus/Persona3FES # the player's own saves in $data/save are never touched: a run plays from $data/test-save
# Each scene's save, as scenario.sh lists them; - boots without one (the save folder is emptied).
declare -A save=([title]=- [movie]=- [dorm]=dorm-4-18-evening [tartarus]=tartarus-entrance-4-20 [battle]=tartarus-entrance-4-20
    [sheet]=dorm-4-7-evening [rooftop]=dorm-4-7-evening [town]=dorm-4-21-evening [date94]=entrance-1-31 [boss]=tartarus-entrance-4-30
    [nyx]=gf-15756-Save0-1-31 [spells]=gf-15756-Save0-1-31 [takaya]=gf-15756-Save0-1-31 [answer]=gf-18286-SaveG0-3-31 [kyoto]=gf-15539-Save8-11-19
    [party]=tartarus-entrance-4-20 [longplay]=dorm-5-11-evening)
# The env.txt lines a scene needs (test hooks), as scenario.sh lists them.
declare -A hooks=([party]="P4PC_PARTY_CONTROL=1" [nyx]="P4PC_TEST_ENCOUNTER=0x1ad" [takaya]="P4PC_TEST_ENCOUNTER=0x1ab" [answer]="P4PC_TEST_ENCOUNTER=0x1f5"
    [spells]="P4PC_TEST_ENCOUNTER=0x2ce P4PC_TEST_SKILLS=0x119,0x116,0x60,0x171,0x11a")

va_ok() { "$agent" "$@" | tail -n 1 | jq -e 'if has("status") then .status | IN("ok", "accepted") else (.code // 0) == 0 end' >/dev/null || { echo "vita-agent $* failed" >&2; exit 1; }; }
exists() { [[ "$("$agent" fs stat "$1" | tail -n 1 | jq -r .status)" == ok ]]; }
remove() { # trash, then purge: a trashed file still takes its space
    local id
    id="$(python3 -c 'import secrets; print(secrets.token_hex(16))')"
    va_ok fs trash "$1" --yes --operation-id "$id"
    va_ok fs purge "$1" --trash-id "$id" --yes
}
files_under() { # every file below a Vita directory, recursively
    "$agent" fs list "$1" | tail -n 1 | jq -r '.result.entries[]? | "\(.kind) \(.name)"' | while read -r kind name; do
        if [[ "$kind" == directory ]]; then files_under "$1/$name"; else echo "$1/$name"; fi
    done
}
# The save's files under $data/test-save/, as scenario.sh lays them out (P4PC_SAVE_DIR). Every file an earlier save left there is removed first.
# Each upload gets a fresh resume state and is read back byte for byte: vita-agent reuses a completed state per source and destination, and
# a second upload of the same pair replied verified without writing anything (2026-12-17: every run loaded the same save).
upload_save() {
    local dir="$saves/$1" file path state back
    [[ "$1" == - || -d "$dir" ]] || { echo "no save $dir: run tools/p3vita/make-saves.sh $1" >&2; exit 1; }
    if exists "$data/test-save"; then
        while IFS= read -r path; do remove "$path"; done < <(files_under "$data/test-save")
    fi
    [[ "$1" != - ]] || return 0
    for path in ux0:data/Orpheus "$data" "$data/test-save" $(cd "$dir" && find . -mindepth 1 -type d | sed "s|^\./|$data/test-save/|"); do
        exists "$path" || va_ok fs mkdir "$path"
    done
    while IFS= read -r file; do
        state="$(mktemp -u)" back="$(mktemp -u)"
        va_ok fs upload "$dir/$file" "$data/test-save/$file" --transfer-state "$state"
        va_ok fs download "$data/test-save/$file" "$back"
        cmp -s "$dir/$file" "$back" || { rm -f "$state" "$back"; echo "save $1: the Vita's $file differs from the upload" >&2; exit 1; }
        rm -f "$state" "$back"
    done < <(cd "$dir" && find . -type f | sed 's|^\./||')
}

mkdir -p "$out"
dirs=()
for run in "${runs[@]}"; do
    scene="${run%%-*}" route="${run#*-}"
    [[ -n "${save[$scene]:-}" && "$route" =~ ^(stencil|native)$ ]] || { echo "unknown run $run" >&2; exit 2; }
    echo "== $run: save ${save[$scene]}, $(date +%T)"
    upload_save "${save[$scene]}"
    read -ra scene_env <<<"${hooks[$scene]:-}"
    "$here/run-vita-hw.sh" "$out/$run" "$here/../p3/routes/scenario-$scene.route" \
        P4PC_DIAG=1 P3VITA_DIAG=gpu,gpuslow,pmu,heartbeat,powertick P4PC_TURBO=2 ${pacing[@]+"${pacing[@]}"} "P4PC_SAVE_DIR=$data/test-save" P4PC_ASPECT=16:9 P4PC_RESOLUTION=960x544 \
        "P4PC_GXM_DATE=$route" ${scene_env[@]+"${scene_env[@]}"} ${extra[@]+"${extra[@]}"} || echo "$run: run-vita-hw.sh failed (exit $?)"
    [[ -f "$out/$run/outcome" ]] || echo error >"$out/$run/outcome"
    dirs+=("$out/$run")
done
python3 "$here/hw-suite/session-table.py" "${dirs[@]}" | tee "$out/table.txt"
