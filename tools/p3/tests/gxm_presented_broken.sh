#!/usr/bin/env bash
# gxm_presented_broken.sh: gxm_presented_test must pass, and fail for gxm.c's draws of the presented frame with any one of these wrong. Run from the repository's
# root; it needs gcc -m32 and VITASDK, as tools/p3vita/gxm-host/run.sh.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
mkdir "$work/sdk"
for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -s "$sdk/$name" "$work/sdk/$name"; done
# name @ the text in gxm.c @ what replaces its first match
variants=(
  "as it is@@"
  "the frame's own alpha read@#define FRAME_FORMAT SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR@#define FRAME_FORMAT SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR"
  "the frame being built@sceGxmTextureInitLinearStrided(&t, sLiveMem[sLiveBuffer], F@sceGxmTextureInitLinearStrided(&t, sLiveMem[(sLiveBuffer + 1) % LIVE_SURFACES], F"
  "the frame before the last@sceGxmTextureInitLinearStrided(&t, sLiveMem[sLiveBuffer], F@sceGxmTextureInitLinearStrided(&t, sLiveMem[(sLiveBuffer + 2) % LIVE_SURFACES], F"
  "the frame drawn white@slot >= 0 && sFrameAsset[slot] && sLive &&@slot >= 0 && sFrameAsset[slot] && !sLive &&"
  "the finished frame's alpha kept@        if (p > 0) {@        if (1) {"
  "a target's alpha lost@        if (p > 0) {@        if (0) {"
  "the layer left out@case 0x58u: d->blend = 7; break;@case 0x58u: d->blend = 8; break;"
)
check() {
    local dir="$work/$1" name from to passed=0
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/tools/p3/tests" "$dir/src"
    cp -r src/render "$dir/src/"; cp tools/p3/tests/gxm_presented_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/gxm.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O1 -w -D__ARM_NEON -D_GNU_SOURCE -Itools/p3vita/gxm-host -isystem "$work/sdk" -I"$dir/src/render/packet" \
        -I"$dir/src/render/gxm" "$dir/tools/p3/tests/gxm_presented_test.c" src/render/gxm/png.c tools/p3vita/gxm-host/fake.c -lm -lpthread -o "$dir/test" ||
        { echo "NOT BUILT: $name"; return 1; }
    timeout 60 "$dir/test" >"$dir/out" 2>/dev/null && passed=1
    [[ $passed == $(($1 == 0)) ]] || { echo "WRONG: $name: passed=$passed: $(tail -1 "$dir/out")"; return 1; }
    echo "$name: $(tail -1 "$dir/out")"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
