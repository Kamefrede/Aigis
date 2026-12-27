#!/usr/bin/env bash
# Host test of the sound device that is lost and opened again (audio_lost_test.c), then of the test itself: each broken variant must fail it.
#
#   tools/p3vita/audio-lost-test/run.sh       (needs a host cc and SDL3 for i386, as the Linux build does; the binaries go to $TMPDIR/p3vita-audio-lost-test)
#
# SDL_FLAGS replaces "-m32 -lSDL3", to test on another SDL3: "-I<include> <dir>/libSDL3.a".
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
sound="$repo/src/platform/sound"
out="${TMPDIR:-/tmp}/p3vita-audio-lost-test"
read -ra sdl <<<"${SDL_FLAGS:--m32 -lSDL3}"
mkdir -p "$out"

build() { # <mixer> <binary>
    cc -std=gnu17 -O1 -g -w -DP4SND_REOPENS_OUTPUT=1 -I"$repo/include" -I"$repo/src" -I"$sound" "$here/audio_lost_test.c" "$1" \
        "$sound/p4snd_detmath.c" "$sound/p4snd_reverb.c" "$sound/vag.c" "${sdl[@]}" -pthread -ldl -lm -o "$2"
}

names=() scenarios=() pids=()
broken() { # <name> <scenario that must fail> <sed expression>
    sed -E -e "$3" "$sound/p4snd_mixer.c" >"$out/$1.c"
    if cmp -s "$sound/p4snd_mixer.c" "$out/$1.c"; then
        echo "broken variant $1 changes nothing" >&2
        exit 1
    fi
    names+=("$1") scenarios+=("$2")
    build "$out/$1.c" "$out/$1" &
    pids+=($!)
}

finish() { # the background jobs so far
    local failed=0 pid
    for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
    pids=()
    if [ "$failed" = 1 ]; then
        echo "failed; the logs are in $out" >&2
        exit 1
    fi
}

must_fail() { # <name> <scenario>
    if timeout 60 "$out/$1" "$2" >"$out/$1.log" 2>&1; then
        echo "broken variant $1 passes the test" >&2
        return 1
    fi
    echo "broken variant $1: caught"
}

# The builds first: the runs are timed. The runs side by side: they mostly wait for real time to pass.
build "$sound/p4snd_mixer.c" "$out/test" &
pids+=($!)
broken never-reopens once 's/^        SDL_AddEventWatch\(output_event_watch, NULL\);/        (void)output_event_watch;/'
broken no-restart-of-sdl once 's/^    SDL_QuitSubSystem\(SDL_INIT_AUDIO\);//'
broken no-pacer late 's/^        start_pacer\(\);$//'
broken stands-still-while-it-closes once '/^        start_pacer\(\);$/d; s/^        SDL_DestroyAudioStream\(lost\);/&start_pacer();/'
broken two-renderers once 's/^    stop_pacer\(\); \/\* the stream.*//'
broken no-limit never 's/^#define REOPEN_TRIES 5/#define REOPEN_TRIES 500/'
broken no-second-chance two-sleeps 's/^            tries = 0;//'
broken closes-on-the-game-thread once 's/^    lost = g.stream;$/    lost = NULL;/'
finish

for run in "healthy 1" "once 1" "once 2" "once 3" "once 4" "once 5" "late 1" "late 2" "never 1" "dies-again 1" "busy-game 1" "busy-game 2" "two-sleeps 1"; do
    read -r scenario seed <<<"$run"
    timeout 60 "$out/test" "$scenario" "$seed" 2>"$out/$scenario-$seed.log" &
    pids+=($!)
done
for i in "${!names[@]}"; do
    must_fail "${names[i]}" "${scenarios[i]}" &
    pids+=($!)
done
finish
