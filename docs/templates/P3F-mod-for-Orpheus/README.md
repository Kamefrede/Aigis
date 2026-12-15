# P3F mod for Orpheus: a folder template

One folder that works three ways: as a **Reloaded-II** mod for Orpheus, as an **Aemulus Package Manager** package (its `P3F` folder, on
PCSX2 or Orpheus), and as a plain mods folder for Orpheus (`p3pc --mods P3F`). Copy this whole folder, rename it, then:

```
yourname.p3f.yourmod/        the Reloaded-II mod folder (rename it to your ModId)
  ModConfig.json             Reloaded-II's metadata: set ModId, ModName, ModAuthor, ModVersion, ModDescription
  Preview.png                (optional) a picture for Reloaded-II, and P3F/Preview.png for Aemulus
  P3F/                       the Aemulus package
    Package.xml              Aemulus's metadata: set name, id (the same as ModId), author, version, link, description
    BTL/BATTLE/SKILL.TBL     your game files, at their disc paths
    DATA/...
```

1. Put the game files you changed under `P3F/`, at the same paths as on the disc (`P3F/BTL/BATTLE/SKILL.TBL`). Delete
   `P3F/BTL/BATTLE/PUT-GAME-FILES-HERE.txt`. [Your first mod](../../FIRST-MOD.md) shows how to make such a file.
2. Edit `ModConfig.json` and `P3F/Package.xml`. Keep `SupportedAppId` (`p3pc.exe`, `p3pc`), keep the DLL fields empty and add no dependency
   on a code framework: Orpheus runs no mod code.
3. Check it: `orpheus-mods check P3F` (or `p3pc --orpheus-mods check --mods P3F`). Every file must say it replaces a game file; a
   **WARN** names each file the game would not read, with the reason.
4. Try it: `p3pc --mods P3F`, or install the whole folder into Reloaded-II's `Mods` folder and tick it. For Aemulus Package Manager, put the
   `P3F` folder in its `Packages\Persona 3 FES\` and build and launch as usual; its **PCSX2.exe Path** must be
   `pcsx2-orpheus.exe`, the launcher beside Orpheus's `p3pc.exe` (see [MODS.md](../../MODS.md#one-time-setup) — Aemulus refuses
   `p3pc.exe` itself with `[ERROR] Invalid EXE.`, and a file named exactly `pcsx2.exe` loses the disc image).

Rules (from [MODS.md](../../MODS.md) "For mod authors"):

- **Whole files only.** Orpheus reads the files of a mod as they are: it does not merge archive members (a folder named like
  `DATA/CAMP/PTYPNL/` next to the disc's `PTYPNL.PAK`), apply `.tbp` table patches or compile `.flow`/`.msg`. Ship the built archive
  (Aemulus's Build output) instead; Aemulus copies a whole file as it is, so the package still works there.
- **No `.pnach` code patches.** Orpheus cannot apply PCSX2 cheats; if part of your mod needs one, say which part is missing on Orpheus.
- **Only files you made or changed.** The game files are Atlus's: do not include files you did not change.
- Turn on Reloaded-II's update support (GameBanana or GitHub) if you want players to get updates.

Line for your mod's page:

> Works on Orpheus (the PC port of Persona 3 FES) via Aemulus or Reloaded-II: see https://github.com/Raikaru/Orpheus/blob/main/docs/MODS.md
