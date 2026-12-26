#!/usr/bin/env bash
# gxm_meshalpha_broken.sh: gxm_meshalpha_test must pass, and fail for gxm.c with any one of these wrong. Run from the repository's root; it needs
# gcc -m32 and VITASDK, as tools/p3vita/gxm-host/run.sh.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
mkdir "$work/sdk"
for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -s "$sdk/$name" "$work/sdk/$name"; done
# name @ the text in gxm.c @ what replaces its first match
variants=(
  "as it is@@"
  "the pass by the frame's alpha left out@envAddsByFrame = (mat->envAlpha & 0xffu) == 0x58u@envAddsByFrame = 0"
  "the map added whole@p->blend = envAdds ? 3 : 7;@p->blend = 3;"
  "a mesh no reader of the frame's alpha@    if (!d->date && !reads_dest_alpha(d)) return;@    if (!d->date && (d->kind == MESH || !reads_dest_alpha(d))) return;"
  "the box it reads forgotten@        if (reads_dest_alpha(p)) reach_box(p);@"
  "a black pass drawn after a whole shadow@(black && shadow_holds_alpha(&base, &m->state))@0"
  "a cutout shadow's black pass left out@.mode == ALPHA_TEST_OFF;@.mode != 99;"
  "depth alone drawn with its colour@if (test.onePass == ONE_PASS_DEPTH_ONLY) d->mask = SCE_GXM_COLOR_MASK_NONE;@"
  "depth alone shaded@        if (d->onePass == ONE_PASS_DEPTH_ONLY) {@        if (0) {"
  "a map lost after depth alone@if (base->onePass == ONE_PASS_DEPTH_ONLY) p->mask@if (0) p->mask"
  "a shadow drawn with no alpha test@d->testMode = d->date && test.mode == ALPHA_TEST_TWO_PASS ? ALPHA_TEST_DISCARD : test.mode;@d->testMode = d->date ? ALPHA_TEST_OFF : test.mode;"
  "a shadow that writes no alpha closing its pixel@(d->mask & SCE_GXM_COLOR_MASK_A) != 0 ? SCE_GXM_STENCIL_OP_ZERO@1 ? SCE_GXM_STENCIL_OP_ZERO"
  "a faint shadow left out@d->blend == 1 && alphaMax == 0.0f;@d->blend == 1;"
  "a shadow that fails in part left out@!d->failRgbOnly && alphaMax <=@alphaMax > 0.0f || alphaMax <="
  "the map in the material's colour alone@    oCol = float4(c.rgb * u[9].rgb, u[9].a);\\n\";@    oCol = u[9];\\n\";"
  "the map of a lit mesh without its lights@? skin | lit | fog | MV_ENV :@? skin | fog | MV_ENV :"
  "a black pass read by the frame's alpha@if (envAddsByFrame && black) {@if (0) {"
)
check() {
    local dir="$work/$1" name from to passed=0
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/tools/p3/tests" "$dir/src"
    cp -r src/render "$dir/src/"; cp tools/p3/tests/gxm_meshalpha_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/gxm.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O1 -w -D__ARM_NEON -D_GNU_SOURCE -Itools/p3vita/gxm-host -isystem "$work/sdk" -I"$dir/src/render/packet" \
        -I"$dir/src/render/gxm" "$dir/tools/p3/tests/gxm_meshalpha_test.c" src/render/gxm/png.c tools/p3vita/gxm-host/fake.c -lm -lpthread -o "$dir/test" ||
        { echo "NOT BUILT: $name"; return 1; }
    timeout 60 "$dir/test" >"$dir/out" 2>/dev/null && passed=1
    [[ $passed == $(($1 == 0)) ]] || { echo "WRONG: $name: passed=$passed: $(tail -1 "$dir/out")"; return 1; }
    echo "$name: $(tail -1 "$dir/out")"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
