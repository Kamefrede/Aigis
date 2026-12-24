#!/usr/bin/env bash
# gxm_sprites_broken.sh: gxm_sprites_test must fail for sprites.h, or support.h's scan of dead texels, with any one of these wrong, and pass
# as it is in plain C and in vectors. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# file @ name @ the text @ what replaces its first match
variants=(
  "sprites@a vertex past the end read@first > lastFirst@first > lastFirst + 1u"
  "sprites@the second corner's index not looked at@otherOrder |= (indices[1] - first) ^ 2u;@"
  "sprites@the third corner's index not looked at@otherOrder |= (indices[2] - first) ^ 1u;@"
  "sprites@the fourth corner's index not looked at@otherOrder |= indices[3] ^ first;@"
  "sprites@the fifth corner's index not looked at@otherOrder |= (indices[4] - first) ^ 3u;@"
  "sprites@the last corner's index not looked at@otherOrder |= indices[5] ^ indices[1];@"
  "sprites@every sprite the first@pair += GXM_SPRITE_CORNERS * 0x10001u;@"
  "sprites@depths of two corners alone@gxm_four_differ(depths, gxm_four_highs(p2, p3))@gxm_four_differ(depths, depths)"
  "sprites@the second corner's depth not looked at@gxm_four_differ(depths, gxm_four_halves(depths))@gxm_four_differ(depths, depths)"
  "sprites@the second corner's colour not looked at@gxm_four_differ(c0, c1)@gxm_four_differ(c0, c0)"
  "sprites@the third corner's colour not looked at@gxm_four_differ(c0, c2)@gxm_four_differ(c0, c0)"
  "sprites@the last corner's colour not looked at@gxm_four_differ(c0, c3)@gxm_four_differ(c0, c0)"
  "sprites@the texture's top not looked at@gxm_four_differ(gxm_two_beside(t0, t1), leftUv)@gxm_four_differ(leftUv, leftUv)"
  "sprites@the texture's bottom not looked at@gxm_four_differ(gxm_two_beside(t2, t3), rightUv)@gxm_four_differ(leftUv, leftUv)"
  "sprites@behind the camera taken@!(w > 0.0f) || @w == 0.0f || "
  "sprites@at the camera taken@!(w > 0.0f)@w < 0.0f"
  "sprites@nearer than the near plane taken@ || gxm_four_get(p0, 2) < -w@"
  "sprites@the kept miscounted@*kept = (pair@*kept = 1u + (pair"
  "sprites@the material forgotten@gxm_four_mul(c0, material)@c0"
  "sprites@the least alpha the last@leastColour = gxm_four_min(leastColour, colour)@leastColour = colour"
  "sprites@the fog forgotten@if (fog.span != 0.0f)@if (0)"
  "sprites@the triangles' areas swapped@twice[0] = fabsf(gxm_support_cross(s.at[0], s.at[2], s.at[1]))@twice[0] = fabsf(gxm_support_cross(s.at[0], s.at[3], s.at[2]))"
  "sprites@the map by the smaller triangle@s->twice[1] > s->twice[0]@s->twice[1] < s->twice[0]"
  "sprites@the map by the first triangle@const int best = s->twice[1] > s->twice[0]@const int best = 0"
  "sprites@the slopes of the other triangle@t == 0 ? 1 : 3];
    for@t == 0 ? 3 : 1];
    for"
  "sprites@no area mapped@if (!(s->twice[best] > 0.0f)) return 0;@"
  "sprites@the second corner's stray lost@gxm_maxf(strays[1], gxm_maxf(strays[2], strays[3]))@gxm_maxf(strays[2], strays[3])"
  "sprites@the third corner's stray lost@gxm_maxf(strays[2], strays[3])@strays[3]"
  "sprites@the last corner's stray lost@gxm_maxf(strays[2], strays[3])@strays[2]"
  "sprites@any stray taken@if (stray > 1.0f) return 0;@"
  "sprites@the margin forgotten@margin + stray@stray"
  "sprites@a box of three corners@gxm_two_min(gxm_two_min(a, b), gxm_two_min(c, d))@gxm_two_min(gxm_two_min(a, b), c)"
  "sprites@half a box of two corners@gxm_two_max(a, gxm_two_max(b, c))@gxm_two_max(a, b)"
  "sprites@an odd row left out@if (row < last) gxm_two_store@if (0) gxm_two_store"
  "sprites@one row past the end@row + 4 <= last@row < last"
  "sprites@rows' right ends narrowed@const GxmFour both = gxm_four(x0, -x1, x0, -x1)@const GxmFour both = gxm_four(x0, x1, x0, x1)"
  "sprites@rows not reached left at infinity@reached ? r->end[k][0] : 0.0f@r->end[k][0]"
  "support@the first live value taken for dead@longest = (GxmDeadValues){(uint8_t)first, (uint8_t)(end - first - 1), 1}@longest = (GxmDeadValues){(uint8_t)first, (uint8_t)(end - first), 1}"
  "support@a palette with no dead value scanned@if (!dead.known) return 0;@"
  "support@the high texel of a byte not looked at@vorrq_u8(vcgtq_u8(vsubq_u8(vandq_u8(texels, low), first), span), vcgtq_u8(vsubq_u8(vshrq_n_u8(texels, 4), first), span))@vcgtq_u8(vsubq_u8(vandq_u8(texels, low), first), span)"
  "support@half a block looked at@vorr_u32(vget_low_u32(words), vget_high_u32(words))@vget_low_u32(words)"
  "support@a block from the right one texel off@x - count - block + 1 : x + count;@x - count - block : x + count;"
  "support@a block past the row's end@x + count + block <= w@x + count < w"
)
vectors="-D__ARM_NEON -Itools/p3vita/gxm-host"
check() {
    local dir="$work/$1" file name from to
    IFS=@ read -r -d '' file name from to <<<"$2" || true
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/*.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_sprites_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%$'\n'} python3 - "$dir/src/render/gxm/$file.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=gnu11 -O1 -w $vectors "$dir/tools/p3/tests/gxm_sprites_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
failed=0
for flags in "" "$vectors"; do
    cc -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-maybe-uninitialized $flags tools/p3/tests/gxm_sprites_test.c -lm -o "$work/whole"
    "$work/whole" || failed=1
done
pids=()
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
