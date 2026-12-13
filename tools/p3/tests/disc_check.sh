#!/bin/bash
# Runs tools/p3/tests/disc_check_test.c (the disc image check of src/platform/files/disc_check.c: every way an image can be wrong, on synthetic images) on THIS build host, from the checkout
# that is on it, inside the p4pc-ci container, for Linux i386, Linux x86-64 and (under Wine) win32 and win64. Nothing is built or run on the PC.
#
#   tools/p3/tests/disc_check.sh [--targets lx,x64,w32,w64] [--neg] [--iso HOSTPATH] [--work DIR] [--no-land-gate]
#
# It takes the host's rules like rbuild.sh does (docs/p3/REMOTE.md "One home per checkout, and the host lock"): ~/orpheus/.build.lock is held while it runs (rc 3 when another build holds it), no
# test starts beside an Izanagi land check (rc 3; rbuild-probe.sh's gate; --no-land-gate for a host that has none), niced, idle I/O class, 2 CPUs, and only ~/orpheus is written: the test
# directory is $HOME/orpheus/disc-check-test (--work), reused by every run (the sources are copied over it; the images the test writes, disc_check_*.img, are overwritten by the next run).
# Per target the line `disc_check_test[<target>]: rc=0: disc_check_test: ok (N checks)` comes back. Exit 0 = all ok.
# --iso HOSTPATH  also checks a real disc image on the host (read-only; e.g. ~/orpheus/iso/p3fes-usa.iso): it must pass with no warning, and its first 64 MB cut to the length of
#                 Raikaru/Orpheus#1 (3,142,743,584 bytes, a sparse copy) must say "This file is incomplete: 3.1 GB of 4.6 GB. Copy it again." Linux targets only (lx, x64).
# --neg           the negative control: the copy of disc_check.c in the test directory no longer checks that the size is a whole number of sectors; the test has to fail (exit 0 then means every
#                 target caught it).
set -u
TARGETS=lx,x64,w32,w64
NEG=0
ISO=
GATE=1
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
O=$HOME/orpheus
W=$O/disc-check-test
while [ $# -gt 0 ]; do
  case $1 in
    --targets) TARGETS=$2; shift 2 ;;
    --neg) NEG=1; shift ;;
    --iso) ISO=$2; shift 2 ;;
    --work) W=$2; shift 2 ;;
    --no-land-gate) GATE=0; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
[ -f "$O/storage.conf" ] && export CONTAINERS_STORAGE_CONF=$O/storage.conf
mkdir -p "$O" "$W" || exit 2
exec 9>> "$O/.build.lock"
flock -n 9 || { echo "disc_check.sh: another Orpheus build holds ~/orpheus/.build.lock: nothing was run"; exit 3; }
if [ $GATE = 1 ]; then
  gate=$(LAND_GATE=1 GATE_ONLY=1 bash "$ROOT/tools/p3/remote/rbuild-probe.sh" 2> /dev/null | tail -1)
  case $gate in BUSY*) echo "disc_check.sh: ${gate#BUSY }: nothing was run"; exit 3 ;; esac
fi
cd "$ROOT" || exit 2
tar cf - include/p4pc src/platform/files/disc_check.c src/platform/files/disc_check.h src/platform/files/iso9660.c src/platform/files/iso9660.h tools/p3/tests/disc_check_test.c | tar xf - -C "$W" || { echo "copy to $W failed" >&2; exit 2; }
cat > "$W/run.sh" <<'EOS'
#!/bin/bash
# inside the container (p4pc-ci): /t is the test directory
set -u
cd /t
TARGETS=$1; NEG=$2; ISO=${3:-}
# a negative control: a check that no longer asks for whole sectors
if [ "$NEG" = 1 ]; then sed -i 's/if (r->file_size % SECTOR != 0) {/if (0) {/' src/platform/files/disc_check.c; fi
rc=0
SRC="tools/p3/tests/disc_check_test.c src/platform/files/disc_check.c src/platform/files/iso9660.c"
for tg in ${TARGETS//,/ }; do
  case $tg in
    lx)  CC="clang --target=i386-linux-gnu -m32"; FL="-fno-pic -no-pie"; RUN=""; EXE=a.out ;;   # non-PIC code needs a non-PIE link: a PIE's PLT stubs expect %ebx = the GOT
    x64) CC="clang --target=x86_64-linux-gnu"; FL="-fPIC"; RUN=""; EXE=a.out ;;
    w32) CC=/opt/llvm-mingw/bin/i686-w64-mingw32-clang; FL="-mno-ms-bitfields"; RUN=wine; EXE=a.exe ;;
    w64) CC=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang; FL="-mno-ms-bitfields"; RUN=wine; EXE=a.exe ;;
    *) echo "unknown target $tg"; rc=2; continue ;;
  esac
  mkdir -p w-$tg && cd w-$tg
  CF="-O2 -g1 -Wall -Wextra -Werror -D_FILE_OFFSET_BITS=64 $FL -I../include -I../src/platform/files"
  $CC $CF -o $EXE $(for s in $SRC; do echo ../$s; done) || { echo "compile failed ($tg)"; rc=1; cd ..; continue; }
  if [ -n "$RUN" ]; then
    export WINEPREFIX=/tmp/wp-$tg WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml=" LANG=C.UTF-8
    [ -d $WINEPREFIX ] || timeout -s KILL 300 wineboot --init < /dev/null > /dev/null 2>&1
  fi
  out=$(timeout -s KILL 600 $RUN ./$EXE 2>&1); r=$?
  echo "disc_check_test[$tg]: rc=$r: $(echo "$out" | tail -8 | tr '\n' ' ')"
  if [ "$NEG" = 1 ]; then [ $r -ne 0 ] || rc=1; else [ $r -eq 0 ] || rc=1; fi
  if [ -n "$ISO" ] && [ -z "$RUN" ]; then
    out=$(timeout -s KILL 600 ./$EXE "$ISO" 2>&1); r=$?
    echo "disc_check_test[$tg, real disc]: rc=$r"; echo "$out" | sed 's/^/    /'
    [ $r -eq 0 ] || rc=1
  fi
  cd ..
done
exit $rc
EOS
ISOMOUNT=; [ -n "$ISO" ] && ISOMOUNT="-v $ISO:/disc.iso:ro"
nice -n 19 ionice -c3 podman run --rm --cpus=2 --security-opt label=disable -v "$W":/t $ISOMOUNT localhost/p4pc-ci bash /t/run.sh "$TARGETS" "$NEG" "${ISO:+/disc.iso}" 9>&-
exit $?
