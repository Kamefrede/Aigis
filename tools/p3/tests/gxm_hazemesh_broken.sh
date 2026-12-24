#!/usr/bin/env bash
# gxm_hazemesh_broken.sh: gxm_hazemesh_test must fail for hazemesh.h or gxm_haze_ended with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "every side an outline@side[slot].count == 1@side[slot].count != 0"
  "sides told apart by vertex@gxm_haze_same_place(a, p[n]) && gxm_haze_same_place(b, p[k])@0"
  "the material's alpha left out@ * material[3] * 255.0f@ * 255.0f"
  "alpha left out@whole * alpha@whole"
  "a doubled colour as it is@m->doubled ? 2.0f : 1.0f@1.0f"
  "a lit colour as recorded@m->lit || c == NULL@c == NULL"
  "the texel left out@texel = m->level[index]@(void)index"
  "the high half first@(x & 1) * 4@(~x & 1) * 4"
  "any run taken@passes && worthSolids@passes"
  "the meshes never put back@GXM_HAZE_TAKEN : GXM_HAZE_AGAIN@GXM_HAZE_TAKEN : GXM_HAZE_LEFT"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/{hazejoin,hazemesh,cover}.h "$dir/src/render/gxm/"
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
