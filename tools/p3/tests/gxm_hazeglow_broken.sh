#!/usr/bin/env bash
# gxm_hazeglow_broken.sh: gxm_hazeglow_test must pass, and fail for gxm.c's find_im3d_haze with any one of these wrong. Run from the repository's
# root; it needs gcc -m32 and VITASDK, as tools/p3vita/gxm-host/run.sh.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
mkdir "$work/sdk"
for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -s "$sdk/$name" "$work/sdk/$name"; done
# name @ the text in gxm.c @ what replaces its first match
variants=(
  "as it is@@"
  "no glow taken@(!particles && !glow)@!particles"
  "every blend of the 2D layer@SCE_GXM_PRIMITIVE_LINES && d->blend == 2;@SCE_GXM_PRIMITIVE_LINES;"
  "lines taken@d->kind == IM2D && d->primitive != SCE_GXM_PRIMITIVE_LINES && d->blend == 2@d->kind == IM2D && d->blend == 2"
  "an untested glow@(!particles && !glow) || !d->depthTest || @(!particles && !glow) || "
  "alpha that is read@if (!d->alphaUnread) return 0;@"
  "a w of its own@if (!(w > 0.0f) || v[corner[1]].pos[3] != w || v[corner[2]].pos[3] != w) return 0;@"
  "a strip walked as a list@primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? i * 3 : i;@i * 3;"
  "a fan walked as a strip@order[primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN ? 0 : first]@order[first]"
  "fine texels taken@layer && d->blend != 1 && fine > area@layer && d->blend == 4 && fine > area"
  "smoke over smoke redrawn@    const float nearer = nearer_pixels(segment)@    if (sDraws[s->first].blend == 1) return 0.0f; const float nearer = nearer_pixels(segment)"
)
check() {
    local dir="$work/$1" name from to passed=0
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/tools/p3/tests" "$dir/src"
    cp -r src/render "$dir/src/"; cp tools/p3/tests/gxm_hazeglow_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/gxm.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O1 -w -D__ARM_NEON -D_GNU_SOURCE -Itools/p3vita/gxm-host -isystem "$work/sdk" -I"$dir/src/render/packet" \
        -I"$dir/src/render/gxm" "$dir/tools/p3/tests/gxm_hazeglow_test.c" src/render/gxm/png.c tools/p3vita/gxm-host/fake.c -lm -lpthread -o "$dir/test" ||
        { echo "NOT BUILT: $name"; return 1; }
    timeout 60 "$dir/test" >"$dir/out" 2>/dev/null && passed=1
    [[ $passed == $(($1 == 0)) ]] || { echo "WRONG: $name: passed=$passed: $(tail -1 "$dir/out")"; return 1; }
    echo "$name: $(tail -1 "$dir/out")"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
