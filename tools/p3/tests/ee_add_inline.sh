#!/bin/bash
# Runs tools/p3/tests/ee_add_inline_test.c (the inline EE adder of tools/ee_float_cc.py against the integer adder, hundreds of millions of operand pairs) on a build host,
# inside the p4pc-ci container, for Linux i386, Linux x86-64 and (under Wine) win32 and win64. Nothing is built or run on the local machine.
#
#   tools/p3/tests/ee_add_inline.sh [--host <build-host>] [--targets lx,x64,w32,w64,a64] [--scale N] [--modes div,sqrt,addhw] [--flags EXTRA] [--keep] [--neg]
#
# The test sources, include/p4pc, tools/ee_float_cc.py and src/platform/ee_float.c of this checkout (the working tree) go over ssh into ~/orpheus-ee-add-inline-TEST on the
# host (outside ~/orpheus; removed at the end unless --keep), one container run per target, nice 19, 2 CPUs. Per target the unit goes through the launcher with the
# given modes (default `div,sqrt,addhw`, the build's own); the line `ee_add_inline_test[<target>]: ok (N results)` or the first differences come back. Exit 0 = all ok.
# EE_X86_IMAGE / EE_A64_IMAGE: other images than localhost/p4pc-ci / localhost/p4pc-ci-a64 (the a64 one needs aarch64-linux-gnu-gcc and qemu-aarch64).
set -u
HOST=${ORPHEUS_BUILD_HOST:?set ORPHEUS_BUILD_HOST (an ssh alias of a build host)}
TARGETS=lx,x64,w32,w64
SCALE=1
MODES=div,sqrt,addhw
EXTRA=
KEEP=0
NEG=0
TEST=add
while [ $# -gt 0 ]; do
  case $1 in
    --host) HOST=$2; shift 2 ;;
    --targets) TARGETS=$2; shift 2 ;;
    --scale) SCALE=$2; shift 2 ;;
    --modes) MODES=$2; shift 2 ;;
    --flags) EXTRA=$2; shift 2 ;;
    --keep) KEEP=1; shift ;;
    --neg) NEG=1; shift ;;
    --neg2) NEG=2; shift ;;
    --test) TEST=$2; shift 2 ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
DIR=orpheus-ee-add-inline-$$
cd "$ROOT" || exit 2
tar cf - include/p4pc tools/ee_float_cc.py tools/build_cache.py src/platform/ee_float.c src/platform/ee_libm.c tools/p3/tests/ee_add_inline_test.c tools/p3/tests/ee_add_inline_unit.c tools/p3/tests/ee_div_test.c tools/p3/tests/ee_libm_p3_test.c tools/p3/tests/ee_libm_expect.h \
  | ssh -o BatchMode=yes "$HOST" "rm -rf ~/$DIR && mkdir -p ~/$DIR && tar xf - -C ~/$DIR" || { echo "copy to $HOST failed" >&2; exit 2; }
ssh -o BatchMode=yes "$HOST" "cat > ~/$DIR/run.sh" <<'EOS'
#!/bin/bash
# inside the container (p4pc-ci for lx, x64, w32, w64; the a64 image for a64): /t is the test directory
set -u
T=/t
cd $T
TARGETS=$1; SCALE=$2; MODES=$3; EXTRA=$4; NEG=${5:-0}; TEST=${6:-add}
# a negative control: the copy of the launcher on the host gets a wrong mask index, which the test has to catch
if [ "$NEG" = 1 ]; then sed -i 's/}, 766/}, 765/' tools/ee_float_cc.py; fi
if [ "$NEG" = 2 ]; then sed -i 's/if ((((bits_of(f) >> 23) \& 255u) - 1u) < 254u) {/if ((((bits_of(f) >> 23) \& 255u) - 1u) < 255u) {/' src/platform/ee_float.c; fi
rc=0
UNITSRC=tools/p3/tests/ee_add_inline_unit.c
case $TEST in
  div) SRC="tools/p3/tests/ee_div_test.c src/platform/ee_float.c" ;;
  libm) SRC="tools/p3/tests/ee_libm_p3_test.c src/platform/ee_float.c"; UNITSRC=src/platform/ee_libm.c; EXTRA="$EXTRA -Itools/p3/tests" ;;   # the retail libm cores (ee_libm.c) through the launcher: one hash per function (the parked P4 test, P3 addresses)
  *) SRC="tools/p3/tests/ee_add_inline_test.c src/platform/ee_float.c" ;;
esac
for tg in ${TARGETS//,/ }; do
  case $tg in
    lx)  CC="clang --target=i386-linux-gnu -m32"; FL="-mfpmath=sse -msse2 -fno-pic"; LD="-lm -lpthread"; RUN="" ; EXE=a.out ;;
    x64) CC="clang --target=x86_64-linux-gnu"; FL="-fPIC"; LD="-lm -lpthread"; RUN=""; EXE=a.out ;;
    w32) CC=/opt/llvm-mingw/bin/i686-w64-mingw32-clang; FL="-mfpmath=sse -msse2 -mno-ms-bitfields"; LD=""; RUN=wine; EXE=a.exe ;;
    w64) CC=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang; FL="-mno-ms-bitfields"; LD=""; RUN=wine; EXE=a.exe ;;
    a64)
      # AArch64: the unit goes through the launcher with clang, the test links statically with the a64 image's GNU cross toolchain (aarch64-linux-gnu-gcc,
      # glibc) and runs under qemu-user (FPCR model: RMode round toward zero, FZ). SCALE 0 = the exhaustive part (63 million results).
      # The 32-bit ARM (VFP) target of this test is gone: Orpheus ships no 32-bit ARM build (Android is arm64-v8a only), and it linked with Zig's musl
      # cross compiler, which Orpheus's images no longer carry (docs/p3/ZIG.md).
      CF="-O2 -g1 -fno-strict-aliasing -fwrapv -ffp-contract=off $EXTRA -Iinclude -w"
      UC="clang --target=aarch64-linux-gnu"
      rm -f a.out unit.o
      python3 tools/ee_float_cc.py --modes=$MODES $UC $CF -c $UNITSRC -o unit.o || { echo "launcher compile failed ($tg)"; rc=1; continue; }
      aarch64-linux-gnu-gcc $CF -static -o a.out $SRC unit.o -lm -lpthread || { echo "link failed ($tg)"; rc=1; continue; }
      t0=$(date +%s)
      out=$(timeout -s KILL 3000 qemu-aarch64 ./a.out $SCALE 2>&1); r=$?
      echo "ee_add_inline_test[$tg, modes $MODES]: rc=$r $(( $(date +%s) - t0 )) s: $(echo "$out" | tail -4 | tr '\n' ' ')"
      [ $r -eq 0 ] || rc=1
      continue ;;
    arm) echo "ee_add_inline: the 32-bit ARM target was dropped (Orpheus ships no 32-bit ARM build; docs/p3/ZIG.md)"; rc=2; continue ;;
    *) echo "unknown target $tg"; rc=2; continue ;;
  esac
  CF="-O2 -g1 -fno-strict-aliasing -fwrapv -fno-omit-frame-pointer -ffp-contract=off $FL $EXTRA -Iinclude -w"
  rm -f $EXE unit.o
  # the unit with the launcher (the mirror's flavour: -mno-implicit-float on the 32-bit targets, as p3decomp has it; the test also runs without, see the second unit)
  for flav in mirror plain; do
    XF=""
    if [ $flav = mirror ]; then case $tg in lx|w32) XF="-mno-implicit-float" ;; esac; fi
    python3 tools/ee_float_cc.py --modes=$MODES $CC $CF $XF -c $UNITSRC -o unit.o || { echo "launcher compile failed ($tg $flav)"; rc=1; continue; }
    $CC $CF -o $EXE $SRC unit.o $LD || { echo "link failed ($tg $flav)"; rc=1; continue; }
    if [ -n "$RUN" ]; then
      export WINEPREFIX=/tmp/wp-$tg WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml=" LANG=C.UTF-8
      [ -d $WINEPREFIX ] || timeout -s KILL 300 wineboot --init < /dev/null > /dev/null 2>&1
    fi
    t0=$(date +%s)
    out=$(timeout -s KILL 3000 $RUN ./$EXE $SCALE 2>&1); r=$?
    echo "ee_add_inline_test[$tg/$flav, modes $MODES]: rc=$r $(( $(date +%s) - t0 )) s: $(echo "$out" | tail -4 | tr '\n' ' ')"
    [ $r -eq 0 ] || rc=1
    # the code size of the unit's adders, for the record
    case $tg in lx|x64) objdump -d --no-show-raw-insn unit.o | awk '/<ee_t_add>:/{f=1} /<ee_t_sub>:/{f=0} f' | grep -c '^ ' | sed "s/^/  ee_t_add: instructions in the function: /" ;; esac
  done
done
exit $rc
EOS
X86T=$(echo "$TARGETS" | tr ',' '\n' | { while read -r t; do case $t in a64) ;; *) printf '%s,' "$t" ;; esac; done; })
ARMT=$(echo "$TARGETS" | tr ',' '\n' | { while read -r t; do case $t in a64) printf '%s,' "$t" ;; esac; done; })
rc=0
if [ -n "$X86T" ]; then
  ssh -o BatchMode=yes "$HOST" "nice -n 19 podman run --rm --cpus=2 -v ~/$DIR:/t ${EE_X86_IMAGE:-localhost/p4pc-ci} bash /t/run.sh '${X86T%,}' '$SCALE' '$MODES' '$EXTRA' '$NEG' '$TEST'" || rc=1
fi
if [ -n "$ARMT" ]; then
  ssh -o BatchMode=yes "$HOST" "nice -n 19 podman run --rm --cpus=2 -v ~/$DIR:/t ${EE_A64_IMAGE:-localhost/p4pc-ci-a64} bash /t/run.sh '${ARMT%,}' '$SCALE' '$MODES' '$EXTRA' '$NEG' '$TEST'" || rc=1
fi
if [ $KEEP = 0 ]; then ssh -o BatchMode=yes "$HOST" "rm -rf ~/$DIR"; fi
exit $rc
