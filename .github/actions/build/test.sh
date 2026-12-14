#!/usr/bin/env bash
# Disc-free counterparts of tools/p3/tests/*.sh; those scripts drive a remote host.
set -euo pipefail
build=$PWD
cd /orpheus/src
tests=tools/p3/tests
platform=src/platform
flags=(-O2 -g1 -Iinclude -ffp-contract=off -fno-strict-aliasing -fwrapv -D_FILE_OFFSET_BITS=64)
run=()
if [[ $TARGET == windows-x64 ]]; then
    cc=/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang
    flags+=(-mno-ms-bitfields -I/opt/p4win64/include)
    os=os_win32.c
    libs=(-L/opt/p4win64/lib -lSDL3 -lwinhttp -lshell32 -lole32)
    cp /opt/p4win64/bin/*.dll "$build/"
    export WINEPREFIX=/tmp/wine WINEDEBUG=-all WINEDLLOVERRIDES='winedbg.exe=d;mscoree,mshtml='
    run=(wine)
    exe=p3pc.exe
else
    cc=clang
    flags+=(-fPIC)
    os=os_posix.c
    libs=(-lSDL3 -lm -lpthread)
    exe=p3pc
fi
"$cc" "${flags[@]}" -I"$platform/config" -I"$platform/files" "$tests/p4iso_cache_test.c" \
    "$platform/config/p4elf_cache.c" "$platform/files/iso9660.c" "$platform/content_digest.c" -o "$build/cache.exe"
"$cc" "${flags[@]}" -I"$platform/files" "$tests/disc_check_test.c" "$platform/files/disc_check.c" "$platform/files/iso9660.c" -o "$build/disc.exe"
"$cc" "${flags[@]}" -I"$platform" "$tests/p4update_managed_test.c" "$platform/diag/p4update.c" \
    "$platform/diag/p4update_net.c" "$platform/config/p4cfg.c" "$platform/os/$os" "${libs[@]}" -o "$build/managed.exe"
"$cc" "${flags[@]}" "$tests/cbs_import_test.c" third_party/miniz/miniz_tinfl.c -o "$build/cbs.exe"
for test in ee_add_inline ee_libm_p3 ee_div; do
    objects=()
    case $test in
        ee_add_inline) unit=$tests/ee_add_inline_unit.c ;;
        ee_libm_p3) unit=$platform/ee_libm.c ;;
        ee_div) unit='' ;;
    esac
    if [[ -n $unit ]]; then
        python3 tools/ee_float_cc.py --modes=div,sqrt,addhw "$cc" "${flags[@]}" -c "$unit" -o "$build/$test.o"
        objects+=("$build/$test.o")
    fi
    "$cc" "${flags[@]}" "$tests/${test}_test.c" "$platform/ee_float.c" "${objects[@]}" -lm -o "$build/$test.exe"
done
cd "$build"
"${run[@]}" "./$exe" --version | tee version.txt
grep -F "(commit ${P4PC_CHECK_SHA:0:12})" version.txt
for test in cache disc managed cbs ee_libm_p3 ee_div ee_add_inline; do
    timeout 300 "${run[@]}" "./$test.exe"
done
