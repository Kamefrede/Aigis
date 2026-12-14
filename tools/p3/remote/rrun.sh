#!/bin/bash
# rrun.sh [-t SECS] [-n TAG] [--build NAME] [--win64|--win32] [--bin FILE] [--pictures|--no-pictures] [--host HOST] [--wayland] [--software] [--save] [--save-in T] [--save-out] [--gdb FILE] [--no-wav|--keep-wav] [--cap-gb N] [--keep] [-e VAR=VAL]...
# One command: copy this checkout's binary (<remote>/out/<home>/p3pc, from rbuild.sh run in the same checkout: rkey.sh) to a run host, run it there in the p4pc-ci container, fetch the log and the screenshots.
# WHERE IT RUNS (docs/p3/REMOTE.md "Run hosts"): a run that needs pictures goes to <picture-host> (the Radeon iGPU, at most 2 runs at once, shared with Izanagi); every other run goes to
#   <shared-host>, else <build-host> (Mesa llvmpipe, no GPU: the game's behaviour is the same, the pictures are drawn by the CPU), and waits when both are busy.
#   A run needs pictures when: --pictures or --wayland; P4PC_CAPTURE_FRAMES / P4PC_CAPTURE_STATE / P4PC_CAPTURE_REF / P4PC_CAPTURE_RGB / P4PC_DRAW_* / P4PC_GS_LOG is set (exported or -e);
#   or the input script (P4PC_INPUT_SCRIPT) has a `shot` step. --no-pictures says the contrary (a `shot` or a capture then comes from llvmpipe, drawn on a no-GPU host).
#   ORPHEUS_RUN_HOST=HOST (or --host HOST) runs there and nowhere else, waiting for a slot. ORPHEUS_RUN_HOSTS="<shared-host> <build-host>" is the order of the no-picture hosts, ORPHEUS_PICTURE_HOST the picture host.
#   A host that does not answer, or has no disc image / container image (<shared-host> is a trial host), is skipped; when none of the no-picture hosts is usable the run goes to <picture-host> (a message says so).
#   A host with a limit is never over it and never started beside another project's job (ORPHEUS_BUSY_PGREP / ORPHEUS_BUSY_LOCKS): the run waits (a message every minute) or takes the next host.
#   -t SECS      wall-clock limit (default 90; the process is killed then: exit code 137 is the normal end of a timed run)
#   -n TAG       name of the run (default: a timestamp); files land in <shots>/remote-<TAG>*. The tag names the run directory on the host: another checkout's run
#                of the same tag less than 2 hours old is refused (pick another tag)
#   --build NAME the binary of `rbuild.sh --build NAME` (out/<home>/p3pc-NAME)
#   --win64      run a Windows x86_64 p3pc.exe (default out/<home>/p3pc-x64.exe: `rbuild.sh --build x64 --cmake "-DCMAKE_TOOLCHAIN_FILE=/orpheus/src/cmake/toolchain-win64.cmake -DP4_WIN64_PREFIX=/opt/p4win64 ..."`)
#   --win32      the same for an i686 p3pc.exe (default out/<home>/p3pc-win32.exe). Both run UNDER WINE 10 in the p4pc-ci container on a no-GPU host (<shared-host>, <build-host>; never <picture-host>: pictures are
#                Mesa llvmpipe's through Wine's GLX, desktop OpenGL 3.3 core because Wine's WGL has no ES profile: rrun.sh sets P4PC_GL_API=gl and P4PC_HIDDEN_WINDOW=1). See docs/p3/REMOTE.md "Windows exes under Wine".
#   --bin FILE   run this binary (an ELF, or with --win64 / --win32 an exe) instead of the checkout's own
#   --wayland    a visible window on the laptop's desktop session instead of SDL's offscreen driver (default: nothing is shown)
#   --software   Mesa llvmpipe (no GPU) instead of the Radeon, for an A/B comparison (a host without a GPU always uses it)
#   --save       share one memory-card folder between runs (default: a new empty one per run)
#   --save-in T  start from the memory card in the local tar T (a --save-out file: `./mc0/BASLUS-21621Save0/...`): a fixture; the run gets its own copy, T is never written
#   --gdb FILE   run the game under gdb in the container with the commands of FILE (gdb batch script: put `run` first; output in run.out, a gdb python script can write
#                its own files into /orpheus/run/<TAG>/, which are fetched like the captures: any other file of the run directory lands in $SHOTS/remote-<TAG>.<name>)
#   --save-out   fetch the run's memory card (tar) into $ORPHEUS_SAVES/<TAG>.save.tar (default <saves>; the saves are never part of the repo)
#   --no-wav     no audio dump is written or fetched: the game hashes the PCM as it renders it (P4PC_AUDIO_HASH) and remote-<TAG>.audio.sha256 (sha256 of the PCM, name, bytes, samples) comes back
#                (a binary without P4PC_AUDIO_HASH writes the WAV on the host and removes it after hashing). What matrix / prepush / nightly use.
#   --keep-wav   keep and fetch the WHOLE WAV (P4PC_AUDIO_DUMP) however long the route is (tools/p3/audio_cmp.py needs it), still bounded by --cap-gb. The default (neither flag) keeps and fetches a WAV only
#                up to ORPHEUS_AUDIO_KEEP_MB (512): a longer dump is dropped as it grows, only its hash stays (a 76,000-flip route is 45 GB of WAV: Izanagi's 30 GB rule for ~/orpheus on every host)
#   --cap-gb N   the most one run's directory (with its wine prefix) may hold on the host while it runs (default 4, ORPHEUS_RUN_CAP_GB; --cap-mb N in MB): over it the game is killed, the big files are removed, exit 77
#   --draw       keep P4PC_TURBO=1 on a no-GPU host (otherwise a run with no picture use gets P4PC_TURBO=2 there: draws skipped, same behaviour, 10-15 times as fast)
#   --where      only say which host(s) this run would use (no run)
#   --keep       keep the run directory on a shared no-GPU host (it is removed after the fetch there, to leave nothing behind; <picture-host> keeps its 12 newest)
#   -e VAR=VAL   an environment variable for the game (any exported P4PC_* variable of the caller is forwarded as well)
# Disk (docs/p3/REMOTE.md "Disk limits"): no run starts while `du -sx ~/orpheus` on the host is over 25 GB (exit 76: the message names the largest directories; a host that is over is skipped when there is another).
# Set for the game: P4PC_ISO (the disc on the host), P4PC_TRAP_CONTINUE=1, P4PC_DIAG=1 (header and frame-time lines; P4PC_DIAG=0 turns them off),
# P4PC_LOG_FILE, P4PC_SAVE_DIR and P4PC_CAPTURE_PNG (a `shot_%d.png` in the run's directory: the caller's values of these three are ignored).
# Fetched: remote-<TAG>_<frame>.png (the captures), remote-<TAG>.out (stdout and stderr: the p4diag lines, GL renderer, traps), remote-<TAG>.env,
# remote-<TAG>.log (the game's own p4pc.log, if it wrote one), remote-<TAG>.audio.sha256 (audio dumps) and remote-<TAG>.crash.log (only after a crash). The last lines say the host, the TRAP count and the audio hashes.
# Example:  P4PC_AUTOPRESS_FRAMES=1 P4PC_AUTOPRESS="cross@1540:3" P4PC_CAPTURE_FRAMES=1500,1800 rrun.sh -t 120 -n title
# Env: ORPHEUS_BIN (binary, default the one of this checkout: out/<home>/p3pc), ORPHEUS_REPO / ORPHEUS_HOME_DIR / ORPHEUS_REMOTE_OUT (as rbuild.sh), ORPHEUS_RUN_HOST / ORPHEUS_RUN_HOSTS / ORPHEUS_PICTURE_HOST,
#      ORPHEUS_IMAGE (the container image the game runs in, default localhost/p4pc-ci: its SDL3 and FFmpeg are the ones the game loads; a host without it is skipped, no fallback host),
#      ORPHEUS_SHOTS (<shots>), RRUN_SLOTS (fewer concurrent runs than the host's default), RRUN_NICE.
# Slots (flock orpheus/slots/<n>.lock on the host, across all checkouts; rrun-slot.sh): <picture-host> 2, <shared-host> 4, <build-host> 3 (~/orpheus/slots.max on a host can lower it). <shared-host> and <build-host> are shared with Izanagi:
# nice 19, idle I/O class, 2 GB and 2 CPUs per game, and no run starts while another project's job is active there (rrun-slot.sh).
# Details: docs/p3/REMOTE.md in the Orpheus repo.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
. "$HERE/rkey.sh"      # ORPHEUS_REPO, REPO_KEY, HOME_DIR, OUT
HOST=${ORPHEUS_RUN_HOST:-}
BUILDNAME=""
SHOTS=${ORPHEUS_SHOTS:-$ORPHEUS_WORK/orpheus-shots}
SAVES=${ORPHEUS_SAVES:-$ORPHEUS_WORK/orpheus-saves}
WINE=0; BINARG=""
SAVEIN=""; SAVEOUT=0; GDBF=""; PICT=auto; NOWAV=0; KEEPWAV=0; KEEP=0; DRAW=0; WHERE=0
CAPGB=${ORPHEUS_RUN_CAP_GB:-4}; CAPMB=""; AUDIOKEEP=${ORPHEUS_AUDIO_KEEP_MB:-512}
SECS=90; TAG=$(date +%Y%m%d-%H%M%S); DISP=offscreen; GL=auto; SAVE=fresh; XENV=()
while [ $# -gt 0 ]; do
  case $1 in
    -t) SECS=$2; shift ;;
    -n) TAG=$2; shift ;;
    --build) BUILDNAME=$2; shift ;;
    --win64) WINE=64 ;;
    --win32) WINE=32 ;;
    --bin) BINARG=$2; shift ;;
    --wayland) DISP=wayland ;;
    --software) GL=software ;;
    --pictures) PICT=yes ;;
    --no-pictures) PICT=no ;;
    --host) HOST=$2; shift ;;
    --save) SAVE=shared ;;
    --save-in) SAVEIN=$2; shift ;;
    --save-out) SAVEOUT=1 ;;
    --gdb) GDBF=$2; shift ;;
    --no-wav) NOWAV=1 ;;
    --keep-wav) KEEPWAV=1 ;;
    --cap-gb) CAPGB=$2; shift ;;
    --cap-mb) CAPMB=$2; shift ;;
    --keep) KEEP=1 ;;
    --draw) DRAW=1 ;;
    --where) WHERE=1 ;;
    -e) XENV+=("$2"); shift ;;
    -h|--help) sed -n 2,45p "$0"; exit 0 ;;
    *) echo "rrun.sh: unknown argument $1" >&2; exit 2 ;;
  esac
  shift
done
[ $NOWAV = 1 ] && [ $KEEPWAV = 1 ] && { echo "rrun.sh: --no-wav and --keep-wav contradict each other" >&2; exit 2; }
case $CAPGB$CAPMB in ''|*[!0-9]*) echo "rrun.sh: --cap-gb / --cap-mb want a whole number" >&2; exit 2 ;; esac
[ -n "$CAPMB" ] || CAPMB=$((CAPGB * 1024))
AUDIO=short; [ $NOWAV = 1 ] && AUDIO=hash; [ $KEEPWAV = 1 ] && AUDIO=keep
case $TAG in *[!A-Za-z0-9._-]*|""|[._-]*) echo "rrun.sh: the tag must be letters, digits, . _ - and start with a letter or digit" >&2; exit 2 ;; esac
if [ $WINE = 64 ]; then BIN=${BINARG:-${ORPHEUS_BIN:-$OUT/p3pc-x64.exe}}
elif [ $WINE = 32 ]; then BIN=${BINARG:-${ORPHEUS_BIN:-$OUT/p3pc-win32.exe}}
else BIN=${BINARG:-${ORPHEUS_BIN:-$OUT/p3pc${BUILDNAME:+-$BUILDNAME}}}; fi
if [ ! -f "$BIN" ]; then
  echo "rrun.sh: no binary at $BIN (run rbuild.sh in this checkout first; the binaries land in out/<home>/ since the per-checkout host directories, not in out/p3pc)" >&2; exit 2
fi
mkdir -p "$SHOTS"
now() { date +%s.%N; }
el() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", b - a }'; }

# the game's environment: a file of NAME=VALUE lines (podman --env-file: no quoting)
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
ENVF=$TMP/env
{
  echo "P4PC_ISO=/orpheus/iso/p3fes-usa.iso"
  echo "P4PC_TRAP_CONTINUE=1"
  if [ $WINE != 0 ]; then echo "P4PC_GL_API=gl"; echo "P4PC_HIDDEN_WINDOW=1"; fi   # Wine's WGL has no OpenGL ES profile; the window stays hidden on the Xvfb (a later line of the caller's wins)
  echo "P4PC_LOG_FILE=/orpheus/run/$TAG/p4pc.log"
  if [ $SAVE = shared ]; then echo "P4PC_SAVE_DIR=/orpheus/save"; else echo "P4PC_SAVE_DIR=/orpheus/run/$TAG/save"; fi
  echo "P4PC_CAPTURE_PNG=/orpheus/run/$TAG/shot_%d.png"
  env | awk -F= '/^P4PC_/ && $1 != "P4PC_ISO" && $1 != "P4PC_LOG_FILE" && $1 != "P4PC_SAVE_DIR" && $1 != "P4PC_CAPTURE_PNG" && $1 != "P4PC_ELF" && $1 != "P4PC_DIAG" { print }'
  echo "P4PC_DIAG=${P4PC_DIAG:-1}"   # p4diag: the header (display, GL renderer) and a perf line per 10 s of frame times
  for kv in ${XENV[@]+"${XENV[@]}"}; do echo "$kv"; done
} > "$ENVF"
cp "$HERE/rrun-remote.sh" "$HERE/rrun-slot.sh" "$HERE/rrun-wine.sh" "$TMP/"
# P4PC_INPUT_SCRIPT=<route file> (state-keyed input, docs/p3/INPUT-SCRIPTS.md): flattened (its `include` lines resolved) and shipped with the run
SHIPFILES=""
if [ -n "${P4PC_INPUT_SCRIPT:-}" ] && [ -f "$P4PC_INPUT_SCRIPT" ]; then
  FLATTEN=; for d in "$(dirname "$P4PC_INPUT_SCRIPT")" "$(dirname "$P4PC_INPUT_SCRIPT")/.." "$HERE/../routes" "$ORPHEUS_REPO/tools/p3/routes"; do [ -f "$d/flatten.py" ] && { FLATTEN=$d/flatten.py; break; }; done
  python "$FLATTEN" "$P4PC_INPUT_SCRIPT" "$TMP/input.script" || { echo "rrun.sh: cannot flatten $P4PC_INPUT_SCRIPT" >&2; exit 2; }
  sed -i "s#^P4PC_INPUT_SCRIPT=.*#P4PC_INPUT_SCRIPT=/orpheus/run/$TAG/input.script#" "$ENVF"
  SHIPFILES="input.script"
fi
# the proof profile is the harness's (src/platform/mod/modgate.h): its private capability, written for THIS run's scratch card only and shipped
# beside it (a release never has one; the game consumes it at the start, so nothing it starts inherits it)
# (P4PC_MODS_PROOF_WITHHOLD=1: the harness's NEGATIVE test of an inherited proof profile: no capability is written, the game must refuse proof)
if [ "$(sed -n 's/^P4PC_MODS_PROFILE=//p' "$ENVF" | tail -1)" = proof ] && [ "$(sed -n 's/^P4PC_MODS_PROOF_WITHHOLD=//p' "$ENVF" | tail -1)" != 1 ]; then
  PROOFSAVE=$(sed -n 's/^P4PC_SAVE_DIR=//p' "$ENVF" | tail -1)
  printf 'orpheus-proof-capability 1\nsave %s\n' "$PROOFSAVE" > "$TMP/proof.cap"
  echo "P4PC_MODS_PROOF=/orpheus/run/$TAG/proof.cap" >> "$ENVF"
  SHIPFILES="$SHIPFILES proof.cap"
fi
if [ -n "$GDBF" ]; then [ -f "$GDBF" ] || { echo "rrun.sh: no gdb script $GDBF" >&2; exit 2; }; cp "$GDBF" "$TMP/gdb.cmd"; fi

# --- which host --------------------------------------------------------------------------------------------------------------------------------------------------
# what the host is: slots (concurrent Orpheus runs across all checkouts), the limits of a shared host (nice, idle I/O, memory and CPUs per game), whether the run directory is removed after the fetch
host_cfg() {
  H_SLOTS=2; H_NICE=15; H_IONICE=0; H_MEM=0; H_CPUS=0; H_CLEAN=0; H_GATE=1; H_NODRAW=0
  # a site's own table (hosts.sh: orpheus_host_cfg HOST run sets H_SLOTS, H_NICE, H_IONICE, H_MEM, H_CPUS, H_CLEAN, H_GATE, H_NODRAW), e.g. a host shared with another project: more slots, idle priorities, a memory cap, clean-up after the fetch
  if declare -F orpheus_host_cfg > /dev/null; then orpheus_host_cfg "$1" run; fi
  [ -n "${RRUN_SLOTS:-}" ] && [ "$RRUN_SLOTS" -ge 1 ] 2>/dev/null && H_SLOTS=$RRUN_SLOTS
  [ -n "${RRUN_NICE:-}" ] && H_NICE=$RRUN_NICE
  return 0
}
has_picture_use() {   # the run itself asks for pictures: a wayland window, captures, draw diagnostics, a `shot` step
  [ $DISP = wayland ] && return 0
  local v kv
  for v in P4PC_CAPTURE_FRAMES P4PC_CAPTURE_STATE P4PC_CAPTURE_REF P4PC_CAPTURE_RGB P4PC_DRAW_LOG P4PC_DRAW_UPTO P4PC_DRAW_SKIP P4PC_GS_LOG P4PC_GS_SKIP P4PC_GLSTATS; do
    [ -n "${!v:-}" ] && return 0
    for kv in ${XENV[@]+"${XENV[@]}"}; do case $kv in $v=?*) return 0 ;; esac; done
  done
  [ -f "$TMP/input.script" ] && awk '/^[ \t]*shot([ \t]|$)/ { f = 1 } END { exit !f }' "$TMP/input.script" && return 0
  return 1
}
wants_pictures() { [ $PICT = yes ] && return 0; [ $PICT = no ] && return 1; has_picture_use; }
probe_host() { ssh -o BatchMode=yes -o ConnectTimeout=8 "$1" "$(gate_env "$H_GATE") $DGENV bash -s -- probe $H_SLOTS" < "$HERE/rrun-slot.sh" 2> /dev/null | tail -1 || true; }
FIXED=0; HOSTS=(); WHYHOST=""
DGENV=""; [ -n "${ORPHEUS_DISK_LIMIT_GB:-}" ] && DGENV="ORPHEUS_DISK_LIMIT_GB=$ORPHEUS_DISK_LIMIT_GB"   # a lower limit for this run (the host's own is 25 GB)
[ -n "${ORPHEUS_IMAGE:-}" ] && DGENV="$DGENV ORPHEUS_IMAGE='$ORPHEUS_IMAGE'"   # another container image than localhost/p4pc-ci (a host that lacks it is skipped: NOSETUP)
if [ -n "$HOST" ]; then HOSTS=("$HOST"); FIXED=1; WHYHOST="ORPHEUS_RUN_HOST"
elif [ $WINE != 0 ]; then read -ra HOSTS <<< "${ORPHEUS_RUN_HOSTS:-}"; WHYHOST="wine (no GPU)"
elif wants_pictures; then read -ra HOSTS <<< "${ORPHEUS_PICTURE_HOST:-}"; WHYHOST="pictures"
else read -ra HOSTS <<< "${ORPHEUS_RUN_HOSTS:-}"; WHYHOST="no pictures"; fi
FALLBACK=${ORPHEUS_FALLBACK_HOST:-}
[ -n "${ORPHEUS_IMAGE:-}" ] && FALLBACK=   # (another image: only the hosts that have it, no fallback that may not)
[ ${#HOSTS[@]} -gt 0 ] || { echo "rrun.sh: no run host: set ORPHEUS_RUN_HOST, or ORPHEUS_RUN_HOSTS (no pictures, Wine) / ORPHEUS_PICTURE_HOST (pictures); docs/p3/REMOTE.md \"Configuration\"" >&2; exit 2; }
if [ $WHERE = 1 ]; then echo "rrun.sh would run on: ${HOSTS[*]} ($WHYHOST)$([ $FIXED = 0 ] && [ "$WHYHOST" = "no pictures" ] && echo "; ${FALLBACK:-no other host} when none of them is usable")"; exit 0; fi
pick_host() {
  local n=0 h r note down
  while :; do
    note=""; down=1
    for h in "${HOSTS[@]}"; do
      host_cfg "$h"
      r=$(probe_host "$h")
      case $r in
        FREE*) HOST=$h; return 0 ;;
        BUSY*) down=0; note="$note; $h: ${r#BUSY }" ;;
        NOSETUP*) note="$note; $h: not set up (${r#NOSETUP })" ;;
        *) note="$note; $h: no answer" ;;
      esac
    done
    if [ $down = 1 ]; then
      if [ "$WHYHOST" = "no pictures" ] && [ -n "$FALLBACK" ]; then
        echo "rrun.sh: no usable run host of ${HOSTS[*]}${note}: running on $FALLBACK" >&2; HOST=$FALLBACK; return 0
      fi
      echo "rrun.sh: no usable run host of ${HOSTS[*]}${note}" >&2; exit 3
    fi
    [ $((n % 6)) = 0 ] && echo "rrun.sh: waiting for a run host (${HOSTS[*]})${note}" >&2
    n=$((n + 1)); sleep 10
  done
}

T0=$(now)
SHA=$(sha256sum "$BIN" | cut -c1-64); NAME=p3pc-${SHA:0:12}; [ $WINE != 0 ] && NAME=$NAME.exe
set +e
N76=0
while :; do
  if [ $FIXED = 1 ]; then HOST=${HOSTS[0]}; else pick_host; fi
  host_cfg "$HOST"; GLM=$GL
  # a no-GPU host, a run with no picture use: P4PC_TURBO=1 (virtual time, every frame drawn by llvmpipe, ~100-150 flips/s) becomes P4PC_TURBO=2 (draws outside capture windows skipped,
  # ~1,500-2,200 flips/s): the game's behaviour is the same (docs/p3/REMOTE.md "Neutrality"). --draw keeps the caller's value.
  if [ $H_NODRAW = 1 ] && [ $DRAW = 0 ] && ! has_picture_use && awk '/^P4PC_TURBO=1$/ { f = 1 } END { exit !f }' "$ENVF"; then
    sed -i 's/^P4PC_TURBO=1$/P4PC_TURBO=2/' "$ENVF"; echo "rrun.sh: $HOST has no GPU and the run needs no pictures: P4PC_TURBO=1 -> 2 (draws skipped; same game behaviour; --draw keeps 1)"
  fi
  if [ $FIXED = 1 ]; then WAIT=0; else WAIT=120; fi
  # (the run directory is named by the tag: one that another checkout used less than 2 hours ago is not wiped; orpheus/run-owner/<tag> says whose it is)
  REMOTE_HAS=$(ssh -o BatchMode=yes "$HOST" "mkdir -p orpheus/bin orpheus/run orpheus/run-owner && { [ ! -f orpheus/run-owner/$TAG ] || [ \"\$(cat orpheus/run-owner/$TAG)\" = '$REPO_KEY' ] || [ \$(( \$(date +%s) - \$(stat -c %Y orpheus/run-owner/$TAG) )) -gt 7200 ] || { echo BUSY; exit 7; }; } && rm -rf orpheus/run/$TAG && mkdir orpheus/run/$TAG && echo '$REPO_KEY' > orpheus/run-owner/$TAG && { test -x orpheus/bin/$NAME && echo yes || echo no; }")
  case $REMOTE_HAS in *BUSY*) echo "rrun.sh: the run tag '$TAG' is in use by another checkout on $HOST (less than 2 hours old): pick another -n TAG" >&2; exit 2 ;; yes|no) ;; *) echo "rrun.sh: cannot prepare the run directory on $HOST: $REMOTE_HAS" >&2; exit 2 ;; esac
  set -e
  if [ "$REMOTE_HAS" = yes ]; then echo "rrun.sh: $NAME already on $HOST"
  else
    # a part file of this process's own (two runs of one binary that start together used one name: the second one's chmod found the first one's file already renamed), and 14 binaries kept, not 5
    # (a proof matrix has six in play on a host at once: a run that found its binary there must not lose it to another run's trimming)
    scp -q "$BIN" "$HOST:orpheus/bin/$NAME.part.$$" && ssh -o BatchMode=yes "$HOST" "chmod +x orpheus/bin/$NAME.part.$$ && mv -f orpheus/bin/$NAME.part.$$ orpheus/bin/$NAME && ls -t orpheus/bin/p3pc-* | awk '!/\.part/' | tail -n +15 | xargs -r rm -f"
  fi
  tar -c -C "$TMP" env rrun-remote.sh rrun-slot.sh rrun-wine.sh $SHIPFILES $([ -n "$GDBF" ] && echo gdb.cmd) | ssh -o BatchMode=yes "$HOST" "tar -x -C orpheus/run/$TAG"
  if [ -n "$SAVEIN" ]; then
    [ -f "$SAVEIN" ] || { echo "rrun.sh: no save fixture $SAVEIN" >&2; exit 2; }
    ssh -o BatchMode=yes "$HOST" "mkdir -p orpheus/run/$TAG/save && tar -x -C orpheus/run/$TAG/save" < "$SAVEIN"
  fi
  T1=$(now)
  echo "rrun.sh: run host $HOST ($WHYHOST): ${H_SLOTS} slots, nice $H_NICE"
  set +e
  # rrun-slot.sh on the host: the busy gate, then one of the host's slot locks (flock, released when the game exits), then the game
  ssh -o BatchMode=yes "$HOST" "$(gate_env "$H_GATE") NICE=$H_NICE IONICE=$H_IONICE MEM=$H_MEM CPUS=$H_CPUS AUDIO=$AUDIO AUDIO_KEEP_MB=$AUDIOKEEP RUN_CAP_MB=$CAPMB $DGENV bash orpheus/run/$TAG/rrun-slot.sh run $H_SLOTS $WAIT '$TAG' '$SECS' '$NAME' '$DISP' '$GLM'" < /dev/null
  RC=$?
  # 75: the host stayed busy for $WAIT s (a host chosen by the probe lost its slot to another run meanwhile): look again, at all candidates
  # 76: the disk guard (~/orpheus over 25 GB on the host, which the probe did not see yet): the host's own message is above; look again, the probe skips a host that is over
  [ $RC = 76 ] && N76=$((N76 + 1))
  if { [ $RC = 75 ] || { [ $RC = 76 ] && [ $N76 -lt 3 ]; }; } && [ $FIXED = 0 ]; then ssh -o BatchMode=yes "$HOST" "rm -rf orpheus/run/$TAG" || true; [ $RC = 76 ] && sleep 5; continue; fi
  if [ $RC = 76 ]; then ssh -o BatchMode=yes "$HOST" "rm -rf orpheus/run/$TAG orpheus/run-owner/$TAG" || true; echo "rrun.sh: $HOST: the disk guard refused the run (exit 76): ~/orpheus is over the limit; nothing was run (clean up on the host, ORPHEUS_DISK_LIMIT_GB moves the limit)" >&2; exit 76; fi
  break
done
set -e
T2=$(now)

# fetch: captures, log, stdout/stderr, env
rm -f "$SHOTS/remote-${TAG}"_*.png "$SHOTS/remote-$TAG".{out,log,env,crash.log,audio.sha256,disk-cap.txt}   # an earlier run of the same tag
rm -rf "$TMP/get"; mkdir -p "$TMP/get"
WAVX=""; [ $NOWAV = 1 ] && WAVX="--exclude='*.wav' --exclude='*.raw'"
ssh -o BatchMode=yes "$HOST" "cd orpheus/run/$TAG && tar -czf - --exclude=save --exclude=rrun-remote.sh --exclude=rrun-slot.sh --exclude=rrun-wine.sh --exclude=input.script --exclude=rc --exclude=audio.hash $WAVX ." | tar -xzf - -C "$TMP/get"
N=0
for f in "$TMP"/get/shot_*.png; do
  [ -e "$f" ] || continue
  b=$(basename "$f" .png); cp "$f" "$SHOTS/remote-${TAG}_${b#shot_}.png"; N=$((N+1))
done
for f in "$TMP"/get/*; do
  case $(basename "$f") in env|rc|run.out|p4pc.log|p4pc-crash.log|gdb.cmd|shot_*.png) ;; *) [ -f "$f" ] && cp "$f" "$SHOTS/remote-$TAG.$(basename "$f")" ;; esac
done
[ -f "$TMP/get/p4pc.log" ] && cp "$TMP/get/p4pc.log" "$SHOTS/remote-$TAG.log"
[ -f "$TMP/get/run.out" ] && cp "$TMP/get/run.out" "$SHOTS/remote-$TAG.out"
[ -s "$TMP/get/p4pc-crash.log" ] && cp "$TMP/get/p4pc-crash.log" "$SHOTS/remote-$TAG.crash.log"
cp "$TMP/get/env" "$SHOTS/remote-$TAG.env"
if [ $SAVEOUT = 1 ]; then
  mkdir -p "$SAVES"
  if [ $SAVE = shared ]; then SAVEDIR=save; else SAVEDIR=run/$TAG/save; fi
  ssh -o BatchMode=yes "$HOST" "cd orpheus/$SAVEDIR 2>/dev/null && tar -cf - ." > "$SAVES/$TAG.save.tar" || true
  echo "rrun.sh: memory card of the run -> $SAVES/$TAG.save.tar ($(wc -c < "$SAVES/$TAG.save.tar") bytes)"
fi
# a shared no-GPU host keeps nothing of the run (everything came back; the binary stays in ~/orpheus/bin, the 14 newest)
if [ $H_CLEAN = 1 ] && [ $KEEP = 0 ]; then ssh -o BatchMode=yes "$HOST" "rm -rf orpheus/run/$TAG" || true; fi
T3=$(now)

echo "rrun.sh: $N screenshot(s), log and output in $SHOTS/remote-$TAG*"
for f in "$SHOTS/remote-$TAG.log" "$SHOTS/remote-$TAG.out"; do
  [ -f "$f" ] && awk '/^p4gl: (OpenGL|[^ ]* *[0-9.]+ .*Mesa|.*renderer)/ { print "  " substr($0, 1, 220) } /^p4diag: perf/ { last[++n] = $0 } END { for (i = (n > 3 ? n - 2 : 1); i <= n; i++) print "  " substr(last[i], 1, 220) }' "$f"
done
[ $RC = 77 ] && echo "rrun.sh: $HOST: DISK CAP (exit 77): $(head -1 "$SHOTS/remote-$TAG.disk-cap.txt" 2> /dev/null): the game was killed and the run failed (--cap-gb N raises the cap; ~/orpheus must stay under 30 GB)" >&2
[ -s "$SHOTS/remote-$TAG.crash.log" ] && echo "rrun.sh: the game left a crash log: $SHOTS/remote-$TAG.crash.log"
[ -f "$SHOTS/remote-$TAG.out" ] && echo "rrun.sh: $HOST: $(awk '/^p4pc: TRAP / { n++ } END { print n + 0 }' "$SHOTS/remote-$TAG.out") TRAP line(s)"
[ -f "$SHOTS/remote-$TAG.audio.sha256" ] && sed 's/^/  audio: /' "$SHOTS/remote-$TAG.audio.sha256"
echo "rrun.sh: copy $(el "$T0" "$T1")s  run $(el "$T1" "$T2")s  fetch $(el "$T2" "$T3")s"
exit $RC
