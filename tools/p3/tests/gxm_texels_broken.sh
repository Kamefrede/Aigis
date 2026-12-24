#!/usr/bin/env bash
# gxm_texels_broken.sh: gxm_texels_test must pass, and fail for gxm.c's texture pool with any one of these wrong. Run from the repository's
# root; it needs gcc -m32 and VITASDK, as tools/p3vita/gxm-host/run.sh.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
mkdir "$work/sdk"
for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -s "$sdk/$name" "$work/sdk/$name"; done
# name @ the text in gxm.c @ what replaces its first match
variants=(
  "as it is@@"
  "palettes at multiples of 16 bytes@#define SPAN_ALIGN 64@#define SPAN_ALIGN 16"
  "a block short of its first span's lead@need + lead > p->blockSize ?@need > p->blockSize ?"
  "a span that keeps no room for its header@(bytes + SPAN_HEADER + SPAN_ALIGN - 1)@(bytes + SPAN_ALIGN - 1)"
  "no merge with the span after@if (after != NULL && (uint8_t *)span + span->size == (uint8_t *)after)@if (0)"
  "no merge with the span before@if (before != NULL && (uint8_t *)before + before->size == (uint8_t *)span)@if (0)"
  "a texture freed while a frame may draw it@    sAssetBody[slot] = sAssetGpu[slot] = NULL;@    if (sAssetGpu[slot] != NULL) texels_free(sAssetGpu[slot]), sFreed[sFrameContext].entry[sFreed[sFrameContext].count - 1].gpu = NULL; sAssetBody[slot] = sAssetGpu[slot] = NULL;"
  "a width GXM may round in the pool@width % 16 == 0 ?@1 ?"
  "no block taken at the start@    if (!pool_grow(&sTexelPool, TEXEL_RESERVE - SPAN_ALIGN))@    if (0)"
)
check() {
    local dir="$work/$1" name from to passed=0
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/tools/p3/tests" "$dir/src"
    cp -r src/render "$dir/src/"; cp tools/p3/tests/gxm_texels_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/gxm.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O1 -w -D__ARM_NEON -D_GNU_SOURCE -Itools/p3vita/gxm-host -isystem "$work/sdk" -I"$dir/src/render/packet" \
        -I"$dir/src/render/gxm" "$dir/tools/p3/tests/gxm_texels_test.c" src/render/gxm/png.c tools/p3vita/gxm-host/fake.c -lm -lpthread -o "$dir/test" ||
        { echo "NOT BUILT: $name"; return 1; }
    (cd "$dir" && timeout 60 ./test >out 2>/dev/null) && passed=1
    [[ $passed == $(($1 == 0)) ]] || { echo "WRONG: $name: passed=$passed: $(tail -1 "$dir/out")"; return 1; }
    echo "$name: $(tail -1 "$dir/out")"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
