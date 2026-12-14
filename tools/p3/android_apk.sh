#!/bin/sh
# Gradle packaging of the Android build (docs/platform/android.md). Runs inside the p4pc-android container after the native build (tools/p3/remote/rbuild-remote.sh, ANDROID_APK=1):
#
#   sh tools/p3/android_apk.sh <src> <build> <cache> <out>
#
#   src    the checkout (android/ is the Gradle project)
#   build  the CMake build directory that has libmain.so
#   cache  the android cache: <deps>/arm64-v8a (SDL3 and FFmpeg, ci/android/build_deps.sh), <deps>/sdl-java, dl/ (their source archives), gradle/ and android-user/ (Gradle's own caches);
#          <deps> = deps-sdl<version>-ffmpeg<version> (`build_deps.sh --name`: one directory per pinned version pair, as rbuild-remote.sh builds them)
#   out    receives orpheus-<variant>.apk, libmain-arm64-v8a.so (unstripped, for llvm-addr2line / ndk-stack), symbols-arm64-v8a.tar.gz and, for a release, mapping-arm64-v8a.txt (R8)
#
# APK_VARIANT=debug|release (default debug): debug is signed with Gradle's debug key (kept in <cache>/android-user, so every build is signed alike and `adb install -r` updates) and has its own
# application id, io.github.raikaru.orpheus.debug; release is unsigned (the key stays outside the repository: docs/platform/android.md "Releasing") and R8-shrunk.
# ORPHEUS_VERSION_NAME / ORPHEUS_VERSION_CODE override the version (default: `git describe` and the commit count of the checkout, else dev / 1).
set -eu
src=$1
build=$2
cache=$3
out=$4
abi=arm64-v8a
variant=${APK_VARIANT:-debug}
export GRADLE_USER_HOME=$cache/gradle ANDROID_USER_HOME=$cache/android-user
ndkbin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
deps=$cache/$(sh "$src/ci/android/build_deps.sh" --name)
sdl_ver=$(sed -n 's/^SDL_VER=//p' "$src/ci/android/build_deps.sh")
ffmpeg_ver=$(sed -n 's/^FFMPEG_VER=//p' "$src/ci/android/build_deps.sh")
mkdir -p "$out"

# the libraries of the ABI, stripped for the APK, with their symbols kept outside it (paired to this build): libmain.so (the game), libdisccheck.so (the launcher's disc image check, JNI), SDL3 and FFmpeg
libs=$build/android-libs
symbols=$build/android-symbols
rm -rf "$libs" "$symbols"
mkdir -p "$libs/$abi" "$symbols/$abi"
cp "$build/libmain.so" "$out/libmain-$abi.so"
for so in "$build/libmain.so" "$build/libdisccheck.so" "$deps/$abi/lib/"*.so; do
  name=$(basename "$so")
  "$ndkbin/llvm-objcopy" --only-keep-debug "$so" "$symbols/$abi/$name.debug"
  "$ndkbin/llvm-strip" --strip-unneeded -o "$libs/$abi/$name" "$so"
done
tar -czf "$out/symbols-$abi.tar.gz" -C "$symbols" .

# notices and the complete corresponding source of the libraries (SDL3 and FFmpeg are the LGPL/zlib parts; they stay separate ELF objects, replaceable by repacking and re-signing)
assets=$build/android-assets
rm -rf "$assets"
mkdir -p "$assets/licenses" "$assets/source/ci/android"
cp "$src/third_party/licenses/FFmpeg-LGPL-2.1.txt" "$src/third_party/licenses/SDL3-zlib.txt" "$assets/licenses/"
cp "$src/third_party/licenses/fdlibm-Sun.txt" "$src/third_party/licenses/newlib-BSD.txt" "$assets/licenses/"
cp "$src/third_party/miniz/LICENSE" "$assets/licenses/miniz-MIT.txt"
cp "$src/LICENSE" "$assets/licenses/MIT.txt"
cp "$src/NOTICE" "$assets/licenses/NOTICE.txt"
cp "$ANDROID_NDK_HOME/NOTICE" "$assets/licenses/Android-NDK-NOTICE.txt"
cp "$ANDROID_NDK_HOME/NOTICE.toolchain" "$assets/licenses/Android-NDK-toolchain-NOTICE.txt"
[ -n "$sdl_ver" ] && [ -n "$ffmpeg_ver" ] || { echo "android_apk: no SDL_VER / FFMPEG_VER in ci/android/build_deps.sh"; exit 1; }
grep -qx "SDL3 $sdl_ver .*" "$deps/$abi/sdl.recipe" || { echo "android_apk: $deps/$abi was not built from SDL3 $sdl_ver"; exit 1; }
for f in $(sh "$src/ci/android/build_deps.sh" --sources); do cp "$cache/dl/$f" "$assets/source/"; done
cp "$src/ci/android/build_deps.sh" "$assets/source/ci/android/"
cp "$src/ci/ffmpeg-7.1-hca-window-alignment.patch" "$assets/source/ci/"
{
  echo "Orpheus (Android, $abi) bundles, beside the app's own code: SDL3 $sdl_ver (zlib licence), FFmpeg $ffmpeg_ver libavcodec/libavutil/libswscale (LGPL 2.1 or later; shared libraries in lib/$abi,"
  echo "replaceable by repacking and re-signing the APK), and the Android NDK's runtime. The licences are in assets/licenses, the sources and the build recipe in assets/source."
} > "$assets/THIRD_PARTY_NOTICES.txt"

# (the tree on a build host has no .git: a release names its version: rbuild.sh --version v0.1.0 --version-code 1)
version_name=${ORPHEUS_VERSION_NAME:-$(git -C "$src" describe --tags --always 2>/dev/null || echo dev)}
version_code=${ORPHEUS_VERSION_CODE:-$(git -C "$src" rev-list --count HEAD 2>/dev/null || echo 1)}
task=assemble$(echo "$variant" | sed 's/^./\U&/')
rm -rf "$src/android/app/build/outputs"   # AGP updates an existing APK in place and leaves the dead space of the old one in the file
gradle --no-daemon --console=plain -p "$src/android" "$task" -Porpheus.abi="$abi" -Porpheus.libs="$libs" -Porpheus.assets="$assets" \
  -Porpheus.versionName="$version_name" -Porpheus.versionCode="$version_code" \
  -Porpheus.sdlJava="$deps/sdl-java/app/src/main/java" > "$build/gradle-$abi.log" 2>&1 || { tail -n 40 "$build/gradle-$abi.log"; exit 1; }
apk=$(find "$src/android" \( -name "app-$variant.apk" -o -name "app-$variant-unsigned.apk" \) 2>/dev/null | head -n 1)
[ -n "$apk" ] || { echo "android_apk: no APK produced"; exit 1; }
# every native library must load on a 16 KiB-page device: PT_LOAD p_align >= 16384 in each lib/*/*.so of the APK, and each stored at a 16 KiB offset (not just zipalign's offsets)
python3 "$src/tools/p3/check_elf_align.py" "$apk" > "$build/elf-align-$abi.log" 2>&1 || { cat "$build/elf-align-$abi.log"; echo "android_apk: a native library is not 16 KiB aligned"; exit 1; }
tail -n 1 "$build/elf-align-$abi.log"
cp "$apk" "$out/orpheus-$variant.apk"
if [ "$variant" = release ]; then   # R8's mapping, for `retrace` of a release crash (keep it with the APK and the unstripped library)
  cp "$src/android/app/build/outputs/mapping/release/mapping.txt" "$out/mapping-$abi.txt" 2>/dev/null || true
fi
echo "android_apk: $out/orpheus-$variant.apk $(stat -c %s "$out/orpheus-$variant.apk") bytes ($version_name, code $version_code)"
