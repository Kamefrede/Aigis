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
for t in mods_folder reloaded; do
    "$cc" "${flags[@]}" -Isrc -I"$platform/files" "$tests/${t}_test.c" "$platform/files/mods_folder.c" "$platform/files/reloaded.c" \
        "$platform/files/vfs.c" "$platform/files/iso9660.c" "$platform/content_digest.c" "$platform/os/$os" "${libs[@]}" -o "$build/$t.exe"
done
# the launch planner (corpus + permutations) and the mods gate (safe mode, all-or-nothing, drift, boot record): tools/p3/tests/modgate.sh
"$cc" "${flags[@]}" -I"$platform/mod" "$tests/modplan_test.c" "$platform/mod/modplan.c" "$platform/content_digest.c" -o "$build/modplan.exe"
"$cc" "${flags[@]}" -Isrc -I"$platform/files" -I"$platform/mod" -include p4pc/compat.h -DP3_MODAPI=1 -DP3GATE_NO_SDL=1 -DP3GATE_TEST=1 \
    "$tests/modgate_test.c" "$platform/mod/modgate.c" "$platform/mod/modplan.c" "$platform/content_digest.c" "$platform/files/mods_folder.c" \
    "$platform/files/reloaded.c" "$platform/files/vfs.c" "$platform/files/iso9660.c" "$platform/mod/p3mod_host.c" "$platform/mod/p3mod_bridge.c" \
    "$platform/mod/p3mod_registry.c" "$platform/mod/p3mod_trace.c" "$platform/mod/p3mod_broker.c" "$platform/mod/modcaps.c" "$platform/mod/modwire.c" "$platform/os/$os" "${libs[@]}" -o "$build/modgate.exe"
# the texture pack converter (src/render/p4texconv.c): ASTC / BC7 error, the in-place GS alpha remap, the blob format (synthetic images, no pack)
"$cc" "${flags[@]}" -Isrc/render -Ithird_party -w -DLODEPNG_NO_COMPILE_ENCODER -DLODEPNG_NO_COMPILE_DISK -DLODEPNG_NO_COMPILE_CPP "$tests/texpack_test.c" \
    src/render/p4texconv.c src/render/p4content_mips.c third_party/lodepng/lodepng.c third_party/bc7enc/bc7enc.c -lm -o "$build/texpack.exe"
"$cc" "${flags[@]}" -I"$platform" "$tests/p4update_managed_test.c" "$platform/diag/p4update.c" \
    "$platform/diag/p4update_net.c" "$platform/config/p4cfg.c" "$platform/os/$os" "${libs[@]}" -o "$build/managed.exe"
"$cc" "${flags[@]}" "$tests/cbs_import_test.c" third_party/miniz/miniz_tinfl.c -o "$build/cbs.exe"
"$cc" "${flags[@]}" -DLODEPNG_NO_COMPILE_ENCODER -DLODEPNG_NO_COMPILE_DISK -DLODEPNG_NO_COMPILE_CPP "$tests/lodepng_test.c" third_party/lodepng/lodepng.c -o "$build/lodepng.exe"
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
# the perf lines' frame-time histogram (src/platform/diag/p4diag_stats.c)
"$cc" "${flags[@]}" -I"$platform/diag" "$tests/p4diag_hist_test.c" "$platform/diag/p4diag_stats.c" -o "$build/p4diag_hist.exe"
# a Vita import whose plugin is not loaded (src/platform/vita/import_vita.h)
"$cc" "${flags[@]}" -I"$platform/vita" "$tests/vita_import_test.c" -o "$build/vita_import.exe"
host_tests=()
if [[ $TARGET == linux-* ]]; then
    # the 64-bit model's indirect-call adapters (src/platform/guest.c), and the kernel's carried pacing with polled waits (src/platform/kernel_thread.c),
    # whose test is written for the i386 identity model
    "$cc" "${flags[@]}" -DP4_PC=1 -I"$platform" "$tests/fn_adapt_clamp_test.c" "$platform/guest.c" "$platform/os/$os" "${libs[@]}" -o "$build/fn_adapt_clamp.exe"
    "$cc" "${flags[@]}" --target=i386-linux-gnu -m32 -DP4_PC=1 -I"$platform" "$tests/kt_carry_poll_test.c" "$platform/kernel_thread.c" -o "$build/kt_carry_poll.exe"
    "$cc" "${flags[@]}" --target=i386-linux-gnu -m32 -DP4_PC=1 -I"$platform" "$tests/kt_measure_paced_test.c" "$platform/kernel_thread.c" -o "$build/kt_measure_paced.exe"
    host_tests=(fn_adapt_clamp kt_carry_poll kt_measure_paced)
fi
cd "$build"
"${run[@]}" "./$exe" --version | tee version.txt
grep -F "(commit ${P4PC_CHECK_SHA:0:12})" version.txt
for test in cache disc managed cbs mods_folder reloaded texpack lodepng ee_libm_p3 ee_div ee_add_inline p4diag_hist vita_import "${host_tests[@]}"; do
    timeout 300 "${run[@]}" "./$test.exe"
done
timeout 300 "${run[@]}" ./modplan.exe /orpheus/src/tools/p3/tests/modplan/*.plan
for scenario in off safe safe-env armed drift-open drift-mount drift-tex drift-tex-worker bad-folder bad-rules rules-host-refused boot; do
    timeout 300 "${run[@]}" ./modgate.exe "$build/modgate-work" "$scenario"
done
for start in 1 2; do
    timeout 300 "${run[@]}" ./modgate.exe "$build/modgate-work" cache-run "$start"
done
for want in legacy legacy off legacy; do
    timeout 300 "${run[@]}" ./modgate.exe "$build/modgate-work" boot-run "$want"
done
if [[ $TARGET == windows-x64 ]]; then
    # the launcher a mod manager is pointed at (src/platform/win32/pcsx2_orpheus.c, docs/MODS.md "One-time setup"): it starts the p3pc.exe
    # beside it with the arguments, folder and environment it was given and exits with that program's exit code (tools/p3/tests/launcher.sh)
    timeout 300 bash "/orpheus/src/$tests/launcher.sh" "$cc" "$build" wine
fi
