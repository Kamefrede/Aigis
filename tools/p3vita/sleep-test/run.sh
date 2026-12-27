#!/usr/bin/env bash
# Host test of the clock that takes off the time the console was asleep (src/platform/vita/sleep_clock.h), then of the test itself: each broken variant must fail it.
#
#   tools/p3vita/sleep-test/run.sh            (needs a host cc; the binaries go to $TMPDIR/p3vita-sleep-test)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
source="$(cd "$here/../../.." && pwd)/src/platform/vita/sleep_clock.h"
out="${TMPDIR:-/tmp}/p3vita-sleep-test"

build() { # <name>: the header is $out/<name>/sleep_clock.h
    cc -std=gnu17 -Wall -Wextra -Werror -O1 -g -fsanitize=thread -pthread -I"$out/$1" "$here/sleep_clock_test.c" -o "$out/$1/test"
}

broken() { # <name> <sed expression>
    mkdir -p "$out/$1"
    sed -E "$2" "$source" >"$out/$1/sleep_clock.h"
    if cmp -s "$source" "$out/$1/sleep_clock.h"; then
        echo "broken variant $1 changes nothing" >&2
        exit 1
    fi
    build "$1"
    if timeout 60 "$out/$1/test" >/dev/null 2>&1; then
        echo "broken variant $1 passes the test" >&2
        exit 1
    fi
    echo "broken variant $1: caught"
}

mkdir -p "$out/good"
cp "$source" "$out/good/sleep_clock.h"
build good
timeout 60 "$out/good/test"
broken keeps-the-jump 's/^#define SLEEP_CLOCK_GAP_US .*/#define SLEEP_CLOCK_GAP_US UINT64_MAX/'
broken forgets-the-gap 's/atomic_fetch_add\(&c->slept, \*gap\);/;/'
broken takes-it-off-twice 's/atomic_load\(&c->last\) == last\)/1)/'
