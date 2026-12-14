# Android

Orpheus runs on Android as an SDL3 activity around `libmain.so`, which is the same game as the Windows and Linux builds: the 64-bit guest-memory model
(`docs/port64.md`, `docs/p3/WINDOWS.md` "x64") compiled with the NDK for `arm64-v8a`. You need your own USA disc image of Persona 3 FES; the APK holds no game data.

Scope (project decision, 2026-12-09): **Android only, arm64-v8a only.** There is no Linux AArch64 build to run or ship, no 32-bit ARM or x86 Android build (the i386 model has no ARM
counterpart, and `ee_float.c`'s x87 path does not take Android's x86_64 `long double`), and no emulator image: the arm64 build is tested on a phone.

## What this builds on

Izanagi (Persona 4) ships this app already; it was left out of the import (UPSTREAM.md, 2026-12-04). Orpheus carries over, adapted:

| Part | Izanagi | Orpheus |
| --- | --- | --- |
| Build image: SDK 34, NDK r27.2 (clang 18), Gradle 8.7, JDK 21 | `ci/android/Dockerfile` | the same image (`p4pc-android-z1-20261113` on <build-host>) |
| SDL3 and the LGPL FFmpeg 7.1.6 subset for the ABI | `ci/android/build_deps.sh` | the same script; SDL **3.2.12** on Android (3.2.10's AAudio output spliced the sound: SDL #12882; the desktop builds stay on 3.2.10), cached in `~/orpheus/android-cache` on the host (a changed recipe rebuilds it) |
| 64-bit model for AArch64: rewritten mirror, tables `--ptr64 --arm64 --pic` | `cmake/sources/080-port64-profile.cmake`, `350-port64-player.cmake` | `cmake/p3/010`, `050`, `060`, `150`, `900` (`P4_ANDROID64`, `P4_PORT64`, `P4_OBJ64`) |
| Entry: `SDL_main` on a thread whose stack is the guest arena, log pipe, `exit` wrapper, executable extracted from the disc image | `src/platform/android/android_main.c` | the same file without the mod, settings-page and scheduling-hook parts Orpheus does not have |
| Java: launcher (Storage Access Framework picker), activity, touch pad, log export | `android/` (`org.p4pc.game`) | `android/` (`io.github.raikaru.orpheus`, app name Orpheus, neutral icon) |
| Packaging | `tools/android_ci_run.sh` | `tools/p3/android_apk.sh` (Gradle step only); the native build is `tools/p3/remote/rbuild.sh --android` |
| Audio, GL ES 3.0, context loss, pad/touch plumbing, `os_posix.c` coroutines for AArch64, 16 KiB pages | `src/platform`, `src/render` | already in Orpheus's import; nothing to change |

What Orpheus needed beyond it: the P3 build is not Izanagi's one library. The mirror is the P3 decomp's, the RenderWare layer is the P4 library and Izanagi's clean layer
bound to P3 addresses (`tools/p3/p4rw_bind.py`, `docs/p3/RWCLEAN.md`), and the win64 build already runs that whole pipeline for x86-64. The Android target is that pipeline
with the NDK as the compiler: `P4_WIN64` conditions that meant "the 64-bit model" became `P4_PORT64`, the object directory is named after the target (`obj64w`, `obj64a`),
and the tools that read the objects (`gen_port.py tables`, `p4rw_bind.py`) take both.

## Not carried over (Izanagi has them; Orpheus has no counterpart)

* Mods (`P4ModsActivity`, `ModInstaller`, bundled mods), the update check (`UpdateCheck`, the `INTERNET` permission: the app asks for no permission at all), Golden mode.
* The scheduling hooks of `android_main.c` that hang on `p4pc_flip_observer` (frame-rate hint, ADPF session, thermal log, clock hold): the game thread's priority
  (`P4PC_GAME_NICE`, default -4) is kept.
* Android keyboard detection for the Controls list (`p4_settings_android_keyboard_*`): the Config rows themselves are Orpheus's own (`docs/platform/settings.md`, "In-game settings"); on a phone the Controls list is left out (no keyboard to bind) and so are the desktop window rows. The touch pad's **CONFIG** pill sends F1, which opens them (the pill is in the `feat/android` pad overlay, `PadOverlay`); the screen is the game's own, driven by the pad overlay's d-pad and buttons: no touch row selection.
* The scene-gate viewer (`p4pc_viewer`) and the phone unit-test pool (`phone_units.py`, `tests/android_phone_stubs.c`): they are Izanagi's test infrastructure.

## Design

**Build.** `cmake -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24` selects the target
(`P4_ANDROID64`); `-DP4_ANDROID_PREFIX=<deps>` is where `build_deps.sh` left SDL3 and FFmpeg. The units of the mirror are rewritten by `tools/port64/unit64.py` exactly as for win64
(pointers in guest memory are 4-byte guest addresses, retail data is reached through `p4_g2h`), compiled for `aarch64-none-linux-android24` with `-fsigned-char -ffp-contract=off
-mno-outline-atomics -fPIC`; the layout oracle is the NDK's `i686-none-linux-android24`. The result links as `libmain.so` (target `p3pc`, `OUTPUT_NAME main`): `-Wl,-z,max-page-size=16384`,
`--wrap=exit`, `-Bsymbolic-functions`. The EE float adder is the inline AArch64 one (`P4_EE_FLOAT_OPS=div,sqrt,addhw`), as in the other 64-bit builds.

**Run.** `OrpheusLauncher` lets the player pick the disc image (`ACTION_OPEN_DOCUMENT`, persisted grant). `OrpheusActivity` (an `SDLActivity`) opens it as a descriptor and hands the game
`P4PC_ISO=fd:N`; `p4_os_fopen_rb` `dup`s and `fdopen`s it, so nothing is copied. The executable is read from the disc and cached in the app's files directory
(`android_main.c`, `extract_elf`, keyed by the disc's size, time and sampled blocks). Saves are the memory card folder `files/saves` (`P4PC_SAVE_DIR`), settings `files/orpheus.ini`,
the log `files/boot.log` (and logcat tag `orpheus`; the run before is `boot.prev.log`). The 64-bit model keeps every game stack in the guest block, so `android_main.c` creates the game thread
on that arena with `pthread_attr_setstack` and attaches it to ART first (the reason is in Izanagi's `docs/private/android_history.md` 4b: ART judges Java calls by the stack bounds a thread
attached with).

**Checking the disc image.** The picked file is checked before the game is asked to use it ([the disc image check](disc_check.md), `src/platform/files/disc_check.c`): `OrpheusLauncher` hands the descriptor to
`libdisccheck.so` (the check and one JNI function, `nativeCheckDisc`; the setup screen does not load the game) when the picker returns and whenever the screen opens, shows the answer under
"Disc image:" in plain words (*This file is incomplete: 3.1 GB of 4.6 GB. Copy it again.*, *This isn't the US Persona 3 FES disc (SLUS_216.21 not found).*, a compressed CSO/CHD/ZIP named as such, ...) and keeps
**Start** disabled until the file passes; a file that passes but is not the retail length shows an amber note and Start works. `android_main.c` runs the same check at the start, for a file that changed since,
an old grant or an `am start`: a failure is a message box (a scripted run only logs it) and the app ends with status 2, and `image.c` is never reached with a missing file. Raikaru/Orpheus#1 (a Retroid Pocket 6
with an `.iso` of 3,142,743,584 bytes that held no `SLUS_216.21`) was an app that closed with nothing said.

**Display, input, audio.** SDL's EGL gives an ES 3.0 context; the game draws into its native 640x448 target and blits it 4:3-fitted with black bars (the Android defaults of `p4cfg.c` and
`p4gl_context.c`). A GL context lost on pause is re-created and the textures uploaded again (`p4gl_context.c`, `context_recover`). Audio plays through the port's own AAudio stream (`p4snd_aaudio.h`, Izanagi's `9f8123ba85`, taken by audio1: [settings](settings.md) `audio.latency`); SDL3's output (AAudio or OpenSL ES behind it) is the fallback and the `safe` path. Controllers arrive
through SDL's gamepad support; the touch pad (`PadOverlay`: d-pad or analog stick, the four face buttons, L1/R1/L2/R2, Start, Select, LAYOUT) injects the keys the keyboard binding of each PS2
button uses, hides while a controller is connected, and has a layout editor (the LAYOUT button; stored in `orpheus.ini` as `input.touch_layout`).

**The end of the process.** Every `exit()` of the game goes through `__wrap_exit` (`android_main.c`), which writes the status to the log, runs the exit handlers that libmain registered
(`__cxa_finalize` on its own `__dso_handle`: the renderer's, the log summary, the audio hash) and leaves with `_exit()`. It does **not** run the other libraries' static destructors: `exit()`
does, while the Java UI thread, the GPU driver's threads and the render thread are still alive, and a thread that then calls into a library gets bionic's `FORTIFY: pthread_mutex_lock called on a
destroyed mutex` and an abort (Qualcomm's gralloc keeps a function-local static `std::mutex` in `AdrenoMemInfo::GetInstance`, which every buffer query takes). That is the stack of
Raikaru/Orpheus#1 (a Retroid Pocket 6, Snapdragon 8 Gen 2): a SIGABRT inside `libgrallocutils` that hides why the game left. `P4PC_ANDROID_EXIT=libc` leaves through `exit()` again.

**Crash reports.** The native handler (`src/platform/os/os_posix.c`) replaces the system's, so a crash leaves **no tombstone**: `adb logcat -b crash` is empty, and
`adb logcat -d -b all` has only the handler's own `p4pc` lines and the aborting library's message (tag `libc`). The report, `p4pc-crash.log` beside `boot.log` (the launcher's *Export logs* zip holds both),
has: the signal and `build`, the `context:` line, `gpu:` (GL_VERSION | GL_RENDERER | GL_VENDOR | the window frame buffer's bits), `display:` (window size, display mode and refresh rate, swap
interval, render target), `thread:` (tid, process, name), the registers, the unwinder's `frame` lines, on arm64 the frame-pointer chain (`fp`) and a scan of the stack for return addresses (`scan`:
the unwinder can end early or fault, as it did inside Qualcomm's display HAL and does at the bottom of the game's coroutine stack: its step is guarded, a fault in it ends its list and
nothing else), `threads:` (every tid and name), `exit:` when `exit()` was in progress, and the last 3 KB of `boot.log` (a library's abort message is in it: it is written to stderr first). Symbolize `frame` / `fp` / `scan` lines of libmain with the `libmain-arm64-v8a.so` kept with the release (`llvm-symbolizer --obj=...`).

## Building

```sh
tools/p3/remote/rbuild.sh --android            # libmain.so -> <remote>/out/<home>/libmain-android.so (build host: <build-host>, the p4pc-android image)
tools/p3/remote/rbuild.sh --apk                # ... and the debug APK: orpheus-debug.apk (+ libmain-arm64-v8a.so unstripped, symbols-arm64-v8a.tar.gz; libdisccheck.so, the launcher's disc image check, rides in the APK beside libmain.so)
tools/p3/remote/rbuild.sh --apk --release      # the unsigned release APK (R8-shrunk), to be signed with the release key ("Releasing" below)
```

The debug APK is `io.github.raikaru.orpheus.debug` ("Orpheus Debug"), signed with Gradle's debug key (kept in the host's android cache, so every build is signed alike and
`adb install -r` updates); the release is `io.github.raikaru.orpheus`. They coexist and have separate storage.

## Installing and playing (a signed release APK)

1. Copy `Orpheus-<version>-android-arm64.apk` to the phone (USB, cloud, a download link), or `adb install Orpheus-<version>-android-arm64.apk` from a PC. A phone that refuses an APK from the file manager or
   the browser asks once to allow "install unknown apps" for that app: allow it, then open the APK again. It needs Android 7.0 (API 24) or newer and a 64-bit ARM phone (arm64-v8a).
2. Put your own disc image on the phone (the `.iso` of your Persona 3 FES USA disc: nothing of the game is in the APK) anywhere the file picker can reach: internal storage, an SD card, a USB drive.
3. Start **Orpheus**. The first run asks for the disc image: pick the `.iso`. Orpheus checks the file at once and says under "Disc image" if it is cut short, is not an `.iso` or is not the US disc (copy it again, or pick
   the right one: **Start** stays off until it passes), reads it where it is (the picker's grant is kept; nothing is copied) and starts the game; the executable is read from the
   disc once and cached in the app's own folder. Later runs go straight to the game.
4. Play with the touch pad (d-pad or stick, the four face buttons, L1 R1 L2 R2, START, SELECT; **LAYOUT** moves and resizes them) or a controller. Saves are the memory card folder in the app's private
   storage (`files/saves`), settings `orpheus.ini` beside it: neither is reachable from a file manager, and uninstalling the app removes them. Updating with a later APK signed by the same key keeps them.
5. If it fails to start, the app's log (`boot.log`) can be exported from the launcher's "Save crash report" banner after a crash, and `adb logcat -s orpheus` shows it live.

## Releasing

The Android package is the fourth package of a release (docs/RELEASING.md, which lives in the public tree: this section is its "Android" step). Same rules: built from the clean tree of the commit
that gets the tag, tested as it is published, no game data in it, never a debug build.

1. **Build** (a build host, the `p4pc-android` image; the host's tree has no `.git`, so the release names its version): `tools/p3/remote/rbuild.sh --apk --release --version v0.1.0 --version-code 1`.
   `--version-code` is an integer that must grow with every release (Android refuses to update to a lower one); `--version` is the name the package shows. The outputs land in
   `<remote>/out/<home>/`: `orpheus-release.apk` (unsigned, zip-aligned; every native library linked for 16 KiB pages: `tools/p3/check_elf_align.py` fails the build when any `lib/*/*.so` has an ELF `PT_LOAD` `p_align` below 16384 or sits at a zip offset that is not a multiple of 16384; SDL3 and FFmpeg get `-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON` / `-Wl,-z,max-page-size=16384` from `ci/android/build_deps.sh`, since NDK r27 links for 4 KiB by default), `libmain-arm64-v8a.so` and `symbols-arm64-v8a.tar.gz`. Keep the last two with the release
   (an addr2line of a crash log needs the exact library), do not publish them. Record the NDK (27.2.12479018), SDK 34 and the image id like the other targets.
2. **Sign** on the PC that holds the key, never on a build host: `python tools/p3/android_sign.py orpheus-release.apk --out Orpheus-v0.1.0-android-arm64.apk` (apksigner v2 and v3 schemes, then
   `apksigner verify` including the native libraries' zip alignment, then `check_elf_align.py` for their ELF alignment). The maintainer's key is `%USERPROFILE%\.orpheus-android\orpheus-release.jks` with its password in `orpheus-release.pass` beside it
   (made by `android_sign.py --create-key`; certificate alias `orpheus`, 100 years, RSA 4096). **Back both up outside the PC**: a release signed with another key cannot update an installed one, and the
   key cannot be recovered. `ORPHEUS_ANDROID_KEYSTORE`, `ORPHEUS_ANDROID_KEYPASS_FILE` and `ORPHEUS_APKSIGNER` (apksigner.jar from the image's build-tools: `podman cp`) name the inputs.
3. **Test the signed APK as a player would**: `adb install` it (id `io.github.raikaru.orpheus`, separate from the debug build) and run the smoke routes from it:
   `ORPHEUS_APP_ID=io.github.raikaru.orpheus python tools/p3/android_run.py install Orpheus-v0.1.0-android-arm64.apk`, then `android_run.py run --route newgame-4-18-exit.route` and
   `--route tartarus-4-22-visit-exit.route --save-in <fixture>` (or `android_matrix.py --set smoke`): the numbers of the desktop packages (`newgame-4-18-exit`: 74 steps, 53,529 flips, 0 TRAP,
   audio `e261520cc756...`). The release build has no `.debug` suffix and no debuggable flag; the test launch extras work in both. Also pick the disc image through the first-run screen
   once (the picker, no storage permission) and check the touch overlay by hand.
4. **Publish** the APK next to the zips with its sha256 in `SHA256SUMS.txt`; the install steps for a player: enable "install unknown apps" for the browser or file manager, open the APK, then
   Orpheus asks for the disc image (an ISO of the player's own disc, read in place, never copied). The release notes say arm64-v8a, Android 7.0 (API 24) or newer, and that it is
   unproven on devices other than the Snapdragon 865 phone.
5. The phone is shared (Izanagi's lab): `android_run.py` takes its lock for one command at a time and leaves the app's own media folder alone otherwise; remove the disc image from
   `/sdcard/Android/media/io.github.raikaru.orpheus.debug/files` when the tests are done.

## Testing

Nothing is tested in an emulator: the build hosts have no usable one (no KVM on arm64 images, and the x86 images cannot run this build), so the arm64 build runs on a **phone**, the Galaxy
S20+ (Snapdragon 865, Adreno 650, Android 13) of the lab Izanagi (the Persona 4 port) shares with this project, attached to the maintainer's PC. `tools/p3/android_run.py` takes the phone's lock file (`ORPHEUS_PHONE_LOCK`, through
`tools/phone_game_runner.Session`, which also restores the stay-awake setting whatever happens and yields to a higher-priority request for the phone) for one command at a time, installs the debug
APK (`io.github.raikaru.orpheus.debug`: its own package, files and picker grants), keeps the disc image and the route in the app's own media directory
(`/sdcard/Android/media/<package>/files`, reachable by adb and the app without a permission) and runs a route with the environment `tools/p3/remote/rrun.sh` gives the desktop builds.
`tools/p3/android_matrix.py` does that for every route of `tools/p3/matrix-routes.tsv` and compares each run with the same route of a desktop matrix run of the same commit
(`tools/p3/android_compare.py`: the steps in order, the flip of every step, every `[state ...]` line, the end, the TRAP count, the PCM hash of all the audio the run renders).

### Results

On the debug APK built from the tree of the landed commit (`orpheus-debug.apk`, libmain.so sha256 in the build log), 2026-12-09, Galaxy S20+ (SM-G986U1), Android 13:

* **All 32 routes of the matrix's `story` set** (`tools/p3/matrix-routes.tsv`: New Game to 4/18 with the first battle, the Tartarus visit, the dorm and school days, the shop, the fights, the
  Thebel and Tartarus floors with their saves, the forced nights, guards and retries; 11,271 steps, 1,104,011 flips) ran headless on the phone at `P4PC_TURBO=2` with the dummy audio
  driver. **Every one is identical to the Linux i386 run of the same commit** (which is identical to win64: the matrix of the same commit, 32 routes x lx,w64, `MATRIX PASS`): the steps in order,
  the flip of every step, every `[state ...]` line, the end (`exit 0`), 0 `TRAP` lines, the sha256 of all the PCM the run rendered (`ng`: 74 steps, 53,529 flips, `e261520cc756...`; `visit`:
  28 steps, 5,410 flips, `e09594fbdab7...`). The longest, `gc` (150,506 flips), takes about 100 s on the phone. Evidence: `<evidence>/phone-story5/` (`android-matrix.md`,
  one `.compare.txt` per route; the run of the final APK, after the resume fix) against the desktop matrix of the final commit `<evidence>/matrix-story3/` (the first full run, `phone-story4/`, was identical too).
* **Real time** (what a player runs: no turbo, no script, the render thread on, real AAudio, the display; `phone-live1/` to `phone-live4/`): the logo, the opening movie with its sound, the
  title at 30 frames a second (`p4diag perf fps=30.0`, 300 frames of 33.3 ms), AAudio STARTED at 48 kHz, the touch pad drawn beside the 4:3 picture, the LAYOUT editor opens. A home-button
  pause and the return (`am start` of the launcher: the same activity instance, `onStop` / `onStart`) left a **black picture** with the log looping `EGL_BAD_SURFACE` until Izanagi's
  `cb1cfb5903` (2 December, after the commit this import started from) was taken: a bind to the new surface is a release then a make-current, and a context whose binds keep failing is built again.
  With it the picture is back at once (`phone-live4/c-resumed.png`); with `P4PC_RENDER_THREAD=0` it always was. The scripted routes leave the render thread off (it is the player's default,
  `p4cfg_player_run`), so `ng` and `visit` were also run with `P4PC_RENDER_THREAD=1` (`android_matrix.py --set smoke --env P4PC_RENDER_THREAD=1`, `phone-smoke-rt/`): identical to the desktop again.
  The disc image is read in place through the picker's descriptor (`file://` URI, `P4PC_ISO=fd:N`), 4.6 GB, never copied.
* **The disc image check** ([disc_check.md](disc_check.md)), 2026-12-12, the debug APK of `fix/disc-check`, Galaxy S20+ (Android 13), under the phone lock, files pushed to the app's media directory and removed again, the original
  debug APK and settings put back (`<evidence>/phone/`). **Setup screen** (the launcher's `iso` setting pointed at each file, the screen read with `uiautomator dump`, Start's state from the dump): the real
  disc's first 315 MB cut inside a sector -> *Disc image: can't be used* and, in red, *This file is incomplete: 315 MB of 4.6 GB. Copy it again.*, Start disabled (the same for the copy cut at a sector: the retail
  disc ends with `SLUS_216.21`, so a copy cut anywhere is cut inside it); a synthetic disc with Persona 4's executable -> *This isn't the US Persona 3 FES disc (SLUS_216.21 not found). Pick the .iso of your own USA disc
  (SLUS-21621).*; random bytes -> *This file isn't a disc image Orpheus can read. ...*; a CSO header -> *This is a compressed CSO file, not a plain .iso. ...*; an empty file -> *This file is empty. Copy it again.*; a file that is
  gone -> *Orpheus can't read this file. ...*; all with Start disabled. A well-formed image of the wrong length (655 KB) -> *Disc image: ready*, Start enabled, and an amber *This disc image is 655 KB; the US disc is 4.6 GB.
  Orpheus will try to start it, ...*. **Game start** (`am start` of the launcher with an `iso` extra, which forwards it to the game): the incomplete copy, the other disc and the random file each put an SDL message box with
  the sentence and an OK button on the screen within 3 seconds (`game-odd.png`), `boot.log` says `orpheus: cannot start (incomplete): This file is incomplete: 315 MB of 4.6 GB. Copy it again.`, and tapping OK ends the app;
  `image.c` is not reached (no `open image` line). **The real disc** (4,594,302,976 bytes, streamed from a build host into the media directory): *Disc image: ready*, no note, Start enabled; the game starts
  (`orpheus: disc image check passed: 4594302976 bytes, SLUS_216.21 9096860 bytes at 4564203520`, `SLUS_216.21 copied from the disc image`, the diagnostic header, the opening, and the attract demo's battle 45 seconds in:
  `game-real-45s.png`), with no message box.
  **The real picker**: from "Disc image: not chosen", **Choose disc image** -> the system document picker -> Galaxy S20+ -> Android > media > the app > files -> the 315 MB copy (a `content://com.android.externalstorage.documents/...`
  document, the persisted grant) -> back on the setup screen at once with *Disc image: can't be used* / *This file is incomplete: 315 MB of 4.6 GB. Copy it again.* and Start disabled (`saf-pick.out`, `pick-5-after.png`).
  The phone was left as found: the original debug APK (sha256 `a1a0071e...`) and settings, the media directory empty again, the lock released (the real-disc start wrote the app's own `orpheus.ini` and `boot.log`: the
  `orpheus.ini`, which the debug app did not have, was removed again).
* The first run on the phone before the fixes below differed from the desktop in 7 of the 32 routes (and crashed in the first fight): the fixes are in the rewriter and every route was re-run
  on the rebuilt APK, after each rebase.


## What arm64 found

The win64 pipeline had never produced an AArch64 object, and the phone found four things the x86 targets hide (each with the run that showed it):

1. **A by-value struct of two floats through a function-pointer type** (`FclMiscCampStatusDraw`, first fight of the New Game route, SIGSEGV on a persona pointer of 0xFF). Windows x64
   passes it in one integer register, which is what the rewritten definitions take (`unsigned long long`); AAPCS64 passes it in s0 and s1. Direct calls were packed already
   (`pack_struct_args`); a call through a pointer type was not. `tools/port64/gptr_rewrite.py` `indirect_float_struct_args` packs those and casts the callee (only where the
   target is not Windows: win64 output is unchanged; the census rule is `indirect-call-float-struct-packed`).
2. **A float converted to an unsigned type** is undefined out of range and the targets differ (x86 and the EE go through a signed integer and keep the low bits, `fcvtzu` saturates:
   `btlUnit.c:3943` converts negative values to `u32`, docs/p3/bug-classes.md class 22). On AArch64 the rewriter goes through a signed 64-bit integer (`float-to-unsigned-via-s64`).
3. **`uint64_t` is `unsigned long` on an LP64 host**, and `long` is a 32-bit word in the decomp, so the rewriter read every `uint64_t *` of the generated EE code (`EE_LD`, `EE_SD`:
   `include/p4pc/ee_game.h`) as a `u32 *`: a 64-bit load kept its low half, a 64-bit store wrote four bytes. `func_00462bb0`, RenderWare's sphere-vs-world walk (the collision
   of every Tartarus floor), copied the sphere centre's x and y with one `ld` / `sd` and lost y; the walk then skipped the wall triangles and the hero walked through a diagonal wall
   (a (7.3, 7.3) difference after one step, 7 of the 32 story routes). Found by printing the walk on the phone and in a Linux build side by side. Fixed in the rewriter's type
   classification (`WIDE_TYPEDEFS`): the stdint 64-bit types stay 64-bit. Windows x64 and i386 have `uint64_t` = `unsigned long long`: no change there.
4. `p3_check` things the guards found by themselves: `backtrace()` is not in bionic at API 24 (`kernel_init.c`), and the P4 RenderWare library's units were compiled `-fno-pic`.

## Taken from Izanagi after the commit this started from

The Android code was read from Izanagi at `eedf6b8f75` (1 December; it is what `parked/p4/android` holds). Izanagi's later Android commits (`git log eedf6b8f75..main` in `<izanagi>`, 2 to 7 December)
were read for what a phone needs: **taken** `cb1cfb5903` (the resume fix above: `p4gl_win_release`, the rebuild of a context whose binds keep failing; `src/render/p4gl_{context,rt}.c`, `p4gl_surface.h`,
`p4gl_win.h`) and `977552b97c` (the exact Im2D ADD/SUB `P4PC_GS_BLEND_IM2D_ZF` is off on Android unless set to 1: an Adreno 619 drew a grid of tiles with it; the S20+'s Adreno 650 shows none, which is
the only GPU this port has run on; `p4gl_im2d.c`, `__ANDROID__` only, desktop code unchanged). **Taken later** (after player reports of audio stuttering on a Retroid Pocket 6 and an
Adreno 710 phone, issue #1): `9f8123ba85`, the port's own AAudio output (`src/platform/sound/p4snd_aaudio.h`; the mixer's output section, the `audio output` diagnostic line;
Izanagi's test as `tools/p3/test/aaudio_output_test.c`). It touches only the output stage of the mixer (what renders into the device), not the synthesizer, the voices or the streams. **Not taken:** the 0.1.4 pad-layout migration (`PadMigration`, `LegacyPadLayout`: Orpheus has no earlier
release), the smaller SELECT and START pills, the layout editor's panel and toast (`9472ca368e`, `e200851449`, `66a2b1d630`: looks, and the Java is Orpheus's own), and the delta-time frame-rate hint of `android_main.c`.

## Distribution policy (for the maintainer)

Checked 2026-12-13 (a dependency audit); none of it binds the GitHub APK today, but two dates matter:

* **Android developer verification** (https://developer.android.com/developer-verification): since 2026-09-30, certified devices
  (Android 8 / API 26 and newer) in Brazil, Indonesia, Singapore and Thailand install apps only from verified developers when they come from
  participating stores; Google expands verification to **all apps on certified devices globally in 2027**, sideloaded APKs like ours included.
  Before that: register as a developer in the **Android Developer Console** (the path for apps distributed only outside Google Play) and
  register the app's package name `io.github.raikaru.orpheus` with the release signing key's certificate (the key of
  `tools/p3/android_sign.py`; the debug id `io.github.raikaru.orpheus.debug` is a separate app). Google's other paths: a
  **limited distribution account** (students, teachers, hobbyists: up to 50 devices, no government ID or fee) and the **advanced flow** that
  lets power users install apps of unverified developers. Which one fits is the maintainer's decision (identity, fee, who may install).
* **Google Play** (not our channel): new apps and updates must target API 36 from 2026-08-31 and support 16 KiB pages for API 35+ from
  2027-02-01. The APK is 16 KiB ready (every `.so` checked by `tools/p3/check_elf_align.py`). For targetSdk 36 later: AGP 8.13.2 + Gradle 8.14.9
  (stay on 8.x), edge-to-edge cannot be opted out, predictive back is on by default, and Android 16 ignores orientation and resizability
  restrictions on large screens (sw600dp+) unless the app is a game: the manifest declares `android:appCategory="game"` (with the older
  `android:isGame`) so `sensorLandscape` keeps working on tablets and foldables.

## Not done

* A physical controller: `pad_sdl.c`'s SDL gamepad path is the desktop's; no controller was attached.
* A sustained thermal soak (the longest real-time run is minutes) and other devices (Mali, Android 14/15).
* The Android x86_64 / x86 and armeabi-v7a builds, a Play Store package (the AAB), Izanagi's Android mods/update UI (the Config screen's PC rows are not yet seen on a phone: built for the desktop targets, proven on Linux and Windows).
