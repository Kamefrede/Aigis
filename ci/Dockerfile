# Build and test image of the maintainers' remote tools (tools/p3/remote, docs/p3/REMOTE.md); BUILDING.md describes the build itself.
# Retail inputs are NOT part of the image or needed to build; tests that need the disc skip without it.
#   docker build -t p4pc-ci ci/
#
# One image builds every desktop target: the Linux i386 and x86_64 builds, and the Windows builds
# (llvm-mingw cross toolchain in /opt/llvm-mingw; SDL3 and FFmpeg for it in /opt/p4win32 and /opt/p4win64;
# Wine to run the Windows host tests). See docs/platform/windows.md.
# SDL3 is the pinned release of ci/win32/build_deps.sh on every target, the Linux ones included (ci/linux/build_sdl.sh,
# installed where Debian's libsdl3-dev would be): Debian 13 ships SDL 3.2.10 only, so its libsdl3 packages are not taken.
FROM debian:trixie-slim@sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0

ENV DEBIAN_FRONTEND=noninteractive
RUN dpkg --add-architecture i386 \
 && apt-get update \
 && apt-get install -y --no-install-recommends \
      ca-certificates git python3 cmake ninja-build ccache \
      clang lld llvm binutils gdb \
      gcc-multilib \
      libc6-dev-i386 libc6-i386 \
      libasound2-dev:i386 libdbus-1-dev:i386 libdecor-0-dev:i386 libdrm-dev:i386 libegl-dev:i386 libgbm-dev:i386 libgl-dev:i386 \
      libgles-dev:i386 libibus-1.0-dev:i386 libpipewire-0.3-dev:i386 libpulse-dev:i386 libsndio-dev:i386 libudev-dev:i386 \
      libwayland-dev:i386 libx11-dev:i386 libxcursor-dev:i386 libxext-dev:i386 libxfixes-dev:i386 libxi-dev:i386 \
      libxinerama-dev:i386 libxkbcommon-dev:i386 libxrandr-dev:i386 libxss-dev:i386 libxt-dev:i386 libxtst-dev:i386 \
      libxv-dev:i386 libxxf86vm-dev:i386 libwayland-bin pkgconf \
      libavcodec-dev:i386 libavutil-dev:i386 libswscale-dev:i386 \
      libgl1-mesa-dri:i386 libglx-mesa0:i386 libegl-mesa0:i386 libgl1:i386 libegl1:i386 \
      xvfb xauth \
      curl xz-utils make nasm patch \
      wine wine32:i386 \
 && rm -rf /var/lib/apt/lists/*

# llvm-mingw (clang + lld + mingw-w64 UCRT headers and CRT for i686/x86_64). Pinned by release and
# checksum; the Windows build needs this exact toolchain family (lld's /sectionlayout places the
# PS2 RAM section, see src/platform/os/win32_ps2ram.S).
ARG LLVM_MINGW_RELEASE=20261006
ARG LLVM_MINGW_SHA256=5f9c6ed95b2d4bdb2869a488c5fd5857fbdabcf288a0aa3eb1da43f6a08d8ab4
RUN curl -fsSL -o /tmp/llvm-mingw.tar.xz \
      https://github.com/mstorsjo/llvm-mingw/releases/download/${LLVM_MINGW_RELEASE}/llvm-mingw-${LLVM_MINGW_RELEASE}-ucrt-ubuntu-22.04-x86_64.tar.xz \
 && echo "${LLVM_MINGW_SHA256}  /tmp/llvm-mingw.tar.xz" | sha256sum -c - \
 && mkdir -p /opt/llvm-mingw \
 && tar -xJf /tmp/llvm-mingw.tar.xz -C /opt/llvm-mingw --strip-components=1 \
 && rm /tmp/llvm-mingw.tar.xz
ENV P4PC_LLVM_MINGW=/opt/llvm-mingw

# SDL3 for the Linux i386 build (the headers of the backends it can load are the :i386 packages above), from the pinned tarball.
COPY win32/build_deps.sh /usr/local/share/p4pc/ci/win32/build_deps.sh
COPY linux/build_sdl.sh /usr/local/share/p4pc/ci/linux/build_sdl.sh
RUN sh /usr/local/share/p4pc/ci/linux/build_sdl.sh i386-linux-gnu /usr \
 && ! dpkg -s libsdl3-0:i386 > /dev/null 2>&1

# SDL3 and the LGPL FFmpeg subset for i686-w64-mingw32, as DLLs plus import libraries.
COPY ffmpeg-7.1-hca-window-alignment.patch /usr/local/share/p4pc/ci/
RUN sh /usr/local/share/p4pc/ci/win32/build_deps.sh /opt/p4win32 /opt/llvm-mingw \
 && rm -rf /opt/deps-build /opt/dl-cache

# SDL3 and FFmpeg for x86_64 Linux (the 64-bit build, docs/port64.md), beside the i386 ones above. A layer of its own: a host that
# has the layers above rebuilds only this one.
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      libasound2-dev libdbus-1-dev libdecor-0-dev libdrm-dev libegl-dev libgbm-dev libgl-dev libgles-dev libibus-1.0-dev \
      libpipewire-0.3-dev libpulse-dev libsndio-dev libudev-dev libwayland-dev libx11-dev libxcursor-dev libxext-dev \
      libxfixes-dev libxi-dev libxinerama-dev libxkbcommon-dev libxrandr-dev libxss-dev libxt-dev libxtst-dev libxv-dev libxxf86vm-dev \
      libavcodec-dev libavutil-dev libswscale-dev \
      libgl1-mesa-dri libglx-mesa0 libegl-mesa0 libgl1 libegl1 \
 && rm -rf /var/lib/apt/lists/* \
 && sh /usr/local/share/p4pc/ci/linux/build_sdl.sh x86_64-linux-gnu /usr \
 && ! dpkg -s libsdl3-0:amd64 > /dev/null 2>&1

# SDL3 and FFmpeg for x86_64-w64-mingw32 (the Windows x64 build, docs/port64.md 2.13) and the 64-bit Wine that runs its tests. Layers of their
# own, like the x86_64 Linux libraries above.
RUN sh /usr/local/share/p4pc/ci/win32/build_deps.sh /opt/p4win64 /opt/llvm-mingw x86_64-w64-mingw32 \
 && rm -rf /opt/deps-build /opt/dl-cache
RUN apt-get update \
 && apt-get install -y --no-install-recommends wine64 \
 && rm -rf /var/lib/apt/lists/*

# Report tests exercise real PNG composition and replay provenance.
# Keep this last so adding the Python runtime dependency does not rebuild SDL/FFmpeg.
RUN apt-get update \
 && apt-get install -y --no-install-recommends python3-pil \
 && rm -rf /var/lib/apt/lists/*

# Host-only C++17 adapters (Luau and Basis). A final layer preserves the cached
# clang/SDL/FFmpeg builds when adding the i386 C++ standard library headers.
RUN apt-get update \
 && apt-get install -y --no-install-recommends g++-multilib \
 && rm -rf /var/lib/apt/lists/*

ENV CCACHE_DIR=/ccache
WORKDIR /lane
