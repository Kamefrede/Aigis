#!/bin/sh
# izsync host tests in the p4pc-ci container (from the repository root):
#   sh tools/p3/tests/izsync_host_tests.sh [alpha|cull render sdr vag_decode ...]
# Builds and runs the port's renderer and sound host tests for x86-64 Linux with clang in the
# image. Exits 0 when every selected test passes.
set -eu
IMAGE=${IMAGE:-localhost/p4pc-ci}
root=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$root"
tests=${*:-"alpha_pass_cull render_smoke sdr vag_decode"}
script='
set -e
cd /s
for t in '"$tests"'; do
  case "$t" in
    alpha_pass_cull)
      clang -std=gnu11 -O1 -Isrc/render tools/p3/tests/alpha_pass_cull_test.c -lm -o /tmp/alpha_pass_cull_test
      /tmp/alpha_pass_cull_test ;;
    render_smoke)
      clang -std=gnu11 -O1 tools/p3/tests/render_smoke.c -lm -o /tmp/render_smoke
      /tmp/render_smoke ;;
    sdr)
      if [ ! -f src/platform/sound/hsyn_se.c ] || [ ! -f tools/p3/tests/sdr_test.c ]; then echo "sdr: skipped (needs fix/izsync-se-voice)"; continue; fi
      clang --target=x86_64-linux-gnu -DP4_PC=1 -D_FILE_OFFSET_BITS=64 -O1 -g -w -include p4pc/compat.h -std=gnu11 \
        -Iinclude -Itools/p3/tests -Isrc/platform -Isrc/platform/sound -Isrc/platform/files -Ithird_party \
        tools/p3/tests/sdr_test.c tools/p3/tests/sdr_test_stubs.c tools/p3/tests/state_dump_test_stubs.c \
        src/platform/state_dump.c src/platform/kernel_thread.c src/platform/ps2_kernel.c \
        src/platform/sound/ps2_sndcom.c src/platform/sound/sdr.c src/platform/sound/sdr_mem.c \
        src/platform/sound/spu_pitch.c src/platform/sound/hsyn_se.c src/platform/sound/hd_bank.c \
        src/platform/sound/p4snd_detmath.c src/platform/sound/vag.c src/platform/sound/p4snd_mixer.c \
        src/platform/sound/p4snd_reverb.c src/platform/files/vfs.c src/platform/files/iso9660.c \
        src/platform/gport.c src/platform/guest.c src/platform/os/os_posix.c src/platform/content_digest.c \
        -o /tmp/sdr_test -lm -lSDL3
      P4PC_VIRTUAL_CLOCK=1 P4PC_TURBO=0 /tmp/sdr_test ;;
    vag_decode)
      clang -std=gnu11 -O1 -Isrc/platform/sound tools/p3/tests/vag_decode_test.c src/platform/sound/vag.c -o /tmp/vag_decode_test
      /tmp/vag_decode_test ;;
    *) echo "unknown test $t" >&2; exit 2 ;;
  esac
done
'
exec podman run --rm --cpus=2 -v "$root":/s -w /s -e P4PC_VIRTUAL_CLOCK=1 -e P4PC_TURBO=0 "$IMAGE" bash -lc "$script"
