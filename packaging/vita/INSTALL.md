# Persona 3 FES on the PS Vita: install guide

The package holds no game data. You need your own disc.

## What you need

- A PS Vita or PS TV with homebrew (taiHEN) enabled, and VitaShell.
- The plugin `kubridge.skprx`, from <https://github.com/bythos14/kubridge/releases>. Take the newest release.
- A plain `.iso` image of your own USA disc of Persona 3 FES (SLUS-21621). Its size is 4,594,302,976 bytes.
- About 5 GB free on the memory card.

You do not need `libshacccg.suprx`.

## Install

1. Copy `kubridge.skprx` to `ux0:tai/`.
2. Open `ux0:tai/config.txt`. If your Vita uses `ur0:tai/config.txt`, open that one.
3. Look for a line that already names `kubridge.skprx`. If there is one, skip step 4.
4. Add the line `ux0:tai/kubridge.skprx` under `*KERNEL`.
5. Restart the console.
6. Install the game's `.vpk` with VitaShell.
7. Create the folder `ux0:data/Orpheus/Persona3FES/`.
8. Name your disc image `p3fes.iso`.
9. Copy it into that folder.
10. Start the game from its bubble.

The first start copies the game's program from your disc image into the same folder. Keep the disc image there: the game reads it all the time.

## Party control

In battle, the game plays your party members for you. To command them yourself, open Config and turn **PARTY CONTROL** on. It is off at first.
Persona changes, fusion spells and Tactics stay with the main character.

## Japanese voices

The game can speak Japanese in two ways. All text and the movies' voices stay English with way 1. All text stays English with way 2. Your saves
work with both.

### Way 1: the undub mod

You need a Windows PC, your own disc image, and about 600 MB more on the memory card.

1. Install [Aemulus Package Manager](https://github.com/TekkaGB/AemulusModManager/releases) 6.1.3 or later on the PC.
2. Choose Persona 3 FES in Aemulus.
3. Open the settings of Aemulus.
4. Set the ISO path to your disc image.
5. Set the output folder to a new, empty folder. Each Build deletes what is in it.
6. Press **Unpack Base Files**.
7. Install the mod [P3FES Undub (Aemulus Compatible)](https://gamebanana.com/mods/292547).
8. Turn the mod on in Aemulus.
9. Press **Build**.
10. Close the game on the Vita.
11. Create the folder `ux0:data/Orpheus/Persona3FES/mods/`.
12. Copy the folders `BTL` and `DATA` from the output folder into it.
13. Start the game. The first start with the mod takes about 10 seconds longer.

If a file is damaged, a message names it and the game starts with English voices. Copy that file again.

To go back, delete the folder `mods`.

### Way 2: an undubbed disc image

This way is for those who already have an undubbed image.

1. Close the game.
2. Name the undubbed image `p3fes.iso`.
3. Copy it over the `p3fes.iso` in the game's folder.
4. Start the game.

To go back, copy your own image there again.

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

Press X to close a screen.

| The screen says | What to do |
|---|---|
| The kubridge plugin is not running | Repeat steps 1 to 5. |
| The game needs the disc image... It is missing or can't be read | Check the folder and the name `p3fes.iso`. |
| This file is empty, too small or incomplete | Copy the image again. |
| This is a compressed file, not a plain .iso | Convert it to a plain `.iso`. |
| This file isn't a disc image, or isn't a standard .iso | Make a plain `.iso` from your disc, not a `.bin`. |
| This disc image looks damaged, or the game file on it is damaged | Copy the image again. If that fails, make it again from your disc. |
| This isn't the US Persona 3 FES disc | Use the USA disc, SLUS-21621. |
| The game's executable could not be read from the disc image | Copy the image again. |
| Cannot write the game's executable | Free some space on the memory card. |
| The game's disc image can't be read any more | Check the memory card and the file. Start again. Progress since your last save is lost. |
| The shader compiler libshacccg.suprx is missing | The package is incomplete. Install the `.vpk` again. |
| The graphics can't go on | Start again. If it comes back, report it with `orpheus.log` from the game's folder. |

If the game closes at once with no screen, look at the end of `orpheus.log`.
