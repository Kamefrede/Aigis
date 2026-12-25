#!/bin/bash
# The mods gate and the launch planner, host-only (docs/p3/MODAPI.md "The launch plan"): tools/p3/tests/modplan_test.c over the corpus
# tools/p3/tests/modplan/ (32- and 64-bit: the same plan hashes) and tools/p3/tests/modgate_test.c (every scenario, one process each) with
# the real mods folder layer, VFS and mod API host. Run in the p4pc-ci image from the repository root:
#   podman run --rm -v "$PWD":/s -w /s localhost/p4pc-ci bash tools/p3/tests/modgate.sh [x64|lx|w64 ...]
# Exit 0 = every line ok.
set -u
TARGETS=${*:-x64 lx w64}
out=${TMPDIR:-/tmp}/modgate_test.$$
mkdir -p "$out"
rc=0
CORPUS=$(ls tools/p3/tests/modplan/*.plan)
GATE="src/platform/mod/modgate.c src/platform/files/mods_check.c src/platform/mod/modplan.c src/platform/content_digest.c src/platform/files/mods_folder.c src/platform/files/reloaded.c
      src/platform/files/vfs.c src/platform/files/iso9660.c src/platform/mod/p3mod_host.c src/platform/mod/p3mod_bridge.c src/platform/mod/p3mod_registry.c
      src/platform/mod/p3mod_trace.c src/platform/mod/p3mod_broker.c src/platform/mod/modcaps.c src/platform/mod/modwire.c"
SCENARIOS="off safe safe-env armed drift-open drift-mount drift-tex drift-tex-worker bad-folder bad-rules rules-host-refused boot stale catalogue override-checked frozen
           classify proof-ok dev-saves dev-mods mount-moved mount-fail mount-lost override-refused tex-deep lock-bad selection selection-error receipt boot-nonce vita-folder vita-damaged vita-loose"
# a proof request without the harness, from every kind of start (stage0fix: the profile is the launch's, never the environment's)
ESCALATIONS="noarg mods aemulus reloaded elf unknown audiodriver config othersave ordinary"
for tg in $TARGETS; do
  case $tg in
    x64) CC="clang"; FL="-fPIC"; OS=src/platform/os/os_posix.c; LIBS="-lm -lpthread"; RUN=""; EXE=bin ;;
    lx)  CC="clang --target=i386-linux-gnu -m32"; FL="-fno-pic -no-pie"; OS=src/platform/os/os_posix.c; LIBS="-lm -lpthread"; RUN=""; EXE=bin ;;
    w64) CC=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang; FL="-mno-ms-bitfields -I/opt/p4win64/include"; OS=src/platform/os/os_win32.c; LIBS=""; RUN=wine; EXE=exe
         export WINEPREFIX=/tmp/wp-modgate WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml=" LANG=C.UTF-8
         [ -d $WINEPREFIX ] || timeout -s KILL 300 wineboot --init < /dev/null > /dev/null 2>&1 ;;
    *) echo "unknown target $tg"; rc=2; continue ;;
  esac
  CF="-std=gnu11 -O1 -g1 -Wall -Wextra -Wno-macro-redefined -D_FILE_OFFSET_BITS=64 $FL -Iinclude -Isrc -Isrc/platform/files -Isrc/platform/mod -include p4pc/compat.h"
  if ! $CC $CF -o "$out/modplan_test.$tg.$EXE" tools/p3/tests/modplan_test.c src/platform/mod/modplan.c src/platform/content_digest.c 2> "$out/cc-plan.$tg.log"; then
    echo "modplan_test[$tg]: compile failed"; tail -20 "$out/cc-plan.$tg.log"; rc=1; continue
  fi
  if ! $CC $CF -DP3_MODAPI=1 -DP3GATE_NO_SDL=1 -DP3GATE_TEST=1 -o "$out/modgate_test.$tg.$EXE" tools/p3/tests/modgate_test.c $GATE $OS $LIBS 2> "$out/cc-gate.$tg.log"; then
    echo "modgate_test[$tg]: compile failed"; tail -20 "$out/cc-gate.$tg.log"; rc=1; continue
  fi
  grep -h 'mod/mod\(gate\|plan\)\.c.*warning' "$out"/cc-*.$tg.log && { echo "[$tg] compiler warnings in the gate/planner"; rc=1; }
  r=$($RUN "$out/modplan_test.$tg.$EXE" $CORPUS 2>&1); x=$?
  echo "modplan_test[$tg]: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | grep FAIL | head -20; rc=1; }
  echo "$r" | tr -d '\r' | grep '^case ' | sed "s/^/  [$tg] /" > "$out/cases.$tg.txt"   # Wine's console output ends lines with CR LF
  w="$out/w-$tg"; rm -rf "$w"; mkdir -p "$w"
  if $CC $CF -o "$out/mods_check_test.$tg.$EXE" tools/p3/tests/mods_check_test.c src/platform/files/mods_check.c src/platform/files/iso9660.c src/platform/content_digest.c $OS $LIBS 2> "$out/cc-check.$tg.log"; then
    r=$($RUN "$out/mods_check_test.$tg.$EXE" "$w/check.bin" 2>&1); x=$?
    echo "mods_check_test[$tg]: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -15; rc=1; }
  else echo "mods_check_test[$tg]: compile failed"; tail -20 "$out/cc-check.$tg.log"; rc=1; fi
  if [ $tg = x64 ]; then # the Vita's code: one host is enough
    if $CC $CF -D__vita__ -DP4PC_PLAYER_DISC=1 -Isrc/platform -ffunction-sections -Wl,--gc-sections -o "$out/mods_notice_test" tools/p3/tests/mods_notice_test.c \
        src/platform/config/p4iso.c 2> "$out/cc-notice.log"; then r=$("$out/mods_notice_test" 2>/dev/null); x=$?; echo "mods_notice_test: rc=$x: $r"; [ $x = 0 ] || rc=1
    else echo "mods_notice_test: compile failed"; tail -20 "$out/cc-notice.log"; rc=1; fi
  fi
  for s in $SCENARIOS; do
    r=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" $s 2>&1); x=$?
    echo "modgate_test[$tg] $s: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -15; rc=1; }
  done
  # o2-play: which files of a --mods folder the game reads (check: the count, WARN when none; plan --explain: every unused file and why)
  for k in 0 1 2; do for what in check plan; do
    r=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" cli-files $k $what 2>&1); x=$?
    echo "modgate_test[$tg] cli-files $k $what: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -25; rc=1; }
    rm -rf "$w/cli-files"
  done; done
  for k in $ESCALATIONS; do
    r=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" escalate $k 2>&1); x=$?
    echo "modgate_test[$tg] escalate $k: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -15; rc=1; }
  done
  # check = arm: every package of kParity, planned by the gate and booted by the host, one process each
  np=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" parity 2>/dev/null | sed -n 's/^parity count \([0-9]*\).*/\1/p' | tr -d '\r')
  [ -n "$np" ] && [ "$np" -gt 0 ] || { echo "modgate_test[$tg] parity: no case count"; rc=1; np=0; }
  for k in $(seq 0 $((np - 1))); do
    r=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" parity $k 2>&1); x=$?
    echo "modgate_test[$tg] parity $k: rc=$x: $(echo "$r" | grep '^parity ' | tr -d '\r') / $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -15; rc=1; }
    # CLI = launch: `--orpheus-mods check` of the same selection gives the same plan hash, or refuses exactly when the start refuses
    want=$(echo "$r" | tr -d '\r' | sed -n 's/^parity-plan [0-9]*: //p')
    c=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" cli $k 2>&1); x=$?; c=$(echo "$c" | tr -d '\r')
    got=$(echo "$c" | sed -n 's/^OK .* plan \([0-9a-f]\{64\}\) content.*/\1/p'); [ -n "$got" ] || { echo "$c" | grep -q '^REFUSED' && got=REFUSED; }
    if [ $x = 0 ] && [ -n "$want" ] && [ "$want" = "$got" ]; then echo "modgate_test[$tg] cli $k: rc=0: the CLI's verdict = the start's ($want)"
    else echo "modgate_test[$tg] cli $k: FAIL: start '$want', CLI '$got' (rc $x)"; echo "$c" | tail -8; rc=1; fi
  done
  for start in 1 2; do
    r=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" cache-run $start 2>&1); x=$?
    echo "modgate_test[$tg] cache-run $start: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -15; rc=1; }
  done
  for start in 1 2 3; do
    r=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" vita-start $start 2>&1); x=$?
    echo "modgate_test[$tg] vita-start $start: rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -15; rc=1; }
  done
  for want in legacy legacy off legacy; do
    r=$(env -i PATH="$PATH" HOME="$HOME" ${WINEPREFIX:+WINEPREFIX=$WINEPREFIX WINEDEBUG=-all} $RUN "$out/modgate_test.$tg.$EXE" "$w" boot-run $want 2>&1); x=$?
    echo "modgate_test[$tg] boot-run (expect $want): rc=$x: $(echo "$r" | tail -1)"; [ $x = 0 ] || { echo "$r" | tail -15; rc=1; }
  done
  unset WINEPREFIX
done
# the same plan hashes on every target
if [ $(ls "$out"/cases.*.txt 2>/dev/null | wc -l) -gt 1 ]; then
  first=$(ls "$out"/cases.*.txt | head -1); same=1
  for f in "$out"/cases.*.txt; do
    [ -s "$f" ] || { echo "no plan hashes in $f"; same=0; rc=1; continue; }
    if ! diff <(sed 's/^  \[[a-z0-9]*\] //' "$first") <(sed 's/^  \[[a-z0-9]*\] //' "$f") > /dev/null; then echo "plan hashes differ: $first vs $f"; same=0; rc=1; fi
  done
  [ $same = 1 ] && echo "plan hashes identical across: $(ls "$out"/cases.*.txt | sed 's/.*cases\.\(.*\)\.txt/\1/' | tr '\n' ' ')"
fi
exit $rc
