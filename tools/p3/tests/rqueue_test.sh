#!/bin/bash
# Tests of tools/p3/remote/rqueue.sh (the FIFO ticket queue in front of the build hosts' lock): simulated contention on a scratch lock, no build involved. Linux + util-linux flock; ~1.5 min.
#   bash tools/p3/tests/rqueue_test.sh          (run it on a build host or any Linux box: it only writes under its own mktemp directory)
# Cases: (1) FIFO with N waiters, mutual exclusion; (2) the holder crashes (SIGKILL of its whole group); (3) stale tickets (dead pid, other boot, reused pid, untouched live pid) never block;
#        (4) fairness: a lane that just held the lock does not take the next turn while another lane waits; (5) timeouts and try-once; (6) hold mode: heartbeat keeps the lock / the ticket,
#        silence or EOF frees it; (7) a plain `flock -n` retry loop (old scripts) does not steal the lock from the head of the queue.
set -u
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
RQ=$HERE/../remote/rqueue.sh
[ -f "$RQ" ] || { echo "no $RQ"; exit 2; }
T=$(mktemp -d "${TMPDIR:-/tmp}/rqtest.XXXXXX") || exit 2
case $T in */rqtest.*) ;; *) echo "odd temp dir $T"; exit 2 ;; esac
ALLPIDS=(); JOBS=()
cleanup() { local p; for p in ${ALLPIDS[@]+"${ALLPIDS[@]}"}; do kill -9 "$p" 2> /dev/null || true; done; rm -rf "$T"; }
trap cleanup EXIT
export ORPHEUS_QUEUE_STALE_S=4 ORPHEUS_QUEUE_LAST_TTL_S=600 ORPHEUS_QUEUE_HB_S=4
unset ORPHEUS_LANE ORPHEUS_QUEUE ORPHEUS_QUEUE_DIR
PASS=0; FAIL=0
ok() { PASS=$((PASS + 1)); echo "  ok   $*"; }
bad() { FAIL=$((FAIL + 1)); echo "  FAIL $*"; }
check() { local what=$1; shift; if "$@"; then ok "$what"; else bad "$what"; fi; }
now() { date +%s.%N; }
since() { awk -v a="$1" -v b="$(now)" 'BEGIN { printf "%.1f", b - a }'; }
lt() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a < b) }'; }
ge() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a >= b) }'; }
newlock() { L=$T/lock$1; Q=$L.queue; LOG=$T/log$1; : > "$LOG"; JOBS=(); export L LOG; }
rq() { bash "$RQ" "$@"; }
spawn() { "$@" & ALLPIDS+=($!); JOBS+=($!); }
waitjobs() { local p; for p in ${JOBS[@]+"${JOBS[@]}"}; do wait "$p" 2> /dev/null || true; done; JOBS=(); }
tickets() { ls "$Q" 2> /dev/null | sed -n '/^[0-9]/p'; }
order() { awk '$2 == "start" { printf "%s ", $1 }' "$LOG" | sed 's/ $//'; }   # the lanes in the order they ran
overlap_free() { awk '{ if ($2 == "start") { if (open) bad = 1; open = 1 } else open = 0 } END { exit bad }' "$LOG"; }
sect() { echo "$1 start" >> "$LOG"; sleep "$2"; echo "$1 end" >> "$LOG"; }
printf '%s\n' 'echo "$1 start" >> "$LOG"; sleep "$2"; echo "$1 end" >> "$LOG"' > "$T/sect.sh"
launch() {   # launch LANE HOLDSECS [rq options]: a queued critical section in the background, output in $T/out-LANE
  spawn bash -c 'bash "$RQ" run --lock "$L" --lane "$1" "${@:3}" -- bash "$T/sect.sh" "$1" "$2" > "$T/out-$1" 2>&1' _ "$@"
}
export RQ T
mk() {   # mk NAME PID START BOOT [age seconds]: a ticket file written by hand
  printf 'ts=%s\npid=%s\nstart=%s\nboot=%s\nlane=ghost%s\nhost=x\nuser=x\n' "${1%%-*}" "$2" "$3" "$4" "${1: -3}" > "$Q/$1"
  [ -z "${5:-}" ] || touch -d "@$(( $(date +%s) - $5 ))" "$Q/$1"
}
startof() { local s; s=$(cat "/proc/$1/stat"); s=${s##*) }; set -- $s; echo "${20}"; }
BOOT=$(cat /proc/sys/kernel/random/boot_id)

echo "== 0. syntax"
check "bash -n rqueue.sh" bash -n "$RQ"
check "bash -n this test" bash -n "${BASH_SOURCE[0]}"

echo "== 1. FIFO with 6 waiters behind a holder"
newlock 1
launch H 2; sleep 0.5
for i in 1 2 3 4 5 6; do launch "W$i" 0.4; sleep 0.25; done
waitjobs
check "turn order is arrival order (got: $(order))" [ "$(order)" = "H W1 W2 W3 W4 W5 W6" ]
check "no two critical sections overlapped" overlap_free
check "a waiter logged its position and wait time" grep -Eq 'waiting: position [0-9]+ of [0-9]+, waited [0-9]+s' "$T/out-W6"
check "the last waiter saw position 6 of 6 first" grep -q 'position 6 of 6' "$T/out-W6"
check "no ticket left behind" [ -z "$(tickets)" ]
check "queue.log has the events" grep -q 'got the lock' "$Q/queue.log"

echo "== 2. the holder crashes (SIGKILL of its whole group); the next waiter goes on"
newlock 2
setsid bash "$RQ" run --lock "$L" --lane crash -- bash -c 'echo "crash start" >> "$0"; sleep 60' "$LOG" > "$T/out-crash" 2>&1 &
HP=$!; ALLPIDS+=($HP); sleep 0.7
launch N1 0.3; sleep 0.3; launch N2 0.3; sleep 1
t=$(now); kill -9 -- "-$HP" 2> /dev/null || kill -9 "$HP"
waitjobs
d=$(since "$t")
check "after the crash N1 then N2 ran (got: $(order))" [ "$(order)" = "crash N1 N2" ]
check "they were done within 6 s of the crash ($d s)" lt "$d" 6

echo "== 3. stale tickets never block"
newlock 3
mkdir -p "$Q"
sleep 300 & SP=$!; ALLPIDS+=($SP); SSTART=$(startof "$SP")
t0=$(( $(date +%s%N) - 50000000000 ))
mk "$(printf '%019d-%d' $((t0 + 1)) 999991)" 999991 1 "$BOOT"                 # dead pid
mk "$(printf '%019d-%d' $((t0 + 2)) "$SP")" "$SP" "$SSTART" other-boot         # written before a reboot
mk "$(printf '%019d-%d' $((t0 + 3)) "$SP")x" "$SP" 12345 "$BOOT"                # reused pid (wrong start tick)
mk "$(printf '%019d-%d' $((t0 + 4)) 77)" "$SP" "$SSTART" "$BOOT" 100           # alive, but not touched for 100 s
t=$(now); launch S1 0.2; waitjobs; d=$(since "$t")
check "S1 ran (got: $(order))" [ "$(order)" = "S1" ]
check "S1 did not wait for the four stale tickets ($d s < 3)" lt "$d" 3
check "the expiry of all four is logged with a reason" bash -c "[ \$(grep -c 'expired ticket' '$Q/queue.log') = 4 ] && grep -q 'reboot' '$Q/queue.log' && grep -q 'was reused' '$Q/queue.log'"
# a live ticket that keeps being touched is respected, until it stops
GH=$(printf '%019d-%d' $(( $(date +%s%N) - 1000000000 )) "$SP"); mk "$GH" "$SP" "$SSTART" "$BOOT"
spawn bash -c 'for _ in 1 2 3 4 5 6; do touch "$1"; sleep 1; done' _ "$Q/$GH"
t=$(now); launch S2 0.2; waitjobs; d=$(since "$t")
check "a fresh live ticket ahead holds S2 back until it stops being touched, then goes stale ($d s >= 8)" ge "$d" 8
kill "$SP" 2> /dev/null || true

echo "== 4. fairness"
newlock 4
launch A1 2 --lane A; sleep 0.5; launch A2 0.3 --lane A; sleep 0.3; launch B1 0.3; sleep 0.3; launch C1 0.3
waitjobs
check "A2 (older than B1, but lane A just held the lock) lets B1 go first, then is next, before C1 (got: $(order))" [ "$(order)" = "A1 B1 A2 C1" ]
newlock 5
spawn bash -c 'for i in 1 2 3 4; do bash "$RQ" run --lock "$L" --lane loopA -- bash "$T/sect.sh" loopA 1 > /dev/null 2>&1; done' 
sleep 0.5; launch B 0.3
waitjobs
check "a lane in a back-to-back loop lets the waiting lane in after one turn (got: $(order))" [ "$(order)" = "loopA B loopA loopA loopA" ]
newlock 6
for i in 1 2 3; do LOG=$LOG rq run --lock "$L" --lane solo -- bash -c 'echo "solo start" >> "$LOG"; echo "solo end" >> "$LOG"' > /dev/null 2>&1; done
check "a lone lane may take 3 turns in a row (got: $(order))" [ "$(order)" = "solo solo solo" ]

echo "== 5. timeouts and try-once"
newlock 7
launch H 5; sleep 0.5
t=$(now); rq run --lock "$L" --lane late --wait 2 -- true > "$T/out-late" 2>&1; rc=$?; d=$(since "$t")
check "--wait 2 gives up with rc 3 after ~2 s (rc=$rc, $d s)" bash -c "[ $rc = 3 ] && awk -v d=$d 'BEGIN { exit !(d >= 1.8 && d < 4) }'"
check "its ticket is gone" [ -z "$(tickets)" ]
rq run --lock "$L" --lane try --wait 0 --busy-rc 75 -- true > /dev/null 2>&1; rc=$?
check "--wait 0 while the lock is held: rc = --busy-rc (75) (rc=$rc)" [ $rc = 75 ]
waitjobs
sleep 300 & SP2=$!; ALLPIDS+=($SP2)
GH=$(printf '%019d-%d' "$(date +%s%N)" "$SP2"); mk "$GH" "$SP2" "$(startof "$SP2")" "$BOOT"
spawn bash -c 'for _ in 1 2 3 4 5 6 7 8; do touch "$1"; sleep 0.5; done' _ "$Q/$GH"
sleep 0.3
rq run --lock "$L" --lane try --wait 0 -- true > "$T/out-try" 2>&1; rc=$?
check "--wait 0 with a live queue and a FREE lock: rc 3, the queue is not jumped (rc=$rc)" [ $rc = 3 ]
check "...and says why" grep -q 'queued for the lock' "$T/out-try"
check "count sees the ticket ($(rq count --lock "$L"))" [ "$(rq count --lock "$L")" = 1 ]
kill "$SP2" 2> /dev/null || true
waitjobs; sleep 4.5
check "count after the waiter died and the ticket went stale: 0 ($(rq count --lock "$L"))" [ "$(rq count --lock "$L")" = 0 ]
ORPHEUS_QUEUE=off rq run --lock "$L" --lane off -- true > /dev/null 2>&1; rc=$?
check "ORPHEUS_QUEUE=off runs like the old flock -n (rc=$rc)" [ $rc = 0 ]
rq status --lock "$L" > "$T/status" 2>&1
check "status prints holder and queue" grep -q '^queue:' "$T/status"

echo "== 6. hold mode (the ssh session of rbuild.sh)"
newlock 8
hbs() { while [ -e "$1" ]; do echo hb; sleep 1; done; sleep 40; }   # heartbeats while the flag exists, then silence (the pipe stays open)
: > "$T/hbA"; : > "$T/hbB"
spawn bash -c 'hbs() { while [ -e "$1" ]; do echo hb; sleep 1; done; sleep 40; }; hbs "$1" | bash "$RQ" hold --lock "$2" --lane holdA > "$3" 2>&1' _ "$T/hbA" "$L" "$T/out-holdA"
sleep 1.5
check "hold prints LOCKED when it has the lock" grep -q '^LOCKED' "$T/out-holdA"
spawn bash -c 'hbs() { while [ -e "$1" ]; do echo hb; sleep 1; done; sleep 40; }; hbs "$1" | bash "$RQ" hold --lock "$2" --lane holdB > "$3" 2>&1' _ "$T/hbB" "$L" "$T/out-holdB"
sleep 1.5
check "a second hold queues: no LOCKED, one ticket" bash -c "! grep -q '^LOCKED' '$T/out-holdB' && [ \$(ls '$Q' | sed -n '/^[0-9]/p' | wc -l) = 1 ]"
: | bash "$RQ" hold --lock "$L" --lane holdGone > "$T/out-holdGone" 2>&1; rc=$?
check "a hold whose client is gone while queued ends with rc 4 and leaves no ticket of its own (rc=$rc)" bash -c "[ $rc = 4 ] && [ \$(ls '$Q' | sed -n '/^[0-9]/p' | wc -l) = 1 ]"
rm -f "$T/hbA"; t=$(now)   # holdA's client goes silent: its lock is let go within HB_S
for _ in $(seq 1 30); do grep -q '^LOCKED' "$T/out-holdB" && break; sleep 0.5; done
d=$(since "$t")
check "silence of holdA's heartbeat lets holdB take the lock ($d s <= 8)" bash -c "grep -q '^LOCKED' '$T/out-holdB' && awk -v d=$d 'BEGIN { exit !(d <= 8) }'"
rm -f "$T/hbB"

echo "== 7. a plain flock -n retry loop (old scripts) does not steal from the head of the queue"
newlock 9
wins=0; rounds=8
for r in $(seq 1 $rounds); do
  : > "$LOG"
  ( exec 9>> "$L"; flock -n 9 && sleep 1.5 ) & OH=$!   # an old-style holder, 1.5 s
  sleep 0.3
  LOG=$LOG rq run --lock "$L" --lane head -- bash -c 'echo "head start" >> "$LOG"; sleep 0.2' > /dev/null 2>&1 & HQ=$!
  ( end=$(( $(date +%s) + 4 )); while [ "$(date +%s)" -lt "$end" ]; do if ( exec 8>> "$L"; flock -n 8 && echo "thief start" >> "$LOG" && sleep 0.2 ); then break; fi; sleep 0.2; done ) & TH=$!
  wait "$OH" "$HQ" "$TH" 2> /dev/null
  [ "$(head -1 "$LOG" | cut -d' ' -f1)" = head ] && wins=$((wins + 1))
done
check "the queue head won $wins of $rounds races against a 0.2 s flock -n loop" [ "$wins" -ge $((rounds - 1)) ]

echo
echo "rqueue_test: $PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
