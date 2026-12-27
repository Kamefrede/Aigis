#!/usr/bin/env bash
# Host test of the memory card's writes that keep the last good save (src/platform/memcard/kept_save.c), then of the test itself: each broken variant of the source
# must fail it, and of the card calls on a full card (a small tmpfs in a user namespace).
#
#   tools/p3vita/kept-save-test/run.sh            (needs a host cc; the binaries go to $TMPDIR/p3vita-kept-save-test)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
source="$repo/src/platform/memcard/kept_save.c"
out="${TMPDIR:-/tmp}/p3vita-kept-save-test"
mkdir -p "$out/full"
[[ -z "${KEPT_SAVE_CARD:-}" && -w /dev/shm ]] && export KEPT_SAVE_CARD=/dev/shm

build() { # <source> <binary> [cc options...]
    cc -std=gnu17 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-builtin -D_GNU_SOURCE -I"$repo/include" \
        -I"$repo/src/platform/memcard" -Wl,--wrap=fopen,--wrap=fwrite,--wrap=fclose,--wrap=remove "$here/kept_save_test.c" "$1" -o "$2" "${@:3}"
}

broken() { # <name> <perl expression>
    perl -0pe "$2" "$source" >"$out/$1.c"
    if cmp -s "$source" "$out/$1.c"; then
        echo "broken variant $1 changes nothing" >&2
        exit 1
    fi
    build "$out/$1.c" "$out/$1" -Wno-error 2>/dev/null
    if ASAN_OPTIONS=detect_leaks=0 timeout 60 "$out/$1" >/dev/null 2>"$out/$1.log"; then
        echo "broken variant $1 passes the test" >&2
        exit 1
    fi
    grep -q '^kept_save_test:' "$out/$1.log" || { echo "broken variant $1 fails for another reason:" >&2; head -5 "$out/$1.log" >&2; exit 1; }
    echo "broken variant $1: caught, $(head -1 "$out/$1.log")"
}

full_card() {
    local memcard="$repo/src/platform/memcard"
    cc -std=gnu17 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -D_GNU_SOURCE -I"$repo/include" -I"$memcard" \
        "$here/full_card_test.c" "$memcard/ps2_memcard.c" "$memcard/save_image.c" "$source" -o "$out/full_card_test"
    KEPT_SAVE_CARD="$out/full" ASAN_OPTIONS=detect_leaks=0 unshare -rm sh -c 'mount -t tmpfs -o size=128k none "$KEPT_SAVE_CARD" && exec "$0"' "$out/full_card_test"
}

build "$source" "$out/kept_save_test"
ASAN_OPTIONS=detect_leaks=0 timeout 120 "$out/kept_save_test"

# The rest is independent: JOBS at a time.
jobs="${JOBS:-4}" running=0 failed=0
start() {
    if ((running == jobs)); then
        wait -n || failed=1
        running=$((running - 1))
    fi
    "$@" &
    running=$((running + 1))
}
start full_card
start broken in-place 's/p4_host_fopen\(part_path, "wb"\)/p4_host_fopen(path, "wb")/'
start broken one-name 's/#define WHOLE "\.new"/#define WHOLE ".part"/'
start broken no-flush 's/ \|\| p4_os_sync_file\(part\) != 0//'
start broken close-ignored 's/if \(fclose\(part\) != 0 && error == 0\)/if (fclose(part) != 0 && error < 0)/'
start broken no-finish 's/return p4_os_replace_file_durable\(whole_path, path\);/return 0;/'
start broken part-trusted 's/(if \(ends_with\(name, PART\)\) \{\n)[^\n]*\n[^\n]*\n    \}/if (0) {\n    }/; s/strlen\(WHOLE\)\] = /(ends_with(name, PART) ? 5 : 4)] = /'
start broken always-io 's/return errno != 0 \? errno : ENOSPC;/return EIO;/'
start broken short-write-unknown 's/errno != 0 \? errno : ENOSPC;/errno;/'
start broken tail-lost 's/old != NULL \? copy_old\(old, part\) : 0/0/'
start broken drops-the-only-one 's/if \(p4_host_stat\(path, &old\) == 0\) \{/{/'
while ((running > 0)); do
    wait -n || failed=1
    running=$((running - 1))
done
exit "$failed"
