# Aigis: install guide

Aigis is Persona 3 FES for the PS Vita. The package holds no game data.

## Requirements

- A PS Vita or PS TV with homebrew (taiHEN) enabled, and the file manager VitaShell. Only the PCH-1000 was tested.
- The plugin `kubridge.skprx`, from <https://github.com/bythos14/kubridge/releases>. Take the newest release.
- A plain `.iso` image of your own USA disc of Persona 3 FES (SLUS-21621). Its size is 4,594,302,976 bytes. ImgBurn makes one on
  Windows (**Create image file from disc**). On Linux: `dd if=/dev/sr0 of=p3fes.iso bs=2048 status=progress`.
- The game's `.vpk`, from the [releases](https://github.com/Kamefrede/Aigis/releases).
- About 5 GB free on the memory card.

You do not need `libshacccg.suprx`.

## Install

1. Copy `kubridge.skprx` to `ux0:tai/`.
2. Open `ux0:tai/config.txt`. If your Vita uses `ur0:tai/config.txt`, open that one.
3. Look for a line that already names `kubridge.skprx`. If there is one, skip step 4.
4. Add the line `ux0:tai/kubridge.skprx` under `*KERNEL`.
5. Restart the console.
6. Install the game's `.vpk` with VitaShell.
7. Create the folder `ux0:data/Orpheus/Persona3FES/`. This guide calls it the game's folder.
8. Name your disc image `p3fes.iso`.
9. Copy it into that folder.
10. Start the game from its bubble on the home screen.

The first start copies the game's program from the disc image into the game's folder. Keep the disc image there: the game reads it as you play.

## Controls

The Vita's buttons and sticks are those of the PS2 pad. A short tap on the left or right half of the rear touch pad presses L2 or R2 once, and a resting finger does nothing.
On a PS TV, use the L2 and R2 of your controller.

## Party control

In battle, your party members act on their own. To command them yourself, open Config and turn **PARTY CONTROL** on.
Persona changes, fusion spells and Tactics stay with the main character.

## Japanese voices

An undub puts the Japanese voices back. Use a mod or an undubbed disc image. All text stays English. With the mod, the voices in the movies stay
English too. Your saves work with both.

### With the undub mod

You need a Windows PC, your own disc image, and about 600 MB more on the memory card.

1. Install [Aemulus Package Manager](https://github.com/TekkaGB/AemulusModManager/releases) 6.1.3 or later on the PC.
2. Choose Persona 3 FES in Aemulus.
3. Open the settings of Aemulus.
4. Set the ISO path to your disc image.
5. Set the output folder to a new, empty folder. Each build deletes what is in it.
6. Press **Unpack Base Files**.
7. Install the mod [P3FES Undub (Aemulus Compatible)](https://gamebanana.com/mods/292547).
8. Turn the mod on in Aemulus.
9. Press **Build**.
10. Close the game on the Vita.
11. Create the folder `ux0:data/Orpheus/Persona3FES/mods/`.
12. Copy the folders `BTL` and `DATA` from the output folder into `mods`.
13. Start the game. The first start with the mod takes about 10 seconds longer.

If a file of the mod is damaged, a message names it and the game starts without the mod. Copy that file again.

To go back to English voices, delete the folder `mods`.

### With an undubbed disc image

Use this if you already have an undubbed image.

1. Close the game.
2. Name the undubbed image `p3fes.iso`.
3. Copy it into the game's folder, over the old `p3fes.iso`.
4. Start the game.

To go back to English voices, copy your first image there again.

## Saves

Saves are in `ux0:data/Orpheus/Persona3FES/save/mc0/`. Copy that folder to back them up.

## Update

1. Close the game.
2. Back up your saves.
3. Install the new `.vpk` over the old one.

## Remove

1. Back up your saves if you want them.
2. Delete the game's bubble.
3. Delete `ux0:data/Orpheus/Persona3FES/`. This deletes your saves and the disc image.
4. Leave kubridge in place if other homebrew uses it.

## Error screens

Most screens say what to do. If one asks you to pick a disc image, copy the right image to the game's folder as `p3fes.iso`.

| The screen says | What to do |
|---|---|
| This disc image looks damaged, or the game file on it is damaged | Copy the image again. If that fails, make it again from your disc. |
| The game's executable could not be read from the disc image | Copy the image again. |
| Cannot write the game's executable | Free some space on the memory card. |
| The shader compiler libshacccg.suprx is missing | The package is incomplete. Install the `.vpk` again. |
| The graphics can't go on | Start again. If it comes back, [report it](https://github.com/Kamefrede/Aigis/issues) with `orpheus.log` from the game's folder. |

If the game closes at once with no screen, look at the end of `orpheus.log`.
