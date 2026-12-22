#!/usr/bin/env bash
# gxm_join_broken.sh: gxm_join_test must fail for join.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name | the text in join.h | what replaces its first match
variants=(
  "no room for rounding|GXM_JOIN_ROUNDING 0.25f|GXM_JOIN_ROUNDING 0.0f"
  "right edge short|- high) + 1.0f;|- high);"
  "y not turned over|-y < y0 ? -y : y0|y < y0 ? y : y0"
  "w left out|v[i].pos[0] / v[i].pos[3]|v[i].pos[0]"
  "a vertex behind the eye trusted|v[i].pos[3] > 0.0f && |"
  "a fifth vertex ignored| \|\| count > 4u|"
  "apart when one side crosses|b.x0 >= a.x1|b.x0 >= a.x0"
  "strips not kept apart|strip && j->count != 0|0"
  "strip's bridge one index short|        j->to[j->count++] = j->last;|"
  "next draw's vertices from 0|j->vertices += vertices;|"
  "bridge without the vertices before|(uint16_t)(j->vertices + indices[0])|indices[0]"
)
check() {
    local dir="$work/$1" name from to
    IFS='|' read -r name from to <<<"${2//\\|/$'\x01'}"
    from=${from//$'\x01'/|} to=${to//$'\x01'/|}
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/*.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_join_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/join.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_join_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if "$dir/test" >"$dir/out"; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name ($(head -1 "$dir/out"))"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[i]}" & pids+=($!); done
for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
exit $failed
