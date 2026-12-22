#!/usr/bin/env bash
# gxm_again_broken.sh: gxm_again_test must pass, and fail for gxm.c's fold_again with any one of these wrong. Run from the repository's
# root; it needs gcc -m32 and VITASDK, as tools/p3vita/gxm-host/run.sh.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
mkdir "$work/sdk"
for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -s "$sdk/$name" "$work/sdk/$name"; done
# name @ the text in gxm.c @ what replaces its first match
variants=(
  "as it is@@"
  "a colour that differs@memcmp(a->vertices, b->vertices, a->vertexBytes) == 0 && @"
  "a texture that differs@memcmp(a->vertices, b->vertices, a->vertexBytes) == 0 && memcmp(&a->texture, &b->texture, sizeof a->texture) == 0@memcmp(a->vertices, b->vertices, a->vertexBytes) == 0"
  "other triangles@ && memcmp(a->indices, b->indices, a->indexCount * sizeof *a->indices) == 0@"
  "another target@return a->pass == b->pass && a->primitive@return a->primitive"
  "another depth test@a->primitive == b->primitive && a->depthTest == b->depthTest && a->cull@a->primitive == b->primitive && a->cull"
  "the blend of the first pass ignored@whole_layer(d, 1)@whole_layer(d, d->blend)"
  "the blend of the second pass ignored@whole_layer(d + count, 2)@whole_layer(d + count, d[count].blend)"
  "a tested layer@d->kind == IM2D && d->blend == blend && d->testMode == ALPHA_TEST_OFF@d->kind == IM2D && d->blend == blend"
  "a fogged layer@ | d->depthWrite | d->fog) &&@ | d->depthWrite) &&"
  "a layer with a factor@d->fix == 1.0f && d->seen == NULL && textured@d->seen == NULL && textured"
  "a layer writing alpha alone@ && d->mask == SCE_GXM_COLOR_MASK_ALL && d->clip == CLIP_NONE &&@ && d->clip == CLIP_NONE &&"
  "a layer fused already@d->feedback | d->fused | d->alphaAlone | d->cellRuns@d->feedback | d->alphaAlone | d->cellRuns"
  "halves that overlap@if (!gxm_rect_pixels(p, (float)width, (float)height, box)) continue;@(void)box;"
  "halves not taken@sDraws[i].indexCount) == 1u ? 2u : 1u@sDraws[i].indexCount) == 1u ? 1u : 1u"
  "the second half's pass left@sDraws[k + count].fused = FUSED_AGAIN@sDraws[i + count].fused = FUSED_AGAIN"
)
check() {
    local dir="$work/$1" name from to passed=0
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/tools/p3/tests" "$dir/src"
    cp -r src/render "$dir/src/"; cp tools/p3/tests/gxm_again_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/gxm.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O1 -w -D__ARM_NEON -D_GNU_SOURCE -Itools/p3vita/gxm-host -isystem "$work/sdk" -I"$dir/src/render/packet" \
        -I"$dir/src/render/gxm" "$dir/tools/p3/tests/gxm_again_test.c" src/render/gxm/png.c tools/p3vita/gxm-host/fake.c -lm -lpthread -o "$dir/test" ||
        { echo "NOT BUILT: $name"; return 1; }
    timeout 60 "$dir/test" >"$dir/out" 2>/dev/null && passed=1
    [[ $passed == $(($1 == 0)) ]] || { echo "WRONG: $name: passed=$passed: $(tail -1 "$dir/out")"; return 1; }
    echo "$name: $(tail -1 "$dir/out")"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
