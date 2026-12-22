#!/usr/bin/env bash
# gxm_mapbox_broken.sh: gxm_mapbox_test must fail for mapbox.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "only the left half cut@count = gxm_map_cut(b, count, 0, -1.0f, a);@memcpy(a, b, sizeof a);"
  "cut at the wrong side@sign > 0.0f ? 0.0f : 1.0f@sign > 0.0f ? 0.5f : 1.0f"
  "the far edge short@: 1.0f;@: 0.8f;"
  "depth left out@p[0] / p[3]@p[0]"
  "a part behind the eye bounded@!(p[3] > 1e-3f) || @"
  "y not flipped@1.0f - p[1] / p[3]@1.0f + p[1] / p[3]"
  "a box not in tiles@(unsigned)lo & ~(GXM_MAPBOX_TILE - 1u)@(unsigned)lo"
  "an end rounded down@(unsigned)hi + GXM_MAPBOX_TILE - 1u@(unsigned)hi"
  "a corner between the cuts lost@if (db >= 0.0f) out[n++] = *b;@"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/{mapbox,cover}.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_mapbox_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/mapbox.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_mapbox_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
