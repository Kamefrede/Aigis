#!/bin/sh
# Host-only tests of the mod API (docs/p3/MODAPI-PROOF.md): src/platform/mod/ as a 64-bit and a 32-bit program (the package parser
# must answer the same on both), the site generator's self test and the E0a checker's self test (its negative fixtures).
# Run in the p4pc-ci image from the repository root:
#   podman run --rm -v "$PWD":/s -w /s localhost/p4pc-ci sh tools/p3/tests/modapi_host_test.sh
set -e
out=${TMPDIR:-/tmp}/modapi_host_test
# The example package of Orpheus's docs/p3/MODAPI.md, and its digest.
DOC_PACKAGE='inline:orpheus-mod=0;id=example.demo;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=trace'
DOC_SHA256=c0ddc7930b2b103ce9009478551295907ae8f8c43d5dd60550a4e039b7969cb7
export DOC_PACKAGE DOC_SHA256
for m in -m64 -m32; do
  clang $m -std=gnu11 -Wall -Wextra -O1 -Iinclude -Isrc/platform/mod -include p4pc/compat.h -DP3MOD_TEST_PROVIDERS -o "$out" \
    tools/p3/tests/modapi_host_test.c src/platform/mod/p3mod_host.c src/platform/mod/p3mod_bridge.c src/platform/mod/p3mod_registry.c \
    src/platform/mod/p3mod_trace.c src/platform/mod/p3mod_broker.c src/platform/mod/modcaps.c src/platform/mod/modwire.c src/platform/content_digest.c
  echo "modapi_host_test $m:"
  "$out" | tail -n 1
  "$out" > /dev/null
done
python3 tools/p3/modapi_sites.py selftest
python3 tools/p3/modapi_e0a_check.py --selftest
