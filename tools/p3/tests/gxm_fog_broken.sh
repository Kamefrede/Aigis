#!/usr/bin/env bash
# gxm_fog_broken.sh: gxm_cover_test must fail for cover.h's fog bounds with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the function @ the text in it @ what replaces its first match
variants=(
  "a box's near side@gxm_box_farthest@gxm_maxf(through * lo[k], through * hi[k])@gxm_minf(through * lo[k], through * hi[k])"
  "a box's far corner alone@gxm_box_farthest@gxm_maxf(through * lo[k], through * hi[k])@through * hi[k]"
  "a box's place left out@gxm_box_farthest@most += w[r] * rows[r * 4 + 3];@"
  "a box's rounding left out@gxm_box_farthest@ + 1e-5f * magnitude@"
  "a sphere's radius left out@gxm_spheres_farthest@at + s->radius * sqrtf(length2)@at"
  "the last sphere alone@gxm_spheres_farthest@most = gxm_maxf(most, @most = (@"
  "the least weight sum alone@gxm_spheres_farthest@gxm_maxf(b->weightMin * most, b->weightMax * most)@b->weightMin * most"
  "the greatest weight sum alone@gxm_spheres_farthest@gxm_maxf(b->weightMin * most, b->weightMax * most)@b->weightMax * most"
  "a negative weight bounded@gxm_spheres_farthest@b->weightMin < 0.0f || @"
  "a fog with no depth dropped@gxm_before_fog@end - start > 1e-3f && @"
  "the fog's end for its start@gxm_before_fog@farthest <= start@farthest <= end"
)
check() {
    local dir="$work/$1" name in from to
    IFS=@ read -r name in from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/cover.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_cover_test.c "$dir/tools/p3/tests/"
    IN=$in FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/cover.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
start = text.index(os.environ['IN'] + '(')
if os.environ['FROM'] not in text[start:]: sys.exit(1)
open(sys.argv[1], 'w').write(text[:start] + text[start:].replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_cover_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    grep -q random_fog "$dir/out" || { echo "FAILED ELSEWHERE: $name"; return 1; }
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
