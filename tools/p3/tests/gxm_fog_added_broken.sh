#!/usr/bin/env bash
# gxm_fog_added_broken.sh: gxm_fog_test must fail for fog.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "two corners alone@return gxm_fog_most(a, gxm_fog_most(b, c)) - gxm_fog_least(a, gxm_fog_least(b, c));@return fabsf(a - b);"
  "the last triangle's extent alone@b->extent[a] = gxm_fog_most(b->extent[a], extent[a]);@b->extent[a] = extent[a];"
  "the last triangle's colour alone@b->colour[a] = gxm_fog_most(b->colour[a], colour * extent[a]);@b->colour[a] = colour * extent[a];"
  "the red channel alone@prelit != NULL && c < 3@prelit != NULL && c < 1"
  "normals as recorded@length2 > 0.0f ? 1.0f / sqrtf(length2) : 0.0f@0.5f"
  "the normals left out@b->normal[i][a] = gxm_fog_most(b->normal[i][a], @b->normal[i][a] = 0.0f * gxm_fog_most(b->normal[i][a], "
  "the most prelit colour for the least@b->least[c] = gxm_fog_least(b->least[c], gxm_fog_least(p[0], gxm_fog_least(p[1], p[2])));@b->least[c] = gxm_fog_most(p[0], gxm_fog_most(p[1], p[2]));"
  "no colour taken as white@prelit != NULL ? 1.0f : 0.0f@1.0f"
  "the depth of one row@clip[12] * rows[a] + clip[13] * rows[4 + a] + clip[14] * rows[8 + a]@clip[12] * rows[a]"
  "depths that cancel between axes@through[a] = fabsf(@through[a] = ("
  "the prelit scale left out@float change = 2.0f * prelit;@float change = prelit;"
  "one light@for (int l = 0; l < 2; l++)
                if@for (int l = 0; l < 1; l++)
                if"
  "a light's direction in the world@at[0] * rows[i] + at[1] * rows[4 + i] + at[2] * rows[8 + i]) / sqrtf(size2)@at[i])"
  "an uneven placing taken as a turn@: INFINITY;
                const@: 0.0f;
                const"
  "the ambient light twice@b->least[c] + light[c]@b->least[c] + 2.0f * light[c]"
  "no fog depth taken as fog@if (!(end - start > 1e-3f)) return INFINITY;@if (!(end - start > 1e-3f)) return 0.0f;"
  "an eighth for a quarter@255.0f / 4.0f@255.0f / 8.0f"
  "the lit colour's own range left out@change = prelit;@change = 0.0f;"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r -d '' name from to <<<"$2" || true
    to=${to%$'\n'}
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/{fog,cover}.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_fog_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/fog.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_fog_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    grep -q 'past the bound' "$dir/out" || { echo "FAILED ELSEWHERE: $name"; return 1; }
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
