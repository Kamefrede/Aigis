#!/usr/bin/env bash
# gxm_quadholds_broken.sh: gxm_quadholds_test must fail for cover.h's gxm_quad_holds with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text in gxm_quad_holds @ what replaces its first match
variants=(
  "a corner behind the eye taken@if (!(p[k][3] > 0.0f)) return 0;@"
  "no shared edge asked@if (shared != 4 || alone[0] < 0 || alone[1] < 0) return 0;@if (alone[0] < 0 || alone[1] < 0) return 0;"
  "one way round only@turn > 0.0f ? 1.0f : -1.0f@1.0f"
  "an edge left out@for (int e = 0; e < 4; e++)@for (int e = 0; e < 3; e++)"
  "two corners of the box alone@for (int c = 0; c < 4; c++)@for (int c = 0; c < 2; c++)"
  "one column of the box alone@box[(c & 1) * 2]@box[0]"
  "no margin@>= margin)@>= 0.0f)"
  "the corners out of order@at[alone[1]], at[last]}@at[last], at[alone[1]]}"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/cover.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_quadholds_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/cover.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
start = text.index('static inline int gxm_quad_holds')
if os.environ['FROM'] not in text[start:]: sys.exit(1)
open(sys.argv[1], 'w').write(text[:start] + text[start:].replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_quadholds_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 20 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
