# File mods: the mods folder and Aemulus Package Manager

Player guide: [docs/MODS.md](../MODS.md). Code: `src/platform/files/mods_folder.c` (the layer, the command line, the Aemulus notice),
`src/platform/config/p4iso.c` (`p4iso_mods_launch`, `p4iso_mods_select`), `src/platform/files/sce_cdvd.c` (registration at `sceCdInit`),
`src/platform/files/reloaded.c` (Reloaded-II's mods as further layers, lane the Reloaded-II test). Test: `tools/p3/tests/mods_folder_test.c`
(`tools/p3/tests/mods_folder.sh`, also in `.github/actions/build/test.sh`).

## Contract

- **Opt-in outside the game.** A mods folder is selected only by the command line (PCSX2's arguments as Aemulus passes them, or
  `--mods FOLDER`), by `P4PC_MODS_DIR`, or by `folder` under `[mods]` in `orpheus.ini`. None of them: nothing is registered and the VFS is the
  one without this layer (proof below). There is no in-game switch.
- **Armed only by the gate.** Whatever selects the folder, the layers register only what the launch plan armed (`src/platform/mod/modgate.h`,
  [MODAPI.md](MODAPI.md) "The launch plan"): safe mode or a refused plan registers nothing, and a file that changes after the plan stops the game.
- **Read-only data layer.** The folder's files replace disc files of the same container-qualified path, or add files the game may ask for.
  No code is loaded, no executable is patched, nothing is written to the folder.
- **Order.** disc < mods layers (in registration order; a later layer wins) < the developer override directory (`P4PC_OVERRIDE_DIR`).
  The rules API ([MODAPI.md](MODAPI.md), lane the E0 work) sits above both: a file mod changes data the game reads, a rules provider changes a
  decision; a provider never addresses files and a file mod never registers a decision.
- **Case-insensitive.** The folder is indexed once before the mount into canonical keys (upper case, `/`-separated) with the host spelling of
  each; a key not in the index is never looked up on the host. Two host names that differ only in case (Linux) keep the first in byte order and
  are reported.
- **Saves.** File mods use the normal memory card and slots.
- **Logged, silent in game.** `orpheus.log` gets the folder, one line per file it replaces or adds (with the disc and mod sizes), and one
  line the first time the game reads each mod file (`p3pc: mods: the game reads BTL/BATTLE/SKILL.TBL from the mods folder`). Nothing is drawn.
- **Safety.** A folder that is, or holds, Orpheus's settings/saves folder or its program folder is refused with a message (Aemulus deletes
  everything in its output folder on Build). A folder inside the data folder is fine.

## The PS Vita

- **Selection.** `[mods] folder`, else `mods` beside `orpheus.ini`, in any case and one folder too deep (`p3gate_vita_folder`).
- **Check.** `src/platform/files/mods_check.c` reads the headers of AFS, ACX, PAC, PAK, BD, HD and SQ files against the game's buffers. It runs on
  every platform; a file that fails refuses the whole set. A BD cut short is not found: nothing in it states its size.
- **Identity.** Size and times from the folder listing, no hash and no look-up by name. A later start opens no unchanged file. The guard at each
  open compares the size only.
- **Unfinished starts** are not counted: closing the game early is normal there.
- **Loose voice pieces** (a mod copied without Build) give one message (`[mods] voices_notice`).

## The layout: what the PCSX2 HostFS patch reads

Aemulus builds for PCSX2's HostFS patch (TGE's loader, `94A82AAA_hostFS.pnach`, a MIPS module at `0x009ACC80`). Read from its code for
interoperability (no code taken): it hooks `H_Cdvd_SelectDirectory` (`0x00101520`) and the ROFS/ADXF open functions (`0x00556048`,
`0x005566d0`, `0x00556790`, `0x00556be8`, `0x00557050`), and `sceSifLoadModule` (`0x0050c2c0`). A file `DEV:NAME` is redirected to
`host:<dir of DEV><selected directory>/<NAME>` where the device folders are:

| PS2 device | container | host folder | Orpheus key |
|---|---|---|---|
| `VOL:` | DATA.CVM | `DATA/` + the directory chosen by `H_Cdvd_SelectDirectory` | `DATA/<dir>/<NAME>` |
| `BTL:` | BTL.CVM | `BTL/` + its directory | `BTL/<dir>/<NAME>` |
| `BGM:` | BGM.CVM | `BGM/` | `BGM/<NAME>` |
| `ENV:` | (P4) | `ENV/` | `ENV/<NAME>` |
| `CDV:` | the disc root | `./` | `<NAME>` (the CVM files themselves are excluded) |

One directory list is special-cased (the sound list at `0x00638320` maps to `/SOUND`, i.e. `DATA/SOUND/`). IRX modules loaded with
`sceSifLoadModule` are taken from the host when present (Orpheus has native drivers and ignores them; the report names them).
That is exactly the container-qualified key Orpheus's VFS already uses (`vfs.c`, `adxf_partition.c` `p4pc_adxf_resolve_name`), so the
layer needs no path translation. HostFS has no size limit of its own; a replaced file larger than the original meets the game's own buffers, as
on PCSX2.

## What Aemulus does for P3F (stock 6.6.0, `TekkaGB/AemulusModManager`)

- **Unpack Base Files**: 7-Zip extracts `BTL.CVM` and `DATA.CVM` from the ISO into `Original\Persona 3 FES\` (only `.BIN .PAK .PAC .TBL .SPR
  .BF .BMD .PM1 .FPC`) and unpacks the archives: the base for merging.
- **Build** (`binMerge.Restart`): empties the output folder except a top-level `SND` folder and top-level `.elf`/`.iso` files, deletes its
  `*_aem.pnach` from the cheats folders; then `FlowMerger`/`BmdMerger`/`PM1Merger` (`.flow`/`.msg` sources compiled with AtlusScriptLibrary),
  `AwbMerger`, `binMerge.Unpack` (copies package files, unpacking `.BIN/.PAK/.PAC/.SPD/.SPR` that packages change in part), `BinaryPatcher`
  (`binarypatches`), `SpdPatcher` (`spdpatches`), `binMerge.Merge` (repacks), `tblPatch` (`tblpatches`: P3F tables), cheats (`cheats/`,
  `cheats_ws/` -> `<cheats>\<name>_aem.pnach`), textures (`texture_override/` -> PCSX2's replacements folder), and finally `Merger.UpperAll`:
  every name in the output is upper-cased. The output is the HostFS layout above.
- **Launch** (`MainWindow.LaunchCommand`): runs the "PCSX2.exe" path with `-nogui -elf "<ELF path>" -fastboot -- "<ISO path>"`, or, when that
  file is named `pcsx2.exe`, the PCSX2 1.6 form `--nogui --elf="<ELF path>"` (no ISO). It needs both paths to exist. The path itself must
  be a file whose name contains `pcsx2` (`ConfigWindowP3F.SetupPCSX2Shortcut` logs `[ERROR] Invalid EXE.` for any other name and keeps the
  old setting), which is why a Windows package ships `pcsx2-orpheus.exe` beside `p3pc.exe` (docs/MODS.md step 4):
  `src/platform/win32/pcsx2_orpheus.c` starts the sibling `p3pc.exe` with exactly those arguments, in the same folder and environment, and
  exits with its exit code (cmake/p3/900-link.cmake builds it as a dependency of `p3pc`; `tools/p3/win/package.sh` and
  `tools/p3/release/package.sh` copy it into the package).

## What Aemulus passes, and what Orpheus does with it

`p4mods_parse_args` recognises a launch whose first argument is a PCSX2 option (`-nogui`, `--nogui`, `-elf`, `--elf=`, `--`, `-fastboot` ...)
or `--mods`. For a PCSX2 launch the mods folder is the folder of the `-elf` file (Aemulus's output folder: the ELF must be in it), the disc is the
argument after `--` (or the positional one) when it is a P3F image (this run only; `orpheus.ini` keeps its own), and the other PCSX2 options are
ignored. The run is then an ordinary player launch (log, disc, saves) with that mods folder. On Windows the arguments are read from
`GetCommandLineW` as UTF-8, so folder names outside the ANSI code page work. The in-game restart keeps the command line, so the mods stay.
Any other launch (no arguments, an ELF path, `--help`, `--import-save`) is unchanged.

**The Aemulus notice.** At an Aemulus launch Orpheus looks for Aemulus's `Config\Config.xml` in the current folder (a process started by
Aemulus inherits Aemulus's), then in the folder of the parent process (Windows), reads `<p3fConfig><loadout>`, then
`Config\Persona 3 FES\<loadout>.xml`, and checks each enabled package under `Packages\Persona 3 FES\` for `cheats/`, `cheats_ws/`, a
top-level `.pnach` (PCSX2 code patches) and `texture_override/` (PCSX2 texture replacement). The list goes to the log and, for a player, into
one message box; `[mods] notice` remembers the list, so the box comes back only when the list changes.

## Proof (the Aemulus test, 12/13)

Stock Aemulus 6.6.0 (release `AemulusPackageManagerv6.6.0.7z`, sha256 `219a368e…`) was driven headless by a local console harness that
calls its own P3F Unpack/Build code in the order of `MainWindow` (test-only, never shipped, not in this repository). Orpheus win64 ran hidden
(`<local>/lrun.sh`). Evidence: `<evidence>/`.

- **Mods off is the control.** The feature build with no mods folder and the control build of the base commit (`d0a3ddbb3`, same flags) gave
  pixel-identical screenshots on both routes (the COMMAND menu of fixture `gf-p3v-15538-Save7-11-1`: 7 shots; New Game to the first battle and
  the 4/18 lounge: 7 shots) and the same 77 route steps at the same flips (`tools/p3/routes/compare.py`: largest difference 0).
- **Aemulus Launch.** Started with exactly Aemulus's arguments (`-nogui -elf <output>\SLUS_216.21.ELF -fastboot -- <iso>`), Orpheus used the
  output folder and the screenshots equal those of the `P4PC_MODS_DIR` run.
- **After the rebase onto gate 612 (66e0dca).** The rebased build gave the same screenshots as before: mods off equal to the control,
  the Aemulus launch with New Moon equal to the earlier New Moon run.
- **Linux x86-64.** The `-DP3_LINUX64=ON` build in the p4pc-ci container (llvmpipe) on the same fixture: New Moon indexed 122 files (the ELF
  copied into the folder left out), the game read the same 8 files, and the screenshots differ from mods off exactly in the SP column and the
  next-skill box, as on Windows (`<evidence>/linux/`).

Compatibility (GameBanana Persona 3 FES mods, local test only). "Read" = mod files the game opened on two short routes (the COMMAND menu of
a PLv 51 fixture; New Game to the first battle); no load error in any run.

| Mod (GameBanana id) | Kind | Output files | Read on the routes | Visible check | Verdict |
|---|---|---|---|---|---|
| New Moon Balance Patch (50307) | tables, text, skill animations, models | 122 | SKILL, UNIT, MSG, PERSONA, EFFECT, AICALC .TBL; DATMSG.PAK; OP_TITLE.BIN | Skill SP costs (Diarahan 20 -> 15 ...), Clotho's next skill (Lv40 Wind Boost -> Lv39 Makarakarn) | works |
| Elemental Icons for Skills (293853) | table patch (`tblpatches` -> MSG.TBL) | 1 | MSG.TBL | element icons beside skill names | works |
| Colorful Partypanel (339818) | UI (camp/battle panel) | 4 | PTYPNL.PAK, BP_ALL.BIN | battle HUD panel colours | works |
| Mod Menu (50311) | field script/pack | 3 | FIELD.BF, F008_003.PAC/.FPC | not checked | loads |
| Shop Everywhere at Night (50314) | field script | 3 | F008_001.PAC | not checked (night) | loads |
| Quick Travel+ (398163) | field scripts, sprites + 6 `.pnach` + `texture_override` | 5 | FIELD.BF, I_MES_WIN01.SPR | not checked | needs .pnach (code) |
| Direct Commands (426860) | battle panel + `.pnach` | 4 | BP_ALL.BIN | wheel unchanged | needs .pnach (code) |
| Social Link Cheat Sheet (50310) | event text (PM1/BMD) | 158 | none (S.Link events not on the routes) | not checked | not reached |
| Xbox Button Prompts (391534) | UI sprites + `texture_override` | 2 | none (facility screens not on the routes) | not checked | not reached; textures PCSX2-only |
| Costume Select, Aigis Maid (316208) | battle models | 7 | none (Aigis not in the party) | not checked | not reached |

Not tested: the Community Enhancement Pack (the 456 MB download did not finish in the time box), P3P Cut-ins (GameBanana answered 408).

## Reloaded-II

Code: `src/platform/files/reloaded.{c,h}` (reading Reloaded-II's setup), `src/platform/files/mods_folder.c` (the layers), selection in
`src/platform/config/p4iso.c` (`p4iso_mods_select`). Tests: `tools/p3/tests/reloaded_test.c` (run by `tools/p3/tests/mods_folder.sh`).
Player guide: [docs/MODS.md](../MODS.md#reloaded-ii).

Reloaded-II (GPL-3) is used as a mod manager only. Orpheus reads its on-disk format for interoperability; no Reloaded-II code is in Orpheus, nothing is
injected and no mod code runs. Orpheus never writes Reloaded-II's files.

### Selection (one opt-in story with the Aemulus folder)

| Source | Effect |
|---|---|
| `--reloaded[=WHERE]` (command line) | this run: Reloaded-II's mods only (no Aemulus folder) |
| started by Reloaded-II's launcher (Windows: the parent process is `Reloaded-II.exe`) | this run: Reloaded-II's mods, from `[mods] reloaded` or `auto` |
| PCSX2 arguments / `--mods` (an Aemulus launch) | this run: that folder only |
| `[mods] reloaded` / `P4PC_RELOADED` (and `[mods] folder`) | a plain launch: both may be set; the folder is the lower layer, Reloaded-II's mods above it |
| none of them | nothing is read, nothing is registered: the VFS is exactly the one without mods |

`WHERE`: `auto`, a `ReloadedII.json`, Reloaded-II's settings folder, its program folder (holding `Reloaded-II.exe`, `Apps/`, `Mods/`) or a Wine prefix.
`auto`: Windows `%APPDATA%\Reloaded-Mod-Loader-II\ReloadedII.json`; elsewhere `$WINEPREFIX`, `~/.wine`, then every Proton prefix
(`compatdata/<id>/pfx`) of `~/.steam/steam`, `~/.local/share/Steam` and the Flatpak Steam, each at
`drive_c/users/<user>/{AppData/Roaming,Application Data}/Reloaded-Mod-Loader-II/ReloadedII.json` (users in byte order, first found).

### Reloaded-II's files (1.31.0)

| File | Fields read | Meaning |
|---|---|---|
| `%APPDATA%\Reloaded-Mod-Loader-II\ReloadedII.json` | `ApplicationConfigDirectory`, `ModConfigDirectory`, `LauncherPath` | Apps and Mods folders; portable mode = `portable.txt` beside `LauncherPath`: `<launcher>\Apps`, `<launcher>\Mods` |
| `Apps\<AppId>\AppConfig.json` (depth 1-2) | `AppId`, `AppLocation` (absolute, or relative to the file's folder), `EnabledMods` | the application; its enabled mod ids in the order of the launcher's list (top first) |
| `Mods\...\<mod>\ModConfig.json` (depth >= 2, not below a folder that has one) | `ModId`, `ModName`, `ModVersion`, `ModDll`, `ModNativeDll32/64`, `ModR2RManagedDll32/64`, `ModDependencies`, `SupportedAppId`, `IsUniversalMod` | one mod |

Not read: `SortedMods` (includes disabled mods), `OptionalDependencies` (Reloaded-II's loader ignores them for order too), `PluginData`
(GameBanana / GitHub / NuGet update metadata), `User\Mods\<id>\` (code mods' own settings), Reloaded-II's NuGet feeds. The JSON is strict (as
System.Text.Json writes it: case-sensitive names, `\u` escapes and surrogate pairs decoded, a BOM allowed, at most 1 MiB per file).

Paths inside these files are Windows paths. On Linux `<local path>` becomes `<prefix>/dosdevices/x:/a/b` (Wine's drive links; without them `C:` =
`<prefix>/drive_c`, `Z:` = `/`), each component matched without regard to case when the exact one is missing. The prefix is the one named, found by
`auto`, or the part before `/drive_c/` of the settings file's path.

### The application

1. the `AppConfig.json` whose `AppLocation` is this program (resolved, case-insensitive on Windows);
2. else the `AppId` named by `[mods] reloaded_app` / `P4PC_RELOADED_APP` (case-insensitive);
3. else the one application with the id `p3pc.exe` or `p3pc` (Reloaded-II's id for a program it adds is its lower-case file name).

Two candidates and no rule above: refused with a message. On Linux Reloaded-II's Add Application dialog only returns `*.exe` names; a link
`p3pc.exe -> p3pc` beside the program is followed by Reloaded-II (`AppLocation` = the real program, `AppId` = `p3pc`).

### Load order and the layers

- The enabled ids in `EnabledMods` order; an id with no installed mod is skipped (as the launcher does). Ids match without regard to case.
- Each enabled mod's `ModDependencies` are added, transitively, even when not enabled (Reloaded-II's loader does the same). A required id that
  is not installed refuses the **whole** set (`P4RL_REFUSED`): Reloaded-II's loader aborts such a set, and a partial set is not what the player chose.
- Sorted exactly like Reloaded-II's `ModConfig.SortMods`: a depth-first walk over the list, each mod after the mods it requires (in their listed
  order), a cycle cut where it closes.
- One read-only VFS layer per mod with game files, in that order: **later wins**, matching Reloaded-II ("the mod lower in the grid takes priority").
  Provider id `reloaded:<ModId>` (`vfs_origin`). At most 62 mods in the set (the VFS has 64 mod layers; one is kept for the Aemulus folder); more refuses
  the set. All layers are indexed before any is registered; a failure registers none of them.
- A mod's game files: `<mod>/P3F/` (any case), an Aemulus package (`Package.xml` + `BTL/`, `DATA/`, `BGM/`, ... at the disc's paths). Without
  `P3F/`, a mod whose top holds `Package.xml` is read as an Aemulus package itself, its top-level files left out. Neither: no game files.
- Inside a package the files Aemulus's Build never copies into its output are left out, so one package gives the same game files both ways:
  `.xml .png .jpg .7z .zip .rar .bat .txt .json .exe .dll .back`, `preview.*`, and the inputs Aemulus or PCSX2 apply themselves (`.pnach`,
  `.tbp`, `.tblpatch`, `.flow`, `.msg`, `.bp`, `mods.aem`, the folders `cheats`, `cheats_ws`, `texture_override`, `tblpatches`, `spdpatches`,
  `binarypatches`).

### What the player is told

- In the log (`p3pc: reloaded:` and `p3pc: mods:` lines): the settings file, prefix, application, every mod in load order with version, game-file
  folder, code (DLL) that does not run, Aemulus-only parts left out, `SupportedAppId` not naming the application; after the mount every file each
  layer replaces or adds, `<file> is in more than one mod: <winner> wins over <losers>`, and folders that edit the members of a disc archive
  (`DATA/CAMP/PTYPNL/` beside `DATA/CAMP/PTYPNL.BIN`: only Aemulus's Build merges those; read loose, the game never asks for them).
- On screen, once per different text (`[mods] reloaded_notice`): a refused set (why), code mods, Aemulus-only parts; and, when Reloaded-II
  injected its loader (the application lacks "Don't Inject Loader"), how to turn it off.

### Not done (owner decisions / later)

- Archive member merging, `.tbp` table patches, `.flow`/`.msg` compilation, BMD/BF merging (Persona Essentials / FileEmulationFramework's model):
  a checked-mode feature of the mod API, not this legacy layer (<work>/modapirev1/REVIEW.md, "content is more than a directory").
- Freezing a generation: the layers are read in place; Reloaded-II changing a mod while the game runs changes what later reads return (as with the
  Aemulus folder). The log is the run's record.
- Writing Reloaded-II's files (adding Orpheus as an application, `DontInject`): never; the player does it in Reloaded-II.

## Not promised

- PCSX2 code patches, PCSX2 texture replacement, IRX modules, Aemulus's `prebuild.bat` effects outside the output folder.
- A changed file the game reads through raw sector reads by LSN (`vfs_disc_read_sectors`): those see the disc (the game's ordinary files
  go through names; none of the mods above needed this).
- Mods that move files between containers or rely on HostFS's `CDV:` root for something other than the files above.
