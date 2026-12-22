#!/usr/bin/env bash
# The inline division that a P4_EE_FLOAT=OFF build gives the game's units (tools/ee_float_cc.py, mode `divnear`) against the EE's:
#
#   tools/p3/tests/ee_div_inline.sh [MODES]
#
# MODES is the launcher's (default divnear). `none` leaves the plain division and must fail. Runs on Linux as i386 and x86-64.
set -euo pipefail
cd "$(dirname "$0")/../../.."
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
rc=0
for bits in 32 64; do
    flags=("-m$bits" -O2 -msse2 -mfpmath=sse -ffp-contract=off -g1 -Iinclude)
    python3 tools/ee_float_cc.py --modes="${1:-divnear}" clang "${flags[@]}" -c tools/p3/tests/ee_div_inline_unit.c -o "$work/unit.o"
    clang "${flags[@]}" -DP4PC_EE_FLOAT_IMPL=1 tools/p3/tests/ee_div_inline_test.c src/platform/ee_float.c "$work/unit.o" -lm -o "$work/test"
    echo "-m$bits:"
    "$work/test" || rc=1
done
exit "$rc"
