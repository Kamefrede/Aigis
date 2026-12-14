#!/bin/bash
# orpheus-mods (docs/p3/MODAPI-TOOL.md): the tool's golden tests, then parity of its planner with the game's (src/platform/mod/modplan.c)
# built for each desktop target: the planner corpus, every plan input the tool's cases lower and a seeded fuzz set must give
# byte-identical explain + canonical plans. Run in the p4pc-ci image from the repository root (outputs under $ORPHEUS_MODS_OUT):
#   podman run --rm -v "$PWD":/s -w /s localhost/p4pc-ci bash tools/p3/tests/orpheus_mods.sh [x64 lx w64 w32]
# Exit 0 = every case ok and no difference on any target. Writes only under $ORPHEUS_MODS_OUT (default $TMPDIR).
set -u
TARGETS=${*:-x64 lx w64 w32}
FUZZ=${ORPHEUS_MODS_FUZZ:-1000}
out=${ORPHEUS_MODS_OUT:-${TMPDIR:-/tmp}/orpheus_mods.$$}   # Wine wants its own TMPDIR: set ORPHEUS_MODS_OUT, not TMPDIR, for a mounted output
mkdir -p "$out"
rc=0
PY=$(command -v python3 || command -v python)
$PY tools/p3/tests/orpheus_mods/run_tests.py --work "$out/tests" || rc=1
# runnable docs: every ```console example of the player pages (FIRST-MOD.md, MODS.md, TEXTURE-REPLACE.md) against a synthetic disc
$PY tools/p3/tests/orpheus_mods/docs_examples.py || rc=1
for tg in $TARGETS; do
  case $tg in
    x64) CC="clang"; RUN=""; EXE=bin ;;
    lx)  CC="clang --target=i386-linux-gnu -m32"; RUN=""; EXE=bin ;;
    w64) CC=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang; RUN=wine; EXE=exe ;;
    w32) CC=/opt/llvm-mingw/bin/i686-w64-mingw32-clang; RUN=wine; EXE=exe ;;
    *) echo "unknown target $tg"; rc=2; continue ;;
  esac
  if [ "$RUN" = wine ]; then
    export WINEPREFIX=/tmp/wp-orpheus-mods-$tg WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml=" LANG=C.UTF-8
    [ -d "$WINEPREFIX" ] || timeout -s KILL 300 wineboot --init < /dev/null > /dev/null 2>&1
  fi
  bin="$out/modplan_test.$tg.$EXE"
  if ! $CC -std=gnu11 -O1 -Iinclude -Isrc/platform/mod -o "$bin" tools/p3/tests/modplan_test.c src/platform/mod/modplan.c src/platform/content_digest.c 2> "$out/cc.$tg.log"; then
    echo "orpheus-mods parity[$tg]: compile failed"; tail -20 "$out/cc.$tg.log"; rc=1; continue
  fi
  r=$($PY tools/p3/tests/orpheus_mods/parity.py --c "$bin" ${RUN:+--run $RUN} --fuzz "$FUZZ" --work "$out/fuzz-$tg" --keep "$out/diff-$tg" 2>&1); x=$?
  echo "orpheus-mods parity[$tg]: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | grep DIFF | head -20; rc=1; }
  unset WINEPREFIX
done
exit $rc
