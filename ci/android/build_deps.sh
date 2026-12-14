#!/bin/sh
# Builds the Android libraries p4pc links, for one ABI: SDL3 (libSDL3.so, plus its Java sources for the app) and the LGPL FFmpeg
# subset of the movie decoder (libavcodec, libavutil, libswscale as shared libraries, which the relink condition of the LGPL needs), like
# ci/win32/build_deps.sh does for Windows.
#
#   sh ci/android/build_deps.sh <prefix> [abi]        abi: x86 (default), x86_64, arm64-v8a, armeabi-v7a
#
# <prefix>/<abi> receives include/ and lib/; <prefix>/sdl-java holds SDL's android-project (the Java classes). Needs the NDK
# (ANDROID_NDK_HOME), curl, tar, xz, cmake, ninja, make, git, python3, flock and, for FFmpeg's x86_64 assembly, nasm. FFmpeg's assembly is on for arm64-v8a
# (NEON) and x86_64 (both position independent: no text relocations) and off for the 32-bit ABIs (x86 needs text relocations, which Android refuses for
# apps; the 32-bit ARM kernels are not used). src/render/p4gl_yuv_shader.h models the colour conversion libswscale then runs, per ABI.
# Every library is linked for 16 KiB pages (Android 15+ devices with a 16 KiB kernel; https://developer.android.com/guide/practices/page-sizes):
# NDK r27 links for 4 KiB unless asked (r28 and later default to 16 KiB), so SDL gets ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES and FFmpeg
# -Wl,-z,max-page-size=16384; tools/p3/check_elf_align.py checks every .so of the APK (tools/p3/android_apk.sh fails the build otherwise).
# What a library was built from (version, checksum, options) is recorded beside it (sdl.recipe, ffmpeg.recipe): another recipe rebuilds it.
#
#   sh ci/android/build_deps.sh --name       prints deps-sdl<version>-ffmpeg<version>: the prefix directory a shared cache keeps these libraries in
#                                            (tools/p3/remote/rbuild-remote.sh, tools/p3/android_apk.sh), so checkouts that pin other versions never
#                                            rebuild each other's libraries in one directory
#   sh ci/android/build_deps.sh --sources    prints the file names of the source archives (in $P4PC_DL_CACHE once a build has fetched them)
set -eu
recipe_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
hca_patch=$recipe_dir/../ffmpeg-7.1-hca-window-alignment.patch

SDL_VER=3.4.22
SDL_SHA=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
SDL_URL=https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL3-$SDL_VER.tar.gz
FFMPEG_VER=7.1.6
FFMPEG_SHA=d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f
FFMPEG_URL=https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VER.tar.xz
PAGE_LDFLAGS="-Wl,-z,max-page-size=16384"
case ${1:-} in
  --name) echo "deps-sdl$SDL_VER-ffmpeg$FFMPEG_VER"; exit 0 ;;
  --sources) echo "SDL3-$SDL_VER.tar.gz ffmpeg-$FFMPEG_VER.tar.xz"; exit 0 ;;
esac

prefix=${1:?usage: build_deps.sh <prefix> [abi]}
abi=${2:-x86}
ndk=${ANDROID_NDK_HOME:?ANDROID_NDK_HOME is not set}
api=24
dl=${P4PC_DL_CACHE:-$prefix/../dl-cache}

case $abi in
  x86) triple=i686-linux-android; arch=x86 ;;
  x86_64) triple=x86_64-linux-android; arch=x86_64 ;;
  arm64-v8a) triple=aarch64-linux-android; arch=aarch64 ;;
  armeabi-v7a) triple=armv7a-linux-androideabi; arch=arm ;;
  *) echo "build_deps: unknown abi $abi" >&2; exit 2 ;;
esac
tc=$ndk/toolchains/llvm/prebuilt/linux-x86_64
mkdir -p "$prefix/$abi" "$dl"
prefix=$(cd "$prefix" && pwd)
dl=$(cd "$dl" && pwd)
out=$prefix/$abi
work=$(mktemp -d "$prefix/../deps-build-$abi.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
# Installs and the existing SDL/FFmpeg marker checks must be under the same lock.
exec 9>"$prefix/../deps-build-$abi.lock"
flock 9

fetch() { # url sha file
  if [ ! -f "$dl/$3" ]; then curl -fsSL --retry 6 --retry-all-errors --retry-delay 10 -o "$dl/$3.part" "$1" && mv "$dl/$3.part" "$dl/$3"; fi
  echo "$2  $dl/$3" | sha256sum -c - >/dev/null || { echo "build_deps: checksum mismatch for $3" >&2; exit 1; }
}

# ---- SDL3
SDL_OPTS=-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON   # the NDK toolchain then links with -Wl,-z,max-page-size=16384
sdl_recipe="SDL3 $SDL_VER $SDL_SHA $SDL_OPTS"
if [ ! -f "$out/lib/libSDL3.so" ] || [ "$(cat "$out/sdl.recipe" 2>/dev/null)" != "$sdl_recipe" ]; then
  fetch "$SDL_URL" "$SDL_SHA" SDL3-$SDL_VER.tar.gz
  rm -rf "$work/sdl" && mkdir -p "$work/sdl" && tar -xzf "$dl/SDL3-$SDL_VER.tar.gz" -C "$work/sdl" --strip-components=1
  # Keep the race-safe mktemp directory, but not its random suffix in SDL's __FILE__ diagnostics and debug paths.
  # CMake passes a canonical source path, not the deps/../ spelling returned by mktemp.
  map="-ffile-prefix-map=$(cd "$work/sdl" && pwd -P)=/SDL3-$SDL_VER"
  cmake -S "$work/sdl" -B "$work/sdl/build" -G Ninja \
    -DCMAKE_C_FLAGS="$map" -DCMAKE_CXX_FLAGS="$map" \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=$abi -DANDROID_PLATFORM=android-$api \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$out" $SDL_OPTS \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_INSTALL_TESTS=OFF -DSDL_DISABLE_INSTALL_DOCS=ON
  cmake --build "$work/sdl/build"
  cmake --install "$work/sdl/build"
  rm -rf "$prefix/sdl-java" && cp -r "$work/sdl/android-project" "$prefix/sdl-java"
  printf '%s' "$sdl_recipe" > "$out/sdl.recipe"
fi

# ---- FFmpeg (LGPL): MPEG-2/parser, ADX, libswscale; no libavformat. hca and vp9 are not built: only the parked Golden paths of
# Persona 4 opened them (ci/win32/build_deps.sh). The HCA window patch is still applied (source only).
FFMPEG_OPTS="--enable-decoder=mpeg2video --enable-parser=mpegvideo --enable-decoder=adpcm_adx"
case $abi in
  arm64-v8a|x86_64) ffasm= ;;
  *) ffasm=--disable-asm ;;
esac
ffmpeg_recipe="FFmpeg $FFMPEG_VER $FFMPEG_SHA $FFMPEG_OPTS $ffasm --extra-ldflags=$PAGE_LDFLAGS"
if [ ! -f "$out/lib/libavcodec.so" ] || [ "$(cat "$out/ffmpeg.recipe" 2>/dev/null)" != "$ffmpeg_recipe" ] ||
   ! cmp -s "$hca_patch" "$out/ffmpeg-7.1-hca-window-alignment.patch"; then
  rm -f "$out"/lib/libavcodec-*.so "$out"/lib/libavutil-*.so "$out"/lib/libswscale-*.so # an earlier version of this script renamed them
  fetch "$FFMPEG_URL" "$FFMPEG_SHA" ffmpeg-$FFMPEG_VER.tar.xz
  rm -rf "$work/ffmpeg" && mkdir -p "$work/ffmpeg" && tar -xJf "$dl/ffmpeg-$FFMPEG_VER.tar.xz" -C "$work/ffmpeg" --strip-components=1
  (cd "$work/ffmpeg" && git apply --unidiff-zero "$hca_patch")
  cc=$tc/bin/$triple$api-clang
  (cd "$work/ffmpeg" && ./configure \
    --prefix="$out" --arch=$arch --target-os=android --enable-cross-compile --enable-pic \
    --cc="$cc" --ar=$tc/bin/llvm-ar --nm=$tc/bin/llvm-nm --ranlib=$tc/bin/llvm-ranlib --strip=$tc/bin/llvm-strip \
    --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect ${ffasm:+"$ffasm"} \
    --disable-avdevice --disable-avformat --disable-avfilter --disable-swresample \
    --enable-avcodec --enable-swscale $FFMPEG_OPTS \
    --enable-shared --disable-static --disable-debug --extra-cflags="-O2" --extra-ldflags="$PAGE_LDFLAGS" \
  && make -j"$(nproc)" && make install) || { echo "build_deps: FFmpeg failed" >&2; exit 1; }
  printf '%s' "$FFMPEG_OPTS $ffasm" > "$out/ffmpeg.opts"
  printf '%s' "$ffmpeg_recipe" > "$out/ffmpeg.recipe"
  cp "$hca_patch" "$out/ffmpeg-7.1-hca-window-alignment.patch"
fi

echo "build_deps: SDL3 and FFmpeg for $abi are in $out"
