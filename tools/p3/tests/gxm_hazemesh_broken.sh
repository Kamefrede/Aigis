#!/usr/bin/env bash
# gxm_hazemesh_broken.sh: gxm_hazemesh_test must fail for hazemesh.h or gxm_haze_ended with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "any light taken@>= GXM_HAZE_WASH)) return 0;@>= 0.0f)) return 0;"
  "the alpha left out@gxm_minf(v->col[c], 1.0f) * gxm_minf(v->col[3], 1.0f)@gxm_minf(v->col[c], 1.0f)"
  "more light than whole counted@gxm_minf(v->col[c], 1.0f) * @v->col[c] * "
  "two channels looked at@c < 3; c++@c < 2; c++"
  "a side short on the left@box[0] > -1.0f || @"
  "a side short above@ || box[1] > -1.0f@"
  "a side short on the right@box[2] < 1.0f || @"
  "a side short below@ || box[3] < 1.0f@"
  "a corner inside the box@(p[0] != box[0] && p[0] != box[2])@0"
  "a depth of its own@if (v->pos[3] != 1.0f) return 0;@"
  "any two triangles@left[0] * left[1] == 8u@1"
  "any run taken@passes && worthSolids@passes"
  "the meshes never put back@GXM_HAZE_TAKEN : GXM_HAZE_AGAIN@GXM_HAZE_TAKEN : GXM_HAZE_LEFT"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/*.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_hazemesh_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir"/src/render/gxm/haze{mesh,join}.h <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
for path in sys.argv[1:]:
    text = open(path).read()
    if os.environ['FROM'] in text:
        open(path, 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
        sys.exit(0)
sys.exit(1)
P
    cc -std=gnu11 -O2 -w "$dir/tools/p3/tests/gxm_hazemesh_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
