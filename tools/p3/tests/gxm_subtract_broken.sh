#!/usr/bin/env bash
# gxm_subtract_broken.sh: gxm_subtract_test must fail for alphatest.h's GXM_GS_SUBTRACT_ALPHA, or its form in halves, with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the macro's body
variants=(
  "the float alpha, as gxm.c blended it@(a)"
  "no quarter step@(floor((a) * 128.0f + 0.00390625f) * 0.0078125f)"
  "half a step@((floor((a) * 128.0f + 0.00390625f) + 0.5f) * 0.0078125f)"
  "rounded, not floored@((floor((a) * 128.0f + 0.5f) + 0.25f) * 0.0078125f)"
  "ceiling, not floor@((ceil((a) * 128.0f - 0.00390625f) + 0.25f) * 0.0078125f)"
  "alpha over 255@((floor((a) * 255.0f + 0.00390625f) + 0.25f) / 255.0f)"
  "no room for the product's error@((floor((a) * 128.0f - 0.00390625f) + 0.25f) * 0.0078125f)"
)
# the form in halves, in the test: name @ the text @ what replaces it
halves=(
  "halves: rounded, not floored@floor(product)@nearbyint(product)"
  "halves: a nudge up before the floor@floor(product)@floor(product + 0.0078125)"
  "halves: no quarter step@floor(product) + 0.25@floor(product)"
  "halves: alpha over 255@vertex / 255.0 * 128.0@vertex / 255.0 * 127.5"
  "halves: ten bits for eleven@exponent) - 11@exponent) - 10"
)
check_halves() {
    local dir="$work/h$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/alphatest.h "$dir/src/render/gxm/"
    FROM=$from TO=$to python3 - tools/p3/tests/gxm_subtract_test.c "$dir/tools/p3/tests/gxm_subtract_test.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[2], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_subtract_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 20 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
check() {
    local dir="$work/$1" name=${2%%@*} body=${2#*@}
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    sed "s|^#define GXM_GS_SUBTRACT_ALPHA(a) .*|#define GXM_GS_SUBTRACT_ALPHA(a) $body|" src/render/gxm/alphatest.h >"$dir/src/render/gxm/alphatest.h"
    cmp -s src/render/gxm/alphatest.h "$dir/src/render/gxm/alphatest.h" && { echo "NOT APPLIED: $name"; return 1; }
    # without the check of the text itself, which any change fails
    grep -v 'strcmp(GXM_TEXT' tools/p3/tests/gxm_subtract_test.c >"$dir/tools/p3/tests/gxm_subtract_test.c"
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_subtract_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 20 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" || failed=1; done
for i in "${!halves[@]}"; do check_halves "$i" "${halves[$i]}" || failed=1; done
exit $failed
