#!/usr/bin/env bash
# Host test of a movie across a wake whose memory card comes back late (movie_wake_test.c), then of the test itself: each broken variant must fail it.
#
#   tools/p3vita/movie-wake-test/run.sh       (needs a host cc that can build for i386; the binaries go to $TMPDIR/p3vita-movie-wake-test)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
out="${TMPDIR:-/tmp}/p3vita-movie-wake-test"
sound="$repo/src/platform/sound"
includes=(-I"$repo/include" -I"$repo/src" -I"$sound" -I"$repo/src/movie" -I"$repo/src/platform/files" -I"$repo/src/platform/vita" -I"$here/../kept-file-test/fake")
# i386: guest addresses are pointers there. The mixer without a device renders when the test says so.
flags=(-m32 -no-pie -std=gnu17 -O1 -g -D__vita__ -DP4SND_HEADLESS)
mkdir -p "$out"

for source in "$repo/src/movie/mwply.c" "$sound/p4snd_mixer.c" "$sound/p4snd_detmath.c" "$sound/p4snd_reverb.c" "$sound/vag.c"; do
    cc "${flags[@]}" -w "${includes[@]}" -c "$source" -o "$out/$(basename "$source" .c).o"
done
cc "${flags[@]}" -Wall -Wextra -Werror "${includes[@]}" -c "$here/movie_wake_test.c" -o "$out/movie_wake_test.o"

build() { # <movie_audio.c> <kept_file_vita.c> <binary>. Unresolved: Golden mode, settings and tiled pictures, which the PS2 movie path never calls.
    cc "${flags[@]}" -Wall -Wextra "${includes[@]}" -I"$out" "$1" "$2" "$out"/{movie_wake_test,mwply,p4snd_mixer,p4snd_detmath,p4snd_reverb,vag}.o \
        -Wl,--unresolved-symbols=ignore-all -pthread -lm -o "$3"
}

broken() { # <name> <movie_audio|kept_file> <sed expression>
    local audio="$sound/movie_audio.c" file="$repo/src/platform/vita/kept_file_vita.c" source
    source="$audio"
    if [ "$2" = kept_file ]; then source="$file"; fi
    sed -E -e "$3" "$source" >"$out/$1.c"
    if cmp -s "$source" "$out/$1.c"; then
        echo "broken variant $1 changes nothing" >&2
        exit 1
    fi
    sed -i 's|"\.\./vita/|"|' "$out/$1.c"
    if [ "$2" = kept_file ]; then file="$out/$1.c"; else audio="$out/$1.c"; fi
    build "$audio" "$file" "$out/$1"
    if timeout 60 "$out/$1" >"$out/$1.log" 2>&1; then
        echo "broken variant $1 passes the test" >&2
        exit 1
    fi
    echo "broken variant $1: caught"
}

build "$sound/movie_audio.c" "$repo/src/platform/vita/kept_file_vita.c" "$out/test"
timeout 60 "$out/test" 2>"$out/log"
broken no-hold movie_audio 's/^    hold_while_card_is_away\(\);/    (void)hold_while_card_is_away;/'
broken never-plays-again movie_audio 's/!= play\)/> play)/'
broken stays-away-after-a-wake kept_file '/works again/!{/if \(attempt > 0\)/{n;d}}'
broken stays-away-after-giving-up kept_file '/P3VITA_KEPT_FILE_WAITS\) \{/{n;d}'
