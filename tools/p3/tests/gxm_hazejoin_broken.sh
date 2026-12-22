#!/usr/bin/env bash
# gxm_hazejoin_broken.sh: gxm_hazejoin_test must fail for hazejoin.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "a layer moved over any draw at full size@if (d->fullSize && commutes)@if (d->fullSize && wasOpen)"
  "the gap forgotten@run->gap = 1;@run->gap = 0;"
  "any layer joins past a gap@(!run->gap || commutes)@1"
  "added and subtracted layers in one sum@subtracts == run->subtracts && @"
  "a draw that is no layer passed over@d->fullSize || !d->layer@d->fullSize"
  "a fine layer summed@if (d->fullSize || !d->layer)@if (!d->layer)"
  "a segment not ended by another draw@run->open = 0;@"
  "subtracted layers never joined past a mesh@run->subtracts ? GXM_HAZE_SUBTRACT : GXM_HAZE_ADD@GXM_HAZE_ADD"
  "a layer over an added one in its sum@ && !covers@"
  "a coarse layer kept with fine ones@ && !d->apart@"
  "a fine layer apart from fine ones@ && fine <= area * share@"
  "coarse layers split at any fine area@segmentFine * 2.0f > segmentArea@segmentFine > 0.0f"
  "coarse layers split at every one@segmentFine * 2.0f > segmentArea && @"
  "a segment started that ends none@ | (wasOpen ? GXM_HAZE_ENDS : 0);@;"
)
check() {
    local dir="$work/$1" name from to
    IFS=@ read -r name from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/hazejoin.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_hazejoin_test.c "$dir/tools/p3/tests/"
    FROM=$from TO=$to python3 - "$dir/src/render/gxm/hazejoin.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[1], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_hazejoin_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
