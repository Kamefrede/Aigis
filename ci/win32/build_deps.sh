#!/bin/sh
# Builds the Windows (i686-w64-mingw32 or x86_64-w64-mingw32, UCRT) or, with the triple x86_64-linux-gnu or i386-linux-gnu, the native Linux libraries p4pc links: SDL3 and the LGPL
# FFmpeg subset the movie decoder uses (libavcodec with the MPEG-2 decoder and parser, libavutil,
# libswscale), as shared libraries (DLLs) so the LGPL relink condition holds like the Linux build.
#
#   sh ci/win32/build_deps.sh <prefix> [llvm-mingw-dir [triple]]
#   sh ci/win32/build_deps.sh <prefix> /usr x86_64-linux-gnu      (a Linux package of Izanagi: <prefix>/lib/libSDL3.so.0, libavcodec.so.61 ...)
#
# <prefix> receives include/, lib/ (import libraries) and bin/ (SDL3.dll, avcodec-61.dll, ...).
# Source tarballs are fetched into <prefix>/../dl-cache (or $P4PC_DL_CACHE) and checked against
# the pinned sha256 below. llvm-mingw (clang, lld, mingw-w64 UCRT headers/CRT) is the toolchain
# the Windows build uses; its location comes from the second argument or $P4PC_LLVM_MINGW
# (default /opt/llvm-mingw). Needs: curl, tar, xz, cmake, ninja, make, nasm, patch, python3.
set -eu
recipe_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
hca_patch=$recipe_dir/../ffmpeg-7.1-hca-window-alignment.patch

prefix=${1:?usage: build_deps.sh <prefix> [llvm-mingw-dir]}
llvm=${2:-${P4PC_LLVM_MINGW:-/opt/llvm-mingw}}
dl=${P4PC_DL_CACHE:-$prefix/../dl-cache}
triple=${3:-i686-w64-mingw32}
case $triple in
  i686-w64-mingw32)   sysproc=i686;  ffarch=x86 ;;
  x86_64-w64-mingw32) sysproc=AMD64; ffarch=x86_64 ;;
  x86_64-linux-gnu)   sysproc=x86_64; ffarch=x86_64 ;;
  i386-linux-gnu)     sysproc=i686; ffarch=x86_32 ;;
  aarch64-linux-gnu) sysproc=aarch64; ffarch=aarch64 ;;
  *) echo "build_deps: unsupported triple $triple" >&2; exit 1 ;;
esac

SDL_VER=3.4.22
SDL_SHA=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
SDL_URL=https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL3-$SDL_VER.tar.gz
FFMPEG_VER=7.1.6
FFMPEG_SHA=d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f
FFMPEG_URL=https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VER.tar.xz

export PATH="$llvm/bin:$PATH"
native=0; linux_cross=0
m32=    # (the i386 libraries: the same compiler with -m32, on an x86_64 system with the 32-bit development packages)
case $triple in x86_64-linux-gnu) native=1 ;; i386-linux-gnu) native=1; m32=-m32 ;; aarch64-linux-gnu) native=1; linux_cross=1 ;; esac
if [ $native = 1 ]; then
  cc=clang; cxx=clang++
  if [ $linux_cross = 1 ]; then cc=aarch64-linux-gnu-gcc; cxx=aarch64-linux-gnu-g++; fi
  sdl_sentinel=lib/libSDL3.so; av_sentinel=lib/libavcodec.so
else cc=$triple-clang; cxx=$triple-clang++; sdl_sentinel=bin/SDL3.dll; av_sentinel=bin/avcodec-61.dll; fi
command -v $cc >/dev/null || { echo "build_deps: $cc not found under $llvm/bin" >&2; exit 1; }
mkdir -p "$prefix" "$dl"
prefix=$(cd "$prefix" && pwd)
dl=$(cd "$dl" && pwd)
work=$prefix/../deps-build-$triple
mkdir -p "$work"
work=$(cd "$work" && pwd)

fetch() { # url sha file
  if [ ! -f "$dl/$3" ]; then curl -fsSL --retry 6 --retry-all-errors --retry-delay 10 -o "$dl/$3.part" "$1" && mv "$dl/$3.part" "$dl/$3"; fi
  echo "$2  $dl/$3" | sha256sum -c - >/dev/null || { echo "build_deps: checksum mismatch for $3" >&2; exit 1; }
}

# ---- SDL3 (what it was built from is recorded beside it, sdl.recipe: a prefix that holds another version is rebuilt, never kept by its file name alone)
sdl_recipe="SDL3 $SDL_VER $SDL_SHA"
if [ ! -f "$prefix/$sdl_sentinel" ] || [ "$(cat "$prefix/sdl.recipe" 2>/dev/null)" != "$sdl_recipe" ]; then
  fetch "$SDL_URL" "$SDL_SHA" SDL3-$SDL_VER.tar.gz
  rm -rf "$work/sdl" && mkdir -p "$work/sdl" && tar -xzf "$dl/SDL3-$SDL_VER.tar.gz" -C "$work/sdl" --strip-components=1
  if [ -n "$m32" ]; then
    sdl_target="-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=$sysproc -DCMAKE_C_COMPILER=$cc -DCMAKE_CXX_COMPILER=$cxx -DCMAKE_C_FLAGS=$m32 -DCMAKE_CXX_FLAGS=$m32 -DCMAKE_ASM_FLAGS=$m32 -DCMAKE_LIBRARY_ARCHITECTURE=$triple -DCMAKE_INSTALL_LIBDIR=lib"
    export PKG_CONFIG_LIBDIR=/usr/lib/$triple/pkgconfig:/usr/share/pkgconfig
  elif [ $native = 1 ]; then sdl_target="-DCMAKE_C_COMPILER=$cc -DCMAKE_CXX_COMPILER=$cxx"
  else sdl_target="-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=$sysproc -DCMAKE_C_COMPILER=$cc -DCMAKE_CXX_COMPILER=$cxx -DCMAKE_RC_COMPILER=$triple-windres"; fi
  if [ $linux_cross = 1 ]; then
    sdl_target="-DCMAKE_C_COMPILER=$cc -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_LIBRARY_ARCHITECTURE=aarch64-linux-gnu"
    export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
  fi
  # shellcheck disable=SC2086
  cmake -S "$work/sdl" -B "$work/sdl/build" -G Ninja $sdl_target \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_INSTALL_TESTS=OFF \
    -DSDL_DISABLE_INSTALL_DOCS=ON
  cmake --build "$work/sdl/build"
  cmake --install "$work/sdl/build"
  printf '%s' "$sdl_recipe" > "$prefix/sdl.recipe"
fi

# ---- FFmpeg (LGPL): the decoders the port uses: mpeg2video + its parser (src/movie/mpeg2_dec.c) and adpcm_adx
# (src/movie/adx_dec.c), and libswscale for picture conversion. Nothing else opens a decoder (the Golden HCA/VP9 paths of
# Persona 4 are parked: src/platform/p3_parked_layers.c), so hca and vp9 are not built. The HCA window patch is still
# applied (source only: a recipe that enables hca again gets the alignment). A changed version or option list rebuilds
# FFmpeg; libavformat stays disabled.
FFMPEG_OPTS="--enable-decoder=mpeg2video --enable-parser=mpegvideo --enable-decoder=adpcm_adx"
if [ ! -f "$prefix/$av_sentinel" ] || [ "$(cat "$prefix/ffmpeg.opts" 2>/dev/null)" != "$FFMPEG_VER $FFMPEG_OPTS" ] ||
   ! cmp -s "$hca_patch" "$prefix/ffmpeg-7.1-hca-window-alignment.patch"; then
  fetch "$FFMPEG_URL" "$FFMPEG_SHA" ffmpeg-$FFMPEG_VER.tar.xz
  rm -rf "$work/ffmpeg" && mkdir -p "$work/ffmpeg" && tar -xJf "$dl/ffmpeg-$FFMPEG_VER.tar.xz" -C "$work/ffmpeg" --strip-components=1
  patch -d "$work/ffmpeg" -p1 < "$hca_patch"
  if [ $native = 1 ]; then ff_target="--arch=$ffarch --target-os=linux --cc=$cc"
    # i386: position-independent code, and no hand-written x86 assembly (some of FFmpeg's writes into the code at load time, which hardened systems refuse)
    [ -z "$m32" ] || ff_target="$ff_target --extra-cflags=$m32 --extra-ldflags=$m32 --enable-pic --disable-asm"
  else ff_target="--arch=$ffarch --target-os=mingw32 --enable-cross-compile --cross-prefix=$triple- --cc=$cc --ar=llvm-ar --nm=llvm-nm --ranlib=llvm-ranlib --strip=llvm-strip"; fi
  if [ $linux_cross = 1 ]; then
    ff_target="--arch=aarch64 --target-os=linux --enable-cross-compile --cross-prefix=aarch64-linux-gnu- --cc=$cc"
  fi
  # shellcheck disable=SC2086
  (cd "$work/ffmpeg" && ./configure \
    --prefix="$prefix" $ff_target \
    --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect \
    --disable-avdevice --disable-avformat --disable-avfilter --disable-swresample \
    --enable-avcodec --enable-swscale $FFMPEG_OPTS \
    --enable-shared --disable-static --disable-debug \
    --extra-cflags="-O2" && make -j"$(nproc)" && make install) && printf '%s' "$FFMPEG_VER $FFMPEG_OPTS" > "$prefix/ffmpeg.opts" \
    && cp "$hca_patch" "$prefix/ffmpeg-7.1-hca-window-alignment.patch"
fi

echo "build_deps: SDL3 and FFmpeg for $triple are in $prefix"
