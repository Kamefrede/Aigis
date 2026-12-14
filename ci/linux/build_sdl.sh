#!/bin/sh
# Builds SDL3 for the Linux development builds of the CI image (ci/Dockerfile) and installs it where Debian's libsdl3-dev would
# be: the headers in <prefix>/include/SDL3, libSDL3.so* with its pkg-config and CMake files in <prefix>/lib/<triple>. The
# image does not take Debian's libsdl3 (trixie ships 3.2.10 only): every desktop build compiles, links and is tested
# against the one pinned SDL, the version and checksum of ci/win32/build_deps.sh (which builds the Windows DLLs and the
# x86_64 libraries a Linux release package carries).
#
#   sh ci/linux/build_sdl.sh <triple> [prefix]      triple: i386-linux-gnu (the Linux i386 build) or x86_64-linux-gnu; prefix default /usr
#
# The backends are SDL's defaults for what the image has the headers of (X11, Wayland with libdecor, KMS/DRM, offscreen;
# PipeWire, PulseAudio, ALSA, sndio; udev, D-Bus, IBus), loaded at run time (dlopen), as in the release package's SDL. The
# Linux i386 release zip carries no SDL (a player's distribution provides it): the executable needs only the SDL 3.2
# functions it calls, which every SDL 3.2 and later exports (symbol version SDL3_0.0.0).
# Downloads are cached in $P4PC_DL_CACHE (default /tmp/sdl-dl) and checked against the pinned sha256. Needs: curl, tar,
# cmake, ninja, a C compiler (gcc; -m32 for i386).
set -eu
recipe_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
triple=${1:?usage: build_sdl.sh <i386-linux-gnu|x86_64-linux-gnu> [prefix]}
prefix=${2:-/usr}
SDL_VER=$(sed -n 's/^SDL_VER=//p' "$recipe_dir/../win32/build_deps.sh")
SDL_SHA=$(sed -n 's/^SDL_SHA=//p' "$recipe_dir/../win32/build_deps.sh")
[ -n "$SDL_VER" ] && [ -n "$SDL_SHA" ] || { echo "build_sdl: no SDL_VER / SDL_SHA in ci/win32/build_deps.sh" >&2; exit 1; }
SDL_URL=https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL3-$SDL_VER.tar.gz
dl=${P4PC_DL_CACHE:-/tmp/sdl-dl}
work=$(mktemp -d /tmp/sdl-build-$triple.XXXXXX)
trap 'rm -rf "$work"' EXIT

case $triple in
  i386-linux-gnu)
    target="-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=i686 -DCMAKE_C_FLAGS=-m32 -DCMAKE_LIBRARY_ARCHITECTURE=i386-linux-gnu"
    export PKG_CONFIG_LIBDIR=/usr/lib/i386-linux-gnu/pkgconfig:/usr/share/pkgconfig ;;
  x86_64-linux-gnu)
    target=
    export PKG_CONFIG_LIBDIR=/usr/lib/x86_64-linux-gnu/pkgconfig:/usr/share/pkgconfig ;;
  *) echo "build_sdl: unsupported triple $triple" >&2; exit 1 ;;
esac

mkdir -p "$dl"
f=SDL3-$SDL_VER.tar.gz
[ -f "$dl/$f" ] || { curl -fsSL --retry 6 --retry-all-errors --retry-delay 10 -o "$dl/$f.part" "$SDL_URL" && mv "$dl/$f.part" "$dl/$f"; }
echo "$SDL_SHA  $dl/$f" | sha256sum -c - >/dev/null || { echo "build_sdl: checksum mismatch for $f" >&2; exit 1; }
mkdir -p "$work/sdl" && tar -xzf "$dl/$f" -C "$work/sdl" --strip-components=1
# shellcheck disable=SC2086
cmake -S "$work/sdl" -B "$work/build" -G Ninja $target \
  -DCMAKE_C_COMPILER=gcc \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR="lib/$triple" \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_INSTALL_TESTS=OFF -DSDL_DISABLE_INSTALL_DOCS=ON \
  > "$work/configure.log" 2>&1 || { tail -n 60 "$work/configure.log"; exit 1; }
# the backends this SDL has (the configure summary), for the build log
sed -n '/SDL3 was configured with the following options:/,/Build Shared Library/p' "$work/configure.log"
cmake --build "$work/build"
cmake --install "$work/build" > /dev/null
printf '%s' "SDL3 $SDL_VER $SDL_SHA" > "$prefix/lib/$triple/sdl3.recipe"
echo "build_sdl: SDL3 $SDL_VER for $triple in $prefix/lib/$triple"
