#!/usr/bin/env bash
# One long-lived vita-agent session for hardware work: `vita-agent serve` (which run-vita-hw.sh needs for every run and crash dump),
# detached, with no time limit, until stopped.
#
#   tools/p3vita/vita-session.sh start [--keep-alive]
#   tools/p3vita/vita-session.sh stop
#   tools/p3vita/vita-session.sh status
#
# --keep-alive: a loop that starts serve again if it exits, and once a minute sends the Vita a read-only `system snapshot`. Every
# command vita-agent handles calls sceKernelPowerTick, so the Vita stays awake without the screen being turned on.
# stop ends only the processes this script started (their PIDs are in the state folder).
# Environment: VITA_AGENT_USE (default ~/tools/vita-agent-use), VITA_AGENT_CONFIG_DIR (default ~/.config/vita-agent-use),
# P3VITA_CACHE (default ~/.cache/p3vita; the state folder is $P3VITA_CACHE/vita-session).
set -euo pipefail

agent="${VITA_AGENT_USE:-$HOME/tools/vita-agent-use}/vita-agent"
export VITA_AGENT_CONFIG_DIR="${VITA_AGENT_CONFIG_DIR:-$HOME/.config/vita-agent-use}"
state="${P3VITA_CACHE:-$HOME/.cache/p3vita}/vita-session"
mkdir -p "$state"

alive() { [[ -f "$state/$1.pid" ]] && kill -0 "$(cat "$state/$1.pid")" 2>/dev/null; }
connected() { [[ "$("$agent" server status 2>/dev/null | tail -n 1 | jq -r .result.connected 2>/dev/null)" == true ]]; }

start_serve() {
    setsid nohup "$agent" serve >>"$state/serve.log" 2>&1 </dev/null &
    echo $! >"$state/serve.pid"
}

keep_alive() {
    while true; do
        alive serve || { echo "$(date +%T) serve had exited: starting it again"; start_serve; }
        "$agent" system snapshot >/dev/null 2>&1 || echo "$(date +%T) snapshot failed"
        sleep 60
    done
}

case "${1:-}" in
start)
    if alive serve; then echo "serve already runs (pid $(cat "$state/serve.pid"))"; else start_serve; fi
    for _ in $(seq 30); do connected && break; sleep 2; done
    connected && echo "serve connected (pid $(cat "$state/serve.pid"), log $state/serve.log)" || echo "serve started but not connected yet: see $state/serve.log"
    if [[ "${2:-}" == --keep-alive ]]; then
        if alive keepalive; then echo "keep-alive already runs (pid $(cat "$state/keepalive.pid"))"; else
            export -f alive start_serve keep_alive
            export agent state
            setsid nohup bash -c keep_alive >>"$state/keepalive.log" 2>&1 </dev/null &
            echo $! >"$state/keepalive.pid"
            echo "keep-alive started (pid $!, log $state/keepalive.log)"
        fi
    fi
    ;;
stop)
    for name in keepalive serve; do
        if alive "$name"; then kill "$(cat "$state/$name.pid")" && echo "stopped $name"; fi
        rm -f "$state/$name.pid"
    done
    ;;
status)
    for name in serve keepalive; do
        if alive "$name"; then echo "$name: running (pid $(cat "$state/$name.pid"))"; else echo "$name: not running"; fi
    done
    connected && echo "serve: connected to the Vita" || echo "serve: not connected"
    ;;
*)
    sed -n '2,13p' "$0" >&2
    exit 2
    ;;
esac
