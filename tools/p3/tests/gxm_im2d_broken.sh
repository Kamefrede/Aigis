#!/usr/bin/env bash
# gxm_im2d_broken.sh: gxm_im2d_test must fail for im2d.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name | the text in im2d.h | what replaces its first match
variants=(
  "255 not corrected|return gxm_four_plus(near, gxm_four_add(gxm_four_minus(p, near, over, k), near), over, (k) + 1);|(void)p; return near;"
  "edge not rounded up|edge = gxm_four_add(edge, gxm_four_less(gxm_four_times(edge, cell, 2), numerator));|"
  "border not moved out|gxm_four_atleast(edge, pixels)|gxm_four_all(0.0f)"
  "position truncated|gxm_four_sub(whole, gxm_four_less(scaled, whole))|whole"
  "rectangle ignores a side|gxm_four_differ(p.gx, gxm_four_halves(p.gx))|gxm_four_differ(p.gx, p.gx)"
  "rectangle ignores u|gxm_four_differ(u, gxm_four_halves(u))|gxm_four_differ(u, u)"
  "rectangle ignores depth|gxm_four_differ(p.z, gxm_four_dup(p.z, 0))|gxm_four_differ(p.z, p.z)"
  "rectangle ignores a colour|gxm_four_differ(colour, gxm_four_load(f[3] + 8))|gxm_four_differ(colour, colour)"
  "rectangle ignores its order|indexCount == 4 && inOrder|indexCount == 4 && (inOrder \|\| 1)"
  "rectangle not moved|u = gxm_four_plus(u, p.shiftX, per, 0);|"
  "rectangle divides by its width|* height / area|/ width"
  "no smallest area|if (fabsf(det) < 1.0f / 256.0f) continue;|"
  "a vertex moves again|if (done[k[j]]) continue;|"
  "varied by one corner|gxm_bits_or(gxm_four_differ(col, col1), gxm_four_differ(col, col2))|gxm_four_differ(col, col1)"
  "depth never varies|\|\| a->uvz[2] != b->uvz[2] \|\| a->uvz[2] != c->uvz[2]|"
  "gradient by y negated|gxm_four_minus(gxm_four_times(d2, e1, 0), d1, e2, 0);|gxm_four_minus(gxm_four_times(d1, e2, 0), d2, e1, 0);"
  "material left out|gxm_four_mul(gxm_four_load(out[i].col), tint)|gxm_four_load(out[i].col)"
)
check() {
    local dir="$work/$1" name from to
    IFS='|' read -r name from to <<<"${2//\\|/$'\x01'}"
    from=${from//$'\x01'/|} to=${to//$'\x01'/|}
    mkdir -p "$dir/src/render" "$dir/tools/p3/tests"
    cp -r src/render/gxm src/render/packet "$dir/src/render/"
    cp tools/p3/tests/gxm_im2d_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/im2d.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w -I"$dir/src/render/packet" "$dir/tools/p3/tests/gxm_im2d_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if "$dir/test" >"$dir/out"; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name ($(head -1 "$dir/out"))"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[i]}" & pids+=($!); done
for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
exit $failed
