# Persona 3 FES for the PS Vita

An unofficial native port of Shin Megami Tensei: Persona 3 FES (USA, SLUS-21621) to the PS Vita. It runs the game's own code, compiled from a
decompilation, with a renderer written for the Vita. It is not an emulator. It is a fork of [Orpheus](https://github.com/Raikaru/Orpheus), the PC port.

![The start page on the Vita](packaging/vita/sce_sys/livearea/contents/bg.png)

This repository and its packages hold no game data. You need your own USA disc. The project is not affiliated with Atlus or SEGA.

## What works

- 30 frames a second on a real Vita at its stock clocks, but for a few late frames, mostly when a scene loads.
- A 16:9 picture at 960x544.
- Commands for every party member, as an option in Config. It is off at first.
- Japanese voices, with an undub mod or an undubbed disc image.

## Play

You need a Vita with homebrew enabled, the kubridge plugin, a plain `.iso` of your disc and about 5 GB on the memory card.
The [install guide](packaging/vita/INSTALL.md) has the steps.

## Known limits

- It was tested on the PCH-1000 only. Other Vita models and the PS TV are untested.
- Scripts played the game through in pieces. No person has played it from start to end. Save often, in more than one slot.

## Build and change it

- [BUILDING.md](BUILDING.md): from a clone to a VPK.
- [The PS Vita](docs/platform/vita.md): costs, memory, the renderer and the traps.
- [Input scripts](docs/p3/INPUT-SCRIPTS.md) drive the tests. [Bug classes](docs/p3/bug-classes.md) lists the defects to expect in decompiled code.
- [Other platforms](docs/other-platforms.md): the desktop and Android builds come from upstream and are not supported here.

## Credits

- [Orpheus](https://github.com/Raikaru/Orpheus) by Raikaru, and [Izanagi](https://github.com/Raikaru/Izanagi), the Persona 4 port it grew from.
- [Megami-Decomps/p3fes-decomp](https://github.com/Megami-Decomps/p3fes-decomp), the decompilation, and the Persona 4 decompilation for RenderWare.
- [sky2hook](https://github.com/tge-was-taken/sky2hook) by tge-was-taken, and recvx-decomp by AshfordFamily.
- VitaSDK, kubridge and SceShaccCgExt by bythos14, SDL, FFmpeg and the others in [THIRD_PARTY.md](THIRD_PARTY.md).

## Licence

The port's own code is under the [MIT licence](LICENSE), and so is Izanagi's ([notice](LICENSES/MIT-Izanagi.txt)).
Code reconstructed from the game has [no licence](LICENSES/LicenseRef-reconstructed.txt): it is not ours to license.
[NOTICE](NOTICE) says which files these are.
