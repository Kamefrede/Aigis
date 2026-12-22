#!/usr/bin/env bash
# gxm_full_broken.sh: gxm_cover_test must fail for cover.h's box of alpha 1 with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the function @ the text in it @ what replaces its first match
variants=(
  "an alpha under 1 passed over@gxm_full_after@memcpy(stain, reach, 4 * sizeof *stain);@"
  "a second stain passed over@gxm_full_after@stain[k + 2] = reach[k + 2]@(void)0"
  "a stain wiped by any rectangle@gxm_full_after@stain[0] >= rect[0] && @"
  "the parts past the stain's top taken@gxm_full_parts@{box[0], rest[3], box[2], box[3]}@{box[0], rest[1], box[2], box[3]}"
  "a part left out@gxm_full_parts@k < 4; k++) {@k < 3; k++) {"
  "small parts drawn@gxm_full_parts@pixels >= least@1"
  "an unknown alpha taken for 1@gxm_full_after@!(least >= 1.0f)@least >= 0.0f && least < 1.0f"
  "254 of 255 taken for 1@gxm_full_after@least >= 1.0f@least >= 0.99f"
  "a smaller box for a larger@gxm_full_after@ >= held@ >= 0u"
  "no box taken@gxm_full_after@memcpy(full, rect, 4 * sizeof *full)@(void)held"
  "the left side left out@gxm_full_parts@box[0] >= full[0] && @"
  "the top left out@gxm_full_parts@box[1] >= full[1] && @"
  "the right side left out@gxm_full_parts@box[2] <= full[2] && @"
  "the bottom left out@gxm_full_parts@ && box[3] <= full[3]@"
)
check() {
    local dir="$work/$1" name in from to
    IFS=@ read -r name in from to <<<"$2"
    mkdir -p "$dir/src/render/gxm" "$dir/tools/p3/tests"
    cp src/render/gxm/cover.h "$dir/src/render/gxm/"
    cp tools/p3/tests/gxm_cover_test.c "$dir/tools/p3/tests/"
    IN=$in FROM=$from TO=${to%@} python3 - "$dir/src/render/gxm/cover.h" <<'P' || { echo "NOT APPLIED: $name"; return 1; }
import os, sys
text = open(sys.argv[1]).read()
start = text.index(os.environ['IN'] + '(')
if os.environ['FROM'] not in text[start:]: sys.exit(1)
open(sys.argv[1], 'w').write(text[:start] + text[start:].replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=c11 -O2 -w "$dir/tools/p3/tests/gxm_cover_test.c" -lm -o "$dir/test" || { echo "NOT BUILT: $name"; return 1; }
    if timeout 60 "$dir/test" >"$dir/out" 2>&1; then echo "NOT CAUGHT: $name"; return 1; fi
    grep -q random_full "$dir/out" || { echo "FAILED ELSEWHERE: $name"; return 1; }
    echo "caught: $name"
}
pids=() failed=0
for i in "${!variants[@]}"; do check "$i" "${variants[$i]}" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || failed=1; done
exit $failed
