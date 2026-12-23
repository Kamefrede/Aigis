#!/usr/bin/env bash
# gxm_cover_broken.sh: gxm_cover_test must fail for cover.h's bounds of boxes and spheres with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text in cover.h @ what replaces its first match
variants=(
  "a side of x lost@by[0] = gxm_lanes_sub(x, w)@by[0] = gxm_lanes_sub(none, w)"
  "a side of y turned@by[3] = gxm_lanes_sub(gxm_lanes_sub(none, y), w)@by[3] = gxm_lanes_sub(y, w)"
  "a term of the palette lost@    through[2] = GXM_THROUGH(2);@    through[2] = GXM_THROUGH(1);"
  "the translation lost@    through[3] = GXM_THROUGH(3);@    through[3] = gxm_lanes_all(0.0f);"
  "the farthest corner for the nearest@least = gxm_lanes_add(least, gxm_lanes_min(@least = gxm_lanes_add(least, gxm_lanes_max("
  "a box's ends swapped@low = gxm_lanes_add(low, gxm_lanes_min(a, b))@low = gxm_lanes_add(low, gxm_lanes_max(a, b))"
  "the spheres as points@*extent = gxm_lanes_mul(gxm_lanes_root(length2), gxm_lanes_all(s->radius))@*extent = gxm_lanes_all(0.0f)"
  "the last sphere alone@least = gxm_lanes_min(least, gxm_lanes_sub(at, extent))@least = gxm_lanes_sub(at, extent)"
  "the least weight alone@low = gxm_lanes_add(gxm_lanes_min(gxm_lanes_mul(weightMin, low), gxm_lanes_mul(weightMax, low)), by[3])@low = gxm_lanes_add(gxm_lanes_mul(weightMin, low), by[3])"
  "a skin over its nearest w alone@left = gxm_lanes_min(left, gxm_lanes_min(gxm_lanes_mul(low, near), gxm_lanes_mul(low, far)))@left = gxm_lanes_min(left, gxm_lanes_mul(low, near))"
  "the last bone alone@right = gxm_lanes_max(right, gxm_lanes_max(@right = (gxm_lanes_max("
  "a skin behind the eye bounded@return w[2] > 1e-6f;@return 1;"
  "a box seen without the view's constants@GxmLanes low = gxm_lanes_add(through[3], by[3]), high = low;@GxmLanes low = through[3], high = low;"
  "a run's box dropped when its bone changes@box[held][0] = gxm_point_min(box[held][0], lo), box[held][1] = gxm_point_max(box[held][1], hi);@"
  "the runs' weights lost@if (most > 0) {@if (0) {"
  "every camera the same@return differ == 0;@return 1;"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/cover.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_cover_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/cover.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_cover_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
