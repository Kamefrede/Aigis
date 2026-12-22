#!/usr/bin/env bash
# gxm_inline_math_test.sh: the Vita's renderer calls no fminf or fmaxf of newlib's, which classify both operands in two more calls: they were
# up to half of a 24 M instruction frame when a scene's meshes came in (boss flip 2661). cover.h has gxm_minf and gxm_maxf. Run from the
# repository's root.
set -euo pipefail
if grep -nE '\bf(min|max)f\(' src/render/gxm/*.c src/render/gxm/*.h; then echo "gxm_inline_math_test: use gxm_minf and gxm_maxf"; exit 1; fi
echo "gxm_inline_math_test: ok"
