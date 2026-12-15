# Your first mod

This page makes two small mods from nothing: **Agi hits harder** and **Agi gets a new name**. It needs your Persona 3 FES (USA) disc
image (the one Orpheus plays), Orpheus, and the `orpheus-mods` program that comes with Orpheus (one file: `orpheus-mods.exe` on Windows,
`orpheus-mods` on Linux; no Python or anything else to install). Nothing here changes your disc image or your saves.

## How a mod works in Orpheus

A mod is a **folder of game files at their disc paths**. When the game opens a file, Orpheus looks in the mod folder first: if the folder
has a file at the same path (`BTL/BATTLE/SKILL.TBL`), the game reads that one instead of the disc's. That is all: a file at any other path
is never read, because the game never asks for it.

So a first mod is: copy one game file from your disc into a folder, change a few bytes of the copy, play with the folder.

## What lives where

| To change | Game file (disc path) | Where in the file | Works as a file mod today? |
|---|---|---|---|
| A skill's power (how hard it hits) | `BTL/BATTLE/SKILL.TBL` | a 2-byte number; Agi's is at `0x532` (40 on the disc). `orpheus-mods skills NAME` gives every skill's place | **yes** (example 1) |
| A skill's name (menus and battle) | `BTL/BATTLE/MSG.TBL` | 19 bytes per skill, the name and zero bytes after it; Agi's starts at `0x2c7` | **yes** (example 2); at most 18 letters, plain ASCII |
| A shop price | an item table (not documented yet) | | **not yet** |
| One line of dialogue | message scripts inside the disc's archives (`.PAK`/`.BIN`) | | **not as loose files**: a file inside an archive needs Aemulus's Build (below) |
| The party panel's colours | textures inside `DATA/CAMP/PTYPNL.PAK` and `BTL/SND_BENC/PANEL/*BP_ALL.BIN` | | **yes, as a texture pack** (not as a loose file: those are archive members, so Aemulus's Build of a panel mod such as Colorful Partypanel also works). `p3pc --texture-dump` saves the panel's pictures too; follow [Recolour one texture](p3/TEXTURE-REPLACE.md#recolour-one-texture) |
| How a place, a character model or a weapon looks | textures of the field and model files | | **yes, as a texture pack**: [Recolour one texture](p3/TEXTURE-REPLACE.md#recolour-one-texture) |

Files *inside* an archive (a folder named like `DATA/CAMP/PTYPNL/` next to the disc's `DATA/CAMP/PTYPNL.PAK`) are what Aemulus
Package Manager's **Build** merges into the archive. Orpheus reads whole files only, so such a folder is never read on its own: use the
output folder Aemulus builds (see [MODS.md](MODS.md)). `orpheus-mods check` and `p3pc --orpheus-mods check` tell you when a folder holds
files like that.

## Before you start

Tell `orpheus-mods` where your disc image is, once per terminal window (it only reads it):

- Windows (Command Prompt): `set ORPHEUS_MODS_DISC=C:\Games\Persona 3 FES (USA).iso`
- Linux: `export ORPHEUS_MODS_DISC="$HOME/Games/Persona 3 FES (USA).iso"`

(Or add `--disc PATH` to each command.) Run the commands in a folder of your own, for example `C:\Mods`.

## Example 1: Agi hits harder

1. Copy the skill table from your disc into a new mod folder `stronger-agi`. The file lands at its disc path inside the folder:

   ```console
   $ orpheus-mods extract BTL/BATTLE/SKILL.TBL --out stronger-agi
   wrote stronger-agi/BTL/BATTLE/SKILL.TBL (21904 bytes, from your disc: do not share it; share only what you change)
   ```

2. Find Agi's power:

   ```console
   $ orpheus-mods skills Agi
   id   name                 Power  Power: BTL/BATTLE/SKILL.TBL name: BTL/BATTLE/MSG.TBL (19 bytes)
   1    Agi                     40  --s16 at 0x532              --text at 0x2c7
   ```

3. Change it from 40 to 60 (`--s16` is the kind of number stored there: two bytes, can be negative):

   ```console
   $ orpheus-mods edit stronger-agi/BTL/BATTLE/SKILL.TBL --at 0x532 --s16 60
   stronger-agi/BTL/BATTLE/SKILL.TBL at 0x532: 40 -> 60
   ```

4. Check the folder. Every file must say it replaces a game file:

   ```console
   $ orpheus-mods check stronger-agi
   orpheus-mods check: stronger-agi (whole game files, as the game's mods folder reads them)
   files: 1 of 1 replace a game file

   Replaces (each is read instead of the disc's file of the same path):
     BTL/BATTLE/SKILL.TBL

   Files added to the folder after a start are not used until the next start (a start serves exactly the files its plan lists).

   The game says the same: p3pc --orpheus-mods check --mods FOLDER (with the disc it plays). Nothing was started.
   ```

5. Play with it:

   ```
   orpheus-mods play stronger-agi
   ```

   `play` asks the game to check the folder, starts it with the folder through the same gate every mod passes (with saves of its own, so
   your memory card is never touched), and after you quit shows the game's admission receipt and which mod files the game read. Load a
   save, go into a battle, cast Agi: it does more damage than before (in our test, the first Shadow at the Tartarus entrance lost 42 HP
   instead of 34). (`p3pc --mods stronger-agi` also plays it, with your normal saves.)

   Aemulus Package Manager can build and launch the same folder too. Its **PCSX2.exe Path** has to be `pcsx2-orpheus.exe`, the launcher
   that comes beside Orpheus's `p3pc.exe`: Aemulus refuses `p3pc.exe` itself with `[ERROR] Invalid EXE.`, and a launcher named exactly
   `pcsx2.exe` makes it leave the disc image out of the launch. The rest of the settings are in [MODS.md](MODS.md#one-time-setup).

## Example 2: give Agi a new name

```console
$ orpheus-mods extract BTL/BATTLE/MSG.TBL --out spark
wrote spark/BTL/BATTLE/MSG.TBL (45648 bytes, from your disc: do not share it; share only what you change)
$ orpheus-mods edit spark/BTL/BATTLE/MSG.TBL --at 0x2c7 --text "Spark" --size 19
spark/BTL/BATTLE/MSG.TBL at 0x2c7: "Agi" -> "Spark"
```

The skill list of the COMMAND menu then shows "Spark" where it showed "Agi". A name has room for 18 letters (`--size 19`: the 19th byte is the zero that ends it); `edit` refuses a longer one and changes nothing. Both
examples can live in one folder: extract both files into the same `--out` folder.

## When the game reads nothing of your folder

`check` counts the files that replace a game file. When none does, it says **WARN** (and `play` does not start), with the reason for
each file:

<!-- docs-example: file my-first-try/TV.TXT = Hello from my mod! -->
```console
$ orpheus-mods check my-first-try
orpheus-mods check: my-first-try (whole game files, as the game's mods folder reads them)
WARN 0 of 1 files replace a game file: the game reads none of them and plays as without mods. 1 not files of the disc (the game never asks for those names).

Not used:
  TV.TXT: not a file of the disc: the game never asks for this name (a game file keeps its disc path, e.g. BTL/BATTLE/SKILL.TBL)

Files added to the folder after a start are not used until the next start (a start serves exactly the files its plan lists).

The game says the same: p3pc --orpheus-mods check --mods FOLDER (with the disc it plays). Nothing was started.
```

The reasons you can meet: *not a file of the disc* (a name the game never asks for), *one folder too deep* (the whole folder sits one
level too low, e.g. `P3F/BTL/...`: move the inside up), *inside a folder named like a disc archive* (needs Aemulus's Build), *a table
patch* (`.tbp`) or *a script source* (`.flow`/`.msg`) (Aemulus's Build turns those into game files), *a PCSX2 code patch* (`.pnach`:
Orpheus cannot apply it). `orpheus-mods extract --list NAME` lists the disc's files whose path contains NAME, to find the right path.

## Sharing

The folder holds a whole copy of a game file from your disc, and that file is Atlus's. Share mods the way the community does (an Aemulus
package with built files; see [MODS.md](MODS.md) "For mod authors" and the folder template
[P3F mod for Orpheus](templates/P3F-mod-for-Orpheus/README.md)), and only files you changed.
