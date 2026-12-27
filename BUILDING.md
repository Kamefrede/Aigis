# Building

To play, follow the [install guide](packaging/vita/INSTALL.md).

A build needs no game files. To run the result you need your own disc image.

## Requirements

A Linux system. The builds were tested on Ubuntu 26.04 with these tools:

- git, CMake 4.2 (at least 3.20), Ninja, Python 3.14 (at least 3.11) and GNU make.
- clang 21 and llvm 21 (`llvm-nm`, `llvm-objdump`, `llvm-objcopy`).
- ccache, optional. It makes later builds faster.
- [VitaSDK](https://vitasdk.org) in `/usr/local/vitasdk`, with its SDL3 package: `vdpm sdl3`.

## Get the source

```sh
git clone --recurse-submodules https://github.com/Kamefrede/Aigis.git
```

The decompilation has no usable source for RenderWare, the game's graphics library. The build takes that from two more repositories. Use exactly
these commits:

```sh
mkdir -p ~/.cache/p3vita && cd ~/.cache/p3vita
git clone https://github.com/Raikaru/Persona4-Decompilation.git p4decomp
mkdir p4pin && git -C p4decomp archive 3a2814000d25d16a1aba5ece57d9a098814b0ccc | tar -x -C p4pin
git clone https://github.com/Raikaru/Izanagi.git izanagi
mkdir izroot && git -C izanagi archive 5aea509f6fc47167f1119f420d34b235dd32b802 | tar -x -C izroot
```

To use another folder, export `P3VITA_CACHE` with its path, and write that path for `~/.cache/p3vita` in every command on this page.

## PS Vita

Run this in bash, in the folder of the clone:

```sh
export VITASDK=/usr/local/vitasdk PATH="/usr/local/vitasdk/bin:$PATH"
cache=~/.cache/p3vita
source tools/p3vita/options.sh
vita_options "$(tools/p3vita/build-ffmpeg.sh)"
tools/p3vita/build.sh "$cache/build-vita" "${options[@]}"
```

The result is `~/.cache/p3vita/build-vita/p3pc.vpk`. Install it as the [install guide](packaging/vita/INSTALL.md) says, with one more file:
`ur0:data/libshacccg.suprx`, which the homebrew ShaRKBR33D installs. Your package has no compiled shaders, so the first start compiles them.

- The first build downloads FFmpeg, for the movies, and SceShaccCgExt, for the shader compiler.
- The build folder must be outside the clone. For later builds, the `export` line and `tools/p3vita/build.sh ~/.cache/p3vita/build-vita` are enough.
- `build.sh` needs Linux user namespaces. If your system forbids them, run this in its place, in the same shell:
  `cmake -S . -B "$cache/build-vita" -G Ninja "${options[@]}"` and `ninja -C "$cache/build-vita"`.
- `tools/p3vita/release.sh` makes the package for players from a clean commit. It adds the compiled shaders, so it needs a disc image and
  the emulator Vita3K. The comment at its top explains how to use it.

## Linux, for the tests

The scene tests also run on a 32-bit Linux build. It uses the same arithmetic as the Vita build and is quicker to work with. It needs
the 32-bit libraries of SDL3 3.2 and FFmpeg 7.1, or newer. On Debian and Ubuntu:

```sh
sudo dpkg --add-architecture i386 && sudo apt-get update
sudo apt-get install libc6-dev-i386 libsdl3-dev:i386 libavcodec-dev:i386 libavutil-dev:i386 libswscale-dev:i386
```

In bash, in the folder of the clone:

```sh
cache=~/.cache/p3vita
source tools/p3vita/options.sh
linux_options
tools/p3vita/build.sh "$cache/build-linux" "${options[@]}"
P4PC_ISO=/path/to/disc.iso "$cache/build-linux"/p3pc
```

[Input scripts](docs/input-scripts.md) says how to run the tests. The tests look for both builds in the folders used above.

## Windows

The build is a cross build on Linux with llvm-mingw 20261006 and `cmake/toolchain-win64.cmake`. `ci/win32/build_deps.sh` makes its SDL3 and FFmpeg.
This fork does not test it. Follow [Orpheus's guide](https://github.com/Raikaru/Orpheus/blob/v0.3.12/BUILDING.md#windows-x64-and-i386-cross-built-on-linux).

## Android

The APK is built in the container of `ci/android/Dockerfile`, with `ci/android/build_deps.sh` and `tools/p3/android_apk.sh`.
This fork does not test it. Follow [Orpheus's guide](https://github.com/Raikaru/Orpheus/blob/v0.3.12/BUILDING.md#android-arm64-v8a).

## Taking a new upstream release

This fork is based on Orpheus v0.3.12 (commit `f0f6dc00`), with the changes on its main branch up to `09a20fd7`. If a comment names a document that is not under `docs/`, look
for it in Orpheus at that version. To take the next release, for example v0.3.13:

1. `git remote add upstream https://github.com/Raikaru/Orpheus.git && git fetch upstream --tags`
2. `git cherry-pick 09a20fd7..v0.3.13`. When it stops, `git rm` the files that this fork has deleted, and resolve the other conflicts.
3. `git submodule update --init`, build for the Vita and for Linux, and run the tests. Then write the new version here.
