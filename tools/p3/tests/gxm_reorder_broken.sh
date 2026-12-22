#!/usr/bin/env bash
# gxm_reorder_broken.sh: gxm_reorder_test must fail for indices.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name ~ the text in indices.h ~ what replaces its first match
variants=(
  "reordered where it was drawn from~uint16_t *out = span(w->triangles * 3u);~uint16_t *out = w->bucket->first; (void)span;"
  "reordered on its first frame~if (b->since == q->frame) return b->first;~"
  "a freed bucket still waits~if (q->wait[i].slot == slot) q->wait[i]~if (q->wait[i].slot == slot && slot < 0) q->wait[i]"
  "one freed bucket dropped of several~q->wait[i] = q->wait[--q->count];~q->wait[i++] = q->wait[--q->count];"
  "no allowance~w->triangles > left~0"
  "the allowance not used up~left -= best->triangles;~left = 0;"
  "laid out triangles not counted~q->laid += triangles;~(void)triangles;"
  "laid out triangles counted for ever~    q->laid = 0;~"
  "reordered again~if (w->bucket->reordered != NULL || ~if ("
  "the reordered indices never drawn~if (b->reordered != NULL) return b->reordered;~"
  "the draws not counted~    b->wanted++;~    b->wanted = 1;"
  "the draws counted for ever~q->wait[i].bucket->wanted = 0;~(void)0;"
  "the least valuable first~* w->bucket->wanted > best~* w->bucket->wanted < best"
  "no room taken for a span~if (out == NULL) return 0;~if (out == NULL) out = w->bucket->first;"
  "the queue not emptied~    q->count = 0;~"
)
check() {
    local dir="$work/$1" name from to
    name=${2%%~*} from=${2#*~}; to=${from#*~} from=${from%%~*}
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/indices.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_reorder_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/indices.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
start = text.index('/* When a bucket is reordered.')
if os.environ['FROM'] not in text[start:]: sys.exit(1)
open(sys.argv[1], 'w').write(text[:start] + text[start:].replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_reorder_test.c" -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 30 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name ($(tail -1 "$dir/out"))"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[i]}" & pids+=($!); done
for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
exit $failed
