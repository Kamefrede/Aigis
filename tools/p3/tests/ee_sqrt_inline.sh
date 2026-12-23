#!/usr/bin/env bash
# The inline square root that a P4_EE_FLOAT=OFF build gives the game's units (tools/ee_float_cc.py, mode `sqrtnear`) against the EE's, every mantissa:
#
#   tools/p3/tests/ee_sqrt_inline.sh [MODES]
#
# MODES is the launcher's (default the build's, divnear,sqrtnear). `divnear` leaves the plain square root and must fail. Runs on Linux as i386 and x86-64.
set -euo pipefail
cd "$(dirname "$0")/../../.."
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
modes="${1:-divnear,sqrtnear}"
run() {
    local bits="$1" out="$work/$1" flags unit
    flags=("-m$bits" -O2 -msse2 -mfpmath=sse -ffp-contract=off -fno-math-errno -g1 -Iinclude)
    unit=("${flags[@]}" -include include/p4pc/native_float.h)
    mkdir "$out"
    python3 tools/ee_float_cc.py --modes="$modes" clang "${unit[@]}" -c tools/p3/tests/ee_sqrt_inline_unit.c -o "$out/unit.o"
    python3 tools/ee_float_cc.py --modes="$modes" clang "${unit[@]}" -c src/platform/ee_libm.c -o "$out/libm.o"
    clang "${flags[@]}" -DP4PC_EE_FLOAT_IMPL=1 tools/p3/tests/ee_sqrt_inline_test.c src/platform/ee_float.c "$out/unit.o" "$out/libm.o" -lm -o "$out/test"
    "$out/test" 2>&1 | sed "s/^/-m$bits: /"
}
run 32 & first=$!
run 64 & second=$!
rc=0
wait "$first" || rc=1
wait "$second" || rc=1
exit "$rc"
