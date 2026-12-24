#!/usr/bin/env bash
# run.sh build OUT, or run.sh OUT CAPTURE.p3f [live|churn|replay|bench]: the replay app (tools/p3vita/replay/) with this tree's src/render/gxm/ on
# this x86 host, over a fake sceGxm (fake.c). It prints the last frame's sceGxm calls by kind, with those that set what was set, and a hash
# of every triangle with the state it is drawn in, and one of the triangles each pixel gets, in order: builds with an equal hash ask GXM for the
# same pixels. It needs gcc -m32 and VITASDK.
#   live (default)   the live path, 301 frames, each hundredth traced; the calls are the settled frame's
#   churn            the same, with every asset sent again, and the frame before's freed, each frame
#   replay, bench    the replay's variants and the GPU bench's, every draw traced (no table: it is the frames drawn last)
# GXM_HOST_CALLS=1 lists every function; GXM_HOST_TRACE=FILE writes each triangle's hash, eight bytes each, for cmp.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd) root=$(cd "$(dirname "$0")/../../.." && pwd)
if [[ $1 == build ]]; then
    out=$2 sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
    mkdir -p "$out/sdk"
    for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -sfn "$sdk/$name" "$out/sdk/$name"; done # without newlib's own headers
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O2 -w -D__ARM_NEON -D_GNU_SOURCE -I"$here" -isystem "$out/sdk" -I"$root/src/render/packet" -I"$root/src/render/gxm" \
        ${CFLAGS:-} "$root/tools/p3vita/replay/main.c" "$root/src/render/gxm/gxm.c" "$root/src/render/gxm/png.c" "$here/fake.c" -lm -lpthread -o "$out/gxm-host"
    exit
fi
out=$(cd "$1" && pwd) capture=$(realpath "$2") mode=${3:-live}
run=$(mktemp -d) && trap 'rm -rf "$run"' EXIT
data=$run/ux0:data/p3replay
mkdir -p "$data"
ln -s "$capture" "$data/date94-1583-v4fmt.p3f"
case $mode in
live | churn) echo "$mode" >"$data/live.txt" ;;
replay) export GXM_HOST_ALL=1 ;;
bench) export GXM_HOST_ALL=1; echo date94-1583-v4fmt.p3f >"$data/bench.txt" ;;
*) echo "run.sh: no mode $mode" >&2; exit 2 ;;
esac
cd "$run"
"$out/gxm-host" 2>"$out/log" || { status=$?; tail -5 "$out/log" >&2; exit $status; }
