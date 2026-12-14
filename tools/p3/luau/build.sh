#!/bin/sh
# Build and run the restricted Luau profile's harness for one target (docs/p3/MODAPI-SCRIPT.md "Proof").
#   sh tools/p3/luau/build.sh TARGET BUILD_DIR [PAIRS]
#   TARGET: l64 lx w64 w32 (image localhost/p4pc-ci) | a64 (an image with the aarch64 cross gcc + qemu-aarch64)
#           | android (an image with the NDK; ANDROID_NDK_HOME): built static, run by run.sh with qemu-aarch64 (no device)
# Writes BUILD_DIR/out/{units,scripts,corpus,vmcorpus,fpdirty,bench}.txt (+ bench-vanilla.txt). Nothing outside BUILD_DIR.
set -eu
target=${1:?target: l64 lx w64 w32 a64 android}
build=${2:?build directory}
pairs=${3:-1000000}
src=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
llvm=${P4PC_LLVM_MINGW:-/opt/llvm-mingw}
runner=
exe=
static=OFF
case $target in
  l64) set -- -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ ;;
  lx) set -- -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        "-DCMAKE_C_FLAGS=--target=i386-linux-gnu -m32 -msse2 -mfpmath=sse" \
        "-DCMAKE_CXX_FLAGS=--target=i386-linux-gnu -m32 -msse2 -mfpmath=sse" ;;
  w64|w32)
    triple=x86_64-w64-mingw32; flags=
    if [ "$target" = w32 ]; then triple=i686-w64-mingw32; flags="-msse2 -mfpmath=sse"; fi
    set -- -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=$llvm/bin/$triple-clang -DCMAKE_CXX_COMPILER=$llvm/bin/$triple-clang++ \
      "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags"
    exe=.exe; static=ON
    runner="wine"
    ;;
  a64)
    a64flags="--target=aarch64-linux-gnu --gcc-install-dir=/usr/lib/gcc-cross/aarch64-linux-gnu/14 -isystem/usr/aarch64-linux-gnu/include -isystem/usr/include/aarch64-linux-gnu -fsigned-char -mno-outline-atomics"
    set -- -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
      "-DCMAKE_C_FLAGS=$a64flags" "-DCMAKE_CXX_FLAGS=$a64flags" "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld"
    static=ON
    runner="qemu-aarch64"
    ;;
  android)
    ndk=${ANDROID_NDK_HOME:?NDK required}
    set -- -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a \
      -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static \
      "-DCMAKE_C_FLAGS=-fsigned-char -mno-outline-atomics" "-DCMAKE_CXX_FLAGS=-fsigned-char -mno-outline-atomics"
    static=ON
    runner=none
    ;;
  *) echo "unknown target $target" >&2; exit 2 ;;
esac
cmake -S "$src/tools/p3/luau" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DP3L_STATIC=$static "$@" > "$build.cmake.log" 2>&1 || { cat "$build.cmake.log"; exit 1; }
cmake --build "$build" --parallel "${P3L_JOBS:-2}"
mkdir -p "$build/out"
# the profile objects must have no x87 arithmetic and no FMA (i386: SSE2 only; every target: -ffp-contract=off).
# Every profile archive must disassemble, and a forbidden instruction fails the build (not just a count). x87 loads and
# stores remain on i386 (the ABI returns doubles in st0); arithmetic is what is forbidden. The C runtime linked into the
# executable is not scanned (it contains libm code the profile never calls).
objdump=$llvm/bin/llvm-objdump
[ -x "$objdump" ] || objdump=llvm-objdump
[ "$target" = android ] && objdump=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-objdump
isa_bad=0
: > "$build/out/isa.txt"
for lib in "$build"/libp3l_VM.a "$build"/libp3num.a "$build"/libp3script.a "$build"/libp3l_Compiler.a "$build"/libp3l_Ast.a \
           "$build"/libp3l_Bytecode.a "$build"/libp3l_Common.a; do
  if ! "$objdump" -d "$lib" > "$build/out/isa.dis" 2> "$build/out/isa.err" || [ ! -s "$build/out/isa.dis" ]; then
    echo "isa $(basename "$lib") DISASSEMBLY FAILED" >> "$build/out/isa.txt"; isa_bad=1; continue
  fi
  case $target in
    a64|android)
      n87=n/a # AArch64 has no x87 (its fadd/fmul/fsqrt are the scalar IEEE instructions)
      nfma=$(grep -cE '\s(fmadd|fmsub|fnmadd|fnmsub|fmla|fmls|bfmlal[bt]?)\s' "$build/out/isa.dis" || true) ;;
    *)
      n87=$(grep -cE '\s(f(add|sub|subr|mul|div|divr|sqrt|prem|prem1|rndint|scale|xtract|sin|cos|sincos|patan|ptan|yl2x|yl2xp1|2xm1)p?[slt]?|fi(add|sub|subr|mul|div|divr)[slq]?)\s' "$build/out/isa.dis" || true)
      nfma=$(grep -cE '\sv?f(n)?m(add|sub)[0-9a-z]*\s' "$build/out/isa.dis" || true) ;;
  esac
  echo "isa $(basename "$lib") x87_arith=$n87 fma=$nfma" >> "$build/out/isa.txt"
  if [ "$nfma" != 0 ] || { [ "$n87" != n/a ] && [ "$n87" != 0 ]; }; then isa_bad=1; fi
done
cat "$build/out/isa.txt"
if [ "$isa_bad" != 0 ]; then echo "isa: FORBIDDEN INSTRUCTION or disassembly failure (see $build/out/isa.txt)" >&2; exit 1; fi
if [ "$runner" = none ]; then
  echo "android: built $build/p3script_test (static); run it with qemu-aarch64 (tools/p3/luau/run.sh)"
  exit 0
fi
if [ "$runner" = wine ]; then
  export WINEPREFIX="$build/wineprefix" WINEDEBUG=-all WINEDLLOVERRIDES="winedbg.exe=d;mscoree,mshtml="
  [ "$target" = w32 ] && export WINEARCH=win32 || export WINEARCH=win64
  [ -d "$WINEPREFIX" ] || timeout 300 xvfb-run -a wineboot --init > /dev/null 2>&1 || true
  runner="xvfb-run -a wine"
fi
[ "$runner" = qemu-aarch64 ] && runner="qemu-aarch64 -L /usr/aarch64-linux-gnu"
sh "$src/tools/p3/luau/run.sh" "$build/p3script_test$exe" "$build/out" "$pairs" "$runner"
$runner "$build/p3script_bench_vanilla$exe" > "$build/out/bench-vanilla.txt" 2>> "$build/out/stderr.txt" || true
