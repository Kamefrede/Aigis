#!/usr/bin/env bash
# gxm_lastframe_broken.sh: gxm_lastframe_test must fail with any one of these wrong in lastframe.h. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "no offset@return whole > 0 ? -(float)(int)(0.49f * 128.0f / (float)whole) / 255.0f : 0.0f@return 0.0f"
  "the offset not scaled by the alpha@0.49f * 128.0f / (float)whole@0.49f"
  "a whole level for the half@0.49f@0.99f"
  "a fraction of a level kept@(float)(int)(0.49f@(float)(0.60f"
  "the alpha left as a byte@*alpha = (float)whole / 128.0f;@"
  "added, not taken away@-(float)(int)@(float)(int)"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r -d '' name from to <<<"$2" || true
    to=${to%$'\n'}
    mkdir -p "$dir"
    cp tools/p3/tests/gxm_lastframe_test.c src/render/gxm/lastframe.h "$dir/"
    FROM=$from TO=$to python3 - "$dir/lastframe.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/gxm_lastframe_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
