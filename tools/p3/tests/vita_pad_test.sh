#!/usr/bin/env bash
# vita_pad_test.sh [-v]: builds and runs vita_pad_test.c on this machine, 32-bit as the game (what it needs: rear_tap_test.sh). -v prints the tables of
# short presses, repeats and stick thresholds. Run from the repository's root.
set -euo pipefail
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
common=(-m32 -O1 -g -std=gnu11 -ffunction-sections -fdata-sections -fno-strict-aliasing)
port=("${common[@]}" -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -DP4_RENDER_PACKET=1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-missing-field-initializers
    -Wno-missing-braces -Wno-sign-compare -Iinclude -Isrc/platform)
game=("${common[@]}" -malign-double -w -Idecomp/include)
clang "${game[@]}" -c decomp/src/h_pad.c -o "$out/h_pad.o"
clang "${game[@]}" -c decomp/src/Kosaka/Field/k_fldStick.c -o "$out/k_fldStick.o"
clang "${game[@]}" -c tools/p3/tests/vita_pad_game.c -o "$out/game.o"
clang "${port[@]}" -c src/platform/os/os_posix.c -o "$out/os.o"
clang "${port[@]}" -c src/platform/pad/ps2_pad.c -o "$out/ps2_pad.o"
clang "${port[@]}" -D__vita__ -idirafter "$VITASDK/arm-vita-eabi/include" -o "$out/test" tools/p3/tests/vita_pad_test.c src/platform/config/p4cfg.c \
    src/platform/pad/walk_script.c "$out"/*.o -lSDL3 -lm -lpthread -Wl,--gc-sections
RECOMPLAUNCHER_DATA="$out/data" "$out/test" "$@"
