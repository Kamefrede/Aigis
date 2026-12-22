#!/usr/bin/env bash
# gxm_ring_broken.sh: gxm_ring_test must fail for ring.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "a copy past the end@bytes > size - *used@bytes > size"
  "a refused copy that takes its room@size - *used) return NULL;@size - *used) { *used = size; return NULL; }"
  "a size that wraps@bytes > size - *used@*used + ((bytes + 15u) & ~15u) > size"
  "the last bytes never given@bytes > size@bytes >= size"
  "copies not on 16 bytes@*used += (bytes + 15u) & ~15u;@*used += bytes;"
  "the last vertex left out@high - low + 1u@high - low"
  "the span always from the first vertex@{low, high - low + 1u}@{0, high + 1u}"
  "the lowest index missed@indices[i] < low ? indices[i] : low@i == 0 ? indices[i] : low"
  "the highest index missed@indices[i] > high ? indices[i] : high@indices[i]"
  "the indices not moved@indices[i] - span.first@indices[i]"
  "no index read as a span@count == 0 ? @count == UINT32_MAX ? "
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/ring.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_ring_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/ring.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w -fsanitize=address,undefined -fno-sanitize-recover=all "$dir/tools/p3/tests/gxm_ring_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
