#!/usr/bin/env bash
# gxm_shadercache_broken.sh: gxm_shadercache_test must pass, and fail for shadercache.h with any one of these wrong. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# name @ the text @ what replaces its first match
variants=(
  "as it is@@"
  "no hash compared@if (hash == gxm_cache_hash(data, *size)) return data;@return data;"
  "written in place@if (written \&\& rename(part, path) == 0) return 1;@if (written) return 1;"
  "a failed write taken for done@written = fclose(f) == 0 \&\& written;@fclose(f); written = 1;"
  "the unfinished file left@    remove(part);@"
)
failed=0
for i in "${!variants[@]}"; do
    IFS=@ read -r name from to <<<"${variants[$i]}"; from=${from//\\/}; to=${to//\\/}
    mkdir -p "$work/$i/src/render/gxm" "$work/$i/tools/p3/tests"; cp tools/p3/tests/gxm_shadercache_test.c "$work/$i/tools/p3/tests/"
    FROM=$from TO=${to%@} python3 - src/render/gxm/shadercache.h "$work/$i/src/render/gxm/shadercache.h" <<'P' || { echo "NOT APPLIED: $name"; failed=1; continue; }
import os, sys
text = open(sys.argv[1]).read()
if os.environ['FROM'] not in text: sys.exit(1)
open(sys.argv[2], 'w').write(text.replace(os.environ['FROM'], os.environ['TO'], 1))
P
    cc -std=gnu11 -O1 -w "$work/$i/tools/p3/tests/gxm_shadercache_test.c" -o "$work/$i/test"
    passed=0; "$work/$i/test" >"$work/$i/out" 2>&1 && passed=1
    [[ $passed == $((i == 0)) ]] && echo "$name: $(tail -1 "$work/$i/out")" || { echo "WRONG: $name: $(tail -1 "$work/$i/out")"; failed=1; }
done
exit $failed
