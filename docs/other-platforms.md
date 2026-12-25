# Other platforms

The Windows, Linux and Android builds come from [Orpheus](https://github.com/Raikaru/Orpheus). This fork does not test or support them.
Take a [release of Orpheus](https://github.com/Raikaru/Orpheus/releases) to play there. Its repository has the full guides.
Every build needs your own USA disc as a plain `.iso` of 4,594,302,976 bytes. The commands to build are in [BUILDING.md](../BUILDING.md).

## Windows

- Needs Windows 10 or 11 and a driver with OpenGL ES 3.0 or OpenGL 3.3.
- Build with llvm-mingw 20261006, SDL3 and FFmpeg DLLs. Keep the DLLs beside `p3pc.exe`.
- Start `p3pc.exe` and choose the disc image. Keep the image where it is.
- Settings (`orpheus.ini`), logs and saves (`save\mc0`) are in `%APPDATA%\Orpheus\Persona3FES\`.

## Linux

- The x86-64 build needs clang 19, SDL3 3.2, FFmpeg 7.1 and OpenGL ES 3.0 or OpenGL 3.3. The i386 build needs the 32-bit libraries.
- Start `./p3pc`, or name the image: `P4PC_ISO=/path/to/disc.iso ./p3pc`.
- Settings, logs and saves are in `~/.local/share/Orpheus/Persona3FES/`.

## macOS

There is no macOS build of this game. Some shared code from Izanagi knows macOS, but no build here uses it.

## Android

- Needs Android 7.0 and a 64-bit ARM phone with OpenGL ES 3.0. Upstream ran it on one phone.
- Build the APK in the container of `ci/android`.
- Install it, start Orpheus and pick the disc image. It is read where it lies.
- Settings and saves are in the app's private folder. Removing the app deletes them.

## Mods

- The game reads whole files at their disc paths, such as `BTL/BATTLE/SKILL.TBL`.
- With [Aemulus](https://github.com/TekkaGB/AemulusModManager/releases), press **Build** and use its output folder. Start with `--mods FOLDER`, or set `folder` under `[mods]` in `orpheus.ini`.
- For Reloaded-II, start with `--reloaded`, or set `reloaded = auto` under `[mods]`.
- A texture pack made for PCSX2 works with `--textures FOLDER`.
- `p3pc --orpheus-mods check` says how many files of a mod the game reads. `--safe-mode` starts without mods.
- These do not work: PCSX2 code patches (`.pnach`), a changed game executable, code mods, and unbuilt parts such as `.tbp`, `.flow`, `.msg` or folders named like an archive.
- On the Vita, copy Aemulus's output into `ux0:data/Orpheus/Persona3FES/mods/`. Texture packs and Reloaded-II are for the PC.
