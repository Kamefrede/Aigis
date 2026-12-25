# Aigis

Aigis is an unofficial native port of Shin Megami Tensei: Persona 3 FES (USA, SLUS-21621) to the PS Vita. It runs the game's own code, compiled from a
decompilation, with a renderer written for the Vita. It is not an emulator. It is a fork of [Orpheus](https://github.com/Raikaru/Orpheus), the PC port.

![The start page on the Vita](packaging/vita/sce_sys/livearea/contents/bg.png)

This repository and its packages hold no game data. You need your own USA disc. The project is not affiliated with Atlus or SEGA.

## Features

- 30 frames a second on a real Vita at its stock clocks, except for a few late frames, mostly when a scene loads.
- A 16:9 picture at 960x544.
- An option in Config to command every party member. It is off at first.
- Japanese voices, from a mod or a disc image that has them.

## Play

You need a Vita with homebrew enabled, the kubridge system plugin, a plain `.iso` of your disc and about 5 GB on the memory card.
Download the package from the [releases](https://github.com/Kamefrede/Aigis/releases) and follow the [install guide](packaging/vita/INSTALL.md).
Report a problem in the [issues](https://github.com/Kamefrede/Aigis/issues).

## Known limits

- Only the first Vita model (PCH-1000) was tested, not the other models or the PS TV.
- Test scripts played the whole game in separate parts. No person has played it from start to end. Save often, in more than one slot.

## Development

- [BUILDING.md](BUILDING.md): build the Vita package.
- [The PS Vita](docs/platform/vita.md): speed, memory, the renderer and common mistakes.
- [Input scripts](docs/input-scripts.md) play the game for the tests. [Bug classes](docs/bug-classes.md) lists the defects to expect in decompiled code.
- [Other platforms](docs/other-platforms.md): Orpheus has the desktop and Android versions.

## Credits

- [Orpheus](https://github.com/Raikaru/Orpheus) by Raikaru, and [Izanagi](https://github.com/Raikaru/Izanagi), the Persona 4 port it grew from.
- [Megami-Decomps/p3fes-decomp](https://github.com/Megami-Decomps/p3fes-decomp), the decompilation, and the Persona 4 decompilation, for the graphics library RenderWare.
- [sky2hook](https://github.com/tge-was-taken/sky2hook) by tge-was-taken, and recvx-decomp by AshfordFamily.
- VitaSDK, kubridge and SceShaccCgExt by bythos14, SDL, FFmpeg and the others in [THIRD_PARTY.md](THIRD_PARTY.md).

## Licence

The port's own code is under the [MIT licence](LICENSE), and so is Izanagi's ([notice](LICENSES/MIT-Izanagi.txt)).
Code reconstructed from the game has [no licence](LICENSES/LicenseRef-reconstructed.txt): this project can't give one.
[NOTICE](NOTICE) says which files these are.
