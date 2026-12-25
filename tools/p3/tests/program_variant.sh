#!/bin/bash
# tools/p3/tests/program_variant_test.c on THIS host with the host compiler (64-bit, and 32-bit where -m32 links):
#   tools/p3/tests/program_variant.sh [retail.elf [patched.elf]]
# Writes only under ${TMPDIR:-/tmp}/program-variant-test-<user>.
set -eu
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
out=${TMPDIR:-/tmp}/program-variant-test-$(id -un)
mkdir -p "$out"
rc=0
for m in -m64 -m32; do
  bin=$out/t$m
  if ! ${CC:-cc} $m -std=gnu11 -O1 -g -Wall -Wextra -I"$root/include" -I"$root/src/platform/files" \
      "$root/tools/p3/tests/program_variant_test.c" "$root/src/platform/files/program_variant.c" -o "$bin" 2> "$out/cc$m.log"; then
    if [ $m = -m32 ]; then echo "program_variant.sh: no 32-bit compiler here: skipped"; continue; fi
    cat "$out/cc$m.log"; exit 1
  fi
  echo "==== $m"
  "$bin" "$@" || rc=1
done
exit $rc
