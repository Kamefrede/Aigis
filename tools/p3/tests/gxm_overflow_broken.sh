#!/usr/bin/env bash
# gxm_overflow_broken.sh: gxm_overflow_test must pass, and fail for gxm.c's full ring and draws with any one of these wrong. Run from the repository's
# root; it needs gcc -m32 and VITASDK, as tools/p3vita/gxm-host/run.sh.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
mkdir "$work/sdk"
for name in psp2 psp2common vitasdk shacccg_ext.h; do ln -s "$sdk/$name" "$work/sdk/$name"; done
# name @ the text in gxm.c @ what replaces its first match
variants=(
  "as it is@@"
  "a full ring ends the game@draws are left out\\n\"@draws are left out\\n\" + 0 * (sceKernelExitProcess(1), 0)"
  "a copy made without room@    if (p != NULL) memcpy(p, src, size);@    memcpy(p, src, size);"
  "a join without room@    if (stream == NULL || join.to == NULL) return i - 1u;@"
  "a whole list copied for its few triangles@gxm_vertex_span(indices, count);@{0, d->vertexBytes / sizeof(ImVertex)};"
  "a draw past the last@if (sDrawCount < MAX_DRAWS) return@if (sDrawCount < 2u * MAX_DRAWS) return"
  "draws past the last end the game@    return &sDraws[MAX_DRAWS];@    fail(\"draws\", 0); return &sDraws[MAX_DRAWS];"
)
check() {
    local dir="$work/$1" name from to passed=0
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/tools/p3/tests" "$dir/src"
    cp -r src/render "$dir/src/"; cp tools/p3/tests/gxm_overflow_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/gxm.c" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    gcc -m32 -msse2 -mfpmath=sse -std=gnu17 -O1 -w -D__ARM_NEON -D_GNU_SOURCE -Itools/p3vita/gxm-host -isystem "$work/sdk" -I"$dir/src/render/packet" \
        -I"$dir/src/render/gxm" "$dir/tools/p3/tests/gxm_overflow_test.c" src/render/gxm/png.c tools/p3vita/gxm-host/fake.c -lm -lpthread -o "$dir/test" ||
        { echo "NOT BUILT: $name"; return 1; }
    (cd "$dir" && timeout 60 ./test >out 2>/dev/null) && passed=1
    [[ $passed == $(($1 == 0)) ]] || { echo "WRONG: $name: passed=$passed: $(tail -1 "$dir/out")"; return 1; }
    echo "$name: $(tail -1 "$dir/out")"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
