#!/bin/bash
# Android (arm64-v8a) build of the managed pair's host test (managed_pair_test.c, managed_route_test.c) with the NDK, run under
# qemu-aarch64 on the build host (no device: kill/suspend of a real Android process is NOT covered by this). In an image with the
# NDK (ANDROID_NDK_HOME) and qemu-aarch64, from the repository root:
#   bash tools/p3/tests/managed_pair_android.sh [OUTDIR]
# The transcript must equal tools/p3/tests/managed_pair/golden.txt (the desktop targets' one).
set -u
out=${1:-/tmp/managed_pair_android}
mkdir -p "$out"
rc=0
if [ -z "${MPT_SKIP_BUILD:-}" ]; then        # MPT_SKIP_BUILD=1: run what an earlier call built in OUTDIR (qemu on the host, the NDK in a container)
ndk=${ANDROID_NDK_HOME:?NDK required}
CC="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android${MPT_ANDROID_API:-29}-clang"
# a static test binary has no liblog and no dynamic linker: the platform layer's log calls go to stderr, dladdr finds nothing
cat > "$out/android_log_stub.c" <<'EOF'
#include <stdarg.h>
#include <stdio.h>
int __android_log_write(int prio, const char *tag, const char *text) { (void)prio; return fprintf(stderr, "%s: %s\n", tag, text); }
int __android_log_print(int prio, const char *tag, const char *fmt, ...) { va_list a; int n; (void)prio; va_start(a, fmt); fprintf(stderr, "%s: ", tag); n = vfprintf(stderr, fmt, a); va_end(a); fputc('\n', stderr); return n; }
_Thread_local _Alignas(64) char p3_tls_align_for_bionic; /* bionic arm64 refuses a static executable whose TLS segment is aligned < 64 */
struct Dl_info_stub; /* the crash handler's symbolizer: a static test binary has no dynamic linker */
int dladdr(const void *addr, void *info) { (void)addr; (void)info; return 0; }
int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list a) { (void)prio; fprintf(stderr, "%s: ", tag); return vfprintf(stderr, fmt, a); }
EOF
F="-std=gnu11 -O1 -g1 -D_FILE_OFFSET_BITS=64 -fPIE -Iinclude -Isrc -Isrc/platform/mod -Isrc/platform/memcard"
$CC $F -c -o "$out/os.o" src/platform/os/os_posix.c 2> "$out/cc.log" || { echo "android: os_posix.c failed"; tail -20 "$out/cc.log"; exit 1; }
SRC="src/platform/memcard/managed_pair.c src/platform/memcard/managed_pair_fs.c src/platform/memcard/save_image.c src/platform/mod/modwire.c
     src/platform/mod/modcodec.c src/platform/content_digest.c"
if ! $CC $F -Wall -Wextra -Werror -static -o "$out/managed_pair_test" tools/p3/tests/managed_pair_test.c $SRC "$out/os.o" "$out/android_log_stub.c" -lm 2>> "$out/cc.log"; then
  echo "android: managed_pair_test failed to build"; grep -i "error\|undefined" "$out/cc.log" | head -20; exit 1
fi
MC="src/platform/memcard/save_transaction.c src/platform/memcard/mod_save_custody.c src/platform/memcard/mod_save_format.c src/platform/memcard/mod_save_hash.c"
if ! $CC $F -DP3_MODSAVE_INTERNAL=1 -static -o "$out/managed_route_test" tools/p3/tests/managed_route_test.c src/platform/memcard/ps2_memcard.c $MC \
     src/platform/memcard/managed_route.c $SRC "$out/os.o" "$out/android_log_stub.c" -lm 2>> "$out/cc.log"; then
  echo "android: managed_route_test failed to build"; grep -i "error\|undefined" "$out/cc.log" | head -20; exit 1
fi
fi
file "$out/managed_pair_test" | sed 's/^.*: /android: managed_pair_test: /'
RUN=$(command -v qemu-aarch64-static || command -v qemu-aarch64)
if [ -z "$RUN" ]; then echo "android: built; no qemu-aarch64 here, not run"; exit 0; fi
w=$(mktemp -d)
(cd "$out" && MPT_NO_SUBPROCESS=1 timeout -s KILL 3000 "$RUN" ./managed_pair_test "$w/p") > "$out/out.txt" 2>&1; x=$?
echo "android managed_pair_test (qemu): rc=$x: $(tail -1 "$out/out.txt")"
grep '^FAIL' "$out/out.txt" | head -20
[ $x = 0 ] || rc=1
grep -v '^FAIL\|^NOTE\|^managed_pair_test:' "$out/out.txt" > "$out/transcript.txt"
# qemu-user cannot start the second process of the interprocess lock probe (bionic's system() wants /system/bin/sh): that one line
# is compared only when the probe ran
export MPT_NO_SUBPROCESS=1
if [ -n "${MPT_NO_SUBPROCESS:-}" ]; then g=$(grep -v '^a second process' tools/p3/tests/managed_pair/golden.txt); else g=$(cat tools/p3/tests/managed_pair/golden.txt); fi
if [ "$(cat "$out/transcript.txt")" = "$g" ]; then echo "android: transcript identical to the golden file${MPT_NO_SUBPROCESS:+ (without the interprocess probe line)}"
else echo "android: transcript DIFFERS"; diff <(echo "$g") "$out/transcript.txt" | head; rc=1; fi
mkdir -p "$w/r"
o=$(P4PC_MODS_PROFILE=proof timeout -s KILL 600 "$RUN" "$out/managed_route_test" managed "$w/r" 2>&1); echo "android managed route (qemu): $(echo "$o" | tail -1)"
echo "$o" | tail -1 | grep -q ': ok ' || { echo "$o" | grep FAIL | head; rc=1; }
rm -rf "$w"
echo "managed_pair_android: $([ $rc = 0 ] && echo PASS || echo FAIL)"
exit $rc
