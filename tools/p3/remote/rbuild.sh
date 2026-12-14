#!/bin/bash
# rbuild.sh [--head] [--rev REV] [--clean] [--no-fetch] [--no-cache] [-j N] [--build NAME] [--cmake "ARGS"] [--host HOST | --any-host]
# One command: sync the Orpheus working tree to a build host (<build-host>, or <shared-host>), build p3pc (i386) there in a p4pc-ci container (niced, -j2), fetch the binary.
#   --head      send the committed tree (HEAD or --rev), not the working tree (other users' uncommitted edits stay out)
#   --clean     rebuild from scratch (deletes ~/<home>/build on the host)
#   --no-fetch  leave the binary on the host
#   --no-cache  build without the host's compiler cache (RBUILD_NOCACHE=1; the binary is the same bytes)
#   --build NAME  another build directory ~/<home>/NAME (its binary lands in out/<home>/p3pc-NAME): two configurations side by side, e.g. --build clean --cmake "-DP3_RW_CLEAN=math"
#   --cmake ARGS  extra cmake arguments, applied each time (a new directory is configured with them)
#   --host HOST   build on HOST (default ORPHEUS_BUILD_HOST). A host that the site's hosts.sh marks as shared with another project (orpheus_host_cfg): the checkout's home is ~/orpheus/orpheus-<key> (nothing is written outside ~/orpheus), the build runs at nice 19 in the idle
#                 I/O class, and it does not start while another project's job is active (ORPHEUS_BUSY_PGREP / ORPHEUS_BUSY_LOCKS) (rc=3 like a busy lock). The inputs p4pin / izroot, which such a host may have no bare repos for, are copied (hardlinked) from another home
#                 on the host, else shipped from the local machine (git archive of <izanagi> and the Persona 4 decomp checkout, cached in out/ship/).
#   --any-host    the first host of ORPHEUS_BUILD_HOSTS (a space-separated list) whose ~/orpheus/.build.lock is free and has no queue (and, for a host with a busy gate, no other job is active); when none, it joins the queue of the host with the fewest waiters (rc=3 only when ORPHEUS_QUEUE_WAIT_S=0 or the wait ran out) is
# Compiler cache (docs/p3/REMOTE.md "Compiler cache"): one per host, ~/orpheus/ccache (ccache + the generated-output cache, at most ~5 GB), mounted into the build container; the build directory is /orpheus/build in the
#   container whatever its name here, so every home compiles under the same paths and a second checkout's cold build is mostly hits. The line `rbuild-remote: ccache: ...` at the end of a build says what it did.
# Disk (docs/p3/REMOTE.md "Disk limits"): no build starts while `du -sx ~/orpheus` on the host is over 25 GB (ORPHEUS_DISK_LIMIT_GB lowers it for one build): exit 76 with the message and the largest directories;
#   --any-host skips such a host (rbuild-probe.sh says NOSETUP disk guard: ...). The line `rbuild-remote: disk: ...` at the end of a build says how big ~/orpheus and the checkout's home are.
# The host lock is a FIFO ticket queue (rqueue.sh, 2026-12-14): a busy host no longer answers rc=3 at once, the script takes a ticket and waits for its turn (the oldest waiter goes first; a lane that just
#   built does not take the next turn while another lane waits), printing `rqueue: ... waiting: position 2 of 3, waited 4m12s; lock held by lane X (pid N, 31m)`; nothing is synced before the turn.
#   ORPHEUS_QUEUE_WAIT_S = the longest wait (default 14400 = 4 h, then rc=3 as before); 0 = do not queue, rc=3 at once when the lock is held or anybody is queued (the old try-once). ORPHEUS_LANE = the lane's
#   name in the queue (default: this checkout's home). --any-host: the first FREE host (lock free AND nobody queued), else it queues on the host with the fewest waiters. ORPHEUS_QUEUE=off: the old flock -n.
# Result: <remote>/out/<home>/p3pc (+ p3pc.info: what it was built from), log rbuild.log beside it. Exit code = the build's; 3 = the host is building for someone else (nothing was synced: retry).
# <home> is orpheus-<worktree name>-<6 hex of its path> (rkey.sh): the tree, builds, inputs and container on the host and the local output directory are this checkout's own, so no other
# user's rbuild.sh can overwrite the sources of a build that is running. The host lock (~/orpheus/.build.lock, one for the host) is taken BEFORE the sync and held until this script ends.
# Env: ORPHEUS_REPO (the checkout, default: the git checkout of the current directory, else the one this script sits in, else an error), ORPHEUS_BUILD_HOST,
#      ORPHEUS_HOME_DIR (the host directory, default orpheus-<key>), ORPHEUS_REMOTE_OUT (the local output directory, default out/<home>),
#      IZRWC_REPO (an Izanagi checkout that has the commit of config/rwclean_pin.txt, needed only when the pin is not cached next to this script: the pin is shipped to the host once, docs/p3/RWCLEAN.md),
#      ORPHEUS_IMAGE (the build container image, default localhost/p4pc-ci, or the Android one: e.g. an image built from a changed ci/Dockerfile; --any-host skips a host that lacks it).
# Details: docs/p3/REMOTE.md in the Orpheus repo.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
. "$HERE/rkey.sh"      # ORPHEUS_REPO, REPO_KEY, HOME_DIR, OUT
HOST=${ORPHEUS_BUILD_HOST:-}
ANYHOST=0
P4_REV=${P4_PIN_REV:-18016afe60c6c73bdc5d0c72177a29c6f25878c6}   # the pins of rbuild-remote.sh (change both): Izanagi's P4 decomp and the Izanagi checkout the P4 library uses
IZ_REV=${IZANAGI_REV:-eedf6b8f750dabc7435e74cb846d1788c84c8c37}
IZRWC_REPO=${IZRWC_REPO:-}   # an Izanagi checkout that has the commit of config/rwclean_pin.txt (only needed when the pin is not cached next to this script)
HEAD_ARGS=(); CLEAN=0; FETCH=1; JOBS=2; REV=HEAD; BUILD=build; CMAKE_ARGS=""; ANDROID=0; ANDROID_APK=0; APK_VARIANT=debug; BUILD_SET=0; NTARGET=p3pc; NKEEP=0; APK_VNAME=""; APK_VCODE=""
while [ $# -gt 0 ]; do
  case $1 in
    --head) HEAD_ARGS=(--head) ;;
    --rev) REV=$2; shift; HEAD_ARGS=(--head --rev "$REV") ;;
    --clean) CLEAN=1 ;;
    --no-fetch) FETCH=0 ;;
    --no-cache) export RBUILD_NOCACHE=1 ;;
    --build) BUILD=$2; BUILD_SET=1; shift ;;
    --target) NTARGET=$2; shift ;;     # the ninja target(s) to build (default p3pc; "p3port p3portee" compiles the native sources only), nothing is fetched unless it is p3pc
    -k) NKEEP=1 ;;                     # ninja -k 0: keep going after a failure (all the compile errors of a bring-up at once)
    --android) ANDROID=1 ;;           # the arm64-v8a libmain.so (docs/platform/android.md), built in the p4pc-android image; build directory "android" unless --build says otherwise
    --apk) ANDROID=1; ANDROID_APK=1 ;;  # ... and the APK (tools/p3/android_apk.sh: Gradle), fetched too: out/<home>/orpheus-<variant>.apk
    --version) APK_VNAME=$2; shift ;;    # (with --apk) the APK's versionName: the tree on the host has no .git, so a release names its version (e.g. v0.1.0)
    --version-code) APK_VCODE=$2; shift ;;   # (with --apk) the APK's versionCode: an integer that grows with every release (default: 1)
    --release) APK_VARIANT=release ;;   # (with --apk) the unsigned release APK, to be signed outside the repo (docs/platform/android.md "Releasing")
    --cmake) CMAKE_ARGS=$2; shift ;;
    --host) HOST=$2; ANYHOST=0; [ "$HOST" = auto ] && { ANYHOST=1; HOST=""; }; shift ;;
    --any-host) ANYHOST=1 ;;
    -j) JOBS=$2; shift ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d'; exit 0 ;;
    *) echo "rbuild.sh: unknown argument $1" >&2; exit 2 ;;
  esac
  shift
done
mkdir -p "$OUT"
[ $ANDROID = 1 ] && [ $BUILD_SET = 0 ] && BUILD=android
if [ $ANDROID = 1 ]; then PRODUCT=libmain-$BUILD.so; LOGNAME=rbuild-$BUILD.log
elif [ "$BUILD" = build ]; then PRODUCT=p3pc; LOGNAME=rbuild.log; else PRODUCT=p3pc-$BUILD; LOGNAME=rbuild-$BUILD.log; fi
exec > >(tee "$OUT/$LOGNAME") 2>&1
now() { date +%s.%N; }
el() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", b - a }'; }

# What a build host is: where this checkout's home lives (RHOME, relative to the host's $HOME), the priority of the build, whether the busy gate applies.
host_cfg() {
  H_PREFIX=""; H_NICE=15; H_IONICE=0; H_GATE=0
  # a site's own table (hosts.sh: orpheus_host_cfg HOST build sets H_PREFIX, H_NICE, H_IONICE, H_GATE), e.g. for a host shared with another project: only ~/orpheus is written, idle priorities, no build beside the other project's job
  case " ${ORPHEUS_PREFIXED_HOSTS:-} " in *" $1 "*) H_PREFIX=orpheus/ ;; esac   # a host shared with another project keeps everything under ~/orpheus
  if declare -F orpheus_host_cfg > /dev/null; then orpheus_host_cfg "$1" build; fi
  [ -n "${ORPHEUS_BUILD_NICE:-}" ] && H_NICE=$ORPHEUS_BUILD_NICE
  # an Izanagi host keeps everything under ~/orpheus, whatever ORPHEUS_HOME_DIR says (a value that already starts with the prefix is taken as it is)
  if [ -n "$H_PREFIX" ] && [ "${HOME_DIR#"$H_PREFIX"}" = "$HOME_DIR" ]; then RHOME=$H_PREFIX$HOME_DIR; else RHOME=$HOME_DIR; fi
  return 0
}
# rbuild-probe.sh on the host, from stdin: FREE | BUSY why | NOSETUP why (empty: no answer)
probe_build_host() { host_cfg "$1"; ssh -o BatchMode=yes -o ConnectTimeout=8 "$1" "$(gate_env "$H_GATE") ${ORPHEUS_DISK_LIMIT_GB:+ORPHEUS_DISK_LIMIT_GB=$ORPHEUS_DISK_LIMIT_GB} ${ORPHEUS_IMAGE:+ORPHEUS_IMAGE='$ORPHEUS_IMAGE'} ${2:-} bash -s" < "$HERE/rbuild-probe.sh" 2> /dev/null | tail -1 || true; }
if [ $ANYHOST = 1 ]; then
  read -ra CANDS <<< "${ORPHEUS_BUILD_HOSTS:-$HOST}"
  HOST=""; NOTE=""; ANYBUSY=0; BESTQ=999999; BESTH=""
  for h in "${CANDS[@]}"; do
    r=$(probe_build_host "$h")
    case $r in
      FREE*) HOST=$h; break ;;
      BUSY*) ANYBUSY=1; NOTE="$NOTE; $h: ${r#BUSY }"
             q=$(printf '%s' "$r" | sed -n 's/.*\[q=\([0-9][0-9]*\)\]$/\1/p'); q=${q:-0}
             if [ "$q" -lt "$BESTQ" ]; then BESTQ=$q; BESTH=$h; fi ;;
      NOSETUP*) NOTE="$NOTE; $h: not set up (${r#NOSETUP })" ;;
      *) NOTE="$NOTE; $h: no answer" ;;
    esac
  done
  if [ -z "$HOST" ]; then
    echo "rbuild.sh: no free build host of ${CANDS[*]}${NOTE}"
    if [ $ANYBUSY = 1 ] && [ "${ORPHEUS_QUEUE_WAIT_S:-14400}" -gt 0 ]; then   # every host is busy: take a ticket on the one with the fewest waiters (the lock is FIFO now; retrying to catch a free moment would starve)
      HOST=$BESTH
      echo "rbuild.sh: queueing on $HOST ($BESTQ lane(s) waiting there)"
    else
      if [ $ANYBUSY = 1 ]; then echo "rbuild.sh: build failed (rc=3); sync 0.0s build 0.0s"; exit 3; fi
      exit 4
    fi
  else
    echo "rbuild.sh: building on $HOST (first free of ${CANDS[*]})${NOTE}"
  fi
fi
if [ -z "$HOST" ]; then echo "rbuild.sh: no build host: set ORPHEUS_BUILD_HOST (or pass --host HOST), or ORPHEUS_BUILD_HOSTS with --any-host (docs/p3/REMOTE.md \"Configuration\")" >&2; exit 2; fi
host_cfg "$HOST"

if [ ${#HEAD_ARGS[@]} -gt 0 ]; then
  SRC="commit $(git -C "$ORPHEUS_REPO" rev-parse --short "$REV")"
else
  SRC="working tree on $(git -C "$ORPHEUS_REPO" rev-parse --short HEAD)$(git -C "$ORPHEUS_REPO" status --porcelain | head -1 | sed 's/.*/ + local changes/')"
fi
TQ0=$(now)
# The host lock, before anything is synced: an ssh session that holds ~/orpheus/.build.lock while this script lives (it reads a heartbeat line every few seconds and lets go of the
# lock when they stop: this script ended or was killed). The lock is a FIFO ticket queue (rqueue.sh hold on the host, shipped first, atomically, with the busy gate script): the session takes a ticket,
# prints its position while it waits (shown here), and answers LOCKED when it is this lane's turn; no heartbeat for 60 s (this script was killed) removes the ticket. rc=3 (nothing synced): the
# wait ran out (ORPHEUS_QUEUE_WAIT_S, default 4 h; 0 = do not wait) or, on a host with a busy gate, the other project's job stayed active that long.
LANE=${ORPHEUS_LANE:-$HOME_DIR}
RQ_WAIT=${ORPHEUS_QUEUE_WAIT_S:-14400}
tar -c -C "$HERE" rqueue.sh rbuild-probe.sh | ssh -o BatchMode=yes "$HOST" 'mkdir -p "$HOME/orpheus/bin" && d=$(mktemp -d "$HOME/orpheus/bin/.q.XXXXXX") && tar -x -C "$d" && chmod +x "$d"/* && mv -f "$d"/* "$HOME/orpheus/bin/" && rmdir "$d"' \
  || { echo "rbuild.sh: cannot ship the queue script to $HOST" >&2; exit 4; }
GATEARG=""; [ "$H_GATE" = 1 ] && GATEARG=" --gate 'bash \"\$HOME/orpheus/bin/rbuild-probe.sh\"'"
LOCKLOG=$(mktemp)
OWNER=$$
( while kill -0 "$OWNER" 2>/dev/null; do echo hb; sleep 10; done ) | ssh -o BatchMode=yes -o ServerAliveInterval=20 "$HOST" "$(gate_env "$H_GATE") GATE_ONLY=1 GATE_RC=1 ORPHEUS_LANE='$LANE' ${ORPHEUS_QUEUE:+ORPHEUS_QUEUE=$ORPHEUS_QUEUE }bash \"\$HOME/orpheus/bin/rqueue.sh\" hold --lock \"\$HOME/orpheus/.build.lock\" --lane '$LANE' --wait $RQ_WAIT$GATEARG" > "$LOCKLOG" 2>&1 &
LOCKPID=$!
trap 'kill "$LOCKPID" 2>/dev/null || true; rm -f "$LOCKLOG"' EXIT
host_busy() { echo "rbuild-remote: another orpheus build is running (lock ~/orpheus/.build.lock on $HOST${1:+: $1}): nothing was synced"; echo "rbuild.sh: build failed (rc=3); sync 0.0s build 0.0s"; exit 3; }
# the busy gate (shared hosts only), asked again once the lock is held: the answer comes from rbuild-probe.sh on stdin, not from this command line
busy_gate_hit() { echo "rbuild.sh: $HOST: $1: nothing was synced"; echo "rbuild.sh: build failed (rc=3); sync 0.0s build 0.0s"; exit 3; }
SHOWN=0
show_queue() {   # the host's progress lines (position, wait time) into this log, once each
  local n; n=$(wc -l < "$LOCKLOG" 2>/dev/null || echo 0)
  if [ "$n" -gt "$SHOWN" ]; then sed -n "$((SHOWN + 1)),${n}p" "$LOCKLOG" | sed -e '/^LOCKED$/d' -e '/^BUSY/d'; SHOWN=$n; fi
}
is_locked() { [ -n "$(sed -n '/^LOCKED$/p' "$LOCKLOG" 2>/dev/null)" ]; }
lock_answer() { # LOCKED | BUSY <why> | (nothing yet)
  if is_locked; then echo LOCKED; return; fi
  sed -n 's/^BUSY \{0,1\}//p;' "$LOCKLOG" 2>/dev/null | head -1 | sed 's/^$/-/;s/^/BUSY /'
}
ANS=""
while :; do
  show_queue
  ANS=$(lock_answer)
  case $ANS in
    LOCKED) break ;;
    BUSY*) ANS=${ANS#BUSY }; [ "$ANS" = - ] && ANS=""; case $ANS in gate:*) busy_gate_hit "${ANS#gate: }" ;; *) host_busy "$ANS" ;; esac ;;
  esac
  if ! kill -0 "$LOCKPID" 2>/dev/null; then
    sleep 0.5; show_queue
    is_locked && break
    ANS=$(lock_answer); case $ANS in BUSY*) ANS=${ANS#BUSY }; [ "$ANS" = - ] && ANS=""; case $ANS in gate:*) busy_gate_hit "${ANS#gate: }" ;; *) host_busy "$ANS" ;; esac ;; esac
    echo "rbuild.sh: cannot take the host lock on $HOST: $(cat "$LOCKLOG")" >&2; exit 4
  fi
  sleep 0.4
done
show_queue
QW=$(el "$TQ0" "$(now)")
[ "${QW%.*}" -ge 2 ] && echo "rbuild.sh: $HOST: waited ${QW}s in the build queue"
T0=$(now)
if [ "$H_GATE" = 1 ]; then
  GATE=$(ssh -o BatchMode=yes -o ConnectTimeout=8 "$HOST" "$(gate_env 1) GATE_ONLY=1 bash -s" < "$HERE/rbuild-probe.sh" 2> /dev/null | tail -1 || true)
  case $GATE in BUSY*) busy_gate_hit "${GATE#BUSY }" ;; esac
fi
python "$HERE/osync.py" --host "$HOST" --dest $RHOME/src --repo "$ORPHEUS_REPO" "${HEAD_ARGS[@]}"
T1=$(now)

# The Izanagi rwclean pin (docs/p3/RWCLEAN.md): `commit <40 hex>` is the first line of config/rwclean_pin.txt. The host keeps the checkout at ~/$HOME_DIR/izrwc; it is shipped from the
# local Izanagi checkout (a `git archive` of the files the pin hashes) when the host has another revision.
if [ ${#HEAD_ARGS[@]} -gt 0 ]; then PINTXT=$(git -C "$ORPHEUS_REPO" show "$REV:config/rwclean_pin.txt" 2>/dev/null || true)
else PINTXT=$(cat "$ORPHEUS_REPO/config/rwclean_pin.txt" 2>/dev/null || true); fi
IZRWC_REV=$(printf '%s
' "$PINTXT" | awk '$1 == "commit" { print $2; exit }')
if [ -n "$IZRWC_REV" ]; then
  HAVE=$(ssh -o BatchMode=yes "$HOST" "cat $RHOME/izrwc.rev 2>/dev/null || true")
  if [ "$HAVE" != "$IZRWC_REV" ]; then
    TAR="$HERE/izrwc-$IZRWC_REV.tar"
    if [ ! -f "$TAR" ]; then
      [ -n "$IZRWC_REPO" ] || { echo "rbuild.sh: the rwclean pin ${IZRWC_REV:0:10} is not cached ($TAR): set IZRWC_REPO to an Izanagi checkout that has it" >&2; exit 4; }
      git -C "$IZRWC_REPO" archive --format=tar "$IZRWC_REV" src/rwclean tools/rw_clean_bind.py config/rw_clean.json -o "$TAR.part" && mv "$TAR.part" "$TAR"
    fi
    echo "rbuild.sh: shipping the rwclean pin ${IZRWC_REV:0:10} ($(stat -c %s "$TAR") bytes)"
    ssh -o BatchMode=yes "$HOST" "mkdir -p $RHOME && rm -rf $RHOME/izrwc.tmp && mkdir $RHOME/izrwc.tmp && tar -x -C $RHOME/izrwc.tmp && rm -rf $RHOME/izrwc && mv $RHOME/izrwc.tmp $RHOME/izrwc && echo $IZRWC_REV > $RHOME/izrwc.rev" < "$TAR"
  fi
fi

# The inputs p4pin / izroot: rbuild-remote.sh finds them in the host's bare repos or in another home of the host (hardlinks) and says `need NAME REV` for what it cannot; those come from the local machine.
ship_input() {   # NAME REV: `git archive REV` of the local checkout that has it (cached in out/ship/), extracted into $RHOME/NAME on the host
  local name=$1 rev=$2 repo tar
  case $name in
    p4pin) repo=${P4_LOCAL_GIT:-} ;;
    izroot) repo=${IZ_LOCAL_GIT:-} ;;
    *) echo "rbuild.sh: unknown input $name" >&2; return 4 ;;
  esac
  tar=$(dirname "$OUT")/ship/$name-$rev.tar.gz
  if [ ! -f "$tar" ]; then
    git -C "$repo" cat-file -e "$rev^{commit}" 2> /dev/null || { echo "rbuild.sh: $name $rev is not in $repo (P4_LOCAL_GIT / IZ_LOCAL_GIT name a checkout that has it)" >&2; return 4; }
    mkdir -p "$(dirname "$tar")"
    git -C "$repo" archive --format=tar.gz "$rev" -o "$tar.part" && mv "$tar.part" "$tar" || return 4
  fi
  echo "rbuild.sh: shipping $name ${rev:0:8} to $HOST:$RHOME ($(stat -c %s "$tar") bytes)"
  ssh -o BatchMode=yes "$HOST" "mkdir -p $RHOME && rm -rf $RHOME/$name.tmp && mkdir $RHOME/$name.tmp && tar -xz -C $RHOME/$name.tmp && rm -rf $RHOME/$name && mv $RHOME/$name.tmp $RHOME/$name && echo $rev > $RHOME/$name.rev" < "$tar"
}
RENV="${APK_VNAME:+ORPHEUS_VERSION_NAME='$APK_VNAME'} ${APK_VCODE:+ORPHEUS_VERSION_CODE='$APK_VCODE'} NINJA_TARGET='$NTARGET' NINJA_KEEP=$NKEEP ANDROID=$ANDROID ANDROID_APK=$ANDROID_APK APK_VARIANT=$APK_VARIANT ORPHEUS_LOCK_HELD=1 ORPHEUS_SRC_INFO='$SRC' JOBS=$JOBS CLEAN=$CLEAN BUILD='$BUILD' CMAKE_ARGS='$CMAKE_ARGS' ORPHEUS_HOME_DIR=$RHOME P4_PIN_REV=$P4_REV IZANAGI_REV=$IZ_REV${P4_GIT:+ P4_GIT=$P4_GIT}${IZ_GIT:+ IZ_GIT=$IZ_GIT}${ORPHEUS_IMAGE:+ ORPHEUS_IMAGE='$ORPHEUS_IMAGE'} NICE=$H_NICE IONICE=$H_IONICE RBUILD_NOCACHE=${RBUILD_NOCACHE:-0}${RBUILD_NOGEN:+ RBUILD_NOGEN=$RBUILD_NOGEN}${ORPHEUS_CCACHE_GB:+ ORPHEUS_CCACHE_GB=$ORPHEUS_CCACHE_GB}${ORPHEUS_CCACHE_GEN_MB:+ ORPHEUS_CCACHE_GEN_MB=$ORPHEUS_CCACHE_GEN_MB}${ORPHEUS_DISK_LIMIT_GB:+ ORPHEUS_DISK_LIMIT_GB=$ORPHEUS_DISK_LIMIT_GB}"
set +e
ssh -o BatchMode=yes "$HOST" "mkdir -p $RHOME/bin && cat > $RHOME/bin/rbuild-remote.sh" < "$HERE/rbuild-remote.sh"
RC=$?
if [ $RC = 0 ]; then
  NEEDOUT=$(ssh -o BatchMode=yes "$HOST" "$RENV NEED_ONLY=1 bash $RHOME/bin/rbuild-remote.sh" 2>&1); RC=$?
  printf '%s\n' "$NEEDOUT"
  if [ $RC = 0 ]; then
    while read -r _w _n _name _rev _rest; do
      [ "$_w $_n" = "rbuild-remote: need" ] || continue
      ship_input "$_name" "$_rev" || RC=$?
    done <<< "$NEEDOUT"
  fi
fi
[ $RC = 0 ] && { ssh -o BatchMode=yes "$HOST" "$RENV bash $RHOME/bin/rbuild-remote.sh"; RC=$?; }
set -e
T2=$(now)
[ $RC = 76 ] && echo "rbuild.sh: $HOST: the disk guard refused the build (exit 76): ~/orpheus on the host is over the limit (Izanagi's rule: under 30 GB); see the message above, clean up there (rrun.sh / matrix.py remove their own run directories; ssh $HOST rm -rf orpheus/run/<tag>)"
if [ $RC -ne 0 ]; then echo "rbuild.sh: build failed (rc=$RC); sync $(el "$T0" "$T1")s build $(el "$T1" "$T2")s"; exit $RC; fi

if [ "$NTARGET" != p3pc ]; then FETCH=0; echo "rbuild.sh: target $NTARGET built on $HOST (nothing fetched)"; fi
if [ "$FETCH" = 1 ]; then
  cd "$OUT"
  # a Windows cross build (-DCMAKE_TOOLCHAIN_FILE=.../toolchain-win64.cmake) produces p3pc.exe: fetched as <product>.exe, run with rrun.sh --win64 / --win32 (under Wine)
  REXE=$(ssh -o BatchMode=yes "$HOST" "[ -f $RHOME/$BUILD/p3pc.exe ] && echo p3pc.exe || echo p3pc")
  [ "$REXE" = p3pc.exe ] && PRODUCT=$PRODUCT.exe
  [ $ANDROID = 1 ] && REXE=libmain.so
  RSHA=$(ssh -o BatchMode=yes "$HOST" "sha256sum $RHOME/$BUILD/$REXE" | cut -c1-64)
  if [ -f $PRODUCT ] && [ "$(sha256sum $PRODUCT | cut -c1-64)" = "$RSHA" ]; then echo "rbuild.sh: $PRODUCT unchanged (same sha256), not fetched"
  else scp -q "$HOST:$RHOME/$BUILD/$REXE" $PRODUCT.new && mv -f $PRODUCT.new $PRODUCT; fi
  scp -q "$HOST:$RHOME/$BUILD/p3pc.info" $PRODUCT.info
  chmod +x $PRODUCT
  if [ $ANDROID = 1 ] && [ $ANDROID_APK = 1 ]; then   # the APK, the unstripped library and the symbols Gradle's packaging step left in out-apk
    for f in $(ssh -o BatchMode=yes "$HOST" "ls $RHOME/out-apk/ 2>/dev/null"); do scp -q "$HOST:$RHOME/out-apk/$f" "$f"; echo "rbuild.sh: fetched $OUT/$f ($(stat -c %s "$f") bytes)"; done
  fi
  [ "$(sha256sum $PRODUCT | cut -c1-64)" = "$RSHA" ] || { echo "rbuild.sh: fetched p3pc differs from the host's"; exit 1; }
fi
T3=$(now)
echo "rbuild.sh: $SRC on $HOST -> $OUT/$PRODUCT ($(stat -c %s "$OUT/$PRODUCT" 2>/dev/null || echo -) bytes)  queued ${QW}s  sync $(el "$T0" "$T1")s  build $(el "$T1" "$T2")s  fetch $(el "$T2" "$T3")s"
