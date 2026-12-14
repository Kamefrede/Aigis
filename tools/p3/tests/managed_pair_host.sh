#!/bin/bash
# Host test of the managed save pair (order 1 lane C1a; docs/p3/MANAGED-SAVES.md): tools/p3/tests/managed_pair_test.c on the four
# desktop targets (x64 = l64, lx = i386, w64 and w32 under Wine) in the p4pc-ci image, from the repository root:
#   podman run --rm -v "$PWD":/s -w /s localhost/p4pc-ci bash tools/p3/tests/managed_pair_host.sh [x64 lx w64 w32]
#   MANAGED_PAIR_BLESS=1 ...   rewrite tools/p3/tests/managed_pair/golden.txt from the first target (review the diff)
# The work folder is on tmpfs when /dev/shm exists (the crash matrix flushes thousands of times). Exit 0 = every target ok and its
# transcript byte-identical to the golden file. Android (arm64): tools/p3/tests/managed_pair_android.sh.
set -u
TARGETS=${*:-x64 lx w64 w32}
out=${TMPDIR:-/tmp}/managed_pair_host.$$
mkdir -p "$out"
rc=0
G=tools/p3/tests/managed_pair/golden.txt
SRC="tools/p3/tests/managed_pair_test.c src/platform/memcard/managed_pair.c src/platform/memcard/managed_pair_fs.c
     src/platform/memcard/save_image.c src/platform/mod/modwire.c src/platform/mod/modcodec.c src/platform/content_digest.c"
# CONTROL_REV (a commit, default: none): the base whose ps2_memcard.c is the control of the ordinary-card and compiled-out checks
CONTROL=""
if [ -n "${CONTROL_REV:-}" ]; then
  CONTROL="$out/ps2_memcard_control.c"
  git show "$CONTROL_REV:src/platform/memcard/ps2_memcard.c" > "$CONTROL" || { echo "CONTROL_REV $CONTROL_REV: no ps2_memcard.c"; exit 2; }
fi
WORK=/tmp
[ -d /dev/shm ] && [ -w /dev/shm ] && WORK=/dev/shm
first=""
for tg in $TARGETS; do
  case $tg in
    x64) CC=clang; FL="-fPIC"; OS=src/platform/os/os_posix.c; LIBS="-lSDL3 -lm -lpthread"; RUN=""; EXE=bin ;;
    lx)  CC="clang --target=i386-linux-gnu -m32"; FL="-fno-pic -no-pie"; OS=src/platform/os/os_posix.c; LIBS="-lm -lpthread"; RUN=""; EXE=bin ;;
    w64) CC=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang; FL="-mno-ms-bitfields -I/opt/p4win64/include"; OS=src/platform/os/os_win32.c; LIBS="-L/opt/p4win64/lib -lSDL3"; RUN=wine; EXE=exe ;;
    w32) CC=/opt/llvm-mingw/bin/i686-w64-mingw32-clang; FL="-mno-ms-bitfields -I/opt/p4win32/include"; OS=src/platform/os/os_win32.c; LIBS="-L/opt/p4win32/lib -lSDL3"; RUN=wine; EXE=exe ;;
    *) echo "unknown target $tg"; rc=2; continue ;;
  esac
  d="$out/$tg"; mkdir -p "$d"
  if [ "$RUN" = wine ]; then
    cp /opt/p4win${tg#w}/bin/*.dll "$d"/ 2>/dev/null
    export WINEPREFIX=/tmp/wp-mpt-$tg WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml=" LANG=C.UTF-8
    [ -d "$WINEPREFIX" ] || timeout -s KILL 300 wineboot --init < /dev/null > /dev/null 2>&1
  fi
  bin="$d/managed_pair_test.$EXE"
  # the platform layer is compiled as it is (its own warnings are not this test's); the pair, its FS and the test with -Werror
  if ! $CC -std=gnu11 -O1 -g1 -D_FILE_OFFSET_BITS=64 $FL -Iinclude -Isrc -c -o "$d/os.o" $OS 2> "$d/cc.log" ||
     ! $CC -std=gnu11 -O1 -g1 -Wall -Wextra -Werror -D_FILE_OFFSET_BITS=64 $FL -Iinclude -Isrc -Isrc/platform/mod -Isrc/platform/memcard \
       -o "$bin" $SRC "$d/os.o" $LIBS 2>> "$d/cc.log"; then
    echo "managed_pair_test[$tg]: compile failed"; grep -v "^$" "$d/cc.log" | grep -i "error\|managed_pair" | head -30; rc=1; continue
  fi
  w="$WORK/mpt-$tg-$$"
  if [ "$RUN" = wine ]; then wpath="Z:${w//\//\\}"; else wpath="$w"; fi
  t0=$(date +%s)
  (cd "$d" && timeout -s KILL 3000 $RUN "./managed_pair_test.$EXE" "$wpath") 2>&1 | tr -d '\r' > "$d/out.txt"; x=${PIPESTATUS[0]}
  t1=$(date +%s)
  echo "managed_pair_test[$tg]: rc=$x ($((t1 - t0)) s): $(tail -1 "$d/out.txt")"
  grep '^FAIL' "$d/out.txt" | head -30
  [ "$x" = 0 ] || rc=1
  grep -v '^FAIL\|^managed_pair_test:' "$d/out.txt" > "$d/transcript.txt"
  if [ -n "${MANAGED_PAIR_BLESS:-}" ] && [ -z "$first" ]; then mkdir -p "$(dirname $G)"; cp "$d/transcript.txt" "$G"; fi
  if cmp -s "$d/transcript.txt" "$G"; then echo "  [$tg] transcript: identical to the golden file ($(wc -l < "$G") lines)"
  else echo "  [$tg] transcript: DIFFERS"; diff "$G" "$d/transcript.txt" | head -20; rc=1; fi
  # the device driven like h_memcard.c (managed_route_test.c): control / off / on builds of ps2_memcard.c
  MC="src/platform/memcard/save_transaction.c src/platform/memcard/mod_save_custody.c src/platform/memcard/mod_save_format.c
      src/platform/memcard/mod_save_hash.c src/platform/memcard/save_image.c src/platform/mod/modwire.c src/platform/mod/modcodec.c
      src/platform/content_digest.c"
  MCF="-std=gnu11 -O1 -g1 -D_FILE_OFFSET_BITS=64 $FL -Iinclude -Isrc -Isrc/platform/mod -Isrc/platform/memcard"
  ok_rt=1
  for v in off on control; do
    case $v in
      off) S=src/platform/memcard/ps2_memcard.c; D="" ; X="" ;;
      on)  S=src/platform/memcard/ps2_memcard.c; D="-DP3_MODSAVE_INTERNAL=1"; X="src/platform/memcard/managed_pair.c src/platform/memcard/managed_pair_fs.c src/platform/memcard/managed_route.c" ;;
      control) [ -n "$CONTROL" ] || continue; S="$CONTROL"; D=""; X="" ;;
    esac
    if ! $CC $MCF $D -o "$d/mrt-$v.$EXE" tools/p3/tests/managed_route_test.c "$S" $MC $X "$d/os.o" $LIBS 2>> "$d/cc-rt.log"; then
      echo "  [$tg] managed_route_test ($v): compile failed"; grep -i "error" "$d/cc-rt.log" | head -10; ok_rt=0; rc=1
    fi
  done
  if [ $ok_rt = 1 ]; then
    rt() { local tag=$1; shift; local wd="$w/rt-$tag"; mkdir -p "$wd"; if [ "$RUN" = wine ]; then wp="Z:${wd//\//\\}"; else wp="$wd"; fi
           (cd "$d" && env "$@" timeout -s KILL 600 $RUN "./mrt-$tag" ordinary "$wp" 2>/dev/null) | tr -d '\r' > "$d/rt-$tag.txt"; }
    rt off.$EXE; rt on.$EXE
    for e in "P4PC_MODS_PROFILE=player" "P4PC_MODS_MANAGED_SAVE=proof" "P4PC_MODS_PROFILE=" "P4PC_MODS_PROFILE=proof MRT_GATE_OFF=1"; do
      tag=on.$EXE; wd="$w/rt-env"; rm -rf "$wd"; mkdir -p "$wd"; if [ "$RUN" = wine ]; then wp="Z:${wd//\//\\}"; else wp="$wd"; fi
      (cd "$d" && env $e timeout -s KILL 600 $RUN "./mrt-$tag" ordinary "$wp" 2>/dev/null) | tr -d '\r' > "$d/rt-on-$(echo "$e" | tr -c 'A-Za-z0-9' _).txt"
    done
    [ -n "$CONTROL" ] && rt control.$EXE
    base=$(head -1 "$d/rt-off.$EXE.txt")
    for f in "$d"/rt-*.txt; do
      [ "$(head -1 "$f")" = "$base" ] && tail -1 "$f" | grep -q ': ok ' || { echo "  [$tg] ordinary card differs or failed: $(basename "$f"): $(cat "$f" | tr '\n' ' ')"; rc=1; }
    done
    echo "  [$tg] ordinary card: $(ls "$d"/rt-*.txt | wc -l) runs (off, on with no plan / player / a lone managed selector / an empty profile / proof without an armed plan$([ -n "$CONTROL" ] && echo ', control')) all: $base"
    wd="$w/rt-managed"; mkdir -p "$wd"; if [ "$RUN" = wine ]; then wp="Z:${wd//\//\\}"; else wp="$wd"; fi
    o=$(cd "$d" && P4PC_MODS_PROFILE=proof timeout -s KILL 600 $RUN "./mrt-on.$EXE" managed "$wp" 2>&1 | tr -d '\r'); x=$?
    echo "$o" | grep '^FAIL' | head -10
    echo "  [$tg] managed route: $(echo "$o" | tail -1)"
    echo "$o" | tail -1 | grep -q ': ok ' || rc=1
    if [ -n "$CONTROL" ]; then
      # compiled out: the object of this branch's ps2_memcard.c without the flag is the control's, byte for byte
      # (both compiled as ./ps2_memcard.c from their own folder: the object names its source file)
      S0=$PWD; mkdir -p "$d/co-off" "$d/co-control"; cp src/platform/memcard/ps2_memcard.c "$d/co-off/"; cp "$CONTROL" "$d/co-control/ps2_memcard.c"
      for v in off control; do (cd "$d/co-$v" && $CC -std=gnu11 -O2 $FL -I"$S0/include" -I"$S0/src" -I"$S0/src/platform/memcard" -c -o "../pm-$v.o" ps2_memcard.c 2>> ../cc-co.log) || echo "  [$tg] compiled out: the $v object failed to build (cc-co.log)"; done
      if cmp -s "$d/pm-off.o" "$d/pm-control.o"; then echo "  [$tg] compiled out: ps2_memcard.o without P3_MODSAVE_INTERNAL = the control's (identical bytes)"
      else echo "  [$tg] compiled out: ps2_memcard.o DIFFERS from the control's: $(cmp "$d/pm-off.o" "$d/pm-control.o" 2>&1 | head -1)"; tail -5 "$d/cc-co.log"; rc=1; fi
    fi
  fi
  [ -n "$first" ] || first=$tg
  rm -rf "$w"
  unset WINEPREFIX
done
echo "managed_pair_host: $([ $rc = 0 ] && echo PASS || echo FAIL) (targets: $TARGETS)"
exit $rc
