#!/bin/bash
# Runs ON a run host (rrun.sh uploads it with the run): the two things that decide whether an Orpheus game may start here, then the game (rrun-remote.sh).
#   bash -s -- probe  SLOTS            < rrun-slot.sh     answers one line: FREE <used>/<max> | BUSY <why> | NOSETUP <why>   (nothing is taken)
#   bash rrun-slot.sh run SLOTS WAIT TAG SECS BINARY DISPLAY GL            waits for the gate and a slot, runs rrun-remote.sh holding the slot; exit 75 = still busy after WAIT seconds (0 = wait for ever)
# 1. The busy gate (for a host shared with another project): never START a game while that project's job is active on the host, never pre-empt it. Active = a process matching ORPHEUS_BUSY_PGREP (a pgrep -f
#    pattern, written with a bracket so that it does not match the ssh command line), or a lock file of ORPHEUS_BUSY_LOCKS (space-separated paths or globs) that is held (flock -n on a read-only open, released at once;
#    the other project's files are never created, written or removed). A game that is already running is left alone. BUSY_GATE=0 turns the gate off (rrun.sh does for hosts without such a rule).
# 2. The slots: orpheus/slots/<n>.lock, n <= min(SLOTS, the number in ~/orpheus/slots.max if that file exists). flock, held by this script (fd 9, inherited by the game) until it exits.
# 3. The disk guard (Izanagi's rule, 12/6: ~/orpheus stays under 30 GB on every host): no game starts while `du -sx ~/orpheus` is over ORPHEUS_DISK_LIMIT_GB (25): `probe` answers NOSETUP disk guard: ...,
#    `run` prints why and the largest directories and exits 76 (rrun-remote.sh then caps the run directory of the game itself: exit 77).
O=$HOME/orpheus
[ -f "$O/storage.conf" ] && export CONTAINERS_STORAGE_CONF=$O/storage.conf   # a host set up with rsetup.sh --private-store keeps its container store under ~/orpheus
# --- disk guard (the same text in rrun-slot.sh, rrun-remote.sh, rbuild-probe.sh and rbuild-remote.sh): Izanagi's rule (12/6) is ~/orpheus under 30 GB on every host. Nothing starts while it is over
# ORPHEUS_DISK_LIMIT_GB (default 25: the 5 GB between is what the runs that are already going may still write). du -x: one filesystem, so the container overlay mounts under ~/orpheus are not counted twice;
# --exclude='*/overlay/*/merged' (buildq 12/14): the merged mounts of RUNNING podman containers (<graphroot>/overlay/<id>/merged, a second view of the layers already counted in diff/) made <shared-host>'s
# ~/orpheus read 39-45 GB when it really was 18 GB, and the guard refused builds (exit 76).
dg_mb() { du -sxm --exclude='*/overlay/*/merged' "$HOME/orpheus" 2> /dev/null | awk '{ n = $1 } END { print n + 0 }'; }
dg_gb() { awk -v m="$1" 'BEGIN { printf "%.1f", m / 1024 }'; }
dg_check() {   # dg_check [short]: 0 = under the limit; else prints why (and, unless `short`, the largest directories) and returns 1
  local lim=${ORPHEUS_DISK_LIMIT_GB:-25} mb
  mb=$(dg_mb)
  [ "$mb" -le $((lim * 1024)) ] && return 0
  echo "disk guard: ~/orpheus on $(hostname) is $(dg_gb "$mb") GB (du -sx), over the $lim GB limit (the rule is 30 GB in all)"
  [ "${1:-}" = short ] || { echo "disk guard: the largest directories (du -x, MB):"; du -xm --exclude='*/overlay/*/merged' --max-depth=2 "$HOME/orpheus" 2> /dev/null | sort -rn | head -12 | sed 's/^/  /'; }
  return 1
}
busy_active() {   # prints why and returns 0 when another project's job is active on this host (BUSY_GATE=0: no such rule here)
  [ "${BUSY_GATE:-0}" = 1 ] || return 1
  if [ -n "${ORPHEUS_BUSY_PGREP:-}" ] && pgrep -f "$ORPHEUS_BUSY_PGREP" > /dev/null 2>&1; then echo "another project's job is running (process matching ORPHEUS_BUSY_PGREP)"; return 0; fi
  local pat l rc
  for pat in ${ORPHEUS_BUSY_LOCKS:-}; do   # lock files of the other project (paths or globs; $HOME and ~/ are the host's): held = flock -n fails on a read-only open, released at once; never created, written or removed
    pat=${pat//\$HOME/$HOME}; pat=${pat/#\~\//$HOME/}
    for l in $pat; do
      [ -e "$l" ] || continue
      ( exec 8< "$l" || exit 2; flock -n 8 ); rc=$?
      if [ $rc = 1 ]; then echo "another project's job holds $l"; return 0; fi
    done
  done
  return 1
}
games_running() { # Orpheus game processes on this host, whoever started them (counted before starting: the host's slot count limits all of them)
  local c; c=$(pgrep -c '^p3pc' 2> /dev/null); echo "${c:-0}"   # process name (comm): p3pc-<hash> (Linux) or p3pc.exe (Wine); one per game
}
slot_max() {      # the number of slots here: the caller's, capped by ~/orpheus/slots.max
  local m=$1 f
  f=$(cat "$O/slots.max" 2>/dev/null) && [ "$f" -ge 1 ] 2>/dev/null && [ "$f" -lt "$m" ] && m=$f
  echo "$m"
}
mode=${1:-}
case $mode in
  probe)
    MAX=$(slot_max "${2:-2}")
    command -v podman > /dev/null || { echo "NOSETUP no podman"; exit 0; }
    [ -f "$O/iso/p3fes-usa.iso" ] || { echo "NOSETUP no ~/orpheus/iso/p3fes-usa.iso"; exit 0; }
    podman image exists "${ORPHEUS_IMAGE:-localhost/p4pc-ci}" 2> /dev/null || { echo "NOSETUP no image ${ORPHEUS_IMAGE:-localhost/p4pc-ci}"; exit 0; }
    why=$(dg_check short) || { echo "NOSETUP $why"; exit 0; }
    mkdir -p "$O/slots"
    used=0
    for i in $(seq 1 "$MAX"); do ( exec 8>> "$O/slots/$i.lock" && flock -n 8 ) || used=$((used + 1)); done
    why=$(busy_active) && { echo "BUSY $why ($used/$MAX slots in use)"; exit 0; }
    [ "$used" -ge "$MAX" ] && { echo "BUSY all $MAX slots in use"; exit 0; }
    g=$(games_running); [ "$g" -ge "$MAX" ] && { echo "BUSY $g Orpheus game processes already running (max $MAX)"; exit 0; }
    echo "FREE $used/$MAX"
    ;;
  run)
    SLOTS=$(slot_max "$2"); WAIT=$3; TAG=$4; SECS=$5; NAME=$6; DISP=$7; GL=$8
    dg_check || exit 76
    mkdir -p "$O/slots"
    n=0; t0=$(date +%s)
    while :; do
      if why=$(busy_active); then state=$why
      else
        for i in $(seq 1 "$SLOTS"); do
          exec 9> "$O/slots/$i.lock"
          if flock -n 9; then
            if why=$(busy_active); then state=$why; break; fi      # a check started while the slot was being taken: do not start
            g=$(games_running); if [ "$g" -ge "$SLOTS" ]; then state="$g Orpheus game processes already running on this host (max $SLOTS)"; exec 9>&-; break; fi
            bash "$O/run/$TAG/rrun-remote.sh" "$TAG" "$SECS" "$NAME" "$DISP" "$GL"
            exit $?
          fi
        done
        [ -n "${state:-}" ] || state="all $SLOTS slots are in use by other Orpheus runs"
      fi
      [ $((n % 12)) = 0 ] && echo "rrun.sh: waiting on $(hostname): $state" >&2
      n=$((n + 1)); state=
      [ "$WAIT" -gt 0 ] && [ $(( $(date +%s) - t0 )) -ge "$WAIT" ] && exit 75
      sleep 5
    done
    ;;
  *) echo "usage: rrun-slot.sh probe SLOTS | run SLOTS WAIT TAG SECS BINARY DISPLAY GL" >&2; exit 2 ;;
esac
