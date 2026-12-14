#!/bin/bash
# rqueue.sh -- a FIFO ticket queue in front of a host's build lock (2026-12-14). Runs ON a build host; sourced as a library (rbuild-remote.sh) or used as a command.
#
# Why: the build lock (~/orpheus/.build.lock on a build host, or another lock file a host's own scripts use) used to go to whoever tried first after a release (flock -n in a retry loop): a lane
# with back-to-back builds starved the others for 45-75+ min. Now every waiter takes a ticket and the lock goes to the oldest live ticket. flock still guards the critical section.
#
# How it works (queue directory = <lock file>.queue, e.g. ~/orpheus/.build.lock.queue; override ORPHEUS_QUEUE_DIR):
#   * a waiter writes a ticket file <19-digit ns timestamp>-<pid> (time, pid, the pid's start tick, the host's boot id, lane, host) under a short mutex, so tickets are ordered by creation
#     even if two arrive in the same millisecond or the clock steps back, and it touches it on every poll (1 s);
#   * only the OLDEST LIVE ticket may take the lock: it waits in a blocking `flock -w 1` (woken the instant the holder lets go, so even a plain `flock -n` retry loop of an old script
#     practically never beats it), then checks it is still first and removes its ticket. The others sleep-poll and log their position;
#   * stale tickets expire: another boot (host rebooted), the pid is gone or reused, or the ticket was not touched for ORPHEUS_QUEUE_STALE_S (300) seconds. Nothing waits for a dead waiter.
#     A holder that crashes frees the flock by itself (the kernel); its .holder note is ignored once its pid is dead;
#   * fairness: the lane that held the lock last (see .last, valid ORPHEUS_QUEUE_LAST_TTL_S = 600 s after it let go) is moved behind every other lane's tickets, so a lane with several
#     tickets queued (parallel targets) or a retry loop cannot take two turns in a row while another lane waits. Nobody waiting: no effect;
#   * every wait is logged: `rqueue: waiting ...: position 2 of 3, waited 4m12s; lock held by lane X (pid N, 31m)` on every position change and every 60 s; the events (queued, got the lock,
#     released, expired ticket) also go to <queue dir>/queue.log.
# A lane is ORPHEUS_LANE, else what the caller passes (rbuild.sh: the checkout's home, orpheus-<key>; a private script: its own name). Two lanes never share a name by accident, two
# processes of one lane do (they queue behind each other's turn only through the fairness rule).
#
# Commands (bash rqueue.sh CMD [options] [-- command...]):
#   run   [opts] -- CMD...   queue, take the lock (fd 9, inherited by CMD; ORPHEUS_LOCK_HELD=1 is set for it), run CMD, release. rc = CMD's; 3 = not got it in time (--busy-rc N: another code,
#                            e.g. 75 for the old `flock -n -E 75`)
#   hold  [opts]             what rbuild.sh runs over ssh: queue (the stdin heartbeat lines of the client keep the ticket alive: none for 60 s, or EOF, = the client is gone), print LOCKED,
#                            keep the lock while heartbeats arrive. rc 3 + `BUSY ...` when it did not get it in time
#   status [opts]            who holds it, the queue, the last events
#   count  [opts]            the number of live tickets (rbuild-probe.sh: a host with a queue is not "free")
#   opts: --lock FILE (default ~/orpheus/.build.lock)  --lane NAME  --wait SECS (default ORPHEUS_QUEUE_WAIT_S, 14400 = 4 h; 0 = do not queue: succeed only if the lock is free AND nobody is queued, else rc 3)
#         --gate CMD (after the turn: while `bash -c CMD` fails, keep the lock and poll every 5 s; its first output line is the reason: another project's job, a lent host's load / disk pauses)  --busy-rc N
# Env: ORPHEUS_QUEUE=off  the old behaviour (plain flock -n, no tickets: rc 3 when held; the emergency exit). ORPHEUS_QUEUE_HB_S (60) client silence limit of `hold`.
# Library (. rqueue.sh): rq_init LOCK LANE; rq_acquire WAIT_S [GATE_CMD] (fd 9 is the lock afterwards; rc 0, 3 = not in time, 4 = client gone); rq_release (also on EXIT once rq_acquire ran).

[ -n "${RQ_LOADED:-}" ] && return 0 2> /dev/null
RQ_LOADED=1
declare -A RQ_TL=()
RQ_HB=0            # 1: stdin carries the client's heartbeat lines (hold)
RQ_HB_AT=0
RQ_TICKET=""; RQ_HELD=0; RQ_ORDER=(); RQ_N=0

rq_now() { date +%s; }
rq_fmt() { local s=$1; if [ "$s" -ge 3600 ]; then printf '%dh%02dm' $((s / 3600)) $((s % 3600 / 60)); elif [ "$s" -ge 60 ]; then printf '%dm%02ds' $((s / 60)) $((s % 60)); else printf '%ds' "$s"; fi; }
rq_pidstart() { local s; s=$(cat "/proc/$1/stat" 2> /dev/null) || return 1; s=${s##*) }; set -- $s; echo "${20:-}"; }   # field 22 of /proc/PID/stat: the start tick (the comm field may hold spaces)
rq_log() {   # rq_log TEXT: the persistent event log of the queue
  local f=$RQ_Q/queue.log
  printf '%s %s lane=%s pid=%s %s\n' "$(date '+%F %T')" "$(hostname -s)" "${RQ_LANE:-?}" "$$" "$*" >> "$f" 2> /dev/null || true
  if [ "$(stat -c %s "$f" 2> /dev/null || echo 0)" -gt 524288 ]; then tail -n 2000 "$f" > "$f.tmp.$$" 2> /dev/null && cat "$f.tmp.$$" > "$f" 2> /dev/null; rm -f "$f.tmp.$$"; fi
  return 0
}
say() { printf 'rqueue: %s\n' "$*"; }

rq_init() {   # rq_init LOCKFILE LANE
  RQ_LOCK=$1
  RQ_LANE=$(printf '%s' "${ORPHEUS_LANE:-$2}" | tr -c 'A-Za-z0-9._-' '_')
  RQ_Q=${ORPHEUS_QUEUE_DIR:-$RQ_LOCK.queue}
  RQ_STALE=${ORPHEUS_QUEUE_STALE_S:-300}
  RQ_LAST_TTL=${ORPHEUS_QUEUE_LAST_TTL_S:-600}
  RQ_HB_S=${ORPHEUS_QUEUE_HB_S:-60}
  RQ_BOOT=$(cat /proc/sys/kernel/random/boot_id 2> /dev/null || echo noboot)
  mkdir -p "$(dirname "$RQ_LOCK")" "$RQ_Q"
}

# the fields of a ticket / holder file into T_*
rq_load() {
  T_pid=""; T_start=""; T_boot=""; T_lane=""; T_since=""
  local k v
  while IFS== read -r k v; do
    case $k in pid) T_pid=$v ;; start) T_start=$v ;; boot) T_boot=$v ;; lane) T_lane=$v ;; since) T_since=$v ;; esac
  done < "$1" 2> /dev/null || return 1
  return 0
}
rq_alive_ticket() {   # T_* describe a process of this boot that still exists (same pid, same start tick)
  [ "$T_boot" = "$RQ_BOOT" ] && [ -n "$T_pid" ] && [ -d "/proc/$T_pid" ] && [ "$(rq_pidstart "$T_pid")" = "$T_start" ]
}
rq_dead() {   # rq_dead TICKETFILE: returns 0 and sets DEAD_WHY when the ticket is stale; T_* hold the ticket's fields either way (call it directly, not in $( ))
  local age
  DEAD_WHY=""
  rq_load "$1" || { DEAD_WHY="unreadable"; return 0; }
  if [ "$T_boot" != "$RQ_BOOT" ]; then DEAD_WHY="written before a reboot of the host"; return 0; fi
  if [ -z "$T_pid" ] || [ ! -d "/proc/$T_pid" ]; then DEAD_WHY="pid ${T_pid:-?} is gone"; return 0; fi
  if [ "$(rq_pidstart "$T_pid")" != "$T_start" ]; then DEAD_WHY="pid $T_pid was reused"; return 0; fi
  age=$(( $(rq_now) - $(stat -c %Y "$1" 2> /dev/null || echo 0) ))
  if [ "$age" -gt "$RQ_STALE" ]; then DEAD_WHY="not touched for ${age}s"; return 0; fi
  return 1
}

# RQ_ORDER = the live tickets in turn order (stale ones are removed and logged), RQ_N = how many, RQ_TL[name] = its lane
rq_scan() {
  local f name last_lane="" last_t=0 other=0
  local -a all=()
  RQ_ORDER=(); RQ_TL=()
  for f in "$RQ_Q"/[0-9]*; do
    [ -e "$f" ] || continue
    name=${f##*/}
    if rq_dead "$f"; then
      if [ "$DEAD_WHY" != unreadable ]; then rq_log "expired ticket $name (lane $T_lane): $DEAD_WHY"; fi
      rm -f "$f"
      continue
    fi
    all+=("$name"); RQ_TL[$name]=$T_lane
  done
  if [ -r "$RQ_Q/.last" ]; then read -r last_lane last_t < "$RQ_Q/.last" 2> /dev/null || true; fi
  if [ -n "$last_lane" ] && [ $(( $(rq_now) - ${last_t:-0} )) -le "$RQ_LAST_TTL" ]; then
    for name in ${all[@]+"${all[@]}"}; do [ "${RQ_TL[$name]}" = "$last_lane" ] || other=1; done
  fi
  if [ $other = 1 ]; then   # the lane that held the lock last goes behind everybody else's tickets
    for name in "${all[@]}"; do [ "${RQ_TL[$name]}" = "$last_lane" ] || RQ_ORDER+=("$name"); done
    for name in "${all[@]}"; do [ "${RQ_TL[$name]}" != "$last_lane" ] || RQ_ORDER+=("$name"); done
  else
    RQ_ORDER=(${all[@]+"${all[@]}"})
  fi
  RQ_N=${#RQ_ORDER[@]}
}
rq_pos() {   # 1-based position of RQ_TNAME in RQ_ORDER (0: not there)
  local i
  for i in "${!RQ_ORDER[@]}"; do [ "${RQ_ORDER[$i]}" = "$RQ_TNAME" ] && { echo $((i + 1)); return 0; }; done
  echo 0
}
rq_write_ticket() {   # rq_write_ticket NAME: (re)create the ticket file
  local f=$RQ_Q/$1
  printf 'ts=%s\npid=%s\nstart=%s\nboot=%s\nlane=%s\nhost=%s\nuser=%s\n' "${1%%-*}" "$$" "$(rq_pidstart $$)" "$RQ_BOOT" "$RQ_LANE" "$(hostname -s)" "$(id -un)" > "$RQ_Q/.tmp.$1.$$"
  mv -f "$RQ_Q/.tmp.$1.$$" "$f"
}
rq_enqueue() {   # sets RQ_TNAME, RQ_TICKET; the timestamp is taken under a mutex, above every existing ticket's
  local out
  out=$(
    exec 8>> "$RQ_Q/.mutex"
    flock -w 10 8 || exit 1
    ts=$(date +%s%N)
    lastf=$(ls -1 "$RQ_Q" 2> /dev/null | sed -n '/^[0-9]/p' | tail -n 1)
    if [ -n "$lastf" ]; then lt=$((10#${lastf%%-*})); [ "$ts" -gt "$lt" ] || ts=$((lt + 1)); fi
    printf '%019d-%d\n' "$ts" "$$"
  ) || return 1
  RQ_TNAME=$out; RQ_TICKET=$RQ_Q/$out
  rq_write_ticket "$RQ_TNAME"
}

rq_holder_desc() {   # who holds the lock, from the .holder note (a holder that is not in the queue has none)
  if [ -r "$RQ_Q/.holder" ] && rq_load "$RQ_Q/.holder" && rq_alive_ticket; then
    printf 'lane %s (pid %s, %s)' "$T_lane" "$T_pid" "$(rq_fmt $(( $(rq_now) - ${T_since:-0} )))"
  else
    printf 'someone outside the queue (a plain flock user)'
  fi
}
rq_tick() {   # sleep up to $1 s; with heartbeats (hold) that is a read of the client's lines. rc 1: the client is gone
  if [ "$RQ_HB" = 1 ]; then
    local rc=0
    read -t "$1" -r _l || rc=$?
    if [ $rc = 0 ]; then RQ_HB_AT=$(rq_now); elif [ $rc -le 128 ]; then return 1; fi
    [ $(( $(rq_now) - RQ_HB_AT )) -le "$RQ_HB_S" ] || return 1
  else
    sleep "$1"
  fi
  return 0
}
rq_note_holder() {   # we hold the lock: the .holder note and the .last lane
  printf 'lane=%s\npid=%s\nstart=%s\nboot=%s\nsince=%s\nhost=%s\n' "$RQ_LANE" "$$" "$(rq_pidstart $$)" "$RQ_BOOT" "$(rq_now)" "$(hostname -s)" > "$RQ_Q/.holder.$$"
  mv -f "$RQ_Q/.holder.$$" "$RQ_Q/.holder"
  printf '%s %s\n' "$RQ_LANE" "$(rq_now)" > "$RQ_Q/.last"
}
rq_release() {
  trap - EXIT
  if [ -n "$RQ_TICKET" ]; then rm -f "$RQ_TICKET"; RQ_TICKET=""; fi
  if [ "$RQ_HELD" = 1 ]; then
    RQ_HELD=0
    if rq_load "$RQ_Q/.holder" && [ "$T_pid" = "$$" ]; then rm -f "$RQ_Q/.holder"; fi
    printf '%s %s\n' "$RQ_LANE" "$(rq_now)" > "$RQ_Q/.last"
    rq_log "released after $(rq_fmt $(( $(rq_now) - RQ_HELD_AT )))"
  fi
  return 0
}

# rq_acquire WAIT_S [GATE_CMD]. 0: the lock is held (fd 9); 3: not in time (RQ_WHY says why); 4: the client of a hold is gone
rq_acquire() {
  local wait=$1 gate=${2:-} t0 pos last_pos=-1 last_say=0 now ahead why gout st
  RQ_WHY=""
  t0=$(rq_now)
  exec 9>> "$RQ_LOCK"
  if [ "${ORPHEUS_QUEUE:-on}" = off ]; then
    flock -n 9 || { RQ_WHY="the lock is held (queue off)"; return 3; }
  elif [ "$wait" -le 0 ]; then   # do not queue: only a free lock and an empty queue will do (the old try-once semantics, fair to the ones that wait)
    rq_scan
    if [ "$RQ_N" -gt 0 ]; then RQ_WHY="$RQ_N lane(s) are queued for the lock"; return 3; fi
    flock -n 9 || { RQ_WHY="the lock is held by $(rq_holder_desc)"; return 3; }
  else
    rq_enqueue || { RQ_WHY="cannot write a ticket in $RQ_Q"; return 3; }
    trap 'rq_release; exit 143' TERM INT HUP
    trap rq_release EXIT
    rq_scan; ahead=$(( $(rq_pos) - 1 ))
    say "lane $RQ_LANE queued for the lock on $(hostname -s): $ahead ahead (ticket ${RQ_TNAME%%-*})"
    rq_log "queued, $ahead ahead"
    while :; do
      rq_scan
      pos=$(rq_pos)
      if [ "$pos" = 0 ]; then   # our ticket was expired (the process was frozen for longer than the stale limit): put it back under its own number, i.e. keep the place
        rq_write_ticket "$RQ_TNAME"; rq_log "ticket was expired, written back"; continue
      fi
      touch "$RQ_TICKET" 2> /dev/null || true
      if [ "$pos" = 1 ] && { flock -n 9 || flock -w 1 9; }; then   # the head blocks in flock: the kernel wakes it the instant the holder lets go
        rq_scan   # still first? (a lane that was behind the fairness rule may have queued meanwhile)
        if [ "$(rq_pos)" = 1 ]; then break; fi
        flock -u 9
      fi
      now=$(rq_now)
      if [ "$pos" -ne "$last_pos" ] || [ $((now - last_say)) -ge 60 ]; then
        say "lane $RQ_LANE waiting: position $pos of $RQ_N, waited $(rq_fmt $((now - t0))); lock held by $(rq_holder_desc)"
        last_pos=$pos; last_say=$now
      fi
      if [ "$pos" = 1 ]; then st=0.05; else st=1; fi
      rq_tick "$st" || { RQ_WHY="the client is gone"; rm -f "$RQ_TICKET"; RQ_TICKET=""; rq_log "client gone while queued (position $pos)"; return 4; }
      if [ $(( $(rq_now) - t0 )) -ge "$wait" ]; then
        RQ_WHY="not got the lock in $(rq_fmt "$wait") (position $pos of $RQ_N)"
        rm -f "$RQ_TICKET"; RQ_TICKET=""; rq_log "gave up: $RQ_WHY"
        return 3
      fi
    done
    rm -f "$RQ_TICKET"; RQ_TICKET=""
  fi
  RQ_HELD=1; RQ_HELD_AT=$(rq_now)
  rq_note_holder
  trap 'rq_release; exit 143' TERM INT HUP
  trap rq_release EXIT
  say "lane $RQ_LANE got the lock on $(hostname -s) after $(rq_fmt $((RQ_HELD_AT - t0)))${pos:+ (it was position $pos)}"
  rq_log "got the lock after $(rq_fmt $((RQ_HELD_AT - t0)))"
  if [ -n "$gate" ]; then   # the turn is ours; the host may still say "not now" (another project's job, load, disk): keep the lock, poll
    last_say=0
    while ! gout=$(bash -c "$gate" 2> /dev/null < /dev/null); do
      now=$(rq_now)
      why=$(printf '%s\n' "$gout" | head -n 1)
      why=${why#BUSY }
      if [ $((now - last_say)) -ge 60 ]; then say "lane $RQ_LANE has the turn but waits: ${why:-the gate is closed} (waited $(rq_fmt $((now - t0))))"; last_say=$now; fi
      if [ $((now - t0)) -ge "$wait" ]; then RQ_WHY="gate: ${why:-closed}"; rq_release; return 3; fi
      rq_tick 5 || { RQ_WHY="the client is gone"; rq_release; return 4; }
    done
  fi
  return 0
}

rq_status() {
  local f name i=0 now; now=$(rq_now)
  rq_scan
  echo "queue dir: $RQ_Q   lock: $RQ_LOCK"
  if ( exec 8>> "$RQ_LOCK"; flock -n 8 ); then echo "holder:    nobody (the lock is free)"; else echo "holder:    $(rq_holder_desc)"; fi
  [ -r "$RQ_Q/.last" ] && echo "last lane: $(cat "$RQ_Q/.last") (now $now; fairness rule applies for ${RQ_LAST_TTL}s)"
  echo "queue:     $RQ_N live ticket(s), in turn order"
  for name in ${RQ_ORDER[@]+"${RQ_ORDER[@]}"}; do
    i=$((i + 1)); rq_load "$RQ_Q/$name" || continue
    echo "  $i. lane ${RQ_TL[$name]}  pid $T_pid  waiting $(rq_fmt $((now - ${name%%-*} / 1000000000)))"
  done
  if [ -r "$RQ_Q/queue.log" ]; then echo "last events:"; tail -n 8 "$RQ_Q/queue.log" | sed 's/^/  /'; fi
}

rq_main() {
  local cmd=${1:-}; shift || true
  local lock=$HOME/orpheus/.build.lock lane="" wait=${ORPHEUS_QUEUE_WAIT_S:-14400} gate="" busyrc=3
  while [ $# -gt 0 ]; do
    case $1 in
      --lock) lock=$2; shift ;; --lane) lane=$2; shift ;; --wait) wait=$2; shift ;; --gate) gate=$2; shift ;; --busy-rc) busyrc=$2; shift ;;
      --) shift; break ;;
      *) echo "rqueue.sh: unknown option $1" >&2; return 2 ;;
    esac
    shift
  done
  [ -n "$lane" ] || lane=${ORPHEUS_LANE:-$(id -un)-$$}
  rq_init "$lock" "$lane"
  local rc=0
  case $cmd in
    count) rq_scan; echo "$RQ_N" ;;
    status) rq_status ;;
    run)
      [ $# -gt 0 ] || { echo "rqueue.sh run: no command" >&2; return 2; }
      rq_acquire "$wait" "$gate" || { rc=$?; say "$RQ_WHY"; [ $rc = 3 ] && rc=$busyrc; return $rc; }
      ORPHEUS_LOCK_HELD=1 "$@" || rc=$?   # (rbuild-remote.sh must not take its own lock on fd 9 over ours)
      rq_release
      return $rc ;;
    hold)
      RQ_HB=1; RQ_HB_AT=$(rq_now)
      rq_acquire "$wait" "$gate" || { rc=$?; say "$RQ_WHY"; [ $rc = 3 ] && echo "BUSY $RQ_WHY"; [ $rc = 3 ] && rc=$busyrc; return $rc; }
      echo LOCKED
      while read -t "$RQ_HB_S" -r _l; do :; done   # the heartbeat of the client; its end (or silence) lets go
      rq_release
      return 0 ;;
    *) echo "usage: rqueue.sh run|hold|status|count [--lock FILE] [--lane NAME] [--wait SECS] [--gate CMD] [--busy-rc N] [-- command...]" >&2; return 2 ;;
  esac
}
if [ "${BASH_SOURCE[0]}" = "$0" ]; then rq_main "$@"; exit $?; fi
