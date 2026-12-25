# Building Orpheus (for contributors)

**Players do not build anything: download a release package from the [Releases page](https://github.com/Raikaru/Orpheus/releases) ([README](README.md#download-and-play)).** This page is for people who change
the code, and for [docs/RELEASING.md](docs/RELEASING.md), which builds the release packages with exactly the commands below.

Orpheus builds `p3pc`, a native executable, from the Persona 3 FES decompilation (the `decomp` submodule) and this repository's platform layer.
**Building needs no game files.** To run the result you need your own disc image ([docs/bring_your_own_iso.md](docs/bring_your_own_iso.md)).

| Target | How | Status |
|---|---|---|
| Windows x64 (`p3pc.exe`, 64-bit guest-memory model) | `cmake/toolchain-win64.cmake`, cross build on Linux below, or [docs/p3/WINDOWS.md](docs/p3/WINDOWS.md) "x64" on Windows | works, same game state as Linux; the main target |
| Windows i386 (`p3pc.exe`) | `cmake/toolchain-win32.cmake`, below, or [docs/p3/WINDOWS.md](docs/p3/WINDOWS.md) | works, same game state as Linux |
| Linux x86-64 (`p3pc`, 64-bit guest-memory model) | `-DP3_LINUX64=ON`, [Linux x86-64](#linux-x86-64) below; [docs/platform/linux.md](docs/platform/linux.md) | works, same game state as the others; the main Linux target (no 32-bit libraries) |
| Linux i386 (`p3pc`) | clang 19 with the 32-bit libraries, below | works; the target the routes and the proof matrix use first |

## What you need

- CMake 3.20+, Ninja, Python 3.11+ and git.
- clang 19 (the host C compiler for the Linux build).
- Linux x86-64 build: the 64-bit development packages of SDL3 3.2 and FFmpeg 7.1 (Debian 13: `libsdl3-dev libavcodec-dev libavutil-dev libswscale-dev`: the tested set; another distribution needs the same
  versions, or `-DP4_LINUX64_PREFIX=` the libraries of `ci/win32/build_deps.sh`) and `llvm` (`llvm-nm`, `llvm-objdump`, `llvm-objcopy`), beside clang 19.
- Linux i386 build: the 32-bit multiarch development libraries for SDL3 and FFmpeg (`/usr/lib/i386-linux-gnu`: `libSDL3.so`, `libavcodec.so`, `libavutil.so`,
  `libswscale.so`) and the 32-bit glibc (`libc6-dev-i386`). Debian 13 "trixie" works.
- Windows builds: **llvm-mingw 20261006** (UCRT; its clang/lld place the `.ps2ram` section) and SDL3 3.4.22 and FFmpeg 7.1.6 built for the target (headers, import libraries, DLLs):
  `sh ci/win32/build_deps.sh <prefix> <llvm-mingw> [x86_64-w64-mingw32]` makes them (`/opt/p4win32` for i686, `/opt/p4win64` for x86_64: the defaults of `P4_WIN32_PREFIX` and
  `P4_WIN64_PREFIX`; it downloads the two source tarballs, checks their sha256 and applies `ci/ffmpeg-7.1-hca-window-alignment.patch`).
- **All of it in one image:** `ci/Dockerfile` is the image the maintainers build in (Debian trixie with the Linux i386 libraries, llvm-mingw in `/opt/llvm-mingw`, the SDL3 / FFmpeg builds
  in `/opt/p4win32` and `/opt/p4win64`, Wine to run the Windows executables headless). `docker build -t p4pc-ci ci/` (an hour, 15 GB), then run the commands below in it
  (`docker run --rm -it -v "$PWD":/work -w /work p4pc-ci bash`).
- The two **RenderWare inputs** below, for a build that can draw.

## The RenderWare inputs

The decompilation has no clean bodies for the RenderWare graphics library. Orpheus gets them from two read-only checkouts that are build inputs and are never committed here
(docs/p3/M2-REPORT.md says how the Persona 4 library is bound to Persona 3 through the twin map). Both repositories are public; use exactly these commits:

| Input | Repository | Commit |
|---|---|---|
| `P3_P4RW_DECOMP`: the Persona 4 decompilation (the library's units) | [Raikaru/Persona4-Decompilation](https://github.com/Raikaru/Persona4-Decompilation) | `3a2814000d25d16a1aba5ece57d9a098814b0ccc` ("Curate canonical RenderWare callable names and kinds"; its tree is the one Izanagi's earlier pin `18016afe` has, a commit a plain clone does not contain) |
| `P3_P4RW_IZANAGI`: Izanagi (its mirror tools, configuration, overrides and headers build the library) | [Raikaru/Izanagi](https://github.com/Raikaru/Izanagi) | `5aea509f6fc47167f1119f420d34b235dd32b802` ("Update to upstream c070edcb0fa7") |

```sh
git clone https://github.com/Raikaru/Persona4-Decompilation.git p4decomp
mkdir p4pin && git -C p4decomp archive 3a2814000d25d16a1aba5ece57d9a098814b0ccc | tar -x -C p4pin
git clone https://github.com/Raikaru/Izanagi.git izanagi
mkdir izroot && git -C izanagi archive 5aea509f6fc47167f1119f420d34b235dd32b802 | tar -x -C izroot
```

Izanagi's clean-room RenderWare layer (the math and the `plcore` subsystems, [docs/p3/RWCLEAN.md](docs/p3/RWCLEAN.md)) needs no checkout: its 19 pinned files are in
[third_party/izanagi-rwclean](third_party/izanagi-rwclean/README.md) (the Izanagi commit they come from is not in the public history), and CMake verifies them against
`config/rwclean_pin.txt` at every configure. `-DP3_RW_CLEAN=none` builds without the layer; `-DP3_RWCLEAN_IZANAGI=<checkout at the pin>` takes the files from a checkout instead.

Without the two inputs the build links, but the RenderWare functions that Persona 3 has no body for stay logged traps and the game cannot draw.

## Linux i386

```sh
git clone --recurse-submodules https://github.com/Raikaru/Orpheus.git orpheus       # the decomp is the `decomp` submodule (an existing clone: git submodule update --init decomp)
cmake -S orpheus -B build -G Ninja -DCMAKE_C_COMPILER=clang \
      -DP3_P4RW_DECOMP=$PWD/p4pin -DP3_P4RW_IZANAGI=$PWD/izroot
ninja -C build p3pc          # at most 2 parallel compiles on a small machine: ninja -j2
P4PC_ISO=/path/to/disc.iso build/p3pc
```

The first build compiles the whole mirror (~375 decomp units and ~150 platform sources): 10 to 15 minutes at `-j2`, and the configure takes a few minutes on a Windows-mounted checkout (the decomp is
globbed). Build in a directory on the Linux file system, not under `/mnt/c`.

## Linux x86-64

The same tree builds the 64-bit Linux executable (the 64-bit guest-memory model; docs/platform/linux.md), with no 32-bit libraries:

```sh
cmake -S orpheus -B build64 -G Ninja -DCMAKE_C_COMPILER=clang -DP3_LINUX64=ON \
      -DP3_P4RW_DECOMP=$PWD/p4pin -DP3_P4RW_IZANAGI=$PWD/izroot
ninja -C build64 p3pc        # a cold build is 25 to 40 minutes at -j2
P4PC_ISO=/path/to/disc.iso build64/p3pc
```

`p3pc` is a position independent executable (the build insists: a non-PIE x86-64 image would sit in the first 64 MiB, where the 64-bit model mistakes a host address for an offset). The census baseline
(`config/port64l_census.txt`) and the reviewed undefined-behaviour baseline are made with clang 19; with another major the build still works and only reports a different census
(`-DP3_CENSUS_CHECK=off`). `-DP4_LINUX64_PREFIX=<dir>` links the SDL3 and FFmpeg that `sh ci/win32/build_deps.sh <dir> /usr x86_64-linux-gnu` built instead of the system's (the libraries of the release
package, which are found next to `p3pc`: its RUNPATH is `$ORIGIN`).

## Windows x64 and i386, cross-built on Linux

In the image above, or anywhere llvm-mingw 20261006 is in `/opt/llvm-mingw` and the DLL prefixes are in `/opt/p4win64` and `/opt/p4win32`. The toolchain file picks the compiler
(`P4PC_LLVM_MINGW` moves llvm-mingw); the result is `build-win64/p3pc.exe` (64-bit) and `build-win32/p3pc.exe` (32-bit), and the DLLs it loads are the prefix's `bin/`
(`SDL3.dll avcodec-61.dll avutil-59.dll swscale-8.dll`):

```sh
cmake -S orpheus -B build-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/orpheus/cmake/toolchain-win64.cmake -DP4_WIN64_PREFIX=/opt/p4win64 \
      -DP3_P4RW_DECOMP=$PWD/p4pin -DP3_P4RW_IZANAGI=$PWD/izroot
ninja -C build-win64 p3pc            # about 25 minutes cold at -j2: the x64 model rewrites every unit of the mirror

cmake -S orpheus -B build-win32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/orpheus/cmake/toolchain-win32.cmake -DP4_WIN32_PREFIX=/opt/p4win32 \
      -DP3_P4RW_DECOMP=$PWD/p4pin -DP3_P4RW_IZANAGI=$PWD/izroot
ninja -C build-win32 p3pc
```

Run the result under Wine (`wine p3pc.exe` beside the four DLLs, `P4PC_GL_API=gl`, see [docs/p3/REMOTE.md](docs/p3/REMOTE.md) "Windows exes under Wine"), or copy the folder to Windows.
Building natively on Windows (Git Bash, MSYS2, llvm-mingw) is in [docs/p3/WINDOWS.md](docs/p3/WINDOWS.md) (`tools/p3/win/setup.sh`, `build.sh`).

## Android (arm64-v8a)

The APK is built in a container that holds the Android SDK 34, NDK r27.2, Gradle 8.7 and a JDK ([ci/android/Dockerfile](ci/android/Dockerfile): `podman build -t p4pc-android ci/android`), with the same two inputs as above mounted
(`p4pin`, `izroot`). Inside it, from the repository root and with a cache directory for SDL3, FFmpeg and Gradle (`/android-cache` below):

```sh
deps=/android-cache/$(sh ci/android/build_deps.sh --name)            # deps-sdl3.4.22-ffmpeg7.1.6: the directory android_apk.sh packs
sh ci/android/build_deps.sh $deps arm64-v8a                          # SDL3 3.4.22 and the FFmpeg 7.1.6 subset, for the ABI
cmake -S . -B build-android -G Ninja -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 \
      -DANDROID_STL=c++_static -DP4_ANDROID_PREFIX=$deps -DP3_P4RW_DECOMP=/path/to/p4pin -DP3_P4RW_IZANAGI=/path/to/izroot
ninja -C build-android p3pc                                          # libmain.so
APK_VARIANT=release ORPHEUS_VERSION_NAME=v0.2.0 ORPHEUS_VERSION_CODE=2 sh tools/p3/android_apk.sh . build-android /android-cache out   # out/orpheus-release.apk, unsigned
```

The release APK is signed with the maintainer's key outside the repository ([docs/platform/android.md](docs/platform/android.md) "Releasing"); a debug APK (`APK_VARIANT=debug`, the default) is signed with Gradle's debug key.

## PS Vita

VitaSDK (`VITASDK` set to its prefix) with SDL3 from vdpm (`vdpm sdl3`), clang 21, and the same two inputs as above. The game code is compiled by clang for armv7-a
with 4-byte enums, the platform layer (`p3port`, `src/platform/vita`) by VitaSDK's GCC with the SDK's short enums, and GCC links. The address model is the fixed-base one
(`P4_GUEST_FIXED_BASE` below, `0x98000000` unless given), its block mapped through kubridge, which the Vita needs installed (`kubridge.skprx` under `*KERNEL` in `config.txt`).
The floats are native: `-DP4_EE_FLOAT=OFF`. FFmpeg with the movie decoders comes from `tools/p3vita/build-ffmpeg.sh`, which prints its prefix.
CMake runs `tools/p3vita/build-shacccg-ext.sh` itself: it fetches SceShaccCgExt once and builds the LGPL library that the game links instead of VitaSDK's GPL one.
The Vita build has no GL, so its renderer is the packet build (`P3_RENDER=packet`, the only choice there): the frames go to a counting sink until the GXM driver exists. It links `p3pc`, checks it with `tools/p3vita/check_cond_bl.py`, and makes `p3pc.self` and `p3pc.vpk`.

```sh
export VITASDK=/usr/local/vitasdk
cmake -S . -B build-vita -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-vita.cmake -DP3_P4RW_DECOMP=/path/to/p4pin -DP3_P4RW_IZANAGI=/path/to/izroot -DP4_PORT64_JOBS=6 \
    -DP4_EE_FLOAT=OFF -DP4_FFMPEG_PREFIX="$(tools/p3vita/build-ffmpeg.sh)"
ninja -C build-vita                                                  # p3pc.self, p3pc.vpk
```

A player needs `libshacccg.suprx` unless the package carries the compiled shaders: `tools/p3vita/pack-shaders.sh build-vita/p3pc.vpk OUT.vpk` adds them (one run in Vita3K)
and proves that a start without the compiler reaches the title.

On the maintainers' machine, build through `tools/p3vita/build.sh`: a fresh worktree then reuses every earlier build's compiles and
generated outputs ([docs/platform/building.md](docs/platform/building.md)).

## Release builds

A release package is built from a clean clone of the commit that is tagged, the same way, with the release named at configure time: `P4PC_BUILD_VERSION=v0.1.0 cmake ...` (the other
builds say `v0.1.0`-less: the version is the newest `vX.Y.Z` tag that is reachable, else this variable, else empty; the update check compares it with the newest release,
[docs/platform/diagnostics.md](docs/platform/diagnostics.md)). `-DCMAKE_BUILD_TYPE` is not used: the flags are the port's own and are the same for every build, and there are
no debug or trace options in a build unless one of the options below is given. The released packages are configured with **`-DP3_MODAPI=OFF`**: file mods (Aemulus, Reloaded-II, texture
packs, [docs/MODS.md](docs/MODS.md)) and the mods gate are in every build, the mod API (rules packages and scripts, a developer preview: [docs/p3/MODAPI.md](docs/p3/MODAPI.md)) is compiled out;
without the option a build has it, hard off unless a rules package is named. [docs/RELEASING.md](docs/RELEASING.md) has the rest (packaging, tests, the GitHub release).

## Options

- `-DP3_AUTO_INIT=zero|none|pattern` (default `zero`): every build zero-initialises the locals of the mirror and the game zero-fills its heaps (`P4PC_HEAP_ZERO`,
  on unless `=0`), so a read of memory the game never wrote sees zero on every target and the same routes play the same on Linux, win32 and win64
  ([docs/p3/bug-classes.md](docs/p3/bug-classes.md) classes 25 and 26). `none` builds the old mirror and `pattern` is the diagnostic flavour: an A/B for a
  bug hunt, not a supported way to play.
- `-DP4_RETAIL=/path/to/SLUS_216.21` additionally checks your executable against `config/retail_fnptr_words.txt` (SHA-256 `d1b163eb...`; only addresses are in
  that file).
- `-DP3_RW_CLEAN=none` builds without Izanagi's clean RenderWare layer (the Persona 4 library keeps the math).
- `-DP4_GUEST_FIXED_BASE=0x98000000` (Linux i386 and the Vita; on Linux the default is empty, the identity model; the Vita's fallback when its default `0x98000000` is taken is `0xA0000000`): the 64-bit guest-memory model of [docs/port64.md](docs/port64.md) on the 32-bit host, with the
  64 MiB guest block mapped at that address and the base a compile-time constant. The mirror is rewritten as in the x64 build (use a build directory of its own; the rewrite is
  slower than the plain mirror, `-DP4_PORT64_JOBS=N` sets its parallel jobs).

## Regenerating inputs

All derived from the decompilation or the retail executable, none from game data beyond addresses:

```sh
python tools/p3/gen_config.py                                   # config/units.txt from the decomp's unit rule
python tools/gen_port.py fnptr-words --retail SLUS_216.21       # config/retail_fnptr_words.txt
```

## Maintainer tools

`tools/p3/remote`, `tools/p3/local`, `tools/p3/matrix.py` and `tools/p3/prepush.sh` build and run the port on remote hosts and compare targets. They are optional and
read their hosts and directories from the environment ([docs/p3/REMOTE.md](docs/p3/REMOTE.md) "Configuration"); nothing in them is needed to build or play.
