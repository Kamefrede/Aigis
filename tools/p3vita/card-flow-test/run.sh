#!/usr/bin/env bash
# Host test of a whole save and load on a card that fails (card_flow_test.c): the game's own steps on the port's card code.
#
#   tools/p3vita/card-flow-test/run.sh            (needs a clang that builds for i386; the binaries go to $TMPDIR/p3vita-card-flow-test)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../../.." && pwd)"
memcard="$repo/src/platform/memcard"
out="${TMPDIR:-/tmp}/p3vita-card-flow-test"
mkdir -p "$out"
[[ -z "${CARD_FLOW_DIR:-}" && -w /dev/shm ]] && export CARD_FLOW_DIR=/dev/shm

python3 "$here/game_side.py" "$repo" "$out"
# 32 bits: the game's code keeps addresses in 32-bit words. Its log lines go nowhere.
clang -m32 -std=gnu11 -w -g -fno-pie -Dprintf=quiet_printf -I"$repo/decomp/include" -c "$out/h_memcard.c" -o "$out/h_memcard.o"
clang -m32 -std=gnu11 -w -g -fno-pie -c "$out/verify.c" -o "$out/verify.o"

build() { # <ps2_memcard.c> <binary>
    clang -m32 -no-pie -fno-pie -std=gnu17 -w -g -O1 -fno-builtin -D_GNU_SOURCE -I"$repo/include" -I"$memcard" \
        -Wl,--wrap=fopen,--wrap=fwrite,--wrap=fread,--wrap=fclose,--wrap=remove,--wrap=stat \
        "$here/card_flow_test.c" "$1" "$memcard"/{kept_save,save_transaction,mod_save_custody,mod_save_format,mod_save_hash,save_image}.c \
        "$out/h_memcard.o" "$out/verify.o" -o "$2"
}

parts() { # <binary>: the four parts at the same time
    local part pids=() failed=0
    for part in save wake start damaged; do
        timeout 100 "$1" "$part" >"$1.$part.log" 2>&1 &
        pids+=($!)
    done
    for part in "${pids[@]}"; do wait "$part" || failed=1; done
    return "$failed"
}

build "$memcard/ps2_memcard.c" "$out/card_flow_test"
rc=0
parts "$out/card_flow_test" || rc=1
cat "$out"/card_flow_test.{save,wake,start,damaged}.log
exit "$rc"
