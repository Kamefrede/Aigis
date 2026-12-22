#!/usr/bin/env bash
# Host test of the Vita files that stay readable after a wake (src/platform/vita/kept_file_vita.c) against a fake card, then of the test itself:
# each broken variant of the source must fail it.
#
#   tools/p3vita/kept-file-test/run.sh            (needs a host cc; the binaries go to $TMPDIR/p3vita-kept-file-test)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
source="$repo/src/platform/vita/kept_file_vita.c"
out="${TMPDIR:-/tmp}/p3vita-kept-file-test"
mkdir -p "$out"

build() { # <source> <binary>
    cc -std=gnu17 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -pthread -I"$here/fake" -I"$repo/src/platform/vita" \
        "$here/kept_file_test.c" "$1" -o "$2"
}

broken() { # <name> <sed expression>
    sed -E "$2" "$source" >"$out/$1.c"
    if cmp -s "$source" "$out/$1.c"; then
        echo "broken variant $1 changes nothing" >&2
        exit 1
    fi
    build "$out/$1.c" "$out/$1"
    if timeout 5 "$out/$1" >/dev/null 2>&1; then
        echo "broken variant $1 passes the test" >&2
        exit 1
    fi
    echo "broken variant $1: caught"
}

build "$source" "$out/kept_file_test"
timeout 60 "$out/kept_file_test" 2>"$out/log" || { tail -20 "$out/log" >&2; exit 1; }
broken no-reopen 's/^        reopen\(file, fd\);/        (void)reopen;/'
broken one-retry 's/attempt > P3VITA_KEPT_FILE_WAITS/attempt > 1/'
broken never-gives-up 's/attempt > P3VITA_KEPT_FILE_WAITS/attempt < 0/'
broken waits-first 's/first_error = result;/first_error = result; sceKernelDelayThread(1);/'
broken leaks-the-dead 's/file->users == 0/file->users < 0/'
