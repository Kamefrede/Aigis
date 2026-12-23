#!/usr/bin/env bash
# gxm_flash_broken.sh: gxm_flash_test must pass, and fail for gxm.c's fold_flashes, drop_unseen, alpha_ahead or run_box with any one of these wrong. Run from the repository's
# root; it needs gcc -m32 and VITASDK, as tools/p3vita/gxm-host/run.sh.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
mkdir "$work/sdk"
for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -s "$sdk/$name" "$work/sdk/$name"; done
# name @ the text in gxm.c @ what replaces its first match
variants=(
  "as it is@@"
  "a flash added twice@if (held != NULL && held->pass == d->pass && join_flash(held, d)) leave_out(held);@if (held != NULL && held->pass == d->pass) join_flash(held, d);"
  "a flash lost@join_flash(held, d)) leave_out(held);@1) leave_out(held);"
  "a colour without its alpha@flash->blend == 3 ? c[k] : c[k] * c[3]@c[k]"
  "a joined colour times the alpha@flash->blend == 3 ? c[k] : c[k] * c[3]@c[k] * c[3]"
  "a joined flash blended by its alpha@    flash->blend = 3;@    flash->blend = 2;"
  "flashes joined over any draw@            held = NULL;@            (void)0;"
  "flashes joined over a clear of colour@d->kind == CLEAR && d->mask == SCE_GXM_COLOR_MASK_NONE) continue;@d->kind == CLEAR) continue;"
  "flashes joined over a layer that blends@(d->fused == FUSED_LAYER && d->blend == 7)@(d->fused == FUSED_LAYER)"
  "another blend@(d->blend != 2 && d->blend != 3) ||@"
  "a flash over part of the target@quad_pixels(d, box) && box[0] == 0 && box[1] == 0 && box[2] == width && box[3] == height@quad_pixels(d, box)"
  "a whole pair that covers a part@                                      : box[0] == 0 && box[1] == 0 && box[2] == width && box[3] == height@                                      : 1"
  "a whole pair never folded@                                      : box[0] == 0 && box[1] == 0 && box[2] == width && box[3] == height@                                      : 0"
  "a shadow left out for any alpha@if (byAlpha && d->noAlpha) leave_out(d);@if (byAlpha) leave_out(d);"
  "a shadow with alpha 0 drawn@(d->date && d->kind != MESH)@d->date"
  "the alpha a shadow reads not kept@    if (d->date && wholly_unseen(d)) return;@    if (d->date) return;"
  "a shadow left out that still reads@    if (d->date && wholly_unseen(d)) return;@"
  "a run's own marks not kept@    read_alpha(a, readsBox ? d->box : whole);@    if (!d->date || !d->alphaKnown) read_alpha(a, readsBox ? d->box : whole);"
  "the unknown alpha before a run not kept@        read_alpha(beforeRun, unknown);@"
  "a seed over the shadows left out@if (left_out(i, pass, skip) || (d->date && wholly_unseen(d))) continue;@if (left_out(i, pass, skip)) continue;"
)
check() {
    local dir="$work/$1" name from to passed=0
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/tools/p3/tests" "$dir/src"
    cp -r src/render "$dir/src/"; cp tools/p3/tests/gxm_flash_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/gxm.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O1 -w -D__ARM_NEON -D_GNU_SOURCE -Itools/p3vita/gxm-host -isystem "$work/sdk" -I"$dir/src/render/packet" \
        -I"$dir/src/render/gxm" "$dir/tools/p3/tests/gxm_flash_test.c" src/render/gxm/png.c tools/p3vita/gxm-host/fake.c -lm -lpthread -o "$dir/test" ||
        { echo "NOT BUILT: $name"; return 1; }
    timeout 60 "$dir/test" >"$dir/out" 2>/dev/null && passed=1
    [[ $passed == $(($1 == 0)) ]] || { echo "WRONG: $name: passed=$passed: $(tail -1 "$dir/out")"; return 1; }
    echo "$name: $(tail -1 "$dir/out")"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
