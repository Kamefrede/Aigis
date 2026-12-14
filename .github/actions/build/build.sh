#!/usr/bin/env bash
# Inside ci/Dockerfile or ci/android/Dockerfile. No game inputs, signing or credentials.
set -euo pipefail
src=/orpheus/src
out=/orpheus/dist
version=$P4PC_BUILD_VERSION
git config --global --add safe.directory "$src"
git config --global --add safe.directory "$src/decomp"
[[ $(python3 "$src/tools/build_id.py" --source "$src" --print-id) == "${P4PC_CHECK_SHA:0:12}" ]]
echo "Building $TARGET $version at $P4PC_CHECK_SHA"
cmake --version
ninja --version
package=()
exe=p3pc
case $TARGET in
    linux-i386) args=(-DCMAKE_C_COMPILER=clang) ;;
    linux-x64) args=(-DCMAKE_C_COMPILER=clang -DP3_LINUX64=ON -DP3_UB_GUARD=fail) ;;
    windows-i386|windows-x64)
        if [[ $TARGET == windows-x64 ]]; then bits=64; arch=x86_64; else bits=32; arch=i686; fi
        args=(-DCMAKE_TOOLCHAIN_FILE="$src/cmake/toolchain-win$bits.cmake" "-DP4_WIN${bits}_PREFIX=/opt/p4win$bits"
              -DCMAKE_C_COMPILER="/opt/llvm-mingw/bin/$arch-w64-mingw32-clang")
        package=(--dlls "/opt/p4win$bits/bin")
        exe=p3pc.exe ;;
    android-arm64)
        export P4PC_DL_CACHE=/android-cache/dl
        adeps=/android-cache/$(sh "$src/ci/android/build_deps.sh" --name)   # (the directory tools/p3/android_apk.sh packs: one per pinned SDL / FFmpeg pair)
        sh "$src/ci/android/build_deps.sh" "$adeps" arm64-v8a >deps.log 2>&1 || { tail -60 deps.log; exit 1; }
        args=(-DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a
              -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static -DP4_ANDROID_PREFIX="$adeps")
        exe=libmain.so ;;
    *) exit 2 ;;
esac
# the mod API (rules packages, scripts) is compiled out of every build this CI makes, like the released packages: file mods (Aemulus,
# Reloaded-II, texture packs) and the mods gate stay; docs/RELEASING.md
args+=(-DP3_MODAPI=OFF)
if [[ -z $version ]]; then
    export P3W_CCACHE=/usr/bin/ccache CCACHE_MAXSIZE=500M CCACHE_COMPILERCHECK=content
    args+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DP3_CENSUS_CHECK=fail -DP3_NOFMA_GUARD=fail
           -DP3_CHECK_ABI=ON -DP3_CHECK_RWCLEAN_SEAM=ON)
fi
cmake -S "$src" -B "$PWD" -G Ninja "${args[@]}" -DP3_P4RW_DECOMP=/orpheus/p4pin -DP3_P4RW_IZANAGI=/orpheus/izroot
ninja -j4 p3pc >build.log 2>&1 || { tail -100 build.log; exit 1; }
grep -E '^(check_abi|rwclean_seam_abi|x64 guards):' build.log
sha256sum "$exe" | tee hashes
if [[ -z $version ]]; then
    ccache --show-stats
    bash /scripts/test.sh
    exit 0
fi
case $TARGET in
    linux-x64)
        P4PC_DL_CACHE=$PWD/l64deps/dl sh "$src/ci/win32/build_deps.sh" "$PWD/l64deps/prefix" /usr x86_64-linux-gnu >deps.log 2>&1 || { tail -60 deps.log; exit 1; }
        package=(--libs "$PWD/l64deps/prefix/lib") ;;
    android-arm64)
        IFS=. read -r major minor patch <<< "${version#v}"
        export ORPHEUS_VERSION_CODE=$((major*1000000 + minor*1000 + patch))
        APK_VARIANT=release ORPHEUS_VERSION_NAME=${version#v} sh "$src/tools/p3/android_apk.sh" "$src" "$PWD" /android-cache "$PWD/apk"
        cp apk/orpheus-release.apk "$out/Orpheus-$version-$TARGET-unsigned.apk"
        sha256sum android-libs/arm64-v8a/*.so apk/mapping-arm64-v8a.txt "$out"/*.apk | tee -a hashes
        sha256sum android-symbols/arm64-v8a/*.debug apk/symbols-arm64-v8a.tar.gz | tee -a hashes
        exit 0 ;;
esac
bash "$src/tools/p3/release/package.sh" --target "$TARGET" --version "$version" --exe "$PWD/$exe" \
    "${package[@]}" --out "$out" --commit "$P4PC_CHECK_SHA"
sha256sum "$out/stage/Orpheus-$version-$TARGET/$exe" "$out"/*.zip | tee -a hashes
