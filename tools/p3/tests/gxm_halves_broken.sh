#!/usr/bin/env bash
# gxm_halves_broken.sh: gxm_halves_test must fail with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "a half cut, not rounded@nearbyint(x / ulp)@trunc(x / ulp)"
  "ten bits for eleven@(exponent < -13 ? -13 : exponent) - 11@(exponent < -13 ? -13 : exponent) - 10"
  "the programs in fixed10@half(half(texel) * half(vertex))@floor(floor(texel * 256.0) / 256.0 * floor(vertex * 256.0) / 256.0 * 256.0) / 256.0"
  "the clamp left out@const double doubled = half(clamp(product) @const double doubled = half(product "
  "the byte cut, not rounded@* 255.0 + 0.5@* 255.0"
  "the fog factor in fixed10@half(factor), half)@floor(factor * 256.0) / 256.0, half)"
  "the fog and the colour swapped@lerp(half(fog), half(lit), half(factor)@lerp(half(lit), half(fog), half(factor)"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r -d '' name from to <<<"$2" || true
    to=${to%$'\n'}
    mkdir -p "$dir"
    cp tools/p3/tests/gxm_halves_test.c "$dir/"
    FROM=$from TO=$to python3 - "$dir/gxm_halves_test.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/gxm_halves_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
