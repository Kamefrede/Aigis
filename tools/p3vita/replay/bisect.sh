#!/usr/bin/env bash
# Compiles mesh variants (main.c kMeshVariants: mesh, xform, xform-mul) one per process in an installed replay app (see main.c bisect()), since a SceShaccCg "fatal internal error" fails
# every later compile in the same process. Prints a table of one result line per variant and saves it, with each run's log, in the root.
#
#   P3VITA_VITA3K=ROOT P3VITA_TITLE_ID=P3RP00001 bisect.sh VARIANT...
#
# ROOT must already have the app installed and libshacccg.suprx in pref/ur0/data. Other variables pass through to vita3k-headless.sh.
# BISECT_TIMEOUT is each run's limit in seconds (default 60).
set -euo pipefail

(($# > 0)) || { echo "usage: $0 VARIANT..." >&2; exit 2; }
here="$(cd "$(dirname "$0")" && pwd)"
root="${P3VITA_VITA3K:?set P3VITA_VITA3K to the installed Vita3K root}"
data="$root/pref/ux0/data/p3replay"
table="$root/bisect.txt"
mkdir -p "$data"
trap 'rm -f "$data/variant.txt"' EXIT

: >"$table"
for variant in "$@"; do
    printf '%s\n' "$variant" >"$data/variant.txt"
    output="$("$here/../vita3k-headless.sh" exit -t "${BISECT_TIMEOUT:-60}" 2>&1)" || true
    cp "$root/vita3k.log" "$root/bisect-$variant.log" 2>/dev/null || true
    line="$(grep -a -m1 "^variant $variant: " <<<"$output" || true)"
    printf '%s\n' "${line:-variant $variant: NO RESULT (see $root/bisect-$variant.log)}" | tee -a "$table"
done
echo "table: $table" >&2
