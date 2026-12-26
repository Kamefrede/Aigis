#!/usr/bin/env bash
# rear_tap_test.sh: builds and runs rear_tap_test.c on this machine, 32-bit as the game (it needs the i386 SDL3 of the Linux build, BUILDING.md, and VitaSDK's headers
# in $VITASDK, searched after the machine's own). Run from the repository's root.
set -euo pipefail
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
flags=(-m32 -O1 -g -std=gnu11 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-sign-compare -ffunction-sections -Iinclude -Isrc/platform)
clang "${flags[@]}" -c src/platform/os/os_posix.c -o "$out/os.o"
clang "${flags[@]}" -D__vita__ -idirafter "$VITASDK/arm-vita-eabi/include" -o "$out/test" tools/p3/tests/rear_tap_test.c src/platform/config/p4cfg.c \
    src/platform/pad/walk_script.c "$out/os.o" -lSDL3 -lm -lpthread -Wl,--gc-sections
"$out/test"
