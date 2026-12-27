#!/usr/bin/env bash
# gxm_camera_broken.sh: gxm_camera_test must fail for camera.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "a parallel camera divides by depth@cam->projection == 2u@0"
  "depth not centred@-(f + n) / (f - n);@0.0f;"
  "w is the depth@rows[12 + col] = col == 3 ? 1.0f : 0.0f;@rows[12 + col] = view[2][col];"
  "no view offset@if (cam->viewOffset[0] == 0.0f && cam->viewOffset[1] == 0.0f) return;@return;"
  "the offset from the eye, not depth 1@(col == 3 ? 1.0f : 0.0f);@0.0f;"
  "the offset's axes swapped@cam->viewOffset[0] / cam->viewWindow[0]@cam->viewOffset[1] / cam->viewWindow[0]"
  "a parallel camera's pixels not at their centres@        gxm_gs_centre(rows, width, height);@"
  "a perspective camera's pixels not at their centres@    gxm_gs_centre(rows, width, height);
    if (@    if ("
  "pixel centres moved left@rows[col] += rows[12 + col] / width@rows[col] -= rows[12 + col] / width"
  "pixel centres moved up@rows[4 + col] -= rows[12 + col] / height@rows[4 + col] += rows[12 + col] / height"
  "a clear joins the pass before@if (c->inPass) return 1;@return 1;"
  "a clear kept after its pass@c->held = NULL;@"
  "no surface for a cut's crossfade@r->depth == 16 || @"
  "a surface for any 16-bit texture@cameraTexture && (r->depth == 16@(r->depth == 16"
  "the shown frame as a target@cameraTexture && (@("
  "a target past the screen@ || r->width > mostWidth@"
  "pixels cut short read@ && r->pixelBytes >= (uint32_t)r->stride * (uint32_t)r->height@"
  "a pass never ends@{ c->inPass = 0; }@{ (void)c; }"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r -d '' name from to < <(printf '%s@\0' "$2")
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/camera.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_camera_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/camera.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w -Isrc/render/packet "$dir/tools/p3/tests/gxm_camera_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
