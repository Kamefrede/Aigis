#!/usr/bin/env bash
# gxm_testpair_broken.sh: gxm_testpair_test must pass, and fail in each of its broken variants. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
for v in 0 1 2 3 4 5 6 7; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -DBROKEN=$v tools/p3/tests/gxm_testpair_test.c -lm -o "$work/t$v"
    if "$work/t$v" >"$work/log" 2>&1; then passed=1; else passed=0; fi
    [[ $passed == $((v == 0)) ]] || { echo "variant $v: passed=$passed"; tail -2 "$work/log"; exit 1; }
done
# gxm_pair_pixels in NEON, over the host's stand-in for arm_neon.h, and that with one line wrong: name @ the text @ what replaces it
cp -r src/render/gxm "$work/gxm"
neon() { sed "s#../../../src/render/gxm/#$1/#" tools/p3/tests/gxm_testpair_test.c >"$work/neon.c"; cc -std=gnu11 -O2 -w -D__ARM_NEON -Itools/p3vita/gxm-host "$work/neon.c" -lm -o "$work/neon"; "$work/neon" >"$work/log" 2>&1; }
neon "$work/gxm" || { echo "the NEON half fails"; tail -2 "$work/log"; exit 1; }
wrongs=(
  "no Newton step@    over = vmulq_f32(over, vrecpsq_f32(w, over));
    over = vmulq_f32(over, vrecpsq_f32(w, over));@"
  "the near plane at the eye@vcgeq_f32(vaddq_f32(zw.val[0], w), vdupq_n_f32(0.0f))@vcgtq_f32(w, vdupq_n_f32(0.0f))"
  "behind the eye@vcgtq_f32(w, vdupq_n_f32(0.0f))@vcgtq_f32(w, vdupq_n_f32(-9.0f))"
  "the box off the target@vmin_f32(high, size)@high"
  "the area of a square@whole = 0.5f * fabsf(vget@whole = fabsf(vget"
  "a row's last texels left out@vld1q_u8(texel + count - 16)@vld1q_u8(texel)"
  "a row's first texels left out@x + 16 < count@x + 32 < count"
  "the high half of 16 left out@vpmin_u8(vget_low_u8(least), vget_high_u8(least))@vpmin_u8(vget_low_u8(least), vget_low_u8(least))"
  "the texture's far side left out@gxm_pair_row(row, count[0] - right, range);@"
  "never the box@return whole < box ? whole : box;@return whole;"
)
for wrong in "${wrongs[@]}"; do
    IFS=@ read -r -d '' name from to _ <<<"$wrong@" || true
    FROM=$from TO=$to python3 - src/render/gxm/testpair.h "$work/gxm/testpair.h" <<'P' || { echo "NOT APPLIED: $name"; exit 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[2], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    if neon "$work/gxm"; then echo "NOT CAUGHT: $name"; exit 1; fi
    grep -q "Assertion" "$work/log" || { echo "FAILED ELSEWHERE: $name"; cat "$work/log"; exit 1; }
done
echo "gxm_testpair_test passes; 7 broken variants fail, and ${#wrongs[@]} of its NEON half"
