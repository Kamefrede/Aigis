# Building

Players do not build anything. They follow the [install guide](packaging/vita/INSTALL.md). This page is for people who change the code.

A build needs no game files. To run the result you need your own disc image.

## What you need

A Linux system. The builds were tested on Ubuntu 26.04 with these tools:

- git, CMake 4.2 (3.20 is the least), Ninja, Python 3.14 (3.11 is the least) and GNU make.
- clang 21 and llvm 21 (`llvm-nm`, `llvm-objdump`, `llvm-objcopy`).
- ccache. It is optional and makes later builds fast.
- [VitaSDK](https://vitasdk.org) in `/usr/local/vitasdk`, with its SDL3: `vdpm sdl3`.

## Get the source

```sh
git clone --recurse-submodules <this repository> p3vita
```

The decompilation has no usable source for RenderWare, the game's graphics library. The build takes that from two more repositories. Use exactly
these commits, and put them where the build scripts look for them:

```sh
mkdir -p ~/.cache/p3vita && cd ~/.cache/p3vita
git clone https://github.com/Raikaru/Persona4-Decompilation.git p4decomp
mkdir p4pin && git -C p4decomp archive 3a2814000d25d16a1aba5ece57d9a098814b0ccc | tar -x -C p4pin
git clone https://github.com/Raikaru/Izanagi.git izanagi
mkdir izroot && git -C izanagi archive 5aea509f6fc47167f1119f420d34b235dd32b802 | tar -x -C izroot
```

To use another folder than `~/.cache/p3vita`, set `P3VITA_CACHE` to it.

## PS Vita

Run this in bash, in the folder of the clone:

```sh
export VITASDK=/usr/local/vitasdk PATH="/usr/local/vitasdk/bin:$PATH"
cache=~/.cache/p3vita
source tools/p3vita/options.sh
vita_options "$(tools/p3vita/build-ffmpeg.sh)"
tools/p3vita/build.sh "$cache/build-vita" "${options[@]}"
```

The result is `~/.cache/p3vita/build-vita/p3pc.vpk`. The [install guide](packaging/vita/INSTALL.md) says how to put it on a console.

- `build-ffmpeg.sh` downloads and builds the movie decoders once. The build itself downloads SceShaccCgExt once.
- `build.sh` needs a build folder outside the clone. After the first time, `tools/p3vita/build.sh "$cache/build-vita"` is enough.
- `build.sh` works in a user namespace, so that all clones share one cache. Where the system forbids that, run
  `cmake -S . -B "$cache/build-vita" -G Ninja "${options[@]}"` and `ninja -C "$cache/build-vita"`.
- `tools/p3vita/release.sh` makes the package for players from a clean commit. It adds the compiled shaders, so it needs a disc image and
  Vita3K. Its first lines explain it.

## Linux, for the tests

The scene tests also run on a 32-bit Linux build. It computes like the Vita build and is quicker to work with. It needs the 32-bit libraries of
SDL3 3.2 and FFmpeg 7.1, or newer. On Debian and Ubuntu:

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

[Input scripts](docs/input-scripts.md) says how to run the tests. They look for both builds in these folders.

## Windows

The build is a cross build on Linux with llvm-mingw 20261006 and `cmake/toolchain-win64.cmake`. `ci/win32/build_deps.sh` makes its SDL3 and FFmpeg.
This fork does not test it. Follow [Orpheus's guide](https://github.com/Raikaru/Orpheus/blob/v0.3.10/BUILDING.md#windows-x64-and-i386-cross-built-on-linux).

## Android

The APK is built in the container of `ci/android/Dockerfile`, with `ci/android/build_deps.sh` and `tools/p3/android_apk.sh`.
This fork does not test it. Follow [Orpheus's guide](https://github.com/Raikaru/Orpheus/blob/v0.3.10/BUILDING.md#android-arm64-v8a).

## Taking a new upstream release

This fork is based on Orpheus v0.3.10 (commit `09db39f1`). Comments that name documents under `docs/` which are not here mean Orpheus's own
documents at that version. To take the next release, here v0.3.11:

1. `git remote add upstream https://github.com/Raikaru/Orpheus.git && git fetch upstream --tags`
2. `git cherry-pick v0.3.10..v0.3.11`. When it stops, `git rm` the files that this fork has deleted, and solve the other conflicts.
3. `git submodule update --init`, build for the Vita and for Linux, and run the tests. Then write the new version here.
