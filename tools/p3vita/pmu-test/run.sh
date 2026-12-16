#!/usr/bin/env bash
# Host test of the Vita build's clean-span logic for the CPU counters (src/platform/vita/pmu_span.c, #79): which spans count for a thread, the 32-bit
# counter wrap, and the line the game prints.
#
#   tools/p3vita/pmu-test/run.sh            (needs a host cc; the binary goes to $TMPDIR/p3vita-pmu-test)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
out="${TMPDIR:-/tmp}/p3vita-pmu-test"
mkdir -p "$out"

cc -std=gnu17 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I"$repo/src/platform/vita" \
  "$here/pmu_span_test.c" "$repo/src/platform/vita/pmu_span.c" -o "$out/pmu_span_test"
"$out/pmu_span_test"
