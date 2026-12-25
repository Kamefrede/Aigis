#!/bin/bash
# Runs tools/p3/tests/mods_folder_test.c (the mods folder over the real VFS, synthetic files, no disc) and tools/p3/tests/reloaded_test.c (Reloaded-II's
# setup read natively, synthetic) and tools/p3/tests/title_rows_test.c (the 16:9 title rows, issue #9) on a build host inside the p4pc-ci container, for Linux x86-64, Linux i386 and (under Wine) win64. Nothing is built or run on the local machine.
#
#   tools/p3/tests/mods_folder.sh [--host <build-host>] [--targets x64,lx,w64] [--keep]
#
# Per target and test the line `mods_folder_test[<target>]: rc=0: mods_folder_test: ok (N checks, 0 failed)` (and reloaded_test[...]) comes back. Exit 0 = all ok.
set -u
HOST=${ORPHEUS_BUILD_HOST:-}   # the build host (docs/p3/REMOTE.md "Configuration"); --host overrides it
TARGETS=x64,lx,w64
KEEP=0
while [ $# -gt 0 ]; do
  case $1 in
    --host) HOST=$2; shift 2 ;;
    --targets) TARGETS=$2; shift 2 ;;
    --keep) KEEP=1; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
DIR=orpheus-mods-folder-$$
cd "$ROOT" || exit 2
tar cf - include/p4pc src/platform/files src/platform/os src/platform/content_digest.c src/platform/config tools/p3/tests/title_rows_test.c tools/p3/tests/mods_folder_test.c tools/p3/tests/reloaded_test.c \
  | ssh -o BatchMode=yes "$HOST" "rm -rf ~/$DIR && mkdir -p ~/$DIR && tar xf - -C ~/$DIR" || { echo "copy to $HOST failed" >&2; exit 2; }
ssh -o BatchMode=yes "$HOST" "cat > ~/$DIR/run.sh" <<'EOS'
#!/bin/bash
set -u
cd /t
rc=0
LIB="src/platform/files/mods_folder.c src/platform/files/reloaded.c src/platform/files/vfs.c src/platform/files/iso9660.c src/platform/content_digest.c"
for tg in ${1//,/ }; do
  case $tg in
    x64) CC=clang; FL="-fPIC"; OS=src/platform/os/os_posix.c; LIBS="-lSDL3 -lm -lpthread"; RUN=""; EXE=a.out ;;
    lx)  CC="clang --target=i386-linux-gnu -m32"; FL="-fno-pic -no-pie"; OS=src/platform/os/os_posix.c; LIBS="-lm -lpthread"; RUN=""; EXE=a.out ;;
    w64) CC=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang; FL="-mno-ms-bitfields -I/opt/p4win64/include"; OS=src/platform/os/os_win32.c; LIBS="-L/opt/p4win64/lib -lSDL3"; RUN=wine; EXE=a.exe ;;
    *) echo "unknown target $tg"; rc=2; continue ;;
  esac
  mkdir -p w-$tg && cd w-$tg
  if [ -n "$RUN" ]; then
    cp /opt/p4win64/bin/*.dll . 2>/dev/null
    export WINEPREFIX=/tmp/wp-$tg WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml=" LANG=C.UTF-8
    [ -d $WINEPREFIX ] || timeout -s KILL 300 wineboot --init < /dev/null > /dev/null 2>&1
  fi
  for t in mods_folder_test reloaded_test; do
    rm -f $t.$EXE
    CF="-O2 -g1 -Wall -Wextra -D_FILE_OFFSET_BITS=64 $FL -I../include -I../src -I../src/platform/files"
    if ! $CC $CF -o $t.$EXE ../tools/p3/tests/$t.c $(for s in $LIB $OS; do echo ../$s; done) $LIBS 2> cc-$t.log; then
      echo "$t[$tg]: compile failed"; tail -15 cc-$t.log; rc=1; continue
    fi
    grep -q 'files/\(mods_folder\|reloaded\)\.c.*warning' cc-$t.log && { echo "$t[$tg]: compiler warnings:"; grep -A3 'files/\(mods_folder\|reloaded\)\.c.*warning' cc-$t.log | head -20; }
    out=$(WINEPREFIX=${WINEPREFIX:-} timeout -s KILL 300 $RUN ./$t.$EXE 2>&1); r=$?
    echo "$t[$tg]: rc=$r: $(echo "$out" | tail -1)"
    [ $r -eq 0 ] || { echo "$out" | grep -v '^p3pc: mods: \(replaces\|adds\)' | tail -20; rc=1; }
  done
  # issue #9: the 16:9 title rows' predicate, one process per case (the answer is latched)
  CF="-O2 -g1 -Wall -Wextra $FL -I../include -I../src/platform/config"
  rm -f title_rows_test.$EXE
  if $CC $CF -o title_rows_test.$EXE ../tools/p3/tests/title_rows_test.c ../src/platform/config/p3_widescreen.c -lm 2> cc-title.log; then
    n=$(WINEPREFIX=${WINEPREFIX:-} timeout -s KILL 300 $RUN ./title_rows_test.$EXE | tr -d '\r'); bad=0
    for i in $(seq 0 $((n - 1))); do WINEPREFIX=${WINEPREFIX:-} timeout -s KILL 300 $RUN ./title_rows_test.$EXE $i >> title.log 2>&1 || bad=$((bad + 1)); done
    echo "title_rows_test[$tg]: rc=$bad: $n cases, $bad failed"
    [ $bad -eq 0 ] || { cat title.log; rc=1; }
  else
    echo "title_rows_test[$tg]: compile failed"; tail -15 cc-title.log; rc=1
  fi
  unset WINEPREFIX
  cd ..
done
exit $rc
EOS
ssh -o BatchMode=yes "$HOST" "nice -n 19 podman run --rm --cpus=2 -v ~/$DIR:/t localhost/p4pc-ci bash /t/run.sh '${TARGETS}'"
rc=$?
if [ $KEEP = 0 ]; then ssh -o BatchMode=yes "$HOST" "rm -rf ~/$DIR"; fi
exit $rc
