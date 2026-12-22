#!/usr/bin/env bash
# im_sampler_test.sh: builds and runs im_sampler_test.c, then checks that it fails without the rule it guards. Run from the repository's root.
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
build() { # IM-SOURCE STATE-SOURCE
    gcc -m32 -std=gnu11 -Wall -ffunction-sections -fdata-sections -Wl,--gc-sections -include include/p4pc/guest.h -Isrc/render -Isrc/render/packet -Iinclude \
        tools/p3/tests/im_sampler_test.c "$1" "$2" -lm -o "$work/t"
}
build src/render/p4rw_im.c src/render/p4rw_state.c && "$work/t"
fails() { # NAME IM-SOURCE STATE-SOURCE
    build "$2" "$3" 2>/dev/null
    if "$work/t" >/dev/null; then echo "im_sampler_test passes with $1"; exit 1; fi
}
sed 's/: p4gl_im_sampler(state->texture);/: state->filter | state->addressU << 8 | state->addressV << 12;/' src/render/p4rw_im.c >"$work/im.c"
cmp -s "$work/im.c" src/render/p4rw_im.c && { echo "no such text: the packet path's sampler"; exit 1; }
fails "the render states alone on the packet path" "$work/im.c" src/render/p4rw_state.c
sed 's/cType & 0x0Fu) == 5u/cType \& 0x0Fu) == 15u/' src/render/p4rw_state.c >"$work/state.c"
cmp -s "$work/state.c" src/render/p4rw_state.c && { echo "no such text: the camera texture's clamp"; exit 1; }
fails "no clamp of camera textures" src/render/p4rw_im.c "$work/state.c"
echo "im_sampler_test.sh: ok"
