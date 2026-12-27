#!/usr/bin/env bash
# im2d_solid_test.sh: builds and runs im2d_solid_test.c, then checks that it fails with the shift on every untextured rectangle, and with it on none.
# Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
build() { gcc -std=gnu11 -Wall -Wextra -Werror -I"$1" tools/p3/tests/im2d_solid_test.c -lm -o "$work/t"; }
build src/render && "$work/t"
fails() { # NAME SED-EXPRESSION
    sed "$2" src/render/p4gl_im2d_solid.h >"$work/p4gl_im2d_solid.h"
    cmp -s "$work/p4gl_im2d_solid.h" src/render/p4gl_im2d_solid.h && { echo "no such text: $1"; exit 1; }
    build "$work"
    if "$work/t" >/dev/null; then echo "im2d_solid_test passes with $1"; exit 1; fi
}
fails "the shift on every rectangle" 's/usesFrameAlpha \&\& !fullWidth ? 0.0f : //; s/int usesFrameAlpha, int fullWidth)/int usesFrameAlpha, int fullWidth __attribute__((unused)))/; s/uint32_t nativeWidth, int usesFrameAlpha/uint32_t nativeWidth, int usesFrameAlpha __attribute__((unused))/'
fails "no shift for a full-width rectangle" 's/usesFrameAlpha \&\& !fullWidth ?/(usesFrameAlpha || fullWidth) ?/'
echo "im2d_solid_test.sh: ok"
