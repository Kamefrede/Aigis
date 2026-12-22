#!/usr/bin/env bash
# gxm_testpair_broken.sh: gxm_testpair_test must pass, and fail in each of its broken variants. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
for v in 0 1 2 3 4 5 6 7; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -DBROKEN=$v tools/p3/tests/gxm_testpair_test.c -lm -o "$work/t$v"
    if "$work/t$v" >"$work/log" 2>&1; then passed=1; else passed=0; fi
    [[ $passed == $((v == 0)) ]] || { echo "variant $v: passed=$passed"; tail -2 "$work/log"; exit 1; }
done
echo "gxm_testpair_test passes; 7 broken variants fail"
