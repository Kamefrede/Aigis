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

## Japanese voices

The game can speak Japanese if you use an undubbed image. A community undub patch, applied to your own disc image, makes one.

1. Close the game.
2. Name the undubbed image `p3fes.iso`.
3. Copy it over the `p3fes.iso` in the game's folder.
4. Start the game.

Your saves carry over, in both directions. All text stays English. The undubbed image can have another size than your disc image. To go back, copy your
own image there again.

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
