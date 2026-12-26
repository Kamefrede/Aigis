#!/usr/bin/env bash
# gxm_gouraud_broken.sh: gxm_gouraud_test must fail for gouraud.h or p4viewcut.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "colours in perspective@v->uv[0] *= q, v->uv[1] *= q;@v->uv[0] *= q, v->uv[1] *= q; for (int i = 0; i < 4; i++) v->col[i] *= q;"
  "coordinates straight across@v->uv[0] *= q, v->uv[1] *= q;@"
  "no 1 / w@v->fog = q;@v->fog = 1.0f;"
  "the depth kept@v->pos[3] = 1.0f;@"
  "no cut at all@if ((crossed >> plane & 1u) == 0) continue;@continue;"
  "the eye's plane for the near one@return p->reach * v->pos[3] + p->side * v->pos[p->axis];@return p->reach * v->pos[3] + (plane == 0 ? 0.0f : p->side * v->pos[p->axis]);"
  "the picture's own edge@return p->reach * v->pos[3]@return v->pos[3]"
  "one plane alone@plane < P4_VIEW_PLANES && count != 0; plane++) {@plane < P4_VIEW_PLANES && count != 0; plane += 6) {"
  "every mesh cut@    return P4_VIEW_NEAR_BIT;
}@    return P4_VIEW_ALL_BITS;
}"
  "a sphere's middle alone@within * within < r * r@within * within < 0.0f * r"
  "the sphere against the picture's edge@kP4ViewPlane[k].whole, n)@kP4ViewPlane[k].reach, n)"
  "the frame's 4:3 height for its width@325.0f / 320.0f, 1727.94f@229.0f / 224.0f, 1727.94f"
  "a corner lost@const int most = gxm_gouraud_most(crossed);@const int most = 4;"
  "a cut corner with the inner one's colour@in->col[i] + t * (beyond->col[i] - in->col[i])@in->col[i]"
  "a cut corner with the inner one's coordinates@in->uv[i] + t * (beyond->uv[i] - in->uv[i])@in->uv[i]"
  "half of a cut triangle@    return count;
}@    return count > 3 ? 3 : count;
}"
  "the bend without alpha@for (int i = 0; i < 4; i++) range = gxm_maxf(range, fabsf(@for (int i = 0; i < 3; i++) range = gxm_maxf(range, fabsf("
  "the bend by plain depths@const float a = sqrtf(near), b = sqrtf(far);@const float a = near, b = far;"
  "the bend of two sides@for (int k = 0; k < 3; k++) {
        const GxmImVertex *p = corner[k], *q = corner[k + 1];
        float range@for (int k = 0; k < 2; k++) {
        const GxmImVertex *p = corner[k], *q = corner[k + 1];
        float range"
  "the nearest corner of two@near = low < r ? low : r@near = low"
  "the farthest corner of two@far = high > r ? high : r@far = high"
  "corners behind the eye ruled out@if (!(near > 0.0f)) return (int)t + 1;@if (!(near > 0.0f)) continue;"
  "the share held against itself@times = apart * apart;@times = apart * apart * apart;"
  "the colours without their factor@vmulq_f32(apart, vld1q_f32(reach->scale))@vmulq_n_f32(apart, 0.1f)"
  "a light's own direction twice@vmlaq_lane_f32(colour, light0, facing, 0), light1, facing, 1)@vmlaq_lane_f32(colour, light0, facing, 0), light1, facing, 0)"
  "a unit normal@vmax_f32(vneg_f32(along), none)@vmax_f32(vmul_n_f32(vneg_f32(along), 1.0f / sqrtf(turned[0] * turned[0] + turned[1] * turned[1] + turned[2] * turned[2])), none)"
  "a byte by a rounded share@vmulq_n_f32(whole, 0x1.010102p-24f)@vmulq_n_f32(whole, 0.0f)"
  "a side by the third corner's depth@near = w[k] < w[n] ? w[k] : w[n], far = w[k] < w[n] ? w[n] : w[k];@near = w[k], far = w[k];"
  "every deep triangle asked again@if (prelit == NULL) return (int)t + 1;@return (int)t + 1;"
  "a ray's colour in perspective@return far / (near + far);@return t;"
  "the other diagonal's colour@    if (rising) {@    if (!rising) {"
  "a ray cut along the other diagonal@side[k] = rising ?@side[k] = !rising ?"
  "a ray left whole@if (alone < 0) {@if (1) {"
  "a piece of a ray lost@return GXM_GOURAUD_RAY_CORNERS;@return 6;"
  "a side split halfway across the screen@t = a / (a + b), screen@t = 0.5f, screen"
  "a split point's colour in perspective@screen = b / (a + b);@screen = a / (a + b);"
  "a side split from its first end@p->pos[3] <= q->pos[3] ? p : q, *far@1 ? p : q, *far"
  "a piece of a split lost@gxm_gouraud_split(p, &pq, r, depth - 1, out, count, room) &&
           gxm_gouraud_split@1 &&
           gxm_gouraud_split"
  "more than the room written@if (*count + 3u > room) return 0;@"
  "a depth no share@const float scale = most > 0.0f ? 1.0f / most : 1.0f;@const float scale = 1.0f;"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r -d '' name from to <<<"$2" || true
    to=${to%$'\n'}
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/*.h "$dir/src/render/gxm/"
    cp src/render/p4viewcut.h "$dir/src/render/"
    cp tools/p3/tests/gxm_gouraud_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/gouraud.h" "$dir/src/render/p4viewcut.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
for name in sys.argv[1:]:
    text = open(name).read()
    if os.environ['FROM'] in text:
        open(name, 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
        sys.exit(0)
sys.exit(1)
P
    cc -std=gnu11 -O2 -w -D__ARM_NEON -Itools/p3vita/gxm-host "$dir/tools/p3/tests/gxm_gouraud_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    grep -q '^wrong: ' "$dir/out" || { echo "FAILED ELSEWHERE: $name"; return 1; }
    echo "caught: $name"
}
# the NEON halves, over the host's stand-in for arm_neon.h
for flags in "" "-D__ARM_NEON -Itools/p3vita/gxm-host"; do
    cc -std=gnu11 -O2 -Wall -Wextra -Werror $flags tools/p3/tests/gxm_gouraud_test.c -lm -o "$work/whole"
    "$work/whole"
done
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
