#!/bin/bash
# Runs ON a run host (uploaded by rrun.sh with its env file, started by rrun-slot.sh once the host's gate and a slot are taken): p3pc inside a p4pc-ci container, with the GPU passed through when
# the host has one. Shared host: only ~/orpheus/ is written, the container is named orpheus-run-<tag>, niced, no network, no host packages.
# usage: rrun-remote.sh TAG SECS BINARY(name in ~/orpheus/bin) DISPLAY(offscreen|wayland) GL(gpu|software|auto: gpu when the host has a render node, else software)
# A BINARY named *.exe (rrun.sh --win64 / --win32) is a Windows exe: it runs under Wine in an Xvfb of its own (rrun-wine.sh, inside the container), always on Mesa llvmpipe; DISPLAY and GL are ignored.
# environment: NICE (default 15), IONICE=1 (idle I/O class, inside the container), MEM (podman --memory, e.g. 2g), CPUS (podman --cpus, e.g. 2; llvmpipe then gets that many threads)
# DISK (Izanagi's rule, 12/6: ~/orpheus under 30 GB on every host; docs/p3/REMOTE.md "Disk limits"):
#   exit 76  the guard: ~/orpheus is over ORPHEUS_DISK_LIMIT_GB (25) before the start (message and the largest directories; nothing was run)
#   exit 77  the game was killed while it ran: its run directory (with its wine prefix) passed RUN_CAP_MB (RUN_CAP_GB * 1024, default 4 GB), or ~/orpheus passed ORPHEUS_DISK_HARD_GB (30); the files over
#            64 MB (a quarter of a small cap) of the run directory are removed (disk-cap.txt lists them) so that rrun.sh does not fetch them
#   AUDIO=hash|short|keep   what becomes of the audio dump the run asks for (P4PC_AUDIO_DUMP): hash = no WAV is written (the port hashes the PCM as it renders it, P4PC_AUDIO_HASH), short (default) = a WAV
#            that passes AUDIO_KEEP_MB (512) MB is removed and only its hash stays, keep = the whole WAV. audio.sha256 gets the hash of the PCM (the bytes after the 44-byte WAV header) either way.
#            A binary without P4PC_AUDIO_HASH writes the WAV (capped as above) and it is hashed and, unless keep, removed after the run.
set -u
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
dg_check || exit 76
TAG=$1; SECS=$2; BIN=$3; DISP=${4:-offscreen}; GL=${5:-gpu}
R=$O/run/$TAG
NICE=${NICE:-15}
IONICE=${IONICE:-0}
MEM=${MEM:-0}
CPUS=${CPUS:-0}
IMAGE=${ORPHEUS_IMAGE:-localhost/p4pc-ci}
AUDIO=${AUDIO:-short}
AUDIO_KEEP_MB=${AUDIO_KEEP_MB:-512}
CAPMB=${RUN_CAP_MB:-$(( ${RUN_CAP_GB:-4} * 1024 ))}
HARDGB=${ORPHEUS_DISK_HARD_GB:-30}
[ -f "$O/bin/$BIN" ] || { echo "rrun-remote: no $O/bin/$BIN"; exit 5; }
WINE=0; case $BIN in *.exe) WINE=1; DISP=xvfb; GL=wine ;; esac
[ -f "$O/iso/p3fes-usa.iso" ] || { echo "rrun-remote: no $O/iso/p3fes-usa.iso"; exit 5; }
if [ "$GL" = auto ]; then if ls /dev/dri/renderD* > /dev/null 2>&1; then GL=gpu; else GL=software; fi; fi
ARGS=()
case $DISP in
  xvfb) ;;   # Wine: the Windows SDL3 picks its own video driver on the Xvfb of rrun-wine.sh
  wayland)   # a visible window on the desktop session of this user
    [ -S "/run/user/$(id -u)/wayland-0" ] || { echo "rrun-remote: no wayland-0 socket"; exit 6; }
    ARGS+=(-v "/run/user/$(id -u)/wayland-0:/run/user/0/wayland-0" -e XDG_RUNTIME_DIR=/run/user/0 -e WAYLAND_DISPLAY=wayland-0 -e SDL_VIDEODRIVER=wayland) ;;
  *)         # SDL's offscreen driver: an EGL context on the render node (Mesa radeonsi), no window anywhere
    ARGS+=(-e SDL_VIDEODRIVER=offscreen) ;;
esac
if [ "$GL" = wine ]; then   # Wine's GLX on the container's Mesa: llvmpipe (the container has no render node)
  if [ "$CPUS" != 0 ] && ! grep -q '^LP_NUM_THREADS=' "$R/env" 2> /dev/null; then ARGS+=(-e "LP_NUM_THREADS=${CPUS%%.*}"); fi
elif [ "$GL" = software ]; then   # Mesa llvmpipe, no render node (a host without a GPU, or an A/B against the GPU)
  ARGS+=(-e LIBGL_ALWAYS_SOFTWARE=1 -e GALLIUM_DRIVER=llvmpipe -e EGL_PLATFORM=surfaceless)
  if [ "$CPUS" != 0 ] && ! grep -q '^LP_NUM_THREADS=' "$R/env" 2> /dev/null; then ARGS+=(-e "LP_NUM_THREADS=${CPUS%%.*}"); fi
else
  ARGS+=(--device /dev/dri)
fi
[ "$MEM" != 0 ] && ARGS+=(--memory "$MEM" --memory-swap "$MEM")
[ "$CPUS" != 0 ] && ARGS+=(--cpus "$CPUS")
# the audio dump: the SHA-256 of the PCM is taken by the game as a stream (P4PC_AUDIO_HASH, binaries since an earlier batch), the WAV is written only when asked for (AUDIO) and not past AUDIO_KEEP_MB
ADUMP=$(sed -n 's/^P4PC_AUDIO_DUMP=//p' "$R/env" | tail -1); ANAME=${ADUMP##*/}; ASUP=0
if [ -n "$ADUMP" ]; then
  if grep -aq P4PC_AUDIO_HASH "$O/bin/$BIN"; then
    ASUP=1; echo "P4PC_AUDIO_HASH=/orpheus/run/$TAG/audio.hash" >> "$R/env"
    case $AUDIO in
      hash) sed -i '/^P4PC_AUDIO_DUMP=/d' "$R/env"; echo "rrun-remote: audio: hash only, no WAV is written" ;;
      short) echo "P4PC_AUDIO_DUMP_MAX_MB=$AUDIO_KEEP_MB" >> "$R/env"; echo "rrun-remote: audio: hash, and the WAV kept up to $AUDIO_KEEP_MB MB" ;;
      *) echo "rrun-remote: audio: hash, and the whole WAV" ;;
    esac
  else
    echo "rrun-remote: audio: $BIN has no P4PC_AUDIO_HASH: the WAV is written whole (run directory cap $CAPMB MB), hashed after the run$([ "$AUDIO" = keep ] || { [ "$AUDIO" = hash ] && echo ' and removed' || echo " and removed when over $AUDIO_KEEP_MB MB"; })"
  fi
fi
cd "$R"
LIM="nice $NICE"; [ "$IONICE" = 1 ] && LIM="$LIM, ionice idle"; [ "$MEM" != 0 ] && LIM="$LIM, memory $MEM"; [ "$CPUS" != 0 ] && LIM="$LIM, cpus $CPUS"
echo "rrun-remote: host $(hostname), image $IMAGE $(podman image inspect "$IMAGE" --format '{{.Id}}' | cut -c1-12), binary $BIN, display $DISP, gl $GL, ${SECS}s limit, $LIM"
T0=$(date +%s.%N)
CMD="/orpheus/bin/$BIN"
if [ $WINE = 1 ]; then   # rrun-wine.sh limits the game itself (SECS counts from the start of the game, not of the prefix); the outer timeout is only a backstop
  [ -f "$R/rrun-wine.sh" ] || { echo "rrun-remote: no $R/rrun-wine.sh"; exit 5; }
  CMD="sh /orpheus/run/$TAG/rrun-wine.sh $TAG $SECS /orpheus/bin/$BIN"; SECS=$((SECS + 300))
fi
if [ -f "$R/gdb.cmd" ]; then
  ARGS+=(--cap-add=SYS_PTRACE --security-opt seccomp=unconfined)
  CMD="gdb -batch -ex 'set pagination off' -ex 'handle SIGUSR1 SIGUSR2 nostop noprint pass' -x /orpheus/run/$TAG/gdb.cmd /orpheus/bin/$BIN"
fi
IOPFX=""; [ "$IONICE" = 1 ] && IOPFX='$(command -v ionice > /dev/null && echo "ionice -c3")'
# the peak resident set of the game (a sample per 2 s): the shared hosts allow Orpheus about 8 GB in all
( peak=0; while sleep 2; do
    if [ $WINE = 1 ]; then pat="p3pc.exe"; else pat="^/orpheus/bin/$BIN"; fi
    r=$(ps -o rss= -p "$(pgrep -f "$pat" | head -1)" 2> /dev/null | tr -d ' ')
    [ -n "$r" ] && [ "$r" -gt "$peak" ] && peak=$r && echo "$peak" > "$R/.rss-peak"
  done ) &
SAMPLER=$!
# the disk watcher (a sample per second): the run directory with its wine prefix may not pass CAPMB, and (a sample per 30 s) ~/orpheus may not pass HARDGB: the game is killed and the run fails (exit 77)
( n=0; while sleep 1; do
    n=$((n + 1)); why=""
    mb=$(du -sxm "$R" "$O/wine/$TAG" 2> /dev/null | awk '{ s += $1 } END { print s + 0 }')
    [ "$mb" -gt "$CAPMB" ] && why="the run directory (with its wine prefix) is $mb MB, over the per-run cap of $CAPMB MB"
    if [ -z "$why" ] && [ $((n % 30)) = 0 ]; then tot=$(dg_mb); [ "$tot" -gt $((HARDGB * 1024)) ] && why="~/orpheus is $(dg_gb "$tot") GB, over the $HARDGB GB limit"; fi
    if [ -n "$why" ]; then echo "$why" > "$R/.diskcap"; podman kill "orpheus-run-$TAG" > /dev/null 2>&1; break; fi
  done ) &
WATCHER=$!
trap 'kill "$SAMPLER" "$WATCHER" 2> /dev/null' EXIT
nice -n "$NICE" podman run --rm --network=none --name "orpheus-run-$TAG" --security-opt label=disable \
  -v "$O":/orpheus --env-file "$R/env" -e HOME=/orpheus/home -e SDL_AUDIODRIVER=dummy -w "/orpheus/run/$TAG" "${ARGS[@]}" "$IMAGE" \
  sh -c "$IOPFX nice -n $NICE timeout -s KILL $SECS $CMD >/orpheus/run/$TAG/run.out 2>&1; echo \$? > /orpheus/run/$TAG/rc" </dev/null
T1=$(date +%s.%N)
kill "$SAMPLER" "$WATCHER" 2> /dev/null; wait "$SAMPLER" "$WATCHER" 2> /dev/null
awk -v a="$T0" -v b="$T1" 'BEGIN { printf "rrun-remote: ran %.1fs\n", b - a }'
echo "rrun-remote: p3pc exit code $(cat "$R/rc" 2>/dev/null || echo ?) (137 = killed at the time limit); peak RSS $(awk '{ printf "%d MB", $1 / 1024 }' "$R/.rss-peak" 2> /dev/null || echo ?)"
rm -f "$R/.rss-peak"
rm -rf "$O/wine/$TAG"   # a wine prefix (1.4 GB) that rrun-wine.sh did not get to remove (the container was killed)
CAPPED=0
if [ -f "$R/.diskcap" ]; then
  CAPPED=1; BIGMB=$((CAPMB / 4)); [ "$BIGMB" -gt 64 ] && BIGMB=64; [ "$BIGMB" -ge 1 ] || BIGMB=1
  { cat "$R/.diskcap"; echo "files over $BIGMB MB removed from the run directory:"; find "$R" -type f -size +${BIGMB}M -printf '  %s bytes  %P\n' -delete; } > "$R/disk-cap.txt" 2> /dev/null
  rm -f "$R/.diskcap"
  echo "rrun-remote: DISK CAP (exit 77): the game was killed: $(head -1 "$R/disk-cap.txt"); the big files were removed (disk-cap.txt)"
fi
# the audio of the run: a hash of the PCM of every dump (the bytes after a WAV's 44-byte header; a raw dump is all PCM), so that a run can be judged by it without the file. From the port's stream hash
# (audio.hash: sha256= bytes= samples= frames= final=, final=0 = a snapshot of a game that was killed) and/or from the file: both are checked against each other when both exist and the game ended by itself.
wavline() {   # wavline FILE: <sha256 of the PCM>  <name>  <PCM bytes> bytes  <samples> samples  pcm
  local f=$1 off=0 sz
  case $f in *.wav) off=44 ;; esac
  sz=$(stat -c %s "$f"); [ "$sz" -ge "$off" ] || off=0
  echo "$(tail -c +$((off + 1)) "$f" | sha256sum | cut -c1-64)  $(basename "$f")  $((sz - off)) bytes  $(( (sz - off) / 2 )) samples  pcm"
}
if [ $CAPPED = 0 ]; then
  SLINE=""
  [ -f "$R/audio.hash" ] && SLINE=$(awk -v n="${ANAME:-audio}" '{ for (i = 1; i <= NF; i++) { split($i, a, "="); v[a[1]] = a[2] } printf "%s  %s  %s bytes  %s samples  pcm%s\n", v["sha256"], n, v["bytes"], v["samples"], v["final"] == 1 ? "" : " partial" }' "$R/audio.hash")
  DONE=""
  if [ -n "$ANAME" ] && [ -f "$R/$ANAME" ]; then
    FLINE=$(wavline "$R/$ANAME"); DONE=$ANAME
    if [ -n "$SLINE" ] && [ "${SLINE%partial}" = "$SLINE" ]; then
      if [ "${SLINE%% *}" != "${FLINE%% *}" ]; then echo "rrun-remote: AUDIO HASH MISMATCH: the game's stream hash ${SLINE%% *} is not the file's ${FLINE%% *} ($ANAME)"
      else echo "rrun-remote: audio $ANAME: the game's stream hash equals the hash of the file's PCM (${FLINE%% *}, $(echo "$FLINE" | awk '{ print $3, $4 }'))"; fi
    fi
    echo "$FLINE" >> "$R/audio.sha256"
    case $AUDIO in
      keep) ;;
      hash) rm -f "$R/$ANAME" ;;
      *) [ "$(stat -c %s "$R/$ANAME")" -gt $((AUDIO_KEEP_MB * 1048576)) ] && { rm -f "$R/$ANAME"; echo "rrun-remote: audio: $ANAME passed $AUDIO_KEEP_MB MB: not kept, its hash is in audio.sha256"; } ;;
    esac
  elif [ -n "$SLINE" ]; then
    echo "$SLINE" >> "$R/audio.sha256"
    [ "$AUDIO" = short ] && [ -n "$ADUMP" ] && [ "$ASUP" = 1 ] && echo "rrun-remote: audio: $ANAME was not kept (it passed $AUDIO_KEEP_MB MB and the game dropped it): its hash is in audio.sha256"
  fi
  for w in "$R"/*.wav "$R"/*.raw; do [ -f "$w" ] && [ "$(basename "$w")" != "$DONE" ] && wavline "$w" >> "$R/audio.sha256"; done
  rm -f "$R/audio.hash"
fi
# keep the 12 newest run directories
ls -dt "$O"/run/*/ 2>/dev/null | tail -n +13 | xargs -r rm -rf
[ $CAPPED = 1 ] && exit 77
exit 0
