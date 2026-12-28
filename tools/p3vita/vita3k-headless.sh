#!/usr/bin/env bash
# Drives a VPK in a headless, muted Vita3K on Xvfb, with kubridge loaded.
#
#   vita3k-headless.sh install VPK                     unpack VPK as the installed app, kubridge under *KERNEL
#   vita3k-headless.sh exit [-t SECONDS]               boot, wait until the app quits, print its output
#   vita3k-headless.sh run  [-o SHOT_DIR] STEPS        boot, wait for the first frame, replay STEPS, quit
#   vita3k-headless.sh start                           boot, wait for the first frame, leave running
#   vita3k-headless.sh send [-o SHOT_DIR] STEPS        replay STEPS on the running session
#   vita3k-headless.sh stop                            quit the running session
#
# STEPS is one comma-separated string of "wait:<ms>", "key:<button>", "tap:<x>:<y>" and "shot:<name>".
# A button is a Vita name (cross circle square triangle start select up down left right l1 r1 l2 r2
# l3 r3 ps) or any X keysym passed through to xdotool.
#
# Environment: P3VITA_TITLE_ID (default P3VT00001), P3VITA_VITA3K (default ~/.cache/p3vita/vita3k:
# pref/, xdg/, session/), P3VITA_DISPLAY (default :97), VITA3K_APPRUN (default our patched Vita3K, which
# build-vita3k.sh builds on first use: several minutes; set it to another AppRun to test against that), P3VITA_VITA3K_SEED (a Vita3K root whose pref/ holds the firmware and
# ux0/tai/kubridge.skprx; default ~/.cache/p3vita/vita3k-seed), P3VITA_RENDER_TIMEOUT (seconds the window
# may stay black before the first frame, default 30), P3VITA_VBLANK_RATE (the display's blanks a second, 60 to 240, default 60: the game waits for one
# at each flip under P4PC_TURBO too, so a run that nobody watches is faster with more).
#
# Vita3K always renders on the host GPU through Mesa's D3D12 driver, still on Xvfb and still headless. It needs Mesa 26.2.6 or newer, as
# older ones deadlock in d3d12.
#
# When a session ends, the game's orpheus.log of that session is copied to the Vita3K root beside vita3k.log, and the per-area fps table of
# its `p4diag: perf` lines (P4PC_DIAG=1, perf-areas.py) is printed and saved there as perf-areas.txt.
#
# The app's stdout and stderr reach the Vita3K log as "*** TTY:" lines (log-level trace). `exit` uses
# the SDL frontend, which quits with the app; the other commands use the Qt frontend, which takes
# xdotool keys.
set -euo pipefail

title_id="${P3VITA_TITLE_ID:-P3VT00001}"
root="${P3VITA_VITA3K:-$HOME/.cache/p3vita/vita3k}"
seed="${P3VITA_VITA3K_SEED:-$HOME/.cache/p3vita/vita3k-seed}"
here="$(cd "$(dirname "$0")" && pwd)"
display="${P3VITA_DISPLAY:-:97}"
pref="$root/pref"
game_data="$pref/ux0/data/Orpheus/Persona3FES"
session="$root/session"
shot_dir="$root/shots"
window_timeout=60
render_timeout="${P3VITA_RENDER_TIMEOUT:-30}"
hold_ms=150

log() { printf '[vita3k %(%H:%M:%S)T] %s\n' -1 "$*" >&2; }
die() { log "error: $*"; exit 1; }
seconds() { printf '%d.%03d' $(($1 / 1000)) $(($1 % 1000)); }

keysym() {
    case "$1" in
        cross) echo x ;; circle) echo c ;; square) echo z ;; triangle) echo v ;;
        start) echo Return ;; select) echo Shift_R ;;
        up) echo Up ;; down) echo Down ;; left) echo Left ;; right) echo Right ;;
        l1) echo q ;; r1) echo e ;; l2) echo u ;; r2) echo o ;; l3) echo f ;; r3) echo h ;;
        ps) echo p ;;
        *) echo "$1" ;;
    esac
}

# The firmware and settings come from the seed once; every installed app and its data stay out of it.
make_root() {
    [[ -f "$root/xdg/config/Vita3K/config.yml" ]] && return
    [[ -d "$seed/pref/os0" ]] || die "no Vita3K firmware in $seed/pref"
    mkdir -p "$root/xdg"
    rsync -a --exclude "/ux0/app/*" --exclude "/ux0/data/*" "$seed/pref/" "$pref/"
    rsync -a --exclude "/cache/" "$seed/xdg/" "$root/xdg/"
    sed -i "s|^pref-path: .*|pref-path: $pref/|; s|^log-level: .*|log-level: 0|" "$root/xdg/config/Vita3K/config.yml"
    log "made $root from $seed"
}

# The renderer reads pixels back: without surface sync Vita3K never writes what the GPU drew back to the app's memory, and every read-back reads
# zeros. With async pipeline compilation Vita3K drops every draw whose host program is still compiling.
sync_draws() {
    local config="$root/xdg/config/Vita3K/config.yml"
    sed -i "s|^disable-surface-sync: .*|disable-surface-sync: false|" "$config"
    if grep -q '^async-pipeline-compilation:' "$config"; then
        sed -i "s|^async-pipeline-compilation: .*|async-pipeline-compilation: false|" "$config"
    else
        echo 'async-pipeline-compilation: false' >>"$config"
    fi
}

set_vblank_rate() {
    sed -i "s|^vblank-rate: .*|vblank-rate: ${P3VITA_VBLANK_RATE:-60}|" "$root/xdg/config/Vita3K/config.yml"
}

install_vpk() {
    local vpk="$1"
    [[ -f "$vpk" ]] || die "no VPK at $vpk"
    make_root
    sync_draws
    [[ -f "$pref/ux0/tai/kubridge.skprx" ]] || die "no kubridge.skprx in $pref/ux0/tai"
    printf '*KERNEL\nux0:tai/kubridge.skprx\n' >"$pref/ux0/tai/config.txt"
    rm -rf "$pref/ux0/app/$title_id"
    mkdir -p "$pref/ux0/app/$title_id"
    unzip -q "$vpk" -d "$pref/ux0/app/$title_id"
    log "installed $vpk as ux0:app/$title_id, kubridge under *KERNEL"
}

kill_pid() {
    local pid="$1" signal="${2:-TERM}"
    kill "-$signal" "$pid" 2>/dev/null || return 0
    for _ in $(seq 50); do
        kill -0 "$pid" 2>/dev/null || return 0
        sleep 0.1
    done
    kill -9 "$pid" 2>/dev/null || true
}

# Only a log written since this session's Xvfb started is this session's.
collect_logs() {
    [[ -f "$session/vita3k.log" ]] || return 0
    cp "$session/vita3k.log" "$root/vita3k.log"
    log "$(grep -a -m1 -o 'GPU = .*' "$root/vita3k.log" || echo 'GPU = ? (not in the Vita3K log)')"
    log "$(grep -a -m1 -o 'GL_VERSION = .*' "$root/vita3k.log" || echo 'GL_VERSION = ? (not in the Vita3K log)')"
    [[ "$game_data/orpheus.log" -nt "$session/xvfb.pid" ]] || return 0
    cp "$game_data/orpheus.log" "$root/orpheus.log"
    python3 "$here/perf-areas.py" "$root/orpheus.log" >&2 || true
}

stop_session() {
    [[ -d "$session" ]] || return 0
    # Vita3K ignores SIGTERM.
    [[ -f "$session/vita3k.pid" ]] && kill_pid "$(<"$session/vita3k.pid")" KILL
    collect_logs
    [[ -f "$session/xvfb.pid" ]] && kill_pid "$(<"$session/xvfb.pid")"
    rm -rf "$session"
}

# Xvfb -displayfd fails under WSLg, which owns /tmp/.X11-unix, so the display number is fixed.
start_xvfb() {
    [[ -d "$pref/ux0/app/$title_id" ]] || die "nothing installed as $title_id, use: $0 install VPK"
    [[ -e "/tmp/.X${display#:}-lock" ]] && die "display $display is taken"
    mkdir -p "$session"
    Xvfb "$display" -screen 0 1280x800x24 -nolisten tcp >/dev/null 2>&1 &
    echo $! >"$session/xvfb.pid"
    disown
    for _ in $(seq 50); do
        DISPLAY="$display" timeout 2 xdotool getdisplaygeometry >/dev/null 2>&1 && return 0
        sleep 0.1
    done
    die "Xvfb did not start on $display"
}

launch() {
    local app_run="${VITA3K_APPRUN:-}"
    set_vblank_rate
    [[ -n "$app_run" ]] || app_run="$("$here/build-vita3k.sh")"
    # Mesa's software winsys (all Xvfb offers) also drives d3d12, which renders on the GPU through /dev/dxg and copies each frame out. Mesa
    # picks a driver by itself when none is named, so the driver is named to keep every run on the same one.
    # VITA3K_STRICT_ALIGNMENT=1: the accesses that fault on the Vita when misaligned (LDRD/STRD, LDM/STM, VLDR/VSTR, hinted VLDn/VSTn)
    # end the app in Vita3K too, as an "Alignment fault at PC" line in vita3k.log, instead of passing on the x86 host.
    # VITA3K_NEAR_CLIP=1: what lies nearer than the near plane is cut, as on the Vita, instead of drawn flattened onto it.
    env -u PULSE_SERVER DISPLAY="$display" SDL_AUDIODRIVER=dummy GALLIUM_DRIVER=d3d12 VITA3K_STRICT_ALIGNMENT=1 VITA3K_NEAR_CLIP=1 \
        XDG_CONFIG_HOME="$root/xdg/config" XDG_DATA_HOME="$root/xdg/data" XDG_CACHE_HOME="$root/xdg/cache" \
        "$app_run" "$@" -r "$title_id" >"$session/vita3k.log" 2>&1 &
    echo $! >"$session/vita3k.pid"
    disown
}

mean_brightness() {
    import -window "$1" -colorspace Gray -format '%[fx:int(255*mean)]' info: 2>/dev/null || echo 0
}

boot() {
    start_xvfb
    local started=$SECONDS window=""
    launch
    while ((SECONDS - started < window_timeout)); do
        window=$(DISPLAY="$display" xdotool search --name "\\($title_id\\)" 2>/dev/null | head -1 || true)
        [[ -n "$window" ]] && break
        kill -0 "$(<"$session/vita3k.pid")" 2>/dev/null || die "Vita3K exited, see $session/vita3k.log"
        sleep 0.5
    done
    [[ -n "$window" ]] || die "no app window after ${window_timeout}s, see $session/vita3k.log"
    echo "$window" >"$session/window"
    # A fresh window can flash one non-black frame before the app draws, so require two in a row.
    local shown=$SECONDS lit=0
    while ((SECONDS - shown < render_timeout)); do
        if (($(DISPLAY="$display" mean_brightness "$window") > 8)); then lit=$((lit + 1)); else lit=0; fi
        if ((lit == 2)); then
            log "first frame after $((SECONDS - started))s"
            return 0
        fi
        sleep 1
    done
    die "window stayed black for ${render_timeout}s, see $session/vita3k.log"
}

# The SDL frontend runs the app given by -r and quits with it.
run_to_exit() {
    local limit="$1"
    start_xvfb
    local started=$SECONDS
    launch --frontend sdl
    while kill -0 "$(<"$session/vita3k.pid")" 2>/dev/null; do
        ((SECONDS - started < limit)) || { log "still running after ${limit}s, stopping it"; break; }
        sleep 1
    done
    log "Vita3K ran $((SECONDS - started))s, log at $root/vita3k.log"
    cp "$session/vita3k.log" "$root/vita3k.log"
    grep -a -F '*** TTY: ' "$root/vita3k.log" | sed 's/.*\*\*\* TTY: //' || true
}

replay() {
    local steps="$1"
    [[ -f "$session/window" ]] || die "no running session, use: $0 start"
    local window
    window=$(<"$session/window")
    export DISPLAY="$display"
    mkdir -p "$shot_dir"
    xdotool windowfocus --sync "$window"
    local step kind arg key
    IFS=',' read -ra step_list <<<"$steps"
    for step in "${step_list[@]}"; do
        kind="${step%%:*}"
        arg="${step#*:}"
        case "$kind" in
            wait) sleep "$(seconds "$arg")" ;;
            key)
                key=$(keysym "$arg")
                # Apps poll the pad once per frame, so hold each key for several frames.
                xdotool keydown "$key"
                sleep "$(seconds "$hold_ms")"
                xdotool keyup "$key"
                ;;
            tap)
                # A mouse press on the window, which Vita3K takes as a front touch at x:y.
                xdotool mousemove --window "$window" "${arg%%:*}" "${arg#*:}"
                xdotool mousedown 1
                sleep "$(seconds "$hold_ms")"
                xdotool mouseup 1
                ;;
            shot)
                import -window "$window" "png:$shot_dir/$arg.png"
                log "shot $shot_dir/$arg.png"
                ;;
            *) die "unknown step: $step" ;;
        esac
    done
}

command="${1:-}"
[[ -n "$command" ]] && shift
limit=300
while getopts 'o:t:' opt; do
    case "$opt" in
        o) shot_dir=$(realpath -m "$OPTARG") ;;
        t) limit="$OPTARG" ;;
        *) die "bad option" ;;
    esac
done
shift $((OPTIND - 1))

case "$command" in
    install)
        (($# == 1)) || die "usage: $0 install VPK"
        install_vpk "$1"
        ;;
    exit)
        [[ -d "$session" ]] && die "a session is already running, use: $0 stop"
        trap stop_session EXIT
        run_to_exit "$limit"
        ;;
    run)
        (($# == 1)) || die "usage: $0 run [-o SHOT_DIR] STEPS"
        [[ -d "$session" ]] && die "a session is already running, use: $0 stop"
        trap stop_session EXIT
        boot
        replay "$1"
        ;;
    start)
        [[ -d "$session" ]] && die "a session is already running, use: $0 stop"
        trap stop_session EXIT
        boot
        trap - EXIT
        log "running on $display, log at $session/vita3k.log"
        ;;
    send)
        (($# == 1)) || die "usage: $0 send [-o SHOT_DIR] STEPS"
        replay "$1"
        ;;
    stop) stop_session ;;
    *) die "usage: $0 install|exit|run|start|send|stop (see the header of $0)" ;;
esac
