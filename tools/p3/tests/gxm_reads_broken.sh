#!/usr/bin/env bash
# gxm_reads_broken.sh: gxm_reads_test must fail for cover.h's gxm_reads_add with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text in gxm_reads_add @ what replaces its first match
variants=(
  "an empty box added@if (box[2] <= box[0] || box[3] <= box[1]) return;@"
  "the start not widened@at[k] = box[k] & ~(GXM_READS_TILE - 1);@at[k] = box[k];"
  "the start rounded up@at[k] = box[k] & ~(GXM_READS_TILE - 1);@at[k] = (box[k] + GXM_READS_TILE - 1) & ~(GXM_READS_TILE - 1);"
  "the end rounded down@(box[k + 2] + GXM_READS_TILE - 1) &@box[k + 2] &"
  "always joined@if (least > GXM_READS_GAP && r->count < GXM_READS) break;@"
  "never joined@if (least > GXM_READS_GAP && r->count < GXM_READS) break;@if (r->count < GXM_READS) break;"
  "a full set overrun@ && r->count < GXM_READS) break;@) break;"
  "the first joined, not the nearest@if (i > 0 && grown >= least) continue;@if (i > 0) continue;"
  "the joined box kept beside@r->box[--r->count]@r->box[r->count - 1]"
  "the wrong box dropped@memcpy(r->box[nearest], r->box[--r->count]@memcpy(r->box[0], r->box[--r->count]"
  "the join forgotten@memcpy(at, joined, sizeof at);@"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/cover.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_reads_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/cover.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
start = text.index('static inline void gxm_reads_add')
if os.environ['FROM'] not in text[start:]: sys.exit(1)
open(sys.argv[1], 'w').write(text[:start] + text[start:].replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_reads_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 20 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
