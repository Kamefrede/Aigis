#!/usr/bin/env bash
# gxm_maps_broken.sh: gxm_maps_test must fail for maps.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "a drawn map taken as clear@held->clear = clear != NULL;@held->clear |= clear != NULL;"
  "another colour skipped@ && memcmp(held->colour, clear, sizeof held->colour) == 0@"
  "alpha not compared@memcmp(held->colour, clear, sizeof held->colour)@memcmp(held->colour, clear, 12)"
  "a fresh target taken as clear@held->clear && memcmp@memcmp"
  "the colour not kept@if (clear != NULL) memcpy(held->colour, clear, sizeof held->colour);@"
  "never skipped@sizeof held->colour) == 0) return 0;@sizeof held->colour) == 0) return 1;"
  "a gap joined@if ((rows + lowest) & rows) continue;@"
  "a row drawn twice@if (rows & row) break;@"
  "a map of the scene sampled@if (rows & sampled) break;@"
  "only the pass's own reads counted@sampled |= pass[n].sampled;@sampled = pass[n].sampled;"
  "five maps in a scene@#define GXM_MAPS_JOINED 4@#define GXM_MAPS_JOINED 5"
  "a target elsewhere joined@ && pass[n].row >= 0@"
  "the first pass's row taken as the lowest@for (*top = 0; !(rows >> *top & 1u);) ++*top;@"
  "a run ended by a gap filled later@if ((rows + lowest) & rows) continue;@if ((rows + lowest) & rows) break;"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/maps.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_maps_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/maps.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w -fsanitize=undefined -fno-sanitize-recover=all "$dir/tools/p3/tests/gxm_maps_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
