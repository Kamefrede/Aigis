# Third-party components and licences

Orpheus's own code is under the MIT licence ([LICENSE](LICENSE), [NOTICE](NOTICE)). Everything below keeps its own licence. Release builds
link the libraries listed as "linked"; nothing else is shipped with the source tree. [third_party/README.md](third_party/README.md) says what the `third_party/`
directory holds.

## In this repository

| Component | Where | Licence | Licence text |
|---|---|---|---|
| Izanagi (Persona 4 port; Copyright (c) 2026 Izanagi contributors) | the platform layer and shared tools that Orpheus started from: `src/platform`, `src/render`, `src/movie`, `src/viewer`, `include/p4pc`, `tools/`, `cmake/`, `ci/win32`, `docs/platform`; per-file origin in [docs/publication-audit.tsv](docs/publication-audit.tsv) | MIT | [MIT-Izanagi.txt](LICENSES/MIT-Izanagi.txt) |
| Izanagi's RenderWare clean layer | `third_party/izanagi-rwclean/` (the 19 files that `config/rwclean_pin.txt` pins, copied unchanged; [README](third_party/izanagi-rwclean/README.md)), `config/rwclean/` (the port's binding and one variant file, `rwc_vu0.c`) | MIT (SPDX line in each file), Copyright (c) 2026 Izanagi contributors | [MIT-Izanagi.txt](LICENSES/MIT-Izanagi.txt) |
| miniz 3.0.2 (with upstream's guard against a zero code length, CVE-2018-12913, in `miniz_tinfl.c`) | `third_party/miniz/` | MIT (RAD Game Tools, Valve Software, Rich Geldreich, Tenacious Software LLC) | [third_party/miniz/LICENSE](third_party/miniz/LICENSE) |
| fdlibm (Sun Microsystems), through the retail newlib libm | translated in `src/platform/ee_libm.c` and `src/platform/ee_dlibm.c`; the generator templates in `tools/mips2c.py` and `tools/mips2c_double.py` carry the same notice | fdlibm notice: permission to use, copy, modify and distribute, provided the notice is kept | [fdlibm-Sun.txt](third_party/licenses/fdlibm-Sun.txt) |
| newlib stdio and stdlib (University of California, Berkeley; AT&T), through the retail executable | translated in `src/platform/ee_printf.c`, `ee_scanf.c`, `ee_strtod.c`, `ee_dtoa.c`, `ee_decimal.c` | BSD (advertising clause rescinded) and the AT&T dtoa notice | [newlib-BSD.txt](third_party/licenses/newlib-BSD.txt) (verbatim from those file headers) |
| dlmalloc (Doug Lea), through the retail newlib allocator | translated in `src/platform/ee_heap.c` | public domain | none required |
| sky2hook (tge-was-taken) | parts of `src/render/p4gl_*.c`, each marked with a comment naming the sky2hook source file | reuse permitted by its author (no licence file in its repository; the permission is recorded) | [sky2hook-permission.txt](third_party/licenses/sky2hook-permission.txt) |
| LodePNG | `third_party/lodepng/` | Zlib | [LodePNG-zlib.txt](third_party/licenses/LodePNG-zlib.txt) |
| PyInstaller 6.22.3 bootloader and run-time files; CPython (3.12 in the Windows tool, 3.13 in the Linux tool) and its standard library | inside the frozen `orpheus-mods` / `orpheus-mods.exe` of the Windows x64 and Linux x64 packages (made by `tools/p3/orpheus_mods/freeze.py`; not in the game, not in the repository) | PyInstaller: GPL-2.0-or-later **with the Bootloader Exception** (the bootloader and its run-time files may be embedded in a program distributed under any terms; run-time hooks Apache-2.0); CPython: PSF-2.0 (the same licence text for 3.12 and 3.13, with the notices of the bundled parts) | [PyInstaller-COPYING.txt](third_party/licenses/PyInstaller-COPYING.txt), [Python-3.12-LICENSE.txt](third_party/licenses/Python-3.12-LICENSE.txt) |
| bc7enc (2022-07-03) | `third_party/bc7enc/bc7enc.c`, `bc7enc.h`: the BC7 encoder of texture pack conversion (`src/render/p4texconv.c`) | MIT option selected (MIT or public domain) | [bc7enc-MIT-or-Unlicense.txt](third_party/licenses/bc7enc-MIT-or-Unlicense.txt) |
| bcdec 0.985 (BC7 only) | `third_party/bcdec/bcdec.h`, static-inline Golden CPU texture decoder; BC1-3 and BC7 by texture pack conversion (`src/render/p4texconv.c`) | MIT option selected | [bcdec-MIT.txt](third_party/licenses/bcdec-MIT.txt) |
| xxHash 0.8.3 (XXH3-64 only) | `third_party/xxhash/xxhash.h`, inlined by the texture replacement prototype (`src/render/p4gl_texreplace.c`) to compute PCSX2-compatible texture names | BSD-2-Clause | [xxHash-BSD-2-Clause.txt](third_party/licenses/xxHash-BSD-2-Clause.txt) |
| recvx-decomp CRI headers (AshfordFamily) | in the decomp submodule, `include/cri/recvx-decomp-cri/` | MIT | [recvx-decomp-MIT.txt](third_party/licenses/recvx-decomp-MIT.txt) |
| PSPSDK's debug font (Marcus R. Brown, James Forshaw, John Kelley), as VitaSDK's samples carry it (`debugScreenFont.c`) | compiled into the Vita build by `src/platform/vita/message_vita.c`, from the SDK's folder | BSD-3-Clause | [PSPSDK-BSD.txt](third_party/licenses/PSPSDK-BSD.txt) |
| Okumura LZARI and Ross Ridge's mymc (formats) | adapted in `src/platform/memcard/import_max.c` (attributed in that file's header) and ported to Python in `tools/p3/saveimport.py` (a developer tool) | public domain (LZARI.C: "use, distribute, and modify freely"; mymc's `ps2save.py`: "Public Domain") | none required |

The clean-room reverb in `src/platform/sound/p4snd_reverb.c` follows the hardware descriptions of the
[psx-spx documentation](https://psx-spx.consoledev.net/soundprocessingunitspu/) (Sound Processing Unit: SPU Reverb Registers, SPU Reverb Formula and Reverb Buffer
Resampling); no code was copied from it.

## Linked or used at build time, not in this repository

| Component | How it is used | Licence | Licence text |
|---|---|---|---|
| SDL3 3.4.22 | linked (built from the pinned release tarball for Windows and the Linux x64 package by `ci/win32/build_deps.sh`, and in the build image by `ci/linux/build_sdl.sh`; the Linux i386 package uses the system's SDL3 3.2 or later) | zlib | [SDL3-zlib.txt](third_party/licenses/SDL3-zlib.txt) |
| FFmpeg 7.1.6: libavcodec, libavutil, libswscale | linked dynamically (replaceable shared libraries): MPEG-2 video and ADX decoding for the movie player; Windows builds and the Linux x64 package (`libavcodec.so.61`, `libavutil.so.59`, `libswscale.so.8` beside `p3pc`, replaceable) use the LGPL-only configuration of `ci/win32/build_deps.sh` | LGPL-2.1-or-later (GPL, nonfree and version3 configurations must not be used) | [FFmpeg-LGPL-2.1.txt](third_party/licenses/FFmpeg-LGPL-2.1.txt) |
| llvm-mingw runtime: mingw-w64 CRT, winpthreads, compiler-rt, libc++ / libc++abi / libunwind | statically linked into the Windows executables | permissive; Apache-2.0 WITH LLVM-exception | [mingw-w64-runtime.txt](third_party/licenses/mingw-w64-runtime.txt), [winpthreads.txt](third_party/licenses/winpthreads.txt), [llvm-mingw-compiler-rt.txt](third_party/licenses/llvm-mingw-compiler-rt.txt), [LLVM-libcxx.txt](third_party/licenses/LLVM-libcxx.txt) |
| Android APK (arm64-v8a): SDL3 3.4.22 with its Java classes, FFmpeg 7.1.6 libavcodec / libavutil / libswscale, the Android NDK 27 runtime (libc++ static) | built by `ci/android/build_deps.sh` and the NDK toolchain in the `ci/android` image; SDL3 and FFmpeg are separate shared libraries in the APK (replaceable by repacking and re-signing), the licences, notices and source archives of the recipe are in the APK's `assets/` | zlib (SDL3); LGPL-2.1-or-later (FFmpeg, the same LGPL-only configuration as the Windows DLLs); Apache-2.0 WITH LLVM-exception (NDK runtime) | [SDL3-zlib.txt](third_party/licenses/SDL3-zlib.txt), [FFmpeg-LGPL-2.1.txt](third_party/licenses/FFmpeg-LGPL-2.1.txt), the NDK's NOTICE files inside the APK |
| PS Vita: FFmpeg n8.0.1 with `tools/p3vita/ffmpeg-vita.patch` | linked **statically** (`tools/p3vita/build-ffmpeg.sh`) | LGPL-2.1-or-later | [LGPL-2.1.txt](packaging/vita/licenses/LGPL-2.1.txt) |
| PS Vita: pthread-embedded (VitaSDK, commit `11d2e5722d98`) | linked **statically** | LGPL-2.1; Vita parts MIT | [COPYING](packaging/vita/licenses/pthread-embedded-COPYING.txt) |
| PS Vita: SDL 3.4.16, newlib, libgcc, VitaSDK and taiHEN stubs | linked statically | permissive; libgcc GPL-3.0 with the runtime exception | [packaging/vita/licenses](packaging/vita/licenses/README.md) |
| PS Vita: SceShaccCgExt, commit `d3c83efceede`, without Sony's intrinsic declarations and the Cg pragmas, which its licence can not cover (`tools/p3vita/shacccg-ext-vita.patch`) | linked **statically** (`tools/p3vita/build-shacccg-ext.sh`; VitaSDK's package 1.0.1 is GPL-3.0 and is not linked) | LGPL-2.1 | [LGPL-2.1.txt](packaging/vita/licenses/LGPL-2.1.txt) |
| PS Vita: kubridge | a plugin the player installs; not shipped. The game imports one of its calls through a stub made from its ids (`src/platform/vita/kubridge.yml`), with none of its library or header | none stated upstream | none: nothing of it is distributed |
| GCC libgcc | static runtime objects of the Linux toolchain (integer and soft-float helpers) | GPL-3.0 WITH GCC-exception-3.1 | [GCC-GPL-3.0.txt](third_party/licenses/GCC-GPL-3.0.txt), [GCC-runtime-exception.txt](third_party/licenses/GCC-runtime-exception.txt) |
| Persona 4 decompilation ([Raikaru/Persona4-Decompilation](https://github.com/Raikaru/Persona4-Decompilation)) at commit `3a281400` (the tree of Izanagi's pin `18016afe`) | build input (RenderWare library units); never copied here | its own terms, including those of the SDK headers it compiles against | in that repository |
| Izanagi ([Raikaru/Izanagi](https://github.com/Raikaru/Izanagi)) at the commit named in `BUILDING.md` | build input (mirror tools, configuration, overrides and headers that build the Persona 4 RenderWare library); never copied here | MIT | [MIT-Izanagi.txt](LICENSES/MIT-Izanagi.txt) |
| Community PCSX2 widescreen patch for SLUS-21621 (`PCSX2/pcsx2_patches`, `patches/SLUS-21621_94A82AAA.pnach`, group `[Widescreen 16:9]`; nemesis2000, devina, CeruleansBlue, Arapapa, The Calculator, Alexankitty) | a **specification only**: `config/widescreen_sites.tsv`, `docs/p3/WIDESCREEN.md` and `docs/p3/WIDESCREEN-ROWS.tsv` name the values it changes and by how much; none of its code is copied, and the patch file is not stored here (`tools/p3/oracle/ws_pnach.py` fetches it for retail reference runs) | the upstream repository has no licence file | none: nothing of it is distributed |
| Megami-Decomps/p3fes-decomp | the `decomp` submodule: the game's decompiled C | CC0 1.0; vendor notices in its own tree | in that repository |

## Not covered by this repository's licence

- **The game.** Persona 3 FES, its code, data, audio, video and trademarks belong to Atlus and SEGA. The original executable and game assets are not distributed in
  this repository.
- **Reconstructed code** (`overrides/`, `src/cri/` and the other files [NOTICE](NOTICE) lists; SPDX `LicenseRef-reconstructed`): no licence is granted, see
  [LICENSES/LicenseRef-reconstructed.txt](LICENSES/LicenseRef-reconstructed.txt).
- **Code derived from sky2hook** is used under the permission its author granted (the comment cited in [sky2hook-permission.txt](third_party/licenses/sky2hook-permission.txt)).
