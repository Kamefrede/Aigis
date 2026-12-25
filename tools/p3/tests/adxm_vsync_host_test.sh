#!/bin/sh
# Host test of the CRI vsync handshake and the async loader it lets run (tools/p3/tests/adxm_vsync_test.c): the EE return values of the port's thread kernel, the
# loader under late frames of several lengths, and a stray wakeup of the game thread. Without the fix the loader starves for ever.
# Run in the p4pc-ci image from the repository root:
#   podman run --rm -v "$PWD":/s -w /s localhost/p4pc-ci sh tools/p3/tests/adxm_vsync_host_test.sh
set -e
out=${TMPDIR:-/tmp}/adxm_vsync_test
clang --target=x86_64-linux-gnu -m64 -std=gnu11 -O1 -g -w -fPIE -pie -DP4_PC=1 -DP4_GUEST_CHECK=1 -D_FILE_OFFSET_BITS=64 -Iinclude -include p4pc/compat.h \
  tools/p3/tests/adxm_vsync_test.c src/cri/adxm.c src/cri/cri_glue.c src/platform/kernel_thread.c src/platform/ps2_kernel.c src/platform/guest.c \
  src/platform/gport.c src/platform/os/os_posix.c tools/p3/tests/state_dump_test_stubs.c src/platform/state_dump.c -o "$out" -lm -lpthread
rc=0
run() {
  echo "== $1 LATE=$2"
  P4PC_LATE_FRAME_TEST=$2 timeout 60 "$out" "$1" >"$out.log" 2>&1 || rc=1
  grep -v "queued wakeup" "$out.log" | tail -n 6 | cut -c1-200
  echo "guard messages: $(grep -c 'a queued wakeup ended the wait' "$out.log" || true)"
}
run kernel ""
# frames on time, then late by about one, two and three VBLANKs, every frame and now and then
for late in "" 1,20 1,35 1,50 2,20 3,20 5,70 1,20,101; do
  run late "$late"
done
run stray ""
run stray 1,20
# the game thread blocked on a read for more than two VBLANKs, every frame
run io ""
[ $rc = 0 ] && echo "PASS adxm_vsync" || echo "FAIL adxm_vsync"
exit $rc
