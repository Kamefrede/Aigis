#!/usr/bin/env bash
# gxm_drawnagain_broken.sh: gxm_drawnagain_test must fail with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the header @ the function @ the text in it @ what replaces its first match @ the test that fails
variants=(
  "a test that drops fragments drawn once@alphatest.h@gxm_alpha_test@afail != 0u && alphaMax@alphaMax@random_tests"
  "the failing half's alpha written@alphatest.h@gxm_alpha_test@t.failRgbOnly = afail == 3u@t.failRgbOnly = 0@random_tests"
  "the failing half's depth written@alphatest.h@gxm_alpha_test@t.onePass = ONE_PASS_CANNOT_PASS;@t.onePass = ONE_PASS_CANNOT_PASS; return (GxmAlphaTest){0, t.failRgbOnly, 0, t.onePass, t.threshold};@random_tests"
  "a largest alpha at the reference@alphatest.h@gxm_alpha_test@alphaMax <= t.threshold - ALPHA_TEST_MARGIN / 2.0f@alphaMax <= t.threshold + ALPHA_TEST_MARGIN * 2.0f@random_tests"
  "any order for a draw writing depth@indices.h@gxm_adds_in_any_order@!depthWrite && @@random_orders"
  "any order for alphas that differ@indices.h@gxm_adds_in_any_order@alphaMin >= 1.0f@alphaMin >= 0.0f@random_orders"
  "a corner left out@cover.h@gxm_box_seen@if (past[c] >= 0.0f) {@if (c == 7u) continue; if (past[c] >= 0.0f) {@random_boxes"
  "x over the farthest w alone@cover.h@gxm_corner_seen@gxm_minf(least / nearest, least / farthest)@least / 1e4f@random_boxes"
  "a corner behind the eye bounded@cover.h@gxm_corner_seen@if (!(nearest > 1e-6f)) return 0;@@random_boxes"
  "the row's constant left out@cover.h@gxm_box_seen@float at = row[3]@float at = 0.0f@random_boxes"
  "an edge cut by the near plane left out@cover.h@gxm_box_seen@if (!(past[c ^ side] >= 0.0f)) continue;@continue;@random_boxes"
  "an edge cut halfway@cover.h@gxm_box_seen@past[c] / (past[c] - past[c ^ side])@0.5f@random_boxes"
  "the near plane at the eye@cover.h@gxm_box_seen@corner[c].at[2] + corner[c].at[3] + 2.0f@corner[c].at[3] + 2.0f@random_boxes"
)
check() {
    local dir="$work/$1" name header in from to where
    IFS=@ read -r name header in from to where <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/*.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_drawnagain_test.c "$dir/tools/p3/tests/"
    IN=$in FROM=$from TO=$to python3 - "$dir/src/render/gxm/$header" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
start = text.index(' ' + os.environ['IN'] + '(')
if os.environ['FROM'] not in text[start:]: sys.exit(1)
open(sys.argv[1], 'w').write(text[:start] + text[start:].replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_drawnagain_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    grep -q "$where" "$dir/out" || { echo "FAILED ELSEWHERE: $name"; return 1; }
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
