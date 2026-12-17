# Releasing Orpheus

How a release is cut, written from the first thirteen (v0.1.0, v0.2.0, v0.2.1, v0.3.0, v0.3.1, v0.3.2, v0.3.3, v0.3.4, v0.3.5, v0.3.6, v0.3.7, v0.3.8 and v0.3.9). A release is four zip packages (Windows x64, Windows i386, **Linux x64**, the main Linux download, and Linux i386 for systems that still have the 32-bit libraries), from v0.2.0 an Android APK (arm64-v8a, step 2b),
`SHA256SUMS.txt` and release notes, attached to a GitHub release of [Raikaru/Orpheus](https://github.com/Raikaru/Orpheus/releases). Players download it ([README](../README.md#download-and-play)); they never build.
v0.1.0 and v0.2.0 were marked **pre-release**; from v0.2.1 a release is a full GitHub release, so that launchers such as RecompLauncher can install it and the update check offers it, and the README, QUICKSTART and the notes say plainly that the port is still early and incomplete.

The rule that makes a release trustworthy: **the binaries are built from the public tree** (a clean clone of the commit that gets the tag, the two public inputs of
[BUILDING.md](../BUILDING.md), nothing of the maintainers' setup), **the packages that are tested are the packages that are published**, and nothing from the game disc is in them.

## 0. Decide

- The commit: the head of the public `main`, which is the verified tree (the maintainers' sync notes). Nothing is built from a working branch.
- The version `vMAJOR.MINOR.PATCH` (`v0.1.0` was the first, `v0.2.0` the second: the Android APK, the experimental 60 Hz field mode; `v0.2.1` the third: RecompLauncher support, the first full release; `v0.3.0` the fourth: the in-game settings menu and the experimental 16:9 widescreen; `v0.3.1` the fifth: fixes only, the boot-executable cache keyed by SHA-256, no update request under RecompLauncher; `v0.3.2` the sixth: the 64-bit Linux download, a clean process exit on Android, fuller crash reports; `v0.3.3` the seventh: the walking animations of the 60 Hz field mode, a disc image check that says what is wrong with a file, the native stencil for the projected shadows on Windows and Linux; APK version code 7; `v0.3.4` the eighth: Android sound through the port's own AAudio output and SDL 3.2.12 (the stuttering of SDL 3.2.10's AAudio output), every Android library 16 KiB aligned, FFmpeg 7.1.6 without the unused hca and vp9 decoders; APK version code 8; `v0.3.5` the ninth: file mods (Aemulus Package Manager output, Reloaded-II, texture packs incl. PCSX2 packs such as P3HD) through the mods gate, the `orpheus-mods` program in the Windows x64 and Linux x64 packages, SDL 3.4.22 on every platform; the mod API compiled out (`-DP3_MODAPI=OFF`); APK version code 9; `v0.3.6` the tenth: the Aemulus launcher `pcsx2-orpheus.exe` in the Windows packages, the texture dump includes interface pictures (menus, portraits, the party panel), the 64-bit message-text crash fix for mods; APK version code 10; `v0.3.7` the eleventh: fixes only, from the issue #4 report and a sanitizer sweep: the title and menu music stops when it should, field music continues across floor changes, battle music starts on time, cutscene cameras move smoothly on Windows x64, the dark glow behind the title logo and the white outlines on Shuffle Time cards are gone; APK version code 11; `v0.3.8` the twelfth: fixes only, from the issue #4 report: the party, All-Out Attack and story cut-ins draw (Fuuka's missing portrait in her "Sorry I'm late!" scene was that cut-in), and on the 32-bit builds (Windows i386, Linux i386) Junpei's max HP/SP at Persona level 2 was wrong; ; `v0.3.9` the thirteenth: fixes for GitHub issue #4 and the Izanagi sync: the log now prints a start line (build, OS, display settings, mods) and a GPU line at every start; battle planar shadows no longer double-darken; the Distress, Charm, Fear and Rage icons are right way up; the shop cover and the critical-hit line effect are fixed; PTank/Im3D fog and particle blending; sound effects closer to the PS2 (the SE voice model and play handles); PCSX2 memory cards up to 64 MiB and damaged saves import more leniently; `video.aspect` accepts any N:M ratio (4:3 still the default); Android: the touch pad hides when a controller is connected; APK version code 13). The README's status section and [docs/QUICKSTART.txt](QUICKSTART.txt) must say what is true of this commit (what works, what has been
  played, the known gaps); fix them first and sync, because the zips carry QUICKSTART.txt and the notes are written from the status.
- The build inputs are exactly the commits of BUILDING.md (Persona 4 decompilation `3a281400`, Izanagi `5aea509f`). When one moves, the maintainers re-prove that the public input builds the same
  executables as the pinned private one (the sync procedure's "Izanagi pins" step) before the move reaches BUILDING.md.

## 1. Build the four targets from a clean clone

On a Linux machine with the `p4pc-ci` image ([BUILDING.md](../BUILDING.md); `localhost/p4pc-ci` on the maintainers' build hosts, run with `--cpus=2`, nice, `ninja -j2`):

```sh
git clone --recurse-submodules https://github.com/Raikaru/Orpheus.git orpheus && git -C orpheus checkout --detach <commit>
git -C orpheus submodule update --init       # the decomp: the commit the gitlink names
# p4pin and izroot exactly as BUILDING.md says ("The RenderWare inputs")
export P4PC_BUILD_VERSION=v0.1.0              # the release's name, at configure time
cmake -S orpheus -B build-lx -G Ninja -DCMAKE_C_COMPILER=clang -DP3_MODAPI=OFF -DP3_P4RW_DECOMP=$PWD/p4pin -DP3_P4RW_IZANAGI=$PWD/izroot && ninja -C build-lx -j2 p3pc
cmake -S orpheus -B build-l64 -G Ninja -DCMAKE_C_COMPILER=clang -DP3_LINUX64=ON -DP3_UB_GUARD=fail -DP3_MODAPI=OFF -DP3_P4RW_DECOMP=$PWD/p4pin -DP3_P4RW_IZANAGI=$PWD/izroot && ninja -C build-l64 -j2 p3pc
sh orpheus/ci/win32/build_deps.sh $PWD/linux64deps /usr x86_64-linux-gnu      # SDL3 3.4.22 and the LGPL FFmpeg 7.1.6 of the linux-x64 package (needs patch, curl, nasm, make, cmake, ninja: the image has them; a host's older image may lack `patch`)
cmake -S orpheus -B build-w64 ... toolchain-win64.cmake ... -DP3_MODAPI=OFF && ninja -C build-w64 -j2 p3pc
cmake -S orpheus -B build-w32 ... toolchain-win32.cmake ... -DP3_MODAPI=OFF && ninja -C build-w32 -j2 p3pc
python3 orpheus/tools/p3/orpheus_mods/freeze.py tools-l64 --check     # the orpheus-mods program (Linux x64), in a venv with pyinstaller==6.22.3; on a Windows PC the same for tools-w64/orpheus-mods.exe
```

(the full command lines are in BUILDING.md). A release build is the default build with `-DP3_MODAPI=OFF` (from v0.3.5: the mod API, a developer preview, is compiled out of every package; the Android build too; file mods and the mods gate stay): no debug or trace option, the update check off by default (`[updates] check = 0`), heap zero-fill on.
**Write down** the commit of the Orpheus clone, of the decomp submodule, of the two inputs, the image id (`podman image inspect`), the compiler versions and every command: they go into the release
notes' "Built from" paragraph and `VERSION.txt` carries the Orpheus commit. Build on a host nothing else is using (one build at a time); a cold build is 10 to 15 minutes (Linux i386), 10 (win32),
25 (win64) and 30 to 40 (Linux x64: the same rewrite and compile of the whole mirror as win64) at `-j2`.

The Windows executables can equally be built natively on a Windows PC (Git Bash, llvm-mingw 20261006: [docs/p3/WINDOWS.md](p3/WINDOWS.md); the maintainers' `tools/p3/local/lbuild.sh` is that build with a compiler cache);
the v0.1.0 Windows packages were. Either way the inputs, the commits and `P4PC_BUILD_ID` / `P4PC_BUILD_VERSION` are the same, and **the build id must be the release's: a build directory that was configured for an
earlier commit keeps its old id until CMake is re-run** (check `p3pc --version` on the result: it prints the release and the first 12 hex of the commit).

**A clean build** (v0.2.0; v0.1.0's builds were incremental) is a fresh clone of the public repository and of the two inputs (`git archive` of the pins into directories), a **fresh build directory per target, and no compiler cache**
(the container recipe of the maintainers' `rbuild-remote.sh` without the `ccache` launcher: sources at `/orpheus/src`, the inputs read-only at `/orpheus/p4pin` and `/orpheus/izroot`, the build at `/orpheus/build`, `SOURCE_DATE_EPOCH=0`,
`P4PC_BUILD_VERSION=<the release>` and `P4PC_CHECK_SHA=<the commit>` in the environment, `ninja -j4`), one build at a time on the host; the clone is mounted read-write (the Android Gradle step writes under `android/`). Times at `-j4` on an 8-core host shared with other jobs:
Windows x64 18 minutes, Linux 8.5, Windows i386 8, Android 17, Linux x64 about as long as Windows x64. Check `p3pc --version` on each result: it must say the release and the first 12 hex of the commit, and not `-dirty`.

**Prove that the public inputs build what the maintainers' pinned ones do** (a sync that did not move a pin repeats it on the final tree): build the same tree once more **without its `.git`** (a copy made with `tar --exclude=.git`: the build id is then `unknown`, as in the maintainers'
pre-push guard, whose hosts have no `.git` either) with the public inputs, and compare it with the executable the guard built from the same code with the private pins. A Linux build records an MD5 of every source file in its DWARF and a GNU build id, so a scrubbed
comment changes the file but not the code: compare after `llvm-objcopy --strip-debug --remove-section .note.gnu.build-id` (the loaded sections `.text .rodata .data` are identical before it too). The Windows executables carry no such debug info and compare whole.
v0.2.0: the Linux executable of the public inputs and the guard's are byte-identical after that. The Linux x64 executable is a Linux build too (its debug info names the source files by MD5, and the host's compiler cache decides which spelling of a file with the same preprocessed text it carries): compare it stripped the same way.

The Windows packages take the four DLLs (`SDL3.dll avcodec-61.dll avutil-59.dll swscale-8.dll`) from the prefix that `ci/win32/build_deps.sh` made (SDL3 3.4.22, FFmpeg 7.1.6 with the LGPL-only
configuration and `ci/ffmpeg-7.1-hca-window-alignment.patch`): `/opt/p4win32` and `/opt/p4win64` in the image, `tools/p3/win/setup.sh`'s `p4win32` / `p4win64` on a Windows PC. Record their sha256 in the notes.
The Linux x64 package takes `libSDL3.so.0 libavcodec.so.61 libavutil.so.59 libswscale.so.8` from the `lib/` of the prefix that `sh ci/win32/build_deps.sh <prefix> /usr x86_64-linux-gnu` made in the image (the same SDL3 and FFmpeg sources, checksums, options and patch as the DLLs; built by the image's clang): record their sha256 too.
`p3pc` is a position independent executable with the RUNPATH `$ORIGIN`, so the libraries beside it are the ones it loads, and **the executable the proof matrix tested (target `l64`, built against the system's libraries by soname) is the one that ships**: the package's libraries have the same sonames.

## 2. Package

`tools/p3/release/package.sh` makes one zip per target from the build's executable (in the container: it needs `llvm-strip`, `strip`, `python3`):

```sh
package.sh --target windows-x64  --version v0.1.0 --exe build-w64/p3pc.exe --dlls /opt/p4win64/bin --tools tools-w64 --out dist --symbols dist/symbols
package.sh --target windows-i386 --version v0.1.0 --exe build-w32/p3pc.exe --dlls /opt/p4win32/bin --out dist --symbols dist/symbols
package.sh --target linux-x64    --version v0.1.0 --exe build-l64/p3pc --libs linux64deps/lib --tools tools-l64 --out dist --symbols dist/symbols
package.sh --target linux-i386   --version v0.1.0 --exe build-lx/p3pc                              --out dist --symbols dist/symbols
( cd dist && sha256sum Orpheus-v0.1.0-*.zip > SHA256SUMS.txt )
```

Each zip is one folder `Orpheus-<version>-<target>/`: the executable (debug info stripped; the unstripped one is kept in `dist/symbols/` under the build id, to resolve the addresses of a crash
log; not published), the DLLs (Windows) or `libSDL3.so.0 libavcodec.so.61 libavutil.so.59 libswscale.so.8` (linux-x64), `QUICKSTART.txt`, `LICENSE`, `NOTICE`, `THIRD_PARTY.md`, `LICENSES/`, `third_party/licenses/`, `third_party/miniz/LICENSE`, `VERSION.txt`, `recomplauncher.json` (from the repository root: RecompLauncher reads it next to
the program, and only the copy in the release reaches players) and, for Windows and linux-x64,
`source/` (the FFmpeg recipe and patch: the LGPL's replace-the-library condition). The Windows zips also hold `pcsx2-orpheus.exe`, the launcher a mod
manager is pointed at instead of `p3pc.exe` (Aemulus Package Manager's picker only takes a name containing "pcsx2", and a file named exactly `pcsx2.exe`
loses the disc image from its command line: [MODS.md](MODS.md) "One-time setup"); it is a dependency of the `p3pc` target (`cmake/p3/900-link.cmake`,
`src/platform/win32/pcsx2_orpheus.c`), stripped like the game, and `package.sh` refuses a package whose launcher is missing or imports a DLL it does not
ship. From v0.3.5 the Windows x64 and Linux x64 zips also hold `orpheus-mods.exe` / `orpheus-mods` (`--tools DIR`: the frozen
mod tool of `tools/p3/orpheus_mods/freeze.py`, one file with its own Python; [docs/FIRST-MOD.md](FIRST-MOD.md)); `freeze.py --check` runs it against the tool's golden cases and every example of the player docs first. The script refuses a Windows executable that imports a DLL it does not ship (no MinGW runtime DLL), and a linux-x64 executable that is not a position
independent x86-64 ELF or whose libraries need anything but the shipped ones and glibc's own; it measures the glibc the files ask for (the newest `GLIBC_x.y` symbol version of `p3pc` and the four libraries: 2.38 for v0.3.2) and writes it
into the package's `recomplauncher.json` (`system.linux.glibc`) and `VERSION.txt` (the i386 package keeps the file's value, 2.41, the Debian 13 i386 libraries'). The zip holds no symlink: each library is the file its soname names.
**No game data**: the package holds nothing from the disc, and `package.sh` copies nothing outside the repository and the build.

## 2b. The Android package

The fifth package of a release, built in the `p4pc-android` image (SDK 34, NDK 27.2.12479018, Gradle 8.7; [BUILDING.md](../BUILDING.md) "Android (arm64-v8a)") from the same clean clone and the same two inputs. Its steps, from the maintainers' notes
([docs/platform/android.md](platform/android.md) "Releasing"):

1. **Build** the unsigned release APK with the release's name and a version code that grows with every release (Android refuses to update to a lower one): `ORPHEUS_VERSION_NAME=v0.2.0 ORPHEUS_VERSION_CODE=2 APK_VARIANT=release sh tools/p3/android_apk.sh ...`
   after the native build (BUILDING.md). It leaves `orpheus-release.apk` (R8-shrunk, zip-aligned, 16 KiB page aligned), the unstripped `libmain-arm64-v8a.so`, `symbols-arm64-v8a.tar.gz` and R8's `mapping-arm64-v8a.txt`.
   Keep the last three with the release (an `llvm-addr2line` of a crash log needs the exact library); **do not publish them**. Record the NDK, the SDK and the image id like the other targets.
2. **Sign** on the PC that holds the key, never on a build host: `python tools/p3/android_sign.py orpheus-release.apk --out Orpheus-v0.2.0-android-arm64.apk` (apksigner v2 and v3 schemes, then `apksigner verify`, which also checks
   the native libraries' alignment). The key is `~/.orpheus-android/orpheus-release.jks` with its password file beside it (`android_sign.py --create-key` made them: alias `orpheus`, RSA 4096, 100 years); `ORPHEUS_ANDROID_KEYSTORE`,
   `ORPHEUS_ANDROID_KEYPASS_FILE` and `ORPHEUS_APKSIGNER` (the image's `apksigner.jar`, copied out with `podman cp`) name the inputs. **Back the key and its password up outside the PC**: a release signed with another key cannot update
   an installed one and the key cannot be recovered. Record the signer certificate's SHA-256 in the notes.
3. **Test the signed APK as a player would**, on a phone (nothing is tested in an emulator; v0.2.0 on the Galaxy S20+ took about 6 minutes of the phone: `install` 15 s, `push-iso` of the 4.6 GB image 112 s, `run ng` 43 s, `run visit` 11 s, a minute of `live`, then `uninstall` and removal of the app's media folder, which leaves the lab phone as it was found;
   compare each run with a desktop run of the same package through `tools/p3/android_compare.py`, which checks the steps, every flip, every state line, the end and the audio hash). `adb install` it (application id `io.github.raikaru.orpheus`, separate from the debug build's `.debug`), and run the two smoke routes from it
   (`tools/p3/android_run.py install` and `run --route ...`, [android.md](platform/android.md) "Testing"): they must give the desktop packages' numbers. The release build has no `.debug` suffix and no debuggable flag. The phone is a shared lab
   phone: `android_run.py` holds its lock for one command at a time; remove the disc image and the release app from it when done.
4. **Publish** the APK next to the zips with its SHA-256 in `SHA256SUMS.txt`. The notes say arm64-v8a, Android 7.0 (API 24) or newer, and which devices it has run on (one: a Galaxy S20+).

## 3. Test the packages as a player would

On a machine or container without the build setup: unzip each package into an empty directory, point the program at the disc image, and run it from there.

- **Linux:** a fresh Debian 13 container with only what QUICKSTART.txt tells a player to install (`debian:trixie-slim` plus those packages; add Xvfb to stand in for a desktop when the player path, with no test
  variable, is to be run: settings file, log files). **Linux x64:** `tools/p3/release/test_linux64.sh <zip> <your disc image>` does all of this (podman, network for the image builds, about 15 minutes for five distributions; it prints one `OK` / `FAILED` line each); by hand: unzip with a tool that keeps the file modes (`unzip`: `p3pc` and the libraries are 0755), and run the zip in a clean container of every
  distribution the QUICKSTART lists packages for, with only those packages and no 32-bit anything: Debian 13 (`debian:trixie-slim`), Ubuntu 24.04, Fedora (`fedora:latest`), Arch (`archlinux:latest`); `SDL_VIDEODRIVER=offscreen` for the headless smoke routes and Xvfb (`xvfb-run`) for the
  X11 path of the player. Each must give the proof matrix's numbers (`newgame-4-18-exit.route`: 74 steps, exit 0 at flip 53,529, 0 `TRAP` lines, audio `c45de8799f7e...`), also with `libSDL3.so.0` deleted from the folder where the distribution has SDL3 (Arch's 3.4 was tried). A missing X11 library (libxi6) makes SDL3 3.2.10 crash on X11
  at its start (the first Debian test image had none): the package list in QUICKSTART.txt is the tested one. **Windows x64 and i386:** natively on a Windows PC, unzipped into an empty folder, through `tools/p3/local/lrun.sh --bin <unzipped p3pc.exe>` (hidden window, silent,
  soft stop, one game at a time: [docs/p3/LOCAL-RUN.md](p3/LOCAL-RUN.md)); Wine 10 on a Linux host ([docs/p3/REMOTE.md](p3/REMOTE.md) "Windows exes under Wine") is the fallback. The only files are the zip's.
- Headless smoke routes from the unzipped files, `P4PC_TURBO=2 P4PC_INPUT_STATE_LOG=1 P4PC_INPUT_SCRIPT=<flattened route> P4PC_AUDIO_HASH=<file>` with the disc image: `newgame-4-18-exit.route` (New Game
  to the lounge on 4/18 with the first battle: **74 steps, 53,529 flips, 0 `TRAP` lines, exit 0, audio PCM sha256 `c45de8799f7e...`**) and `tartarus-4-22-visit-exit.route` from the fixture
  `tartarus-entrance-4-22` (28 steps, 5,410 flips, audio `55cfcc053713...`). They must be the same on all three targets, and equal to the proof matrix's numbers
  ([docs/p3/REMOTE.md](p3/REMOTE.md)). A change of game behaviour moves these numbers: then they are updated here, from the matrix, in the commit that moved them.
- The command line of the Windows executable (`--version`, `--help`, `--import-save` with `P4PC_SAVE_DIR` pointing at a scratch folder). Since v0.2.0 its text goes to the terminal that started it (the executable joins the parent's console
  with `AttachConsole` unless stdout / stderr are redirected; started from Explorer it stays silent), and into a file with `> out.txt 2>&1` as before: test both.
- **The experimental 60 Hz field mode** (from v0.2.0): the same package with `P4PC_FRAMERATE=60` runs `fps-walk2.route` (the 1F lounge, 15 continuous holds; fixture `gf-p3v-15538-Save7-11-1` of the maintainers' saves, `lib/load_slot1_any.route`) and must end as at 30 (both
  end at flip 1,718 in the maintainers' runs, the final hero position within a unit of the 30 Hz run's), with `p4pc dt: on` lines in the log. At the default the two smoke routes' numbers above are the check.
- **Hero positions at 30 against 60** (`P4PC_DT_HERO=1` prints `[dthero flip=N x y z]` with `%.2f`): the Windows and the Linux C libraries round the second decimal differently (about 6 % of the ticks differ by 0.01 between the two; the 30 Hz and 60 Hz runs of one target
  agree with each other the same way on all three). Compare the flips, the audio hashes and the final position (within 0.3 units of the 30 Hz run's: 0.25 in v0.2.0), not the digits across targets.
- **The Windows command line, without a window:** start the exe with no standard handles from a process that has a console (`CreateProcess` with `STARTF_USESTDHANDLES` and NULL handles: what a GUI-subsystem program gets when it is typed into a terminal) and read that console's
  screen buffer back (`ReadConsoleOutputCharacter`); then again with stdout and stderr redirected to a file, where nothing may reach the console. v0.1.0 prints nothing in the first case, v0.2.0 prints the text.
- A visible window is **not** part of the routine test: it opens on a person's desktop. If one is wanted, ask the machine's owner first, use the same soft stop as `lrun.sh`, and keep it short. The first-run
  flow (the file dialog for the disc image) cannot be scripted; a maintainer does it once by hand on a Windows PC they own.
- **The in-game settings menu and the widescreen** (from v0.3.0, the two features whose code is in the packages): the proof matrix of the commit (95 routes, three targets, identical to the control) is the check of the default 4:3 game and is cited, not re-run per package. Then, from the Windows x64 zip, hidden, one run of a menu route that writes the settings file: `cfg-camp.route` (fixture `gf-24308-Save0-1-31`) with `P4PC_SETTINGS_TEST=1` and `P4PC_CONFIG=<a path to a file in the run's folder>`: the file it writes must hold exactly the route's changes (`fullscreen = 1`, `resolution = scale:2`, `aspect = 16:9`, `fit = 4:3`, `vsync = on`, `movie_fit = zoom`, `framerate = 60`, `volume = 90`); and one run of `newgame-4-18-exit.route` with `P4PC_ASPECT=16:9`, which must end where the 4:3 run does (74 steps, 53,529 flips, 0 `TRAP` lines: the widescreen rows change what is drawn, not what the game does). The pictures of the 16:9 comparison with the patched PCSX2 are the maintainers' (docs/p3/WIDESCREEN.md).
- **RecompLauncher** (`recomplauncher.json`): check it against the schema (`https://recomplauncher.com/schema/recomplauncher.json`, any JSON-schema validator) and that every key it
  writes still exists in `orpheus.ini`; then run the unzipped program the way the launcher starts it, `RECOMPLAUNCHER=1 RECOMPLAUNCHER_DATA=<empty folder> P4PC_ISO=<disc image>`: the
  memory card (`save/`), the settings, the logs and the shader cache (`cache/shadercache/`) must appear in that folder and nowhere else, and no update check may run. The same package
  without those variables must behave as before (the smoke routes above). **Which file RecompLauncher installs on a 64-bit Linux:** the schema has no platform or architecture field (`system.linux` knows `glibc` and `graphics` only); the launcher
  scores the release's files by the words of their names (`assets.rs` of github.com/elripalda/RecompLauncher: +50 for a word of the system (`linux`), +20 for the processor (`x64`, `x86_64`, `amd64`), a zip +8 on Linux): `Orpheus-v0.3.2-linux-x64.zip` scores 78 and `Orpheus-v0.3.2-linux-i386.zip` 58, so the x64 zip is the
  pick, and the i386 one stays in the launcher's "Change Build" list. Keep the names exactly `Orpheus-<version>-linux-x64.zip` and `...-linux-i386.zip` (a name without `x64` or `x86_64` would tie with the 32-bit one); a player who had the i386 package is moved to the x64 one by the update, which brings its own SDL3 and FFmpeg.
- Read QUICKSTART.txt against what you saw: the data folder, the log, importing a save (`--import-save`), the settings keys.

Anything missing or crashing is fixed in the packaging (`package.sh`, QUICKSTART.txt) or in the tree (a new sync, and a new build: the tested packages must be the published ones), and the test is repeated.

## 4. The notes, the tag, the draft

The release notes say what the README's status says and no more: what works, what has been played (and how: scripted routes, imported saves), the known gaps, the experimental options (`video.aspect` 16:9,
`video.resolution` above native and, from v0.2.0, the 60 Hz field mode `video.framerate = 60` are experimental), that you bring your own disc image and that no game data is included, the SHA-256 sums, and the "Built from"
paragraph (commits, image, compiler). Keep the file in the maintainers' work area; it is not part of the repository.

```sh
gh release create v0.2.1 --repo Raikaru/Orpheus --draft --target <the public main commit that was built> \
   --title "Orpheus v0.2.1" --notes-file notes.md \
   dist/Orpheus-v0.2.1-windows-x64.zip dist/Orpheus-v0.2.1-windows-i386.zip dist/Orpheus-v0.2.1-linux-x64.zip dist/Orpheus-v0.2.1-linux-i386.zip dist/Orpheus-v0.2.1-android-arm64.apk dist/SHA256SUMS.txt
```

(v0.1.0 and v0.2.0 were created with `--prerelease` and a title ending in "(pre-release)".)

A draft has no tag yet: GitHub makes the tag `v0.2.1` on `--target` when the draft is published. (`--target` is the public `main` commit the maintainers publish from: the commit the binaries were built from, or a
later one that differs from it in documentation only; the notes say which. Every zip's `VERSION.txt` and `--version` name the commit it was built from.) **Publishing is the maintainer's act** (a draft is private to the repository's writers): check the draft's
files against `SHA256SUMS.txt` (download them again), read the notes once more, then `gh release edit v0.2.1 --draft=false` (or the web page). After publishing, `git fetch --tags` and check that the tag is on
the commit the binaries were built from (`git rev-parse v0.2.1^{commit}`; it is also in each zip's `VERSION.txt`).

**The update check** ([docs/platform/diagnostics.md](platform/diagnostics.md)): off by default; when a player turns it on it reads `releases/latest`, which GitHub answers with the newest release that is
neither a draft nor a pre-release. v0.1.0 and v0.2.0 were pre-releases, so the check found nothing; v0.2.1 is the first full release, so from its publication a player on v0.2.0 who turned the check on is told that a newer release exists.

## 5. Could GitHub Actions do the building? (assessment, nothing added)

Feasible, and cheap, but not added: a workflow can only be shown to pass by running it on GitHub, and this one has not been run.

- **What it needs is all public.** The Persona 4 decompilation, Izanagi and the p3fes-decomp submodule are public repositories, `ci/Dockerfile` (with `ci/win32/build_deps.sh` and the FFmpeg patch) makes the same image the
  maintainers build in, and the clean RenderWare layer is in the repository. No secret and no private input.
- **Izanagi already runs the same recipe there.** Its `build.yml` (public) builds the `p4pc-ci` image once per hash of `ci/Dockerfile` and pushes it to ghcr.io (a run that finds it takes 0.2 minutes), then builds in
  parallel jobs with ccache and the generated-output cache restored: "Windows x64 (build, Wine tests, package)" 18.4 minutes, "Linux i386 host (build, test)" 7.6 minutes, whole run about 30 minutes (run 47860685998,
  2026-12-07); a tag run attaches the packages of the green run of the same commit to the release. The runners are the hosted `ubuntu-24.04` (4 vCPU, 16 GB, 14 GB free disk: the image and a build fit, the workflow
  frees the runner's preinstalled toolchains), the job limit is 6 hours, the repository's cache space 10 GB.
- **Cost.** Free for a public repository (hosted-runner minutes and release storage are not charged). Time: a cold first run builds the image (an hour on a 4-vCPU runner) and then the three targets in
  parallel (Orpheus cold at `-j2`: Linux 12 minutes, win32 about 10, win64 about 25; more cores shorten it), so about 1.5 hours for the first run and 30 to 45 minutes with warm caches.
- **What it cannot do: the tests that need the game.** There is no disc image on GitHub and there must never be one. A workflow can build, package, checksum and check that the executables start and print
  `--help` (under Wine for Windows); the smoke routes and the windowed check of section 3 stay with the maintainers, who run them on the draft's files before publishing.
- **Identity.** An executable built there is not byte-identical to one built on the maintainers' hosts unless the image is the same (a rebuilt image gets newer Debian packages); the game state is the same
  (the proof matrix, docs/p3/REMOTE.md), but the published packages must be the tested ones, so the packages of one run are tested and published as they are.
- **Shape of a workflow to add:** `release.yml`, `workflow_dispatch` with the version and the commit as inputs; job `image` (build or pull the image for the hash of `ci/`); jobs `lx`, `w64`, `w32` that clone the two
  inputs, build as in section 1 and run `package.sh`; job `draft` that downloads the three zips, writes `SHA256SUMS.txt` and runs `gh release create --draft --target $commit` (add `--prerelease` for a pre-release). Needs
  `permissions: contents: write` for that job and Actions enabled for the repository. Try it on a branch first; it counts as shipped when a run passes, and then the maintainers test its draft as in section 3.
