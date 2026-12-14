# SDL3 in Orpheus

Orpheus uses SDL3 for the window and GL context, input (keyboard, gamepads), the audio device, threads, files, file dialogs and
message boxes. It uses none of SDL's renderer, surface, image or GPU code. Every target builds and ships one pinned release,
**SDL 3.4.22** (`SDL3-3.4.22.tar.gz`, sha256 `60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427`).

## Where each target's SDL comes from

| Target | Built by | Notes |
| --- | --- | --- |
| Windows i386 / x64 | `ci/win32/build_deps.sh` (in `ci/Dockerfile`: `/opt/p4win32`, `/opt/p4win64`) | `SDL3.dll` ships beside the exe |
| Linux x86-64 package | `ci/win32/build_deps.sh <prefix> /usr x86_64-linux-gnu` | `libSDL3.so.0` ships beside `p3pc` (RUNPATH `$ORIGIN`) |
| Linux i386 / x86-64 development builds, the matrix | `ci/linux/build_sdl.sh` (in `ci/Dockerfile`) | installed where Debian's `libsdl3-dev` would be; Debian 13 has only 3.2.10 |
| Linux i386 zip | the player's distribution | the executable needs only SDL 3.2 functions (below) |
| Android | `ci/android/build_deps.sh` | libraries in `<cache>/deps-sdl<ver>-ffmpeg<ver>` (`build_deps.sh --name`), SDL's Java from the same tarball |
| macOS | `ci/macos/build_deps.sh` | not released |

The version and checksum are written in `ci/win32/build_deps.sh` (which `ci/linux/build_sdl.sh` reads), `ci/android/build_deps.sh`
and `ci/macos/build_deps.sh`; each build records what it built (`sdl.recipe` / `sdl3.recipe`), so a prefix that holds another
version is rebuilt. `ci/android/build_phone_sdl.sh` takes the Android pin. `ci/Dockerfile.arm64` / `ci/Dockerfile.a64` (AArch64
test images; nothing ships from them) still use Debian's arm64 SDL 3.2.10.

## Compatibility rule

The port calls only functions that SDL 3.2.10 exports (all under the symbol version `SDL3_0.0.0`), and every type size, struct
offset, constant and hint string it names is the same in 3.2.10 and 3.4.22 (measured for i386 and x86-64 when moving to 3.4.22).
So the same executable runs on a distribution's SDL 3.2.x and on 3.4.x. A change that calls a function added after 3.2 breaks the
Linux i386 zip on older distributions: check `nm -D --undefined-only p3pc` against 3.2's exports.

## Bumping SDL

1. Change the pin in the three `build_deps.sh` files (and nothing else: the other scripts read them).
2. Build the CI image from the changed `ci/Dockerfile` on a build host under a name of its own (never retag `p4pc-ci`), and the
   control's image the same way.
3. `tools/p3/matrix.py --image <new image> --control-image <control image>` on the four desktop targets (each side is built and
   run in its own image: the Linux targets load the image's `libSDL3.so.0`, the Wine runs copy its DLLs). The matrix proves game
   state and the mixer's audio (hashed before SDL); it cannot see what SDL itself changes.
4. What the matrix cannot see, each with both SDL versions side by side: the API (types, constants, imports), gamepad mappings
   (`src/joystick/SDL_gamepad_db.h` diff; a virtual gamepad through the same calls as `pad_sdl.c`), keyboard (scancode names and
   keycodes; key presses into a real X server), window resize / fullscreen (`P4PC_TEST_RESIZE`, F11 under a window manager), the
   real audio device path (WASAPI shared mode on Windows; PulseAudio, PipeWire and the dummy driver on Linux), swap interval and
   pacing, Android (APK with the ELF 16 KiB check, a phone run with the port's own AAudio output and with
   `P4PC_AAUDIO_OUTPUT=sdl`), and SDL's release notes against every SDL function the port calls.

The 3.2.10 -> 3.4.22 move did all of the above; its evidence and the list of SDL behaviour changes that touch the port are in the
commit messages of `chore/sdl34` and in the lane report.
