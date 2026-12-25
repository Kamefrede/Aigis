# Playing with mods (Aemulus Package Manager)

Orpheus reads Persona 3 FES mods built by **Aemulus Package Manager**, the mod manager most P3F players already use with PCSX2.
You keep using Aemulus as it is: pick your mods, press **Build**, press **Launch**. Orpheus then starts with those mods.
Nothing in Aemulus has to be changed or patched.

Mods change game files (text, tables, models, textures, scripts, music). Orpheus loads those: **whole files at their disc paths**, as
Aemulus's **Build** leaves them in its output folder (a downloaded package is often *not* that yet: see [what does not work](#what-does-not-work)).
HD texture packs made for PCSX2 (such as P3HD) work too, as one texture pack folder: see [HD texture packs](p3/TEXTURE-REPLACE.md). Mods that
also need PCSX2 code patches (`.pnach` cheats) only partly work. To make a mod yourself, start with [Your first mod](FIRST-MOD.md).

## One switch for all mods

Orpheus plays three kinds of mods: an **Aemulus** output folder, the mods you enabled in **Reloaded-II**, and a **texture pack** folder.
However you select them (Aemulus's Launch button, Reloaded-II, `orpheus.ini`, the command line), they all pass one gate when the game
starts:

- **Nothing selected: nothing happens.** The game is exactly the game without mods. Orpheus reads no mod file and writes nothing.
- **One plan, all or nothing.** Before the game opens its first file, Orpheus looks at everything selected, reads every mod file once and
  writes down one *launch plan*: the disc, each mod with its version, every file with its size and checksum, the load order and which mod
  wins a file that several mods have. If the plan is fine, all of it is used. If anything is wrong (a folder that is gone, a mod file
  that cannot be read), **none** of your mods is used, not even the fine ones, and a message tells you why.
  You never play half of a mod set without knowing it.
- **Files cannot change under you.** If a mod file changes while you play (you pressed Build in Aemulus again, or Reloaded-II updated a
  mod), the game stops with a message instead of mixing old and new files. Start it again to use the new files.
- **A start that keeps failing.** If the game did not get through its first seconds twice in a row with the same mods, the third start is
  made without mods and tells you so. The start after that tries your mods again.

### Safe mode

Start Orpheus with **`--safe-mode`** (for example `p3pc.exe --safe-mode`, or a shortcut with it added), or set the environment variable
`P4PC_SAFE_MODE=1`. Every mod source is off for that run, whatever selects it: the `[mods]` settings, a launch from Aemulus or
Reloaded-II, a texture pack. Use it to check whether a problem comes from your mods. Nothing in your settings is changed:
the next normal start uses your mods again.

### What will I play? `--orpheus-mods plan --explain`

`p3pc --orpheus-mods plan --explain` prints the plan the next start would use, without starting the game (add the same `--mods`,
`--reloaded`, `--textures` options you start with, or leave them out to use your settings). It says:

- the **mode**: `off` (nothing), `legacy` (an Aemulus output is in the set: Orpheus sees the result of Aemulus's Build, not the packages it
  was built from), or `checked` (only mods Orpheus read itself);
- the **load order** and, for every file that more than one mod has, **which mod wins and why** (the later one in the order; identical
  files are credited to all of them);
- a **refusal** with its reason when the set cannot be played;
- three checksums: the **content** checksum (the mods that change the game; a texture pack is not in it, so a texture update does not
  change it; the pack's files are admitted by their size and dates, not read at the start), the **plan** checksum (everything, for bug reports) and, in the log, the **execution** checksum (also this build and its
  settings).

`p3pc --orpheus-mods check` prints OK with the checksums, or REFUSED with the reason, and then **how many files of your mods replace a
game file**. A file is used only when its path is a file of the disc (`BTL/BATTLE/SKILL.TBL`); every other file is never read. When **no**
file replaces anything, the first word is **WARN** instead of OK (exit code 3): the game would play exactly as without mods. `plan
--explain` then names each file the game will not read, with the reason and what to do:

```
Files and the disc (Persona 3 FES (USA).iso):
  the mods folder: 0 of 38 files replace a game file; not used:
    DATA/CAMP/PTYPNL/ (11 files): edits inside the disc archive DATA/CAMP/PTYPNL.PAK; only Aemulus's Build merges those, read as loose files the game never asks for them. Use the mod's built output (Aemulus's output folder) or the built DATA/CAMP/PTYPNL.PAK
    ...
```

For that count Orpheus reads your disc's file list (the disc you play: `iso` under `[game]` in `orpheus.ini`, `P4PC_ISO`, or `--iso FILE`);
without a disc it says the count is not known. The same check without the game: `orpheus-mods check FOLDER` ([Your first mod](FIRST-MOD.md)).
Files you add to a folder after a start are not used until the next start: a start serves exactly the files its plan lists.

Each start also writes the plan next to `orpheus.ini`: `launch-plan.txt` (the exact plan) and `launch-plan-explain.txt` (the same
explanation). Attach them to a bug report.

## One-time setup

1. Get **Aemulus Package Manager** (6.6.0 or later) from <https://github.com/TekkaGB/AemulusModManager/releases> and pick **Persona 3 FES**.
2. Make a new, **empty** folder for Aemulus's output, for example `C:\Mods\P3F\output`.
   **Never use Orpheus's own folder or its data folder** (where `orpheus.ini` and your saves live): every Build deletes everything in the output
   folder. Orpheus refuses to use such a folder and tells you so.
3. Copy the game's executable into that folder as `SLUS_216.21.ELF`. Orpheus already has a copy: open the folder that holds `orpheus.ini`
   (`%APPDATA%\Orpheus\Persona3FES\` on Windows, `~/.local/share/Orpheus/Persona3FES/` on Linux), copy `SLUS_216.21` into the output folder and
   rename the copy to `SLUS_216.21.ELF`. (Aemulus only checks that this file exists; Orpheus always reads the game from your disc image.)
4. In Aemulus, open the settings (the gear icon) and set:

   | Aemulus setting | Set it to |
   |---|---|
   | Output Folder | your empty folder, e.g. `C:\Mods\P3F\output` |
   | P3F ISO Path | your Persona 3 FES (USA) disc image (`.iso`) |
   | P3F ELF Path | the `SLUS_216.21.ELF` in the output folder |
   | PCSX2.exe Path | `pcsx2-orpheus.exe`, the launcher in Orpheus's folder, beside `p3pc.exe` (an older download: see below) |
   | Cheats Folder, Cheats WS Folder, Textures Folder | leave empty (Orpheus does not use them) |

   Aemulus only accepts a launcher whose file name contains `pcsx2` (pick any other file and it logs `[ERROR] Invalid EXE.` and keeps the
   old setting), and it builds PCSX2's command line from that name: a file named exactly `pcsx2.exe` gets PCSX2 1.6's form, which does not
   name the disc image, so the game would start with the disc in Orpheus's own settings instead (or stop with "No disc image").
   `pcsx2-orpheus.exe` is the launcher Orpheus ships for this: it starts the `p3pc.exe` beside it with exactly the arguments and the folder
   Aemulus passes, waits for it, and ends with the game's exit code (it says so on stderr and exits 2 when `p3pc.exe` is missing).

   **An older download that has no `pcsx2-orpheus.exe`**: copy `p3pc.exe` (in the same folder) to `pcsx2-orpheus.exe` and pick the
   copy: a copy of the game plays exactly the same, it is just not replaced when Orpheus is updated (`pcsx2-orpheus.exe` follows
   `p3pc.exe`). Copy it again after such an update, or download the current package.
5. Press **Unpack Base Files** once (it takes a few minutes).

## Playing

- Enable and order your mods in Aemulus, press **Build** (the hammer), then **Launch** (the rocket). Orpheus starts with the mods.
- Started any other way (double-click, RecompLauncher), Orpheus plays the game **without** mods, exactly as before.
- To always play with a mods folder, set `folder` under `[mods]` in `orpheus.ini`. Leave it empty for no mods.
- Saves: mods use your normal memory card. Some mods ask for a New Game, or for their own tool to update an older save; follow the mod's page.
  New Moon (full) changes party skills: start a New Game / New Game+ or run its Party Skill Editor; New Moon Lite works with any save.

### On the PS Vita

Copy the contents of Aemulus's output folder to `ux0:data/Orpheus/Persona3FES/mods/`. To play without the mod, delete that folder. `folder` under
`[mods]` in `orpheus.ini` names another folder. The game checks the sound files at the start. A damaged one turns the whole mod off, and a message
names it. Steps for the Japanese voices: [the install guide](../packaging/vita/INSTALL.md#japanese-voices).

## What does not work

- **Edits inside an archive, table patches and script sources: whole files only.** Many downloaded packages hold folders named after a
  file of the disc without its extension (`DATA/CAMP/PTYPNL/` next to the disc's `DATA/CAMP/PTYPNL.PAK`, `BTL/SND_BENC/PANEL/BP_ALL/`),
  `.tbp` table patches or `.flow`/`.msg` script sources. Those are Aemulus's **inputs**: its **Build** merges them into whole game files.
  Orpheus reads whole files only, so copied as they are, those parts are never read. Use the folder Aemulus builds (its Output Folder), or
  a package that ships built files. `p3pc --orpheus-mods check` says how many files of a folder the game would read (WARN when none) and
  `plan --explain` names the others with the reason.

  How to tell them apart: a **built output** (or a ready package) has only game files at disc paths, such as `BTL/BATTLE/SKILL.TBL`,
  `DATA/CAMP/PTYPNL.PAK`. A **raw package** has `Package.xml` and folders such as `DATA/CAMP/PTYPNL/i_f_face01spr/....tmx` (member folders
  of an archive), or `.tbp`/`.flow`/`.msg` files. A package can be both: its whole files work, its member folders do not. The
`orpheus-mods` program that comes with Orpheus checks a folder without starting the game:

  <!-- docs-example: file raw-panel/DATA/CAMP/PTYPNL/i_f_face01spr/face01.tmx = (member) -->
  <!-- docs-example: file raw-panel/DATA/CAMP/PTYPNL/i_f_face02spr/face02.tmx = (member) -->
  ```console
  $ orpheus-mods check raw-panel
  orpheus-mods check: raw-panel (whole game files, as the game's mods folder reads them)
  WARN 0 of 2 files replace a game file: the game reads none of them and plays as without mods. 2 inside folders named like a disc archive (only Aemulus's Build merges those).

  Not used:
    DATA/CAMP/PTYPNL/ (2 files): edits inside the disc archive DATA/CAMP/PTYPNL.PAK; only Aemulus's Build merges those, read as loose files the game never asks for them. Use the mod's built output (Aemulus's output folder) or the built DATA/CAMP/PTYPNL.PAK

  Files added to the folder after a start are not used until the next start (a start serves exactly the files its plan lists).

  The game says the same: p3pc --orpheus-mods check --mods FOLDER (with the disc it plays). Nothing was started.
  ```
- **Code patches (`.pnach`)**: PCSX2 cheats that change the game's program. Orpheus cannot apply them. A mod that ships a `cheats` folder
  loads its files, but the part done by the patch is missing (Direct Commands, Quick Travel+, mod menus that need a patch).
  When you launch from Aemulus, Orpheus tells you once which of your enabled packages need PCSX2.
- **PCSX2 texture packs inside a mod** (an Aemulus package's `texture_override` folder): Aemulus copies them to PCSX2, not to its output
  folder, so they do not come with the mods folder. Orpheus plays **one** texture pack folder (`[textures] pack` in `orpheus.ini`,
  `--textures FOLDER`, or RecompLauncher's Add-ons): a separate HD pack such as P3HD, or a `texture_override` folder on its own. A PCSX2
  pack is converted texture by texture as the game first shows each one, in the background ([HD texture packs](p3/TEXTURE-REPLACE.md));
  safe mode turns it off like every mod. A pack file that changes while the game runs stops the game at the next frame, with a message.
- **PS2 driver modules** (`.IRX` files): Orpheus has its own; they are ignored.

## Tested with Orpheus

Tested on 13 December 2026 with Orpheus (development branch, commit `2338631`, Windows x64; New Moon also on Linux x64) and Aemulus 6.6.0; New Moon, Colorful
Partypanel (through Reloaded-II) and P3HD again together with v0.3.5 (Linux and Windows x64), P3P Cut-ins and the CEP on 14 December 2026 with v0.3.5 (Linux).
The Aemulus launch itself was re-checked on 15 December 2026 with v0.3.5: Aemulus's own command line (`-nogui -elf "<output>\SLUS_216.21.ELF" -fastboot -- "<iso>"`)
through `pcsx2-orpheus.exe` and through a copy of `p3pc.exe` under that name, on Windows x64 (hidden) and under Wine on Linux, with the Aemulus output folder in
the launch plan, the game reading its mod file, and exit 0; and the `pcsx2.exe` name without a disc image in the command line (no settings `iso`): "No disc image".
Links only: get each mod from its own page.

The results are for **Aemulus's Build output** (enable the mod in Aemulus, press Build, play the output folder). The column "Raw package"
says what happens when the downloaded package is copied into a mods folder as it is, without Build.

| Mod | Kind | Result (Build output) | Raw package (no Build) | Note |
|---|---|---|---|---|
| [New Moon Balance Patch](https://gamebanana.com/mods/50307) | skills, Personas, party, text | works | **tables only**: the title logo, the help text and 4 battle models are archive members (missing) | SP costs and skill progressions change as the mod describes. Full version: New Game/NG+ or its Party Skill Editor; Lite works with any save. |
| [Elemental icons for skills](https://gamebanana.com/mods/293853) | text table | works | not checked | Element icons beside skill names in menus. |
| [Colorful Partypanel](https://gamebanana.com/mods/339818) | interface | works | **nothing is read** (all 38 files are archive members): `check` says WARN | Coloured party panel in battle. |
| [Mod Menu](https://gamebanana.com/mods/50311) | field scripts | loads | not checked | Its files load; the menu itself was not checked. |
| [Shop Everywhere at Night](https://gamebanana.com/mods/50314) | field scripts | loads | not checked | Its files load; the night shops were not checked. |
| [Social Link Cheat Sheet](https://gamebanana.com/mods/50310) | event text | not yet checked | not checked | Loads without errors; no Social Link event was reached in the test. |
| [Xbox Button Prompts](https://gamebanana.com/mods/391534) | interface | partly | not checked | Its game files load; its PCSX2 texture part does not apply. Screens not reached in the test. |
| [Costume Select](https://gamebanana.com/mods/316208) (Aigis Maid) | battle models | not yet checked | not checked | Loads without errors; Aigis was not in the test party. |
| [Quick Travel+](https://gamebanana.com/mods/398163) | field scripts + `.pnach` | needs .pnach (feature missing) | needs .pnach | The travel menu needs its PCSX2 code patches (new script commands). |
| [Direct Commands](https://gamebanana.com/mods/426860) | battle + `.pnach` | needs .pnach (feature missing) | needs .pnach | Controlling party members is a code patch; its files load but change nothing visible. |
| [P3P Cut-ins](https://gamebanana.com/mods/33847) | battle cut-ins | not checked | **works**: all its files are whole files (15 of 17; the other two are `Package.xml` and the preview) | The game reads its cut-in files in battle (the 6/6 Thebel guardians). |
| [P3F Community Enhancement Pack](https://gamebanana.com/mods/50322) 5.99 | a collection of 17 packages | not checked | **partly**: of its default selection 78 of 207 files are read | Read as downloaded: High Quality Music, Level Up Theme (its `.pnach` part is missing), Widescreen Font Fix, Slightly Rounded UI, The Answer Compendium, Paulownia Mall QOL Pack and the two cheat sheets. Classic Title Screen, Community Widescreen Fixes, High Quality Party Portraits, Persona 3 The Movie Portraits, Healing Clocks and P3FastStart are archive folders or scripts (they need Aemulus's Build); Emulation Essentials, Render Velvet Room Background and Direct Commands are code patches. |

The raw-package column is from the the beginner test test (2026-12-14: a beginner copied the GameBanana packages into a folder; the game's own
`mods: the game reads` lines and the pictures of the same scene without mods). Whatever the column says, `p3pc --orpheus-mods check
--mods FOLDER` tells you for your own folder.


## Telling players a mod works on Orpheus

If your mod is only whole game files (no `cheats` folder, no `.pnach`, no texture pack, no rebuilt executable, no archive-member folders,
`.tbp` or `.flow`/`.msg` sources, or players use Aemulus's Build output), it works on Orpheus. A ready-made folder to start from:
[P3F mod for Orpheus](templates/P3F-mod-for-Orpheus/README.md) (one folder for Aemulus and Reloaded-II, see below). You can paste this line into your mod's description:

> Works on Orpheus (the PC port of Persona 3 FES) via Aemulus or Reloaded-II: see https://github.com/Raikaru/Orpheus/blob/main/docs/MODS.md

What makes a mod incompatible: PCSX2 code patches (`.pnach`, cheats), a rebuilt or patched game executable (`SLUS_216.21`), and PCSX2
texture-replacement packs. If only part of your mod is a code patch, say which part is missing on Orpheus.

## Reloaded-II

[Reloaded-II](https://reloaded-project.github.io/Reloaded-II/) is the mod manager most Persona PC players already use (Persona 3 Reload, 4 Golden,
5 Royal). Orpheus can play the Persona 3 FES mods you manage with it:

- **Reloaded-II only manages.** You install, enable, order and update mods in Reloaded-II, including GameBanana's one-click install buttons.
  Orpheus reads Reloaded-II's list when it starts and plays the game files of the enabled mods. Orpheus needs nothing injected by Reloaded-II,
  and no mod code runs.
- **Mods off is the default.** Nothing changes until you turn it on (below). Turn it off again and the game is exactly as without mods.
- **Saves.** Mods that only change game files use your normal save slots. Back up your memory card folder before you try a big mod such as a
  rebalance: a save made with one can be different from what the unmodded game expects.

### Windows

1. Install Reloaded-II (its `Setup.exe` from its releases page) and start it once.
2. In Reloaded-II, press **+** (Add an Application) and pick Orpheus's `p3pc.exe`.
3. Open **Edit Application** for it and turn on **Don't Inject Loader**. Orpheus is not a game Reloaded-II can load code into; without this
   setting Orpheus warns you when Reloaded-II starts it.
4. Install mods: a GameBanana **1-Click Install** button for a Reloaded-II mod, Reloaded-II's own **Download Mods** page, or drop a mod's
   folder into Reloaded-II's `Mods` folder.
5. In **Configure Mods**, tick the mods you want. **A mod lower in the list wins** when two mods change the same file (the opposite of Aemulus).
6. Start the game:
   - from Reloaded-II with **Launch Application**: Orpheus sees that Reloaded-II started it and plays its mods; or
   - any other way (desktop shortcut, RecompLauncher, Steam) after setting `reloaded = auto` under `[mods]` in Orpheus's settings file
     (`orpheus.ini`), or by starting `p3pc.exe --reloaded`.

### Linux and Steam Deck

Reloaded-II is a Windows program: it runs under Wine or Proton to manage your mods. Orpheus itself runs natively and reads the same setup.

1. Install Reloaded-II into a Wine prefix (`wine Setup.exe`, or Reloaded-II's Linux guide with Protontricks for a Proton prefix) and start it once.
2. Reloaded-II only adds programs whose name ends in `.exe`. In Orpheus's folder, make a link to the Linux program with that name:
   `ln -s p3pc p3pc.exe`. In Reloaded-II, press **+** and pick that `p3pc.exe` (it is on drive `Z:`, e.g. `<local path>`).
   Reloaded-II follows the link and records the real program.
3. Install and tick mods as on Windows (steps 4 and 5). GameBanana's 1-Click buttons work when your desktop sends `r2:` links to Reloaded-II
   in that prefix.
4. Start Orpheus natively with `./p3pc --reloaded`, or set `reloaded = auto` under `[mods]` in its settings file. `auto` looks in `$WINEPREFIX`,
   `~/.wine` and Steam's Proton prefixes. If Reloaded-II is somewhere else, give the prefix instead: `reloaded = /home/you/Games/reloaded-prefix`
   (or `--reloaded=/home/you/Games/reloaded-prefix`).

Do not start the Linux program from Reloaded-II's **Launch Application** button: Wine cannot run it. Start it yourself, from Steam or from
RecompLauncher.

### What works

| In a mod | In Orpheus |
|---|---|
| Whole game files (`BTL/`, `DATA/`, `BGM/`, ... in the mod's `P3F` folder): tables, scripts, messages, models, textures inside game files, music | Works |
| An Aemulus package used as a Reloaded-II mod as it is (`Package.xml` at the top) | Works for its whole game files |
| Files inside an archive (a folder named like `PTYPNL` next to the disc's `PTYPNL.BIN`), table patches (`.tbp`), `.flow`/`.msg` scripts | Left out: only Aemulus's Build merges those. Use the Aemulus version, or ask the author for built files |
| PCSX2 code patches (`.pnach`) | Left out: they need PCSX2 |
| PCSX2 texture packs (`texture_override` in a package) | Not with the mods folder; as the one texture pack folder (`--textures`, `[textures] pack`) they work |
| Reloaded-II code mods (a DLL), and frameworks such as Persona Essentials | Do not run: Orpheus runs no mod code |

When an enabled mod has parts that cannot work, Orpheus says so once in a message when it starts, and lists the details in its log
(`orpheus.log`), together with every file each mod replaces and which mod wins a file that several mods change.

If an enabled mod needs another mod that is not installed, Orpheus starts without Reloaded-II's mods and tells you which one is missing
(Reloaded-II would refuse to start that set as well).

### With RecompLauncher

RecompLauncher can install and start Orpheus while Reloaded-II manages the mods: set `reloaded = auto` once in Orpheus's settings and start the
game from RecompLauncher as usual. RecompLauncher's own mod button does not install Reloaded-II mods.

## For mod authors: one package for Aemulus and Reloaded-II

A Persona 3 FES mod can be one folder that works in Aemulus Package Manager (on PCSX2 or Orpheus) and as a Reloaded-II mod for Orpheus.
Copy the template [`templates/P3F-mod-for-Orpheus`](templates/P3F-mod-for-Orpheus/README.md) and follow its README:

```
yourname.p3f.yourmod/        the Reloaded-II mod folder (named after ModId)
  ModConfig.json             Reloaded-II's metadata (Create Mod in Reloaded-II writes it)
  Preview.png
  P3F/                       an ordinary Aemulus package
    Package.xml
    Preview.png
    BTL/BATTLE/SKILL.TBL     game files at their disc paths
    DATA/...
```

- Players of Aemulus add the `P3F` folder to Aemulus as a package; Reloaded-II users install the whole folder.
- In `ModConfig.json` put `p3pc.exe` and `p3pc` in `SupportedAppId`, leave the DLL fields empty and add no dependency on a code framework.
- Ship whole files. Orpheus reads the files of a mod as they are; it does not merge archives, apply `.tbp` table patches or compile `.flow`/`.msg`.
  If your mod edits files inside an archive, ship the built archive (`DATA/CAMP/PTYPNL.PAK`) rather than its member folders: Aemulus copies a
  whole archive as it is, so the package still works there.
- Turn on Reloaded-II's update support (GameBanana or GitHub) if you want players to get updates; Orpheus reads whatever version is installed.
- Do not include game files you did not make or change.

## If something goes wrong

`orpheus.log` (next to `orpheus.ini`) lists the mods folder, every file it replaces, and each mod file the game actually reads
(`mods: the game reads ...`). Attach it when you report a problem.

- Start once with `--safe-mode`: if the problem is gone, it comes from your mods.
- `p3pc --orpheus-mods plan --explain` shows what the mods combine to and why a set is refused.
- Attach `orpheus.log`, `launch-plan.txt` and `launch-plan-explain.txt` (all next to `orpheus.ini`) to a report.
