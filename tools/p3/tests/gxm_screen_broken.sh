#!/usr/bin/env bash
# gxm_screen_broken.sh: gxm_screen_test must fail for cover.h's gxm_clip_outside or gxm_box_holds with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text in cover.h from gxm_clip_outside on @ what replaces its first match
variants=(
  "past +w alone@if (!(p[a] <= -p[3])) outside &= ~(2u << (2 * a));@outside &= ~(2u << (2 * a));"
  "past -w alone@if (!(p[a] >= p[3])) outside &= ~(1u << (2 * a));@outside &= ~(1u << (2 * a));"
  "an edge counted inside@p[a] >= p[3]@p[a] > p[3]"
  "the low edge counted inside@p[a] <= -p[3]@p[a] < -p[3]"
  "w taken as 1@p[a] >= p[3]@p[a] >= 1.0f"
  "x alone@a < 2@a < 1"
  "sides mixed@outside &= ~(2u << (2 * a))@outside &= ~(1u << (2 * a))"
  "the last vertex unread@k < count@k + 1 < count"
  "the first vertex alone@k * stride@0 * stride"
  "any side for each vertex@unsigned outside = 15u;@unsigned outside = 31u;"
  "x not cut to the target@gxm_minf(gxm_maxf((p[0] + 1.0f) * 0.5f * w, 0.0f), w)@(p[0] + 1.0f) * 0.5f * w"
  "y not turned over@(1.0f - p[1]) * 0.5f * h@(p[1] + 1.0f) * 0.5f * h"
  "the left edge free@x0 >= (float)box[0] && @"
  "the top edge free@y0 >= (float)box[1] && @"
  "the right edge free@x1 <= (float)box[2] && @"
  "the bottom edge free@ && y1 <= (float)box[3]@"
  "the right edge a pixel late@x1 <= (float)box[2]@x1 <= (float)box[2] + 1.0f"
  "the sides swapped@x1 <= (float)box[2] && y1 <= (float)box[3]@x1 <= (float)box[3] && y1 <= (float)box[2]"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/cover.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_screen_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/cover.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
start = text.index('static inline int gxm_clip_outside')
if os.environ['FROM'] not in text[start:]: sys.exit(1)
open(sys.argv[1], 'w').write(text[:start] + text[start:].replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_screen_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 20 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
