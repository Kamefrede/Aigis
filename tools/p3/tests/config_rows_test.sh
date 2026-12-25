#!/usr/bin/env bash
# config_rows_test.sh: builds and runs config_rows_test.c on this machine, once as the desktop and once as the Vita (-D__vita__), 32-bit as the game (it needs the i386 SDL3 of
# the Linux build, BUILDING.md). Run from the repository's root.
set -euo pipefail
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
flags=(-m32 -O1 -std=gnu11 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Wall -Wextra -Wno-unused-parameter -Iinclude -Isrc/platform)
clang "${flags[@]}" -c src/platform/os/os_posix.c -o "$out/os.o"
for platform in desktop vita; do
    define=()
    [[ "$platform" == desktop ]] || define=(-D__vita__)
    clang "${flags[@]}" "${define[@]}" -o "$out/$platform" tools/p3/tests/config_rows_test.c src/platform/config/p4settings.c src/platform/config/p4cfg.c \
        src/platform/diag/p4report.c "$out/os.o" -lSDL3 -lm -lpthread
done
rc=0
for platform in desktop vita; do "$out/$platform" 2>"$out/log" || { rc=1; grep '^FAIL' "$out/log" || cat "$out/log"; }; done
exit "$rc"
