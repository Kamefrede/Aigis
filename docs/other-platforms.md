# Other platforms

To play on Windows, Linux or Android, take a [release of Orpheus](https://github.com/Raikaru/Orpheus/releases), the PC port that this fork comes from.
This fork does not test or support those versions. Each needs your own USA disc as a plain `.iso` of 4,594,302,976 bytes.
To build one, follow [Orpheus's build guide](https://github.com/Raikaru/Orpheus/blob/v0.3.12/BUILDING.md).

## Windows

- Needs 64-bit Windows 10 or 11 and a graphics driver with OpenGL ES 3.0 or OpenGL 3.3.
- Keep the DLLs beside `p3pc.exe`.
- Start `p3pc.exe` and choose the disc image. Do not move the image later.
- Settings (`orpheus.ini`), logs and saves (`save\mc0`) are in `%APPDATA%\Orpheus\Persona3FES\`.

## Linux

- Needs a graphics driver with OpenGL ES 3.0 or OpenGL 3.3. The i386 version also needs 32-bit libraries.
- Start `./p3pc`, or name the image: `P4PC_ISO=/path/to/disc.iso ./p3pc`.
- Settings, logs and saves are in `~/.local/share/Orpheus/Persona3FES/`.

## macOS

There is no macOS version.

## Android

- Needs Android 7.0 or newer and a 64-bit ARM phone with OpenGL ES 3.0. Orpheus's author ran it on one phone.
- Install the APK, start Orpheus and pick the disc image. Do not move the image later.
- Settings and saves are in the app's private folder. Removing the app deletes them.

## Mods

On the Vita, use a mod built with Aemulus, as the [install guide](../packaging/vita/INSTALL.md) shows for the undub mod. On a PC:

- For a mod built with [Aemulus](https://github.com/TekkaGB/AemulusModManager/releases), press **Build** there. Then start `p3pc --mods FOLDER` with its output folder, or set `folder` under `[mods]` in `orpheus.ini`.
- For mods managed by Reloaded-II, start `p3pc --reloaded`, or set `reloaded = auto` under `[mods]`.
- For a texture pack made for the emulator PCSX2, start `p3pc --textures FOLDER`.
- `p3pc --orpheus-mods check` says how many files of a mod the game reads. `p3pc --safe-mode` starts without mods.
- These do not work: PCSX2 code patches (`.pnach`), a changed game executable, code mods, and mod files that Aemulus has not built yet, such as `.tbp`, `.flow` or `.msg`.
