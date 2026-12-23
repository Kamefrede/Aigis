#!/usr/bin/env bash
# gxm_indices_broken.sh: gxm_indices_test must fail for indices.h, or support.h's scan of dead texels, with any one of these wrong, and pass
# as it is in plain C and in vectors. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# file @ name @ the text @ what replaces its first match
variants=(
  "indices@an odd last triangle counted twice@solid -= (uint32_t)gxm_solid(triangles - 6, prelit);@;"
  "indices@a solid triangle among the others' most@vmax_u8(high, vbic_u8(hi, isSolid))@vmax_u8(high, hi)"
  "indices@opaque by one vertex of all@const uint32_t shared = vget_lane_u32(all, 0) & @const uint32_t shared = vget_lane_u32(all, 0) | "
  "indices@a change of material passed by@(vget_lane_u32(half, 0) | vget_lane_u32(half, 1)) != 0u@vget_lane_u32(half, 0) != 0u"
)
vectors="-D__ARM_NEON -Itools/p3vita/gxm-host"
check() {
    local dir="$work/$1" file name from to
    IFS=@ read -r -d '' file name from to <<<"$2" || true
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/*.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_indices_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%$'\n'} python3 - "$dir/src/render/gxm/$file.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=gnu11 -O1 -w $vectors "$dir/tools/p3/tests/gxm_indices_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
failed=0
for flags in "" "$vectors"; do
    cc -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-maybe-uninitialized $flags tools/p3/tests/gxm_indices_test.c -lm -o "$work/whole"
    "$work/whole" || failed=1
done
pids=()
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
