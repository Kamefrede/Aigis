#!/usr/bin/env bash
# comb_test.sh [W H < planes]: builds and runs comb_test.c: src/movie/comb.c as plain C and as its NEON code over tools/p3vita/gxm-host/arm_neon.h.
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d) && trap 'rm -rf "$out"' EXIT
flags=(-std=gnu17 -O2 -Wall -Wextra -Werror -I"$root/src/movie")
gcc "${flags[@]}" -DP4COMB_PLAIN -Dp4comb_test=c_test -Dp4comb_clean=c_clean -c "$root/src/movie/comb.c" -o "$out/c.o"
gcc "${flags[@]}" -D__ARM_NEON -I"$root/tools/p3vita/gxm-host" -Dp4comb_test=neon_test -Dp4comb_clean=neon_clean -c "$root/src/movie/comb.c" -o "$out/neon.o"
gcc "${flags[@]}" -fsanitize=address,undefined "$root/tools/p3/tests/comb_test.c" "$out/c.o" "$out/neon.o" -o "$out/comb_test"
"$out/comb_test" "$@"
