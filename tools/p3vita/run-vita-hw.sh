#!/usr/bin/env bash
# Runs the port once on a real PS Vita through the vita-agent-use CLI ($VITA_AGENT_USE, default ~/tools/vita-agent-use; read its
# AGENTS.md first): optionally installs a VPK, writes orpheus.ini, env.txt and the input route
# beside the ISO, launches the game (P3VT00001) as a vita-agent run with pushed CPU/FPS/memory samples, waits for the route's exit
# (orpheus.log's "p4diag: clean exit"), a crash or the timeout, then collects the log, the route's shots and the samples.
#
#   tools/p3vita/run-vita-hw.sh OUT ROUTE [ENV_LINE...]
#   tools/p3vita/run-vita-hw.sh --app TITLE LOG LITERAL OUT [FILE...]
#
#   OUT        a new PC directory for the evidence: orpheus.log, heartbeat.log (with P3VITA_DIAG), shot_*.png, events.jsonl (every server event of the run),
#              perf.tsv (one row per sample: seconds, fps, CPU0-3 %, USER_RW / CDRAM / PHYCONT free MiB, foreground title ID), run.json
#   ROUTE      the input script (tools/p3/routes/...); it should end with `exit 0` so the run ends cleanly
#   ENV_LINE   extra lines for env.txt (P3VITA_DIAG=heartbeat,memory: the diagnostics of docs/platform/diagnostics.md; heartbeat writes
#              heartbeat.log beside orpheus.log once a second, synced, for runs that end without a log line or a dump); P4PC_INPUT_SCRIPT and
#              P4PC_CAPTURE_PNG are always written
#   --app      any other installed app (--app TITLE ux0:data/APP/results.tsv DONE OUT skip.txt):
#              each FILE is uploaded beside LOG first, the run waits for a line of LOG that starts with LITERAL, and LOG is collected into OUT
#
# OUT/outcome gets one word, from the collected log and run.json only: `complete` when the log holds the completion literal (a line starting with
# "p4diag: clean exit", or LITERAL), whatever run.json's phase says (vita-agent's close step fails with 0x80802012 after a clean exit, so clean runs
# read `failed`); else `unconfirmed` (the launch was never confirmed: no app came to the foreground), `timeout` (the run lasted its timeout_s: its
# docs give no error text for it, and the timeout limits only the completion wait) or `crash` (anything else: a dump, the app quitting early, a
# run ended as connection_lost).
#
# Logs are collected with `fs download --live` (the run's close step can fail with the app still writing them), other files without it.
# Every collected file is deleted from the Vita after its download (trashed, then purged: a trashed file still takes its space), so the next run
# starts from none and the card does not fill. One exception: an --app LOG without LITERAL stays, with the FILEs, so an app that resumes from its
# log after a crash resumes on its next run; P3VITA_HW_FRESH=1 deletes LOG before the run instead.
#
# `vita-agent screen capture` needs pngshot.suprx out of ur0:tai/config.txt: with it, a capture aborts inside pngshot (undefined
# instruction at pngshot@1+0x8000 in SceShell's VauService thread), SceShell dies and takes the running port and the console with it (#43).
#
# Environment: P3VITA_HW_TITLE (the game's title ID, default P3VT00001), P3VITA_HW_VPK (install this VPK first; the uploaded file is deleted afterwards),
# P3VITA_HW_INSTALL_ONLY=1 (stop after that install),
# P3VITA_HW_TIMEOUT (seconds the run may wait for the exit, default 1200; vita-agent caps a run at 3600), P3VITA_HW_POLL (seconds between
# status polls, default 10), VITA_AGENT_USE, VITA_AGENT_CONFIG_DIR (default ~/.config/vita-agent-use).
# The file a P4PC_MOVIE_LOG= line of env.txt names is collected too (movie.log).
#
# `vita-agent serve` must already be running and connected: only it receives crash dumps and runs need it. A crash ends
# the run as failed: coredump; the dump stays on the Vita (ux0:data/*.psp2dmp), its path is in run.json. Analyse it with
# psp2_core_parse and --image p3pc=<build>/p3pc. A run started right after a fresh install once failed with an unconfirmed
# launch (#39); a plain `app launch` worked seconds later.
set -euo pipefail

usage() { sed -n '2,42p' "$0" >&2; exit 2; }
app=0
if [[ "${1:-}" == --app ]]; then
    [[ $# -ge 5 ]] || usage
    app=1 title="$2" log="$3" literal="$4" out="$5"
    shift 5
    data="$(dirname "$log")"
else
    [[ $# -ge 2 ]] || usage
    out="$1"; route="$2"; shift 2
    title="${P3VITA_HW_TITLE:-P3VT00001}"
    data=ux0:data/Orpheus/Persona3FES
    log="$data/orpheus.log" literal="p4diag: clean exit"
fi
agent_dir="${VITA_AGENT_USE:-$HOME/tools/vita-agent-use}"
export VITA_AGENT_CONFIG_DIR="${VITA_AGENT_CONFIG_DIR:-$HOME/.config/vita-agent-use}"
timeout="${P3VITA_HW_TIMEOUT:-1200}"
poll="${P3VITA_HW_POLL:-10}"
route_dir="$(cd "$(dirname "$0")/../p3/routes" && pwd)"

va() { "$agent_dir/vita-agent" "$@"; }
# The CLI prints newline-delimited JSON; the last object is the result. Exit 0 alone is not success, and helper outputs (uploads) have no status.
va_ok() {
    local reply exit_status=0
    reply="$(va "$@")" || exit_status=$?
    reply="$(tail -n 1 <<<"$reply")"
    (( exit_status == 0 )) && jq -e 'if has("status") then .status | IN("ok", "accepted") else (.code // 0) == 0 end' <<<"$reply" >/dev/null \
        || { echo "vita-agent $* (exit $exit_status): $reply" >&2; exit 1; }
    printf '%s\n' "$reply"
}
operation_id() { python3 -c 'import secrets; print(secrets.token_hex(16))'; }
exists() { [[ "$(va fs stat "$1" | tail -n 1 | jq -r .status)" == ok ]]; }
# Trash frees no space; `fs purge ORIGINAL_PATH --trash-id ID` does, irreversibly. The trash's operation ID is its trash ID, so it is chosen here.
remove() {
    local id
    id="$(operation_id)"
    va_ok fs trash "$1" --yes --operation-id "$id" >/dev/null
    # The trash already moved the file out of the run's way. vita-agent's file policy has denied the purge of a 2 MB shot (an ACL it wants
    # approved on the Vita), so a failed purge costs only space and is reported, not fatal.
    (va_ok fs purge "$1" --trash-id "$id" --yes >/dev/null) || echo "run-vita-hw.sh: $1 stays in vita-agent's trash (purge refused)" >&2
}
# vita-agent keeps an upload's resume state per source and destination (pc/transfers/) and reuses a completed one: a second upload of the
# same pair then replied complete and verified without writing anything (2026-12-17: every run loaded the same save, and a rerun ran the
# previous run's route). Each upload gets a fresh state file, and the file is read back byte for byte.
upload() {
    local state back reply
    state="$(mktemp -u)" back="$(mktemp -u)"
    if exists "$2"; then reply="$(va_ok fs upload "$1" "$2" --overwrite --yes --transfer-state "$state")"; else reply="$(va_ok fs upload "$1" "$2" --transfer-state "$state")"; fi
    rm -f "$state"
    jq -e '(.result // .) | .complete == true and .verified == true' <<<"$reply" >/dev/null || { echo "vita-agent fs upload $1 $2: not verified: $reply" >&2; exit 1; }
    va_ok fs download "$2" "$back" >/dev/null
    cmp -s "$1" "$back" || { rm -f "$back"; echo "vita-agent fs upload $1 $2: the Vita's copy differs" >&2; exit 1; }
    rm -f "$back"
}
download() { # PATH OUTPUT: --live for the logs a running app may still append to
    case "$1" in
        *.log | *.csv | *.tsv) va_ok fs download "$1" "$2" --live >/dev/null ;;
        *) va_ok fs download "$1" "$2" >/dev/null ;;
    esac
}

# The shots beside the log.
listed() { va fs list "$data" | tail -n 1 | jq -r '.result.entries[].name | select(startswith("shot_"))'; }
game_setup() {
    printf '[game]\niso = %s/p3fes.iso\n' "$data" >"$files/orpheus.ini"
    {
        echo "P4PC_INPUT_SCRIPT=$data/hw.route"
        echo "P4PC_CAPTURE_PNG=$data/shot_%d.png"
        printf '%s\n' "$@"
    } >"$files/env.txt"
    python3 "$route_dir/flatten.py" "$route" "$files/hw.route"
    for name in orpheus.ini env.txt hw.route; do
        upload "$files/$name" "$data/$name"
    done

    # Files an earlier run left (one that stopped before its collection) would be collected again when this run does not write them.
    path="$(sed -n "s/^P4PC_MOVIE_LOG=//p" "$files/env.txt" | tail -n 1)"
    [[ -z "$path" ]] || side_files+=("$(basename "$path")")
    side_files+=(heartbeat.log)
    for name in orpheus.log "${side_files[@]}" $(listed); do
        if exists "$data/$name"; then remove "$data/$name"; fi
    done
}

mkdir -p "$out"
out="$(cd "$out" && pwd)"
[[ "$(va server status | tail -n 1 | jq -r .result.connected)" == true ]] || { echo "vita-agent serve is not running or not connected" >&2; exit 1; }

if [[ -n "${P3VITA_HW_VPK:-}" ]]; then
    # A new name each install, with a fresh transfer state. The file policy denies writing a path again once it was deleted (it needs
    # a physical ACL approval) and denies overwriting it; and vita-agent reuses a completed transfer state per source and destination,
    # replying "complete" without writing anything (2026-12-20: installs failed with policy denials and 0x80010002).
    staged="ux0:data/p3vita-hw/p3pc-$(date +%s)-$$.vpk"
    exists ux0:data/p3vita-hw || va_ok fs mkdir ux0:data/p3vita-hw >/dev/null
    reply="$(va_ok fs upload "$P3VITA_HW_VPK" "$staged" --skip-hash --transfer-state "$(mktemp -u)")"
    jq -e '(.result // .) | .complete == true and .code == 0' <<<"$reply" >/dev/null || { echo "vita-agent fs upload $P3VITA_HW_VPK: $reply" >&2; exit 1; }
    reply="$(va_ok app install "$staged" --yes)"
    jq -c '.result | {installed, state, code, running, title_id}' <<<"$reply"
    jq -e --arg title "$title" '.result | .installed == true and (.code // 0) == 0 and (.running // false) == false and .title_id == $title' <<<"$reply" >/dev/null \
        || { echo "vita-agent app install: $title is not installed: $reply" >&2; exit 1; }
    remove ux0:data/p3vita-hw
fi

[[ "${P3VITA_HW_INSTALL_ONLY:-0}" != 1 ]] || exit 0

files="$out/vita-files"
mkdir -p "$files"
side_files=()
if (( app )); then
    exists "$data" || va_ok fs mkdir "$data" >/dev/null
    if [[ "${P3VITA_HW_FRESH:-0}" == 1 ]] && exists "$log"; then remove "$log"; fi
    for file in "$@"; do
        cp "$file" "$files/"
        upload "$file" "$data/$(basename "$file")"
    done
else
    game_setup "$@"
fi

first_event="$(va server status | tail -n 1 | jq -r .result.latest_event)"
jq -n --arg title "$title" --argjson timeout "$timeout" --arg log "$log" --arg literal "$literal" \
    '{title_id: $title, timeout_s: $timeout, performance_interval_ms: 1000, close_on_completion: true,
      completion: {log: {path: $log, literal: $literal}}}' >"$out/run-spec.json"
# A launch onto a sleeping screen is never confirmed (2026-12-20: the Vita had dimmed between runs, the run read `unconfirmed`).
va_ok screen on >/dev/null
va_ok run start "$out/run-spec.json" | jq -c .result
while va server status | tail -n 1 | jq -e '.result.run.phase | IN("completed", "failed", "cancelled", "connection_lost") | not' >/dev/null; do
    sleep "$poll"
done
va server status | tail -n 1 | jq .result.run >"$out/run.json"

last_event="$(va server status | tail -n 1 | jq -r .result.latest_event)"
: >"$out/events.jsonl"
cursor="$first_event"
# A page is capped at 1 MiB ("IPC reply exceeds 1 MiB; request a limit."): a long run's samples and tty lines overflowed 1024 events
# a page, and the run ended before its log was collected (rooftop, 2026-12-20). The page shrinks until it fits.
limit=1024
while (( cursor < last_event )); do
    page="$(va server events --after "$cursor" --limit "$limit" | tail -n 1 || true)"
    if jq -e '.message // "" | contains("exceeds 1 MiB")' <<<"$page" >/dev/null 2>&1 && (( limit > 1 )); then
        limit=$(( limit / 2 ))
        continue
    fi
    jq -e '.status == "ok"' <<<"$page" >/dev/null || { echo "server events: $page" >&2; exit 1; }
    jq -c '.result.events[]' <<<"$page" >>"$out/events.jsonl"
    cursor="$(jq -r .result.next <<<"$page")"
done
jq -r 'select(.type == "performance.sample") | .sample as $s
    | [($s.end_us | tonumber) / 1e6, $s.fps.value, $s.cpu.percent.CPU0, $s.cpu.percent.CPU1, $s.cpu.percent.CPU2, $s.cpu.percent.CPU3]
      + [$s.memory.partitions[] | select(.name | IN("USER_RW", "CDRAM", "PHYCONT")) | .free_bytes / 1048576 | floor]
      + [$s.foreground.title_id]
    | @tsv' "$out/events.jsonl" >"$out/perf.tsv"

# A run that never started writes no log; one that died early may not have written every file.
collected="$out/$(basename "$log")"
if exists "$log"; then download "$log" "$collected"; else : >"$collected"; fi
for name in "${side_files[@]}" $( (( app )) || listed); do
    if exists "$data/$name"; then
        download "$data/$name" "$out/$name"
        remove "$data/$name"
    fi
done
if awk -v literal="$literal" 'index($0, literal) == 1 { found = 1 } END { exit !found }' "$collected"; then
    outcome=complete
else
    error="$(jq -r '.error // ""' "$out/run.json")"
    if [[ "$error" == *'"unconfirmed"'* ]]; then
        outcome=unconfirmed
    elif [[ "$error" != coredump* ]] && jq -e '.phase == "failed" and .finished_at - .started_at >= .spec.timeout_s' "$out/run.json" >/dev/null; then
        outcome=timeout
    else
        outcome=crash
    fi
fi
echo "$outcome" >"$out/outcome"
if (( ! app )) || [[ "$outcome" == complete ]]; then
    if exists "$log"; then remove "$log"; fi
    for file in "$@"; do
        if (( app )) && exists "$data/$(basename "$file")"; then remove "$data/$(basename "$file")"; fi
    done
fi
jq -r --arg outcome "$outcome" '"run " + .phase + (if .error then " (" + .error + ")" else "" end) + ", outcome " + $outcome' "$out/run.json"
(( app )) || grep -E 'p4diag: summary|startup probes|built from source|link failed|GPU-skinned' "$collected" || true
