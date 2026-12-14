#!/bin/bash
# Runs ON <build-host> (uploaded and started by rbuild.sh): the build inputs and the p3pc build, in a p4pc-ci container.
# Shared host: only ~/orpheus/ is written, container names start with "orpheus-", everything runs niced, -j2 at most.
# P4_GIT / IZ_GIT (bare repositories on the host, optional) are only read: `git archive` of two pinned commits.
# A host without Izanagi's bare repos (<shared-host>): the inputs come from another home on the host that has the same revision (hardlinked, no extra disk), else they are asked for: with
# NEED_ONLY=1 this script only prints `rbuild-remote: need NAME REV` for what rbuild.sh has to ship from the local PC (exit 0); without it, a missing input is exit 6.
# The disk guard (Izanagi's rule, 12/6: ~/orpheus under 30 GB on every host): no build starts while `du -sx ~/orpheus` is over ORPHEUS_DISK_LIMIT_GB (25): the message, the largest directories, exit 76.
set -euo pipefail
O=$HOME/${ORPHEUS_HOME_DIR:-orpheus}
# a host set up with rsetup.sh --private-store (<shared-host>) keeps its container store under ~/orpheus: every podman call here needs it, as in rrun-remote.sh
[ -f "$HOME/orpheus/storage.conf" ] && export CONTAINERS_STORAGE_CONF=$HOME/orpheus/storage.conf
# --- disk guard (the same text in rrun-slot.sh, rrun-remote.sh, rbuild-probe.sh and rbuild-remote.sh): Izanagi's rule (12/6) is ~/orpheus under 30 GB on every host. Nothing starts while it is over
# ORPHEUS_DISK_LIMIT_GB (default 25: the 5 GB between is what the runs that are already going may still write). du -x: one filesystem, so the container overlay mounts under ~/orpheus are not counted twice;
# --exclude='*/overlay/*/merged' (2026-12-14): the merged mounts of RUNNING podman containers (<graphroot>/overlay/<id>/merged, a second view of the layers already counted in diff/) made <shared-host>'s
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
IMAGE=${ORPHEUS_IMAGE:-localhost/p4pc-ci}
# The Android build (docs/platform/android.md; rbuild.sh --android): the arm64-v8a libmain.so (and the APK) in Izanagi's p4pc-android image (SDK, NDK r27, Gradle, JDK), SDL3 and FFmpeg for the ABI cached
# in ~/orpheus/android-cache (ci/android/build_deps.sh). ANDROID_APK=1 also runs tools/p3/android_apk.sh (Gradle) after the native build.
ANDROID=${ANDROID:-0}
ANDROID_APK=${ANDROID_APK:-0}
[ "$ANDROID" = 1 ] && IMAGE=${ORPHEUS_IMAGE:-localhost/p4pc-android-z1-20261113}
P4_REV=${P4_PIN_REV:-18016afe60c6c73bdc5d0c72177a29c6f25878c6}          # Izanagi's pin of the P4 decomp (BUILDING.md)
IZ_REV=${IZANAGI_REV:-eedf6b8f750dabc7435e74cb846d1788c84c8c37}         # the Izanagi checkout whose tools/config/overrides/include the P4 library uses
P4_GIT=${P4_GIT:-}                                 # optional, read-only: bare repos on the host that hold those commits (else another home's copy, else rbuild.sh ships them)
IZ_GIT=${IZ_GIT:-}
JOBS=${JOBS:-2}
[ "$JOBS" -le 2 ] || JOBS=2
NICE=${NICE:-15}
IONICE=${IONICE:-0}          # 1: the idle I/O class too (a host shared with another project)
BUILD=${BUILD:-build}
mkdir -p "$O/$BUILD" "$O/out"
now() { date +%s.%N; }
T0=$(now)

# the one lock of all orpheus builds on the host (trees of other ORPHEUS_HOME_DIRs share it). rbuild.sh takes it before it syncs the tree and holds it for the whole run
# (ORPHEUS_LOCK_HELD=1); run on its own, this script takes it here, through the FIFO ticket queue (rqueue.sh next to this script: the oldest waiter goes first, the wait is logged with
# position and time; ORPHEUS_QUEUE_WAIT_S (default 14400) is how long it waits before rc 3, 0 = the old try-once; ORPHEUS_LANE names the lane, default: this home).
if [ "${ORPHEUS_LOCK_HELD:-0}" != 1 ]; then
  mkdir -p "$HOME/orpheus"
  if [ -f "$(dirname "${BASH_SOURCE[0]}")/rqueue.sh" ]; then
    . "$(dirname "${BASH_SOURCE[0]}")/rqueue.sh"
    rq_init "$HOME/orpheus/.build.lock" "${ORPHEUS_LANE:-$(basename "$O")}"
    rq_acquire "${ORPHEUS_QUEUE_WAIT_S:-14400}" || { echo "rbuild-remote: another orpheus build is running (lock ~/orpheus/.build.lock): ${RQ_WHY:-}"; exit 3; }
  else   # a copy of this script without its rqueue.sh: the old behaviour
    exec 9>"$HOME/orpheus/.build.lock"
    flock -n 9 || { echo "rbuild-remote: another orpheus build is running (lock ~/orpheus/.build.lock)"; exit 3; }
  fi
fi

NEEDS=()
input() {   # input NAME GITDIR REV: $O/NAME = `git archive REV` of GITDIR (re-extracted only when REV changes), or a hardlinked copy of another home's, else a NEED
  local name=$1 gitdir=$2 rev=$3 d
  [ "$(cat "$O/$name.rev" 2>/dev/null || true)" = "$rev" ] && [ -d "$O/$name" ] && return 0
  if git --git-dir="$gitdir" cat-file -e "$rev^{commit}" 2>/dev/null; then
    echo "rbuild-remote: extracting $name at ${rev:0:8} from $gitdir"
    rm -rf "$O/$name.tmp"; mkdir -p "$O/$name.tmp"
    nice -n "$NICE" git --git-dir="$gitdir" archive "$rev" | tar -x -C "$O/$name.tmp"
    rm -rf "$O/$name"; mv "$O/$name.tmp" "$O/$name"
    echo "$rev" > "$O/$name.rev"
    return 0
  fi
  for d in "$(dirname "$O")"/orpheus-*/; do   # the homes of the other checkouts next to this one
    d=${d%/}
    [ "$d" != "$O" ] && [ "$(cat "$d/$name.rev" 2>/dev/null || true)" = "$rev" ] && [ -d "$d/$name" ] || continue
    echo "rbuild-remote: $name at ${rev:0:8}: hardlinked copy of $d/$name"
    rm -rf "$O/$name.tmp"; mkdir -p "$O"
    cp -al "$d/$name" "$O/$name.tmp" || { rm -rf "$O/$name.tmp"; continue; }
    rm -rf "$O/$name"; mv "$O/$name.tmp" "$O/$name"
    echo "$rev" > "$O/$name.rev"
    return 0
  done
  NEEDS+=("$name $rev")
}
input p4pin "$P4_GIT" "$P4_REV"
input izroot "$IZ_GIT" "$IZ_REV"
if [ ${#NEEDS[@]} -gt 0 ]; then
  for n in "${NEEDS[@]}"; do echo "rbuild-remote: need $n (no $P4_GIT / $IZ_GIT with it, no other home that has it): rbuild.sh ships it from the local PC"; done
  [ "${NEED_ONLY:-0}" = 1 ] && exit 0
  exit 6
fi
[ "${NEED_ONLY:-0}" = 1 ] && { echo "rbuild-remote: inputs present"; exit 0; }
T1=$(now)
dg_check || exit 76

[ -f "$O/src/CMakeLists.txt" ] || { echo "rbuild-remote: no source in $O/src (run rbuild.sh, not this file)"; exit 5; }
RETAIL=()
[ -f "$O/SLUS_216.21" ] && RETAIL=(-DP4_RETAIL=/orpheus/SLUS_216.21)   # optional: checks config/retail_fnptr_words.txt against the retail ELF
[ "${CLEAN:-0}" = 1 ] && rm -rf "$O/$BUILD" && mkdir -p "$O/$BUILD"
RWC=()
[ -d "$O/izrwc/src/rwclean" ] && RWC=(-DP3_RWCLEAN_IZANAGI=/orpheus/izrwc)   # the Izanagi rwclean pin (shipped by rbuild.sh)

# --- the compiler cache (docs/p3/REMOTE.md "Compiler cache"): ONE per host, ~/orpheus/ccache (inside Izanagi's 30 GB rule), mounted at /ccache whatever home builds; RBUILD_NOCACHE=1 builds without it.
#   /ccache/cc   ccache: every C compile (the CMake targets through CMAKE_C_COMPILER_LAUNCHER; the decomp mirror and the rewritten x64 units through tools/ee_float_cc.py, whose whole compile is one entry: P3W_CCACHE)
#   /ccache/gen  the generated-output cache of tools/build_cache.py (Izanagi's CI facility: the clang AST / layout / ABI / rewrite / printf passes of the x64 build and the printf pass of the i386 mirror)
# What makes a second home hit the first one's entries: every compile sees the same paths. The source tree, the P4 inputs and the build directory are /orpheus/src, /orpheus/p4pin, ... in every container, and the
# build directory of this run is mounted at /orpheus/build whatever its name on the host (a directory configured under another name is emptied once). The toolchain is the image (compiler_check = its ID, not
# the compilers' mtimes); __DATE__ is fixed (SOURCE_DATE_EPOCH=0: the RenderWare headers print it, so a build is the same bytes on any day, with the cache or without).
CC_ROOT=$HOME/orpheus/ccache
CC_ON=1; [ "${RBUILD_NOCACHE:-0}" = 1 ] && CC_ON=0
CC_GB=${ORPHEUS_CCACHE_GB:-1}                 # ccache's max_size (LRU): the objects are small (a full build adds 20-30 MB compressed)
GEN_MB=${ORPHEUS_CCACHE_GEN_MB:-3500}         # the generated-output cache is trimmed to this after a build (oldest entries first; 0 = not used); the two together stay under 5 GB
IMAGE_ID=$(podman image inspect "$IMAGE" --format '{{.Id}}')
cc_mb() { du -sxm "$CC_ROOT${1:+/$1}" 2> /dev/null | awk '{ n = $1 } END { print n + 0 }'; }
GEN_ON=1; { [ $CC_ON = 0 ] || [ "$GEN_MB" = 0 ] || [ "${RBUILD_NOGEN:-0}" = 1 ]; } && GEN_ON=0
# only the 64-bit builds (win64, Linux x86-64, Android) use it: their rewrite / ABI passes run on every build, whatever ccache says; in the i386 and win32 builds ccache hits skip the passes that use it (and its entries are 730 MB per build)
case "${CMAKE_ARGS:-}" in *toolchain-win64*|*P3_LINUX64=ON*) ;; *) [ "$ANDROID" = 1 ] || GEN_ON=0 ;; esac
[ $CC_ON = 1 ] && mkdir -p "$CC_ROOT/cc"
[ $GEN_ON = 1 ] && mkdir -p "$CC_ROOT/gen"

# What runs in the container (cwd /orpheus/build): configure when needed, ninja, then the cache's statistics.
read -r -d '' BUILD_SCRIPT <<'EOS' || true
set -e
cd /orpheus/build
export SOURCE_DATE_EPOCH=0
LAUNCH=
if [ "$CC_ON" = 1 ]; then
  export CCACHE_DIR=/ccache/cc CCACHE_MAXSIZE=${CC_GB}G CCACHE_COMPILERCHECK="string:$IMAGE_ID"   # no base_dir: with it ccache hands the compiler relative paths and the objects (debug info) differ from an uncached build's
  export P3W_CCACHE=$(command -v ccache) P4PC_BUILD_TRACE_DIR=/tmp/p4pc-trace
  if [ "$GEN_ON" = 1 ]; then export P4PC_BUILD_CACHE_DIR=/ccache/gen P4PC_BUILD_TOOLCHAIN_ID="sha256:$IMAGE_ID"; fi
  case "$CMAKE_ARGS" in *toolchain-win64*) export P4PC_BUILD_PROFILE=orpheus-rbuild-w64 ;;  *toolchain-win32*) export P4PC_BUILD_PROFILE=orpheus-rbuild-w32 ;; *P3_LINUX64=ON*) export P4PC_BUILD_PROFILE=orpheus-rbuild-l64 ;; *) export P4PC_BUILD_PROFILE=orpheus-rbuild-lx ;; esac
  [ "$ANDROID" = 1 ] && export P4PC_BUILD_PROFILE=orpheus-rbuild-android
  mkdir -p "$P4PC_BUILD_TRACE_DIR"
  LAUNCH=ccache
  ccache --zero-stats > /dev/null
fi
# a build directory configured under another path (this script used to mount it at /orpheus/$BUILD) is emptied once: its paths would differ from every other build's
if [ -f CMakeCache.txt ]; then
  d=$(sed -n 's/^CMAKE_CACHEFILE_DIR:INTERNAL=//p' CMakeCache.txt | head -1)
  if [ "$d" != /orpheus/build ]; then
    echo "rbuild-remote: this build directory was configured as $d: starting it over as /orpheus/build (the one path every build compiles under, for the compiler cache)"
    find . -mindepth 1 -delete
  fi
fi
have=$(sed -n 's/^CMAKE_C_COMPILER_LAUNCHER:[A-Z]*=//p' CMakeCache.txt 2> /dev/null | head -1 || true)
if [ "$ANDROID" = 1 ]; then
  # SDL3 and FFmpeg for the ABI (a no-op when /android-cache/<deps>/arm64-v8a has them), and the NDK's toolchain file instead of a compiler. <deps> is named after the pinned versions
  # (`build_deps.sh --name`, e.g. deps-sdl3.4.22-ffmpeg7.1.6): checkouts that pin other versions share the host's cache without rebuilding each other's libraries (tools/p3/android_apk.sh packs the same one)
  export P4PC_DL_CACHE=/android-cache/dl
  ADEPS=/android-cache/$(sh /orpheus/src/ci/android/build_deps.sh --name)
  echo "rbuild-remote: android libraries $ADEPS"
  sh /orpheus/src/ci/android/build_deps.sh "$ADEPS" arm64-v8a > /orpheus/build/deps-arm64-v8a.log 2>&1 || { tail -n 40 /orpheus/build/deps-arm64-v8a.log; exit 1; }
  CMAKE_COMPILER="-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static -DP4_ANDROID_PREFIX=$ADEPS"
else
  CMAKE_COMPILER="-DCMAKE_C_COMPILER=clang"
fi
# (an Android build directory configured against another library directory, i.e. other pinned versions, is configured from scratch: find_library keeps the paths it found in the cache)
stale=0
if [ "$ANDROID" = 1 ] && [ -f CMakeCache.txt ] && [ "$(sed -n 's/^P4_ANDROID_PREFIX:[A-Z]*=//p' CMakeCache.txt | head -1)" != "$ADEPS" ]; then
  echo "rbuild-remote: this build directory was configured against other Android libraries: configuring it again"; rm -f CMakeCache.txt; stale=1
fi
if [ ! -f CMakeCache.txt ] || [ ! -f build.ninja ] || [ -n "$CMAKE_ARGS" ] || [ "$have" != "$LAUNCH" ] || [ $stale = 1 ]; then
  cmake -S /orpheus/src -B /orpheus/build -G Ninja $CMAKE_COMPILER -DP3_P4RW_DECOMP=/orpheus/p4pin -DP3_P4RW_IZANAGI=/orpheus/izroot $EXTRA_CMAKE \
    "-DCMAKE_C_COMPILER_LAUNCHER=$LAUNCH" "-DCMAKE_CXX_COMPILER_LAUNCHER=$LAUNCH" $CMAKE_ARGS
fi
echo "rbuild-remote: configured $(date +%s.%N)"
rc=0
KEEPARG=; [ "${NINJA_KEEP:-0}" = 1 ] && KEEPARG="-k 0"
ninja -C /orpheus/build -j"$JOBS" $KEEPARG ${NINJA_TARGET:-p3pc} || rc=$?
if [ "$ANDROID" = 1 ] && [ "$ANDROID_APK" = 1 ] && [ $rc = 0 ]; then
  sh /orpheus/src/tools/p3/android_apk.sh /orpheus/src /orpheus/build /android-cache /orpheus/out-apk || rc=$?
fi
if [ "$CC_ON" = 1 ]; then
  ccache --print-stats | awk -F'\t' '
    NF == 2 { d[$1] = $2 }
    END { hit = d["direct_cache_hit"] + d["preprocessed_cache_hit"]; miss = d["cache_miss"]; other = 0
          for (k in d) if (k ~ /^(bad_|could_not|unsupported_|compile_failed|called_for_|preprocessor_error|multiple_source|no_input|output_to_stdout|autoconf|compiler_)/ || k == "disabled" || k == "internal_error") other += d[k]
          printf "rbuild-remote: ccache: %d hits (%d direct, %d preprocessed), %d misses, %d not cacheable", hit, d["direct_cache_hit"], d["preprocessed_cache_hit"], miss, other
          if (hit + miss > 0) printf " (hit rate %.1f%% of %d)", 100 * hit / (hit + miss), hit + miss
          printf "\n" }'
  python3 - <<'PY'
import collections, glob, json
n = collections.Counter()
for f in glob.glob("/tmp/p4pc-trace/*.jsonl"):
    for line in open(f):
        r = json.loads(line)
        c = r.get("details", {}).get("cache")
        if c in ("hit", "miss"):
            n[(r["pass"], c)] += 1
kinds = sorted({k for k, _ in n})
print("rbuild-remote: generated-output cache: " + (", ".join("%s %d hit / %d miss" % (k, n[(k, "hit")], n[(k, "miss")]) for k in kinds) or "no pass used it"))
PY
fi
exit $rc
EOS
EXTRA_CMAKE="${RWC[*]:-} ${RETAIL[*]:-}"
NAME=$(basename "$O")-build
podman rm -f "$NAME" >/dev/null 2>&1 || true     # only a leftover of ours (name prefix orpheus-)
IOPFX=""; [ "$IONICE" = 1 ] && IOPFX="ionice -c3"
MOUNTS=(-v "$O":/orpheus)
[ "$BUILD" = build ] || MOUNTS+=(-v "$O/$BUILD":/orpheus/build)          # the canonical build directory, whatever the host directory is called
[ $CC_ON = 1 ] && MOUNTS+=(-v "$CC_ROOT":/ccache)
if [ "$ANDROID" = 1 ]; then
  # ORPHEUS_ANDROID_CACHE: another cache than the host's shared one, e.g. to try a changed ci/android/build_deps.sh recipe without rebuilding the libraries every other checkout links
  AC=${ORPHEUS_ANDROID_CACHE:-$HOME/orpheus/android-cache}
  mkdir -p "$AC" "$O/out-apk"
  MOUNTS+=(-v "$AC":/android-cache)
fi
echo "rbuild-remote: image $IMAGE $(echo "$IMAGE_ID" | cut -c1-12), -j$JOBS, nice $NICE, compiler cache $([ $CC_ON = 1 ] && echo "on ($CC_ROOT, $(cc_mb) MB now)" || echo off)"
set +e
nice -n "$NICE" podman run --rm --name "$NAME" --security-opt label=disable --cpus="$JOBS" \
  "${MOUNTS[@]}" -w /orpheus/build -e JOBS="$JOBS" -e NICE="$NICE" -e BUILD="$BUILD" -e CMAKE_ARGS="${CMAKE_ARGS:-}" -e EXTRA_CMAKE="$EXTRA_CMAKE" -e CC_ON=$CC_ON -e CC_GB="$CC_GB" -e GEN_ON=$GEN_ON -e IMAGE_ID="$IMAGE_ID" -e ANDROID="$ANDROID" -e ORPHEUS_VERSION_NAME="${ORPHEUS_VERSION_NAME:-}" -e ORPHEUS_VERSION_CODE="${ORPHEUS_VERSION_CODE:-}" -e NINJA_TARGET="${NINJA_TARGET:-p3pc}" -e NINJA_KEEP="${NINJA_KEEP:-0}" -e ANDROID_APK="$ANDROID_APK" -e APK_VARIANT="${APK_VARIANT:-debug}" \
  "$IMAGE" $IOPFX nice -n "$NICE" bash -c "$BUILD_SCRIPT" </dev/null
RC=$?
set -e
T2=$(now)
if [ $CC_ON = 1 ]; then   # the generated-output cache has no size limit of its own: the oldest entries (by last use) go first (awk, not head: under pipefail a closed pipe would end this script with 141)
  while [ $GEN_ON = 1 ] && [ "$(cc_mb gen)" -gt "$GEN_MB" ]; do
    old=$(find "$CC_ROOT/gen/entries" -mindepth 2 -maxdepth 2 -type d -printf '%A@ %p\n' 2> /dev/null | sort -n | awk 'NR <= 200 { sub(/^[^ ]* /, ""); print }' || true)
    [ -n "$old" ] || break
    printf '%s\n' "$old" | while IFS= read -r e; do rm -rf "$e"; done
  done
  echo "rbuild-remote: compiler cache now $(cc_mb) MB ($(cc_mb cc) MB ccache, $(cc_mb gen) MB generated outputs; limits ${CC_GB} GB and $([ $GEN_ON = 1 ] && echo "${GEN_MB} MB" || echo "off"))"
fi
if [ $RC -ne 0 ]; then echo "rbuild-remote: BUILD FAILED rc=$RC"; exit $RC; fi
cd "$O/$BUILD"
echo "${ORPHEUS_SRC_INFO:-unknown source}; built $(date -u +%FT%TZ); image $(podman image inspect "$IMAGE" --format '{{.Id}}' | cut -c1-12)" > p3pc.info
EXE=p3pc; [ -f p3pc.exe ] && EXE=p3pc.exe   # a Windows cross build (toolchain-win64.cmake / toolchain-win32.cmake) makes p3pc.exe
[ "$ANDROID" = 1 ] && EXE=libmain.so        # the Android build makes the shared library SDL's activity loads
echo "rbuild-remote: $EXE $(stat -c %s $EXE) bytes sha256 $(sha256sum $EXE | cut -c1-64)"
awk -v a="$T0" -v b="$T1" -v c="$T2" 'BEGIN { printf "rbuild-remote: timings inputs %.1fs build %.1fs\n", b - a, c - b }'
echo "rbuild-remote: disk: ~/orpheus $(dg_gb "$(dg_mb)") GB, this home ($(basename "$O")) $(dg_gb "$(du -sxm "$O" 2> /dev/null | awk '{ n = $1 } END { print n + 0 }')") GB (the rule: ~/orpheus under 30 GB; no run or build starts over ${ORPHEUS_DISK_LIMIT_GB:-25})"
