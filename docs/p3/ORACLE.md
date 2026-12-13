# The retail oracle: comparing Orpheus with the retail game at checkpoints

Every other proof in this repository compares port builds with each other (Linux against win32, fix on against off). A bug that every build shares (the calendar task of
[bug-classes.md](bug-classes.md) class 20, `func_00180c40` returning garbage where retail returns the everyday-script task) is invisible to that. The oracle runs **the retail game**
(Izanagi's `p4hook`: the PCSX2 core with hooks, software GS, no window, no audio device) and compares what it does with what the port does, at three levels that need no RNG match:

| level | what is compared | tool |
| --- | --- | --- |
| debug TTY | the sequence of the game's own `printf` lines (`procedure start <f006_002_init>`, `!!!!!!!asa seq`, `## NO EVENT ##`, `Scene data load...`, the `+-task [n]` trees ...), order exact, and **the time between them** | `ttycmp.py` (retail side: `pfdecode.py`; port side: `P4PC_TTY_FLIP=1`) |
| game state at a checkpoint | `gGlobalWork` (every member of `DatGlobal`), `gPcs[0..10]`, `gMtScene`, the item counts, the `RpRandom` generator, the kwln task names, field by field with named paths and `FLG_` flag names | `state_diff.py` (field table: `gen_fields.py` from the decomp headers) |
| a stretch of the calendar | the two above at every evening of a day loop, driven by a retail walk and the matching Orpheus route | `dayloop.py` |

Everything private stays out of the repository: the ISO, the BIOS, the retail savestates (8-10 MB each), the RAM dumps (31 MiB each), the memory-card fixtures. Run outputs that a report
cites go to `<evidence>/<run>/`.

## Setup (the local machine: nothing to do)

Retail runs are **local and hidden**: one at a time across all users (the PC is the maintainer's PC), headless (`--software-gs`, `CREATE_NO_WINDOW`, `SDL_AUDIODRIVER=dummy`, below-normal priority),
exactly as `runhook.py` starts them; stop at once when the maintainer takes the PC. Orpheus runs go to the remote hosts (`rrun.sh`; a TTY or state comparison needs no pictures).

Paths come from `oracle_cfg.py`: the environment variable `ORACLE_<NAME>`, else the JSON file `ORACLE_CONFIG` (default `tools/p3/oracle/oracle.json`, untracked), else the default (the local machine's layout).

| name | default | what |
| --- | --- | --- |
| `hook` | `<hook>/bin/p4hook.exe` | Izanagi's p4hook (read-only; copy the binary before they rebuild it if you need a fixed one) |
| `work` | `<work>/batch` | working directory: `bios/`, `states/`, `out/`, `dumps/`, `loops/` (private) |
| `bios` | `<work>/bios/scph10000.bin` | the PS2 BIOS |
| `iso` | `<disc>/Shin Megami Tensei - Persona 3 FES (USA).iso` | the disc |
| `decomp` | `<repo>/decomp` | a decomp checkout (`git submodule update --init decomp`; any checkout works, e.g. `--reference` another worktree's) for `gen_fields.py` |
| `saves` | `<saves>` | the memory-card fixtures (`dorm-4-21-evening.save.tar` ...) |
| `zstd` | `zstd` | PCSX2 savestates are zip files with zstd members |

Needs Python 3.8+ (stdlib only), the `zstd` command, clang (only for `gen_fields.py`). `python tools/p3/oracle/selftest.py` checks what needs no game data (the field table, `gen_fields.py --check`,
the TTY comparer, the printf decoder, the tape writer, the differ on synthetic images).

## The tools (`tools/p3/oracle/`)

| file | what |
| --- | --- |
| `runhook.py OUT [--card TAR\|DIR] -- p4hook args` | one retail run: adds `--bios`, `--out`, the ISO; stages the memory card (a `.tar` fixture or a folder, plus the PCSX2 folder-card superblock, which is generated in code) into `OUT.card`; private data directory `OUT.data`; the command line in `OUT.cmd`; log `OUT.stderr.txt`. Relative paths in the p4hook arguments are relative to the current directory |
| `p2s.py STATE\|DUMP ...` | the EE RAM of a `.p2s` savestate or an Orpheus `P4PC_DUMP_RAM` dump, and a summary line: game-frame counter, calendar day / time, scene, task count, the hero's position |
| `pfdecode.py TRACE.jsonl STATE [--out F]` | decodes a p4hook `--call-trace 005225a8:FILE --call-mem a1:48` (every call of the game's `printf`) into the lines the port prints; format strings come out of the savestate; `%s` arguments out of the memory words of the trace or the static image |
| `ttycmp.py RETAIL.txt PORT.out... [--structural] [--timing] [--from= --to= --after=]` | aligns the two sequences (difflib on normalised text: numbers and addresses are `N`), prints the differing blocks and the vocabulary only one side has; `--timing`: see below |
| `state_diff.py A B [--names=a,b]` | the game-state differ; exit status 1 when a region differs |
| `gen_fields.py [--check]` | generates `fields.json` (below) |
| `scenelist.py STATE` | the loaded scene's type-13 / 21 hit boxes and the hero's position, out of RAM (what a retail walk has to reach: the sign-in sheet `3405`, a door ...) |
| `dayloop.py retail\|route\|compare` | the day-loop driver (below) |
| `ws_pnach.py`, `shotcmp.py` | the widescreen reference (docs/p3/WIDESCREEN.md): `ws_pnach.py OUTDIR` fetches the community PCSX2 widescreen patch for SLUS-21621 (never stored in the repository) and writes the folder `runhook.py --patches OUTDIR` takes (203 patches active in the log; the patch must be on from boot: a savestate of an unpatched run keeps its 4:3 camera); `shotcmp.py REF ORPHEUS OUT` compares a PCSX2 frame (p4hook `--gs-at` / `--timeline`: 640x480, the 640 columns stretched over the 16:9 frame) with an Orpheus 853x448 picture |
| `walks/`, `routes/` | an earlier batch's retail walk files (waits on calendar words, `--walk-save`) and the matching Orpheus input scripts |
| `rngstate.py`, `btl_state.py`, `btlretail.py`, `btlroute.py`, `btlcmp.py`, `rngcmp.py`, `rngpass1.py`, `hostsym.py`, `routes/fight-4-22-e*.route` | the RNG-aligned battle comparison: retail fights under p4hook, the port's `rngload` / `rngarm` / `rng rolls` steps, unit states and rolls compared turn by turn: see "RNG-aligned battle comparison" at the end |

### A retail run, by hand

```sh
cd $ORACLE_WORK        # the relative paths below
# 1. boot, LOAD GAME from a fixture's card, savestate at the lounge with control (blind presses: retail is deterministic; the title is ready at frame ~2300, the load at ~5500)
python tools/p3/oracle/runhook.py out/lounge421 --card $SAVES/dorm-4-21-evening.save.tar -- --software-gs --no-golden --frames 6700 \
  --script "start@1850:6,start@2500:6,cross@3100:6,cross@3700:6,cross@4100:6,cross@4500:6,cross@4900:6" --script-hold 6 --save-at 6400:states/lounge421.p2s
# 2. from the state: presses, the debug TTY, a savestate when a walk ends
python tools/p3/oracle/runhook.py out/Y --card $SAVES/dorm-4-21-evening.save.tar -- --software-gs --no-golden --state states/lounge421.p2s \
  --script "up@30:20,right@70:12,cross@130:6" --script-hold 3 --walk tools/p3/oracle/walks/wait_morning.walk --walk-save states/cpb.p2s \
  --call-trace 005225a8:out/Y.printf.jsonl --call-mem a1:48
python tools/p3/oracle/pfdecode.py out/Y.printf.jsonl states/lounge421.p2s --out out/Y.txt
# 3. the port, same route, from a fixture; state at the checkpoint by P4PC_DUMP_RAM (the `dump TAG` step of an input script, or P4PC_DUMP_RAM_AT=flips)
P4PC_TTY_FLIP=1 P4PC_INPUT_SCRIPT=tools/p3/oracle/routes/sleep-421-long.route P4PC_DUMP_RAM=dump P4PC_DUMP_RAM_AT=800,1300 \
  <remote>/rrun.sh -t 150 -n myrun --save-in $SAVES/dorm-4-21-evening.save.tar
python tools/p3/oracle/ttycmp.py out/Y.txt $SHOTS/remote-myrun.out --structural --timing
python tools/p3/oracle/state_diff.py states/cpb.p2s $SHOTS/remote-myrun.dump_1300.bin --names=retail,port
```

What p4hook's walk engine can and cannot do on P3: `wait`, `press`, `waitstate16:ADDR==V` on absolute guest addresses (the calendar days u16 `0x0083679c`, time u8 `0x0083679e`, `gMtSceneData` major / minor `0x0095afc0` / `0x0095afc4`) and `exit` +
`--walk-save` work; the P4 ones (`waittask`, `skipmsg`, `battle:` ...) read P4 addresses. **Use `--script` for presses and the walk file for waiting and saving**: the walk engine's own `press:` came out
about 10 frames longer than `--script`'s on a d-pad walk (the same `down 20, right 6` ended on the sign-in sheet with `--script` and 20 units beside it with `press:`), and `--script` has at most 64 entries
(`cross@510:6/90*129` is one). A `--poke ADDR=VALUE@FRAME` writes a guest word once at that frame (the hero's matrix: `p2s.heropos`).

Units: **a retail frame (`f` in the TTY) is a vsync (60 Hz); the game runs at 30 frames per second, and one Orpheus flip is one game frame without `P4PC_TURBO` and two with `P4PC_TURBO=2`** (which `rrun.sh`
sets by default on the no-picture hosts: use `-e P4PC_TURBO=1` for a timing comparison). `hold up 10` (flips) is `up@..:20` (vsyncs).

## `P4PC_TTY_FLIP=1`: the port's TTY with the flip number

Dev option, default off. With it every line the game prints through `printf` (`func_005225a8` on i386, `p4pf_printf` on x64) or `scePrintf` starts with `[f<flip>] `, the number of the frame flip
it was printed in (`p4pc_flip_count`); a line that several `printf` calls build gets one stamp. Off, the code path is the formatter writing to stdout and a flush, as before. On, the same formatter
writes into a buffer that is written out with the stamps; the input-script ring (`wait log=TEXT`) gets the unstamped text.

**Proven neutral** (`<evidence>/tty-flip-neutral.txt`): Linux i386 build, `sleep-421-long.route` from `dorm-4-21-evening` on <shared-host>, RAM dumps at flips 800 and 1300: three runs (option off, off,
on). The output of the two off runs is identical; the on run's output is identical to it after the `[fN] ` stamps are removed (2481 lines each, 2196 stamped); the game-state differ finds 39 of 39 regions equal in every pair (the
raw RAM differs in 3,600 bytes between *any* two runs, host heap pointers: the off/off control pair differs as much as the off/on pair).

### `ttycmp.py --timing`

Retail's frame numbers are vsyncs from its own start, the port's are flips from process start, so only **differences** mean anything. `--timing` aligns the two sequences by event, takes the aligned lines that
carry a stamp on both sides, and reports the scale (retail frames per port flip over the stretch and the median over event pairs), every gap where retail took more than the scaled port delta (default 30 frames:
`--timing-min`), and the net drift. Retail's gaps include what the port does not have: disc and IOP latency of every scene load (the CDVD read of the field pack), so a gap after `Scene data load...` is expected
and a gap between two script steps of one scene is not.

## The field table (`gen_fields.py`)

`state_diff.py` used to carry the offsets of `DatGlobal`'s members, the unit and pc fields and the RNG words by hand. Now `fields.json` is generated from the decomp: one translation unit that includes the headers of the
compared structs (`Main/g_data.h`, `Kernel/Kwln/kwlnTask.h`, `Scene/mt_scene.h`, `Kosaka/Field/k_unit.h`, `Graphics/Model/mdlManager.h`) is compiled with clang for `mipsel-unknown-linux-gnu` (the EE's type widths,
alignments and 4-byte pointers) with `-Xclang -fdump-record-layouts`; the decomp's own `typedef char X[offsetof(..) == N ? 1 : -1]` checks are compiled too, so a layout that is dumped is a layout the decomp asserted.
The records (every member with offset, size, element type, count), the symbol addresses (`config/symbols_recovered.txt`, `symbol_addrs.txt`, `static T name; // 007ce07c` declarations in `src/`) and the flag names
(`#define FLG_*` of `g_flags.h`) come out of that. `state_diff.py` walks the records: a difference is reported as a path (`gGlobalWork.heroStatus.socialLink.progress[3]`, `gPcs[2].equipments[1].unk_10`, flags as
`bit 3125 (0xc35) FLG_HERO_HANDS_IN_POCKET`), pointer-typed members are skipped (guest heap addresses), `IGNORE` lists the rest with the reason.

* **A rename follows**: change the header, run `python tools/p3/oracle/gen_fields.py` (needs a decomp checkout and clang), commit `fields.json`. `gen_fields.py --check` says whether the committed file is stale
  (it is part of `selftest.py`); a symbol the decomp no longer has (renamed, or still a placeholder such as `iGpffffba88`, the RpRandom offset slot) falls back to the address recorded in the script and is
  listed under `unresolved`, which `state_diff.py` prints, so a rename is visible instead of silently reading the wrong word.
* Bumps: the file records the decomp commit it was made from (gate 612, `597943504`; the bump from gate 601 to 612 renamed **59 members of 20 records** at unchanged offsets and sizes (`Battle` 11, `BtlAction` 6, `MdlCueOwner` 8, `Model` 4, `BtlTargetResult` 3, `BtlUnit` 3, `BtlVoicePlayback` 3, `DatSocialLinkBlock` 3, `FldUnit` 3, ...: `Battle.preloadTarget` / `preloadCharId` / `preloadSlots` / `soundBank` / `formResult` -> `analyzeTargetUnitId` / `analyzeTargetCharId` / `supportRecordSlots` / `supportMessageSlotIndex` / `aliveEnemyCountAtPlacement`, `BtlAction.rageTurnsLeft` -> `rageActionsLeft`, `FldUnit.heldItemAmount` -> `heldItemFlags`, `DatGlobal.personaSlotBits` -> `knownAffinityBits`, `Model.trackAnim` -> `uvAnim`, `MdlCueOwner.ramp*` -> `se*`, ...), moved `BtlAction`'s result words (offsets 200..223) into a new record `BtlActionResolution` (the oracle expands it; offsets unchanged), widened `DatPc.altEquipments` from 4 to 20 elements (`unused1d0[320]` is its tail: **`state_diff.py`'s `gPcs[0].unused1d0` expectation is an exact-address rule of `EXPECTED_ADDR` now**, the three name ranges at `0x00833bb0` / `bd0` / `bf0`, because a generalised `gPcs[*].altEquipments` would hide every party member's equipment differences; `selftest.py` `test_state_diff_expected` pins it) and renamed 16 `FLG_*` names; `fielddiff.py`, `fielddiff.out` in `<evidence>/`; the bump from gate 584 to 601 renamed 5 members (`BtlOrder.actions2` -> `queuedActions`, ...); the bump from gate 569 to 584 (`e6dde2540`) renamed **86 members of 29 records** (`BtlAction` 13, `DatSocialLinkBlock` 9, `Battle` 8, `BtlUnit` 8, `KwlnTask` 6, `FldUnit` 5, ...: 49 of them `unk_XX` / `reserved` placeholders that became `pad_XXXX` or `unusedXXXX`, 37 real names: `Battle.preloadFlags` / `preloadResult` -> `soundRecordFlags` / `soundRecordState`, `FldUnit.unk_17c` -> `markerTask`, `DatSocialLinkBlock.extraCounters` -> `eventCounters`, `MtScene.unk_14` -> `fieldVariant`, `DatPc.unk_1d0` -> `unused1d0`, ...) and re-typed one (`BtlTarget.procedureTask` `void *` -> `struct KwlnTask *`); no offset, size or record changed (`fielddiff.py`, `fielddiff.out` in `<evidence>/`); `state_diff.py`'s one hard-coded path `gPcs[0].unk_1d0` is `gPcs[0].unused1d0` now (the names come from the file, a rename follows by regenerating it); the bump from gate 562 to 569 renamed 9 members the same way; the bump from gate 558 to 562 changed the commit line, the checkout's path and renamed two members the records carry (`FldUnit` `unk_184` -> `aiLevel`, `MtScene` `cmrCdvd` -> `envCmrRequest`; no offset or type changed: `fielddiff.py`, `fielddiff.out` in the evidence directory); the bump from gate 545 to 550 renamed 6 fields (the old and new names are in the `UPSTREAM.md` row of 2026-12-08; `btl_state.py` names `DatUnit`'s `buffTurns`), the bump from gate 550 to 554 renamed 11 members of `DatEquipment`, `DatGlobal`, `DatHeroStatus`, `DatPc`, `DatPersonaWork` and `DatSocialLinkBlock` and the type `DatCalendarSlot` -> `DatRequestSlot` (`state_diff.py`'s `EXPECTED` keys `gPcs[*].equipments[*].unk_0e` / `unk_10` are `defense` / `evasion` now), added 100 `FLG_*` names and the path of the checkout inside the anonymous-struct type names (`--check` compares those too: it is current only in the checkout it was generated in); the bump from gate 554 to 556 changed only the commit line and the checkout's path in the anonymous-struct names (gates 555 / 556 rename functions and fields of types the records do not carry: `fields.json`'s 77 records have the same members, offsets and types, `fielddiff.py` in the evidence directory); the bump from gate 556 to 558 changed the commit line, the checkout's path and added 14 `FLG_*` names (`FLG_COMU_INVITED_BASE`, `FLG_CLND_SKIP_*`, `FLG_COMU_REQ_*`, `FLG_CLND_MORNING_EVENT_321_DUE`, `FLG_NOW_LOADING_HIDDEN`, ...: enums-3's flag names, no existing name changed; the 77 records have the same members, offsets and types, `fielddiff.py`); the bumps from gate 543 to 545 changed only the commit line: gates 544 / 545 touch no header the records come from).

## The day loop (`dayloop.py`)

A stretch is a chain of segments, each from a state with control to the next one: **L** the sign-in sheet in the 1F Lounge (Evening): "What will you do?" Go back to your room, Late Night "Sleep earlier", the day in
cut-ins; **S1-S5** the walk home from Classroom 2-F after school (door B, the stairs, the lobby exit, the Entranceway and the Town Map: Dorm, the dorm door), which Orpheus' routes do with `teleport` and which on
retail is a `--poke` of the hero's matrix plus a probed d-pad nudge; **F** a day off (the bed). Blind input is calibrated once per segment: pass 1 runs a long tape and reads when the debug TTY goes quiet, pass 2 replays
the tape with the spam cut there and saves the state, checked by a short run that the hero walks (control). Retail then replays bit-identically.

```sh
cd $ORACLE_WORK
python tools/p3/oracle/dayloop.py retail --name a421 --card $SAVES/dorm-4-21-evening.save.tar --state states/lounge421.p2s --kind Lload --days 5   # <work>/loops/a421/: seg<k>.p2s, seg<k>.printf.txt, segments.json
python tools/p3/oracle/dayloop.py route --name a421 --card ...                                                                                    # tools/p3/oracle/routes/loop-a421.route
P4PC_TTY_FLIP=1 P4PC_INPUT_SCRIPT=tools/p3/oracle/routes/loop-a421.route P4PC_DUMP_RAM=dump <remote>/rrun.sh -t 600 -e P4PC_TURBO=1 -n a421 --save-in $SAVES/dorm-4-21-evening.save.tar
python tools/p3/oracle/dayloop.py compare --name a421 --port-out $SHOTS/remote-a421.out --dumps $SHOTS/remote-a421.dump      # TTY + state per checkpoint -> <work>/loops/a421/compare.txt
```

The route writes `log SEG<k> <kind> begin` before each segment and `sleep 30`, `dump c<k>` after it (the new input-script step `dump TAG`: the guest RAM of the next flip into `<P4PC_DUMP_RAM>_<flip>.bin`, no game effect).

Resumable: `dayloop.py retail` continues a stretch from its `segments.json` (the next kind is recorded); `--days N` counts the sheet / bed segments of one invocation. **Where the first control is**: the
hero can only have control while the task `player pad proc` runs, so pass 1 also records the calls of its update (`--call-trace` of `K_VPad_UpdateTask`, address from the decomp's `symbol_addrs.txt`),
every run of calls that starts after a scene load is a candidate (+90 frames, then +300, +600 ...) and pass 2 cuts a savestate at up to 15 candidates in the same run; the first state in which a short run
with `down` held moves the hero is the end of the segment. That is the point where the Orpheus route's `talk idle=60 until control` stops, so both sides checkpoint at "the first control after the sheet".
A story stretch that never gives control back (4/8: the day, the station, an evening event; `dayloop.py retail --until-proc-end f009_001_init`) ends at the `end <NAME>` line of a scene instead.

Kinds not driven yet: the Tartarus night (`lib/entrance_to_dorm.route`), the dorm-door detour of 6/8, the shop and the fights (those need the RNG alignment). The driver stops with the state and its summary
when a segment ends in a place it has no kind for.

## Running the port side

`rrun.sh` builds on `<build-host>` / `<shared-host>`, which were busy for over an hour with other users' builds (22 refused attempts in a row): a **win32 exe built on the local machine (`lbuild.sh`, 9 min) runs on the remote hosts under
Wine** (`rrun.sh --win32 --bin <local>/out/<key>/win32/p3pc-<sha>.exe`, no local game run). Under Wine `rrun.sh` does **not** set `P4PC_TURBO` (the Linux exe gets 2 on a no-picture host): the game then runs in real
time at 30 frames per second (a 4,000-flip route took 209 s). Pass `-e P4PC_TURBO=2` (the 20-segment route below: 14,513 flips in 18.7 s on <shared-host>). The flips of the TTY stamps are game frames, identical with and without
turbo.

## Results (2026-12-06, decomp gate 543, win32 exes under Wine on <shared-host>, `P4PC_TURBO=2`; "unfixed" = tools/batch `220db06`, "fixed" = the same plus the one-row fix `003487e`, below)

Three stretches, each a retail walk (`dayloop.py retail`, `<work>/loops/<name>/`: ~2 minutes of wall clock per game day, 20-50 s per walk-home hop) and the generated Orpheus route (`routes/loop-<name>.route`, the
fixture's card), compared segment by segment. Reports: `<evidence>/loop-<name>-unfixed.txt` and `-fixed.txt` (the port outputs `remote-batch-l*.out`, the routes and `oob/` are beside them).

| stretch | fixture | segments | retail frames | structural TTY lines (retail / port) | all TTY lines (retail / port), differing blocks unfixed -> fixed | state at the checkpoints |
| --- | --- | --- | --- | --- | --- | --- |
| `a421` | `dorm-4-21-evening`: 4/21 Evening -> 4/29 (a day off), 8 nights | 33: seven sheets and one bed (4/26 Sunday), five walks home of five hops (4/23, 4/24, 4/25, 4/27, 4/28) | 65,807 | **1,776 / 1,776, 0 differing blocks** | 15,558 / 15,588 -> 15,556: 64 -> 44 | 33 checkpoints, **0 DIFF** (RNG, fatigue and conditions differ in expected ways) |
| `b407` | `dorm-4-7-evening`: 4/7 Evening -> the Iwatodai station, 4/8 After School | 1 (the day passes in cut-ins: the first control is at the station `f009_001`) | 8,078 | 101 / 102, 1 block (the end-of-segment boundary, item 5) | 1,432 / 1,447 -> 1,438: 21 -> 17 | 1 checkpoint: **1 DIFF unfixed (the model lists, item 1)**, 0 fixed |
| `c511` | `dorm-5-11-evening`: 5/11 Evening -> 5/16 After School, 5 nights | 25: five sheets, four walks home (and the sheet of 5/16) | 39,049 | **1,239 / 1,239, 0 differing blocks** | 10,042 / 10,055 -> 10,038: 32 -> 22 | 25 checkpoints, 0 DIFF |

("Structural" = `procedure start`, `start`, `end`, `!!!!!!!asa seq`, `## NO EVENT ##`, `Scene data load...`, `brfUpdateFriendEquip`, `free local int`, `itfMesMng*` lines: the day loop's skeleton; the old pre-fix class-20 build stops
after 6 of such lines in the 4/21 stretch where retail has 85.) Every scene, every script procedure, every event id (`evt majorno=117 minorno=1`, `e501_110to111`, `field_everyday` ...), every calendar print and every model
pack load of 14 game days (about 27,000 retail TTY lines, 113,000 retail frames) is in the same order in the port as in retail. **The port has none of the early-morning day-loop defects class 20 was about**, on these three
stretches, on the fixed build.

### Every difference, with its first point

Retail frame = vsync since the segment's savestate; port flip = game frame since process start; `SEG<k>` as in `loop-<name>-*.txt`.

1. **Port-only weapon-model texture prints (the open item of an earlier batch, `mozoutou`): found, a port bug (class 23 of bug-classes.md), fixed on main `003487e`.** Unfixed: `wakyu_t01` / `wp066_t01` / `mozoutou filter mode = 2`
   32 times in `a421` (first at SEG1, port flip 1609, the first event of the 4/22 day), 9 in `b407` (first `mozoutou` at port flip **1063**, retail f1010, in event 117_001 right after `##### AFS =[117:001]`, then at
   flips 2105, 2755, 3398), 17 in `c511` (SEG1 flip 1494); 71 in the `ng` smoke route. Retail prints none of them in 14 game days. The line is `K_Scene_AppendTextureToList` (a model's texture dictionary was read:
   `mdlManager.c` :4351, :4363, :4632): a model file finished loading; the names are party weapon models (`weapon/wp%03X_R.RMD` in `mdlFileAttachPcNpcWeapons`: `mozoutou` Junpei's, `wakyu` Yukari's bow, `wp066` category 9's).
   **State evidence** (the "model lists" region of `state_diff.py`, `p2s.model_lists`: the models the engine holds per `ModelType`, from `sMdlListTails`): at the `b407` checkpoint the port holds type-7 (weapon) models
   `[1, 105 x8, 172]`, retail none; 172 = 0xac and 1 are the equipped weapon ids of Yukari and Junpei (`gPcs[2].equipments[0].id`, `gPcs[5].equipments[0].id`). **Cause**: `mdlFileFindListedCategory` (`mdlFile.c`) loops
   `index < 20` over a local `u16 ids[10]`; retail copies the ten ids of the static table at `0x0069b190` to its stack frame and its loop of twenty reads the frame (the words behind the array: `$sp+0x34` unused, `variant` and `category` = 0, the caller's frame; corrected in bug-classes.md class 23, the data segment behind the table holds `0, 0, 0, 0, 0, 0, 1201, 1202, 1203, 1204`); as a local
   of ten the read is undefined and clang -O2 compiles the loop into a first-match chain that always returns 1 (id 306 -> category 5, 47 -> 2, 19651 -> 9), so `mdlFileTryAttachPcNpcWeapons`, which the event viewer calls for every NPC model
   (`mt_evtMain.c` state 8) and which returns 0 in retail (p4hook `--call-trace 0031be80`: six models, `v0 = 0` each, `mdlFileAttachPcNpcWeapons` never called), attached weapons to NPCs. Demo, trace and table: `oob/`. **Fix**: one row of
   `config/mirror_fixes_late.txt` (the local becomes `u16 ids[20]`: the ten ids and ten zero words, which is what retail's frame gives for every id the game passes; first written with the six zeros and 1201..1204 of the data segment). **After it**: the three stretches have no weapon print and no model-list difference; the smoke matrix on win32
   (`<evidence>/matrix-smoke-w32/`): `MATRIX PASS`, `visit` identical to the control, `ng` ends as before (74 steps, final flip 53,529, the same audio sha256, 0 TRAP; its state-log lines differ only in
   heap addresses and in the raw battle-menu words the log prints while no menu is open).
2. **Voice archive open latency**: `##### AFS =[117:001]  : TIME[%d]` (`H_Snd_AfsLoadTaskUpdate`, `h_snd.c`): retail 5 frames, port 1 (`b407`, retail f1006 / port flip 1062): the IOP/disc latency of opening
   `sound/v117001.afs`. Timing, not behaviour. The only aligned line of the three stretches that prints another number than retail (`ttycmp.py --values`; addresses, floats and `%s` arguments masked).
3. **Order jitter of lines printed in the same frame**: `motion change hModel=..` (a421 x8, b407 x5, c511 x1; first a421 retail f3079), `push kai page button!!` (a421 x12, b407 x3, c511 x8; first a421 retail f5281;
   it follows the input cadence: retail presses on a tape, the port's `talk` presses when a page is ready), `stop manager exec` (a421 SEG2 f2227), `itfPnlRelease()` (a421 SEG8 f2959).
4. **retail-only `motion change`** (a421 SEG21 x2, first retail f8837; c511 SEG7 x4, first retail f4503): four and two more animation changes in retail than in the port in one event each (not fixed by the item 1 fix;
   unexplained; counts, not order).
5. **Segment-end boundary** (`b407`: port-only `open message request!!` / `itfPnl*` / `stop manager exec` at port flip 3441): the retail checkpoint is saved 30 frames after the event's `end <f009_001_init>`, the port's
   `sleep 30` is 30 flips = 60 frames; a message opens in between. An artefact of where the two sides stop, not a difference of the game.
6. **State** (`state_diff.py`, 40 regions per checkpoint, 59 checkpoints): **no region differs except the model lists of `b407` unfixed (item 1) and the ones the unaligned RNG explains**: the `RpRandom` generator state
   (31 of 31 words, retail draws once per frame even idle), the party's fatigue counters and `physicalCondition` after a night (e.g. `gPcs[2].physicalCondition`: Yukari SICK (5) in retail, GOOD (0) in the port on
   5/12: the day change rolls tired/sick), `FLG_HERO_HANDS_IN_POCKET` (standing time). Calendar, flags, money, party HP/SP, equipment, item counts, `gMtScene`, the kwln task names match at every checkpoint.
7. **Timing** (`--timing`, one flip = 2 vsync: the median of the gaps that waited for no button is exactly 2.00 in all three stretches): retail's extra time is its disc and IOP: the gap before every `Scene data load...`
   exceeds 2 x the port's flips by 30 to 246 frames (median 40-42), `end <save_point>` (the save-point script after the sheet) by 106-128 frames, `end <f007_001_init>` by 114-154; over a whole day retail
   minus 2.00 x port is +460 to +946 frames (SEG1 and SEG2 of `a421`). Gaps that end at a message page are input cadence and are left out. No gap shorter in retail than 2 x the port by more than 30 frames.

What this does **not** cover: the RNG (nothing that draws is compared: battles, Tartarus floors, shop stock), pictures and audio (see `docs/p3/audio.md`, `shots_cmp.py`), the Tartarus nights and the 6/8 detour, and a day with a
choice the tape answers differently from the route (the tapes and routes take every first choice and "Sleep earlier"). Each walk-home hop is a debug teleport on both sides (retail: a `--poke` of the hero's matrix).

**How the oracle found item 1, as a method**: a TTY line only one side prints is a difference of *what was loaded*; the "model lists" region turns it into state; `--call-trace` of the function that decides (here
`0031be80`, retail's return value) says what retail does; a standalone compile of the suspect function at `-O0` and `-O2` says whether the port's compiler is the cause. The same loop for the other `array-bounds` sites of
UBSan (bug-classes.md 22c) is cheap.

## RNG-aligned battle comparison (2026-12-07: retail against the port, fight by fight)

The day loop compares what needs no RNG. A fight does: damage, hit / miss, criticals, the AI's choices, the initiative and the ambush are rolls. This section makes the two generators of a fight start from the same state and
compares the two games roll by roll, turn by turn. Everything below was measured on the fixture `tartarus-entrance-4-22` (the Entrance, 4/22 night, party of three: the protagonist PLv 3, Yukari, Junpei) and, for one fight,
`tartarus-entrance-4-30`; evidence in `<evidence>/` (port outputs `remote-o3*.out`, retail roll traces `fr*.dcr.txt`, snapshots `snaps/*.rng`, the comparer outputs `compare-*.txt`).

### Which generator decides what (read from the decomp, checked against p4hook call traces)
| generator | code | state | drawn by |
| --- | --- | --- | --- |
| **effMiscRand** | `effMiscRand` (retail 0x00357fd0, `src/Graphics/Effect/effMisc.c`) | 4 words at 0x00957bf0, seeded once with 0x12345678 | **every battle roll** (`datCalcRand`, 0x002ffbc0: `effMiscRand % max`, the percent roll `((r1 % 4096 + r2 % 4096) % 4096) / 41`, rerolled when within 3 of `sPrevPercentRand` 0x007ce510) **and every particle emitter** (mdlEffect.c: ~2 draws per game frame when idle, bursts of 12..300 while an effect plays: ~38,000 draws in a three-turn fight, 1 % of them battle rolls) |
| **RpRandom** | the P4 RenderWare library's `RpRandom` bound at 0x00488f30 (the decomp's `src/rw/rprandom.c` is "not compiled"; the library's function calls `p4pc_rng_value`, so `P4PC_LOG_RANDOM` logs P3 too) | `RpRandomGlobals` at `rwGlobals + *0x007ce778`: 31 words + two pointers (additive lagged Fibonacci) | **once per game frame even when idle** (`kwlnRootUpdateShowRasterTask`), the Tartarus floor builder (~9,500 draws in two game frames in retail), the enemy placement and their formation rolls (`K_Encount_*`), drops and UI effects. In a fight it only idles |
| MT | `RpRandomSeedMT`, 624 words at 0x0095d410 | nothing in a fight reads it | |

`tools/p3/oracle/rngstate.py` simulates both (exact against 150 / 592 retail draws of a call trace), moves a snapshot by draws (RpRandom both ways) and writes the file the port reads.

### The tools
| file | what |
| --- | --- |
| `btlretail.py` | the retail side: `entrance` (boot + LOAD GAME from a fixture), `gate` (the hero's model position is **poked** onto the Clock gate (3401, (-3, 628, -663)) with `up` held and Cross spammed: "Are you ready?" Yes, the 2F floor f021_000 loads, `init_village` f813, the floor burst f833, `dng_floor_init` f1001, control ~f1500; **13 s wall**), `enemies`, `fight STATE K` (the three party units poked onto field enemy K, x and z only: p4hook takes at most 8 `--poke`; `up` held: contact; the tape is found by iteration: Cross (Attack) 10 vsyncs and Cross (the first foe) 40 vsyncs after every `ATTACK : ON` of the TTY; then the reference run with the printf, RpRandom, effMiscRand and **datCalcRand (`--call-trace 002ffbc0`: a0 = max, v0 = the roll, ra = the battle function)** traces and savestates before the first battle roll, at every later wheel and after the last roll; `NAME.json`, the snapshot `NAME.rng`) |
| `rngstate.py` | read / advance / check / trace / locate / **roll** (the snapshot immediately before a fight's first `datCalcRand`) |
| `btl_state.py` | `gBtl` of a savestate or a port dump: every BtlUnit's DatUnit (HP, SP, ailments, buff flags and levels), the action list's states, the battle's own words (`openingSide`, flags); `diff` of two (action state 32, the idle-weapon-animation timer, is compared as 1) |
| `btlroute.py` | the port's route for a fight: the gate, the two floor `rngload`s, `rng ... ; rngarm` (and `rng rolls` with `--rolls`), the teleport onto the enemy, per turn `wait log=ATTACK`, `sleep 4`, Cross, `sleep 12`, Cross (retail's tape in game frames), `dump wheelN`, the results screens (`--end`), `dump end` |
| `btlcmp.py` | the roll-by-roll report (max and value, the retail function and the port's host function through `hostsym.py`, game frames of both, the wheels' frames, state diffs at the checkpoints) |
| `rngcmp.py`, `rngpass1.py` | draw counts per game frame / the placement of the floor and enemy bursts and the two stage snapshots |
| port: `rngload`, `rng`, `rngarm`, `rnglog`, `P4PC_LOG_RNG` | [INPUT-SCRIPTS.md](INPUT-SCRIPTS.md) "RNG alignment steps"; `src/platform/pad/input_script.c`, `src/platform/kernel_init.c`, two mirror rows in `config/mirror_fixes_late.txt` (`datCalcRand`: before and after its draws) |

### Getting the same fight on both sides
1. **The floor and its enemies are a function of RpRandom, which draws once per game frame, so the port never builds retail's floor unaided** (and the flip it reaches the floor at depends on the host: the same plain route, `lib/load_slot1.route`, reaches control at flip 842 on <shared-host> in 6 of 6 runs (with and without `P4PC_INPUT_STATE_LOG=3` / `P4PC_TTY_FLIP=1`, 4 at a time) and at 840 on <build-host> and the picture host, 839-843 under load, 854 with `P4PC_TURBO=1`: the asynchronous loader's thread phase against the game thread. RpRandom is indexed by frame, so the same enemy got foes (17,17,17) on one host and (17,17,21) on another. Nothing of the rng steps or the retail pokes is involved: the steps run after these flips are fixed)
   Two `rngload`s fix it: before the floor builder (`talk ... until proc=init_village`) and before the placement (`proc=dng_floor_init`). The state to load is retail's at **draw index `b_r - m`**: `b_r` = index of the burst's first draw in the retail RpRandom trace
   (floor: 416; enemies: 9,987), `m` = the draws the PORT makes between its poll and its burst (16, 1; measured once with `rnglog` and the natural route: `rngpass1.py`; the burst's flip starts with the frame's idle draw, as in retail).
   Result: the port's 2F floor is retail's (enemies 0-5 at retail's positions, retail's formations: (1,1,21), (21,21), (5,5), (17,17,17), (1), (17,17,21)); the port's own floor had a burst of 3,892 draws where retail's has 9,488.
2. **The opening of a fight is rolled before any message or wheel**: the actions' set-up rolls (`btlActionCreate`: nine rolls, idle-weapon timers), the initiative, the ambush decision (`btlTargetGetOpeningSide`, max 100) fall in one game frame, ~170 frames before the battle's first message
   (`itfMesMngChangeWindowType() type=5`). A snapshot taken at that TTY line is too late (the port got the wheel with no ambush where retail had the enemy strike first). `rngarm` loads **inside `datCalcRand`, before the first roll**;
   the snapshot is `rngstate.py roll` (effMiscRand advanced to the first `datCalcRand` draw, RpRandom to the idle draws up to its frame, `prev` as saved).
3. **The tape is in game frames from the wheel's `ATTACK : ON`** (retail Cross at +10 and +40 vsyncs = port `sleep 4`, Cross 3 flips, `sleep 12`, Cross 3 flips).
4. `rng rolls`: the retail outcome of every roll, in order, is returned by the port's `datCalcRand` while the maxima agree: the battle LOGIC is fed retail's randomness; the port's own draws are logged beside it (`own` / `injected`).

Retail facts the work needed: a savestate (`--save-at`) takes ~17 game frames to write (later requests queue: keep them >= 40 vsyncs apart, at most 16), p4hook refuses to overwrite one, `--poke` takes at most 8 words, four `--call-trace` files in one run work,
a run that ends in a state p4hook cannot leave hangs (`runhook` has a timeout; kill only your own PID).

### Results (retail p4hook against the port, Linux i386 on <shared-host>, `P4PC_TURBO=2`; port builds of this branch)
First roll to the end of the fight; "natural" = aligned at the first roll only; "injected" = `rng rolls`. Rolls = `datCalcRand` calls (the retail trace has the same count as the port's log up to the first difference).

| fight (floor 2F of 4/22) | foes | turns | retail rolls | natural: identical rolls | injected: rolls in lockstep (same max) | unit state at the wheels (retail savestate vs port dump) | first roll the port does differently |
| --- | --- | --- | --- | --- | --- | --- | --- |
| e0 | (1,1,21) | 2 | 196 | 12 (value differs at roll 12) | 193 | **equal at both wheels** | port rolls max 1 in `mdlCueOwnerScheduleAnimCue` (the animation's sound cue) at frame 1,028; retail does not |
| e1 | (21,21) | 1 | 116 | **113 (all values; the eff draw counter equal between every pair of rolls 0..112)** | 88 | equal at the wheel | the same `mdlCueOwnerScheduleAnimCue` roll (max 3) at frame 432 |
| e2 | (5,5) | 2 | 141 | not run | 101 | **equal at both wheels** | `btlEfficacyGetResultIndexOnCommandIdle` / `btlSoundUpdateRecordRequest` (the battle voice pick and its bank variant: max 1, 1) at the wheel's frame; retail goes on to the hit roll |
| e3 | (17,17,17) | 3 | 237 | 14 | **237 of 237** | **equal at all three wheels** | none |
| e4 | (1) | 1 | 74 | not run | **74 of 74** | equal (action state 32 aside) | none |
| e5 | (17,17,21) | 4 | 282 | 12 | **282 of 282** | **equal at all four wheels** | none |
| 4/30 e0 | (1,21) | 3 | 149 | not run | 117 | **equal at wheels 2 and 3** | `mdlCueOwnerScheduleAnimCue` (max 2) at frame 624 |
| 4/30 e1 | (21,21), 32 / 46 HP | 4 | 213 | not run | **213 of 213** | **equal at wheels 2, 3 and 4** | none |
| 4/30 e2 | (5,5); Yukari is knocked out in turn 1 | 3 | 161 | not run | 121 | **equal at wheels 2 and 3** (the dead member's `bad` 0x80000 and the action state 33 included) | `btlEfficacyGetResultIndexOnCommandIdle` / `btlSoundUpdateRecordRequest` (voice, max 1, 1) at frame 1,038 |

(The 4/30 rows are the same floor, enemies and RNG stages: the retail gate of `tartarus-entrance-4-30` builds the floor of 4/22 draw for draw, since its RpRandom is the same function of the boot; enemy 1 is another formation there: the calendar is in the encounter tables. 4/30 e3 and e5 replay 4/22's fights exactly. A wheel 1 has no retail savestate in the 4/30 rows.)

**Nine fights, 20 wheel states (units, ailments, buffs, the action list, the battle's header) equal, none unequal; 1,426 of the 1,569 retail rolls of the nine fights were in lockstep before the first roll the port makes that retail does not (the injection stops there; the later wheels of that fight are compared by their states when the port's fight still reached them).**

**Natural alignment (first roll only, no injection) against injected**: the unit state at wheel 1 (the ambush's damage) is equal in e1 only (the fight whose effect-draw counters stay equal); e0, e3 and e5 differ (e5: Junpei 85 / 84, Yukari 61 / 53, the protagonist 72 / 83 HP; e3: 83 / 74, 61 / 44, one foe not knocked down): their third foe's model-load rolls (item 1 below) move the stream before the damage rolls. That is the size of the load-timing problem: with retail's outcomes injected the same fights are equal at every wheel.

**Reproducible without retail**: `tools/p3/oracle/routes/fight-4-22-e{3,4,5}.route` are the port sides of three fights with the retail rolls and snapshots embedded (no game data: generator words and roll outcomes); on a build of this branch (`P4PC_TTY_FLIP=1 P4PC_INPUT_STATE_LOG=3 P4PC_DUMP_RAM=dump`, `--save-in tartarus-entrance-4-22.save.tar`, Linux `rrun.sh`) the log has no `MAXIMUM MISMATCH` and `O3 wheel` at +275 / +688 / +1,002 game frames after the `rngload` (e3). e4 was run five times (`o3j4`, `o3e4`, `o3m4`, `o3t4` at TURBO=1, ...): the same 74 rolls, the wheel at +141, the same unit states, while the absolute flip of the `rngload` moved with the host and the load (1529 to 1531 at TURBO=2, 1545 at TURBO=1: the plain load of the same route is 839-843 / 854 flips), which is why everything is counted from the first roll.

**End of the fight (EXP, money, drops, the party after the results, the floor reloaded with control)**: e4 and e3 (injected, results by Cross spam on both sides): `state_diff.py` retail savestate against the port dump:
**e4: 38 of 40 regions match and the other two differ only in expected ways (RNG state, `FLG_HERO_HANDS_IN_POCKET`); e3: 37 match, the same two expected, and one kwln task (`atomic fade CTL`, the floor's fade-in, present in retail's later savestate)**:
EXP (`heroStatus.exp`), `heroMoney`, `totalBtl`, the item counts, `gPcs[0..10]`, the model lists and the task names are equal.

**Wheel timing**: the wheels come 5-7 game frames EARLIER in the port than in retail counted from the first roll (e3: retail 280 / 692 / 1,007, port 275 / 688 / 1,002; e5: 273 / 644 / 1,003 / 1,460 against 268 / 639 / 997 / 1,445)
with the wheel-to-wheel intervals equal to within one frame (e3 412 / 315 against 413 / 314). The port's own wheels move by up to two game frames between runs of one route (e3 wheel 2 at +686 in two runs and +688 in two others, wheel 3 at +1,000 / +1,002; e4 +141 in all five): the audio / stream timing; `P4PC_TURBO=1` (real time) and `=2` give the same rolls and states (e3 and e4 re-run with `-e P4PC_TURBO=1`: 237 of 237 and 74 of 74 rolls, states equal at the wheels, the same end-state result). The offset is made in the opening (retail's first roll to its first message: 80 game frames against the port's 75): the disc.

### What every divergence is (none is a battle-logic difference)
1. **Load-timed rolls** (`btlUnitUpdateModelPacket`, max 270 / 250, one per foe model): the roll happens when the model finishes loading. Retail's third foe model lands at game frame 30 after ~1,073 effect draws, the port's at frame 10 after ~200:
   the natural runs part at roll 12 in every fight with three foes (e0, e3, e5), by value, not by structure. This is the "timing-seeded input" of the task (CDVD latency of a model pack against a host file), expected and not chased.
2. **Sound-cue and voice rolls that exist only when no sound is playing**: `mdlCueOwnerScheduleAnimCue` (`mdlFile.c`, "starts the sound and ramp of an animation slot": `owner->startId = row->ids[datCalcRand(count)]` only `if slot != 2 || owner->slot != slot || H_Snd_IsAuxStreamActive(3) == 0`, i.e. when the voice channel's CRI stream is no longer playing),
   `btlEfficacyGetResultIndexOnCommandIdle` (`btlEfficacy.c`: the random battle voice among the candidates, skipped when `supportRecordSlots[2]` already holds it) and `btlSoundUpdateRecordRequest` (the voice bank's variant: only when the bank preload state `soundRecordState` reaches 2).
   Whether the stream is still playing or the bank has loaded is the IOP / SPU against the port's virtual audio clock: e0 and e1 got a roll retail does not make, e2 two. Each is one effMiscRand draw, so it moves every later battle roll of a natural run by one:
   **the outcome of a fight is a function of audio timing as well as of the effects' timing.**
3. **Effect emitter timing**: in the stretch after a hero's attack (e1, frames 526 to 616) retail and port draw from the same emitters (`mdlEffectUpdateHelixEmitter`, `EffWaveUpdate`, `FunnelWindUpdateStrip`, `FlashDirectionalEmitQuads`) with the same bursts (12 / 24 / 36 / 132 / 312 draws) 0-3 frames apart;
   5,584 draws in retail against 5,525 in the port over 100 frames (1 %). Up to the hero's attack (rolls 0..112) the effect generator's draw counter is **identical** in the two games. These fights use only physical attacks: the effects that read stale heap bytes
   (class 22a / 26: the Thunder bolt of Zio, the Shuffle Time ground) were not played, so **no stale-byte draw-count difference was observed** and none is claimed.
   The effect packs that the attack plays finish loading at the same game frames after the hit roll in both games (TTY `filter mode` prints of `be_phatu` 0 / 0, `p_herm1_01` +32 / +33, `be_ichimonji_01` +88 / +89 in e1: retail / port), and the port's per-frame pattern is the retail one 1 frame later:
   with the port shifted by one frame the summed absolute difference of the per-frame counts falls from 2,333 to 1,130 and 56 of 92 frames are equal.
4. State 32 of a BtlAction (idle weapon animation after its 120..359 frame timer) is a timing state; the `push kai page button!!` / `itfPnlRelease()` prints of the message pages come in another order (5 blocks in a three-turn fight: item 3 of the day loop's list above).

**The battle's debug TTY** (`ttycmp.py --from="ATTACK : ON" --to="friend 5"`, retail printf trace against the port's, injected runs): e3 retail 296 lines, port 296, similarity 0.9865, 5 blocks (all page-button / panel-release order jitter); e4 142 / 140 (0.9929); e5 394 / 397 (0.9886): every `procedure start <AI_PC_00x_001>` (the allies' AI scripts), `num_unit`, `num_unit_dead`, `player lv`, `friend` line is in the same order. (After a won 4/30 fight the port's Shuffle Time starts (`card type sarcana`) where the retail tape stops: the Shuffle Time ground, the stale-byte class 22a, is the next thing to compare.)

### The Shuffle Time ground: retail's stale bytes, measured once (class 22a's open question)
The fight of 4/30 / 2F enemy 1 is won in 4 turns and its Shuffle Time starts (retail: `card num 2`, `card type persona`, `card type sarcana` at vsync 3567; port: `card type sarcana` at flip 2969). With the RpRandom call trace (`--call-trace 00488f30`, callers by return address):

| | retail | port (heap zero) |
| --- | --- | --- |
| draws of the frame of `card type sarcana` | 272 = 1 idle + 13 `sflRootBuildCardList` + **258 `sflGroundUpdate` (the ground's first update: 43 respawns x 6)** | 303 (the ground's 48 respawns = 288) |
| the card frame after it (retail vsync 3831, port flip 3061) | `sflGroundInitParticles` 336 + 1 idle = 337 | 337 |

So `BrCardWork.particle[]` held **5 live (odd) `flags` words of 48** in retail at that block; the port's zeroed heap spawns all 48. Retail's ground is therefore also (almost) synchronised at the start, not the staggered scatter class 26 feared; one sample, a function of this route's heap history (the next Shuffle Time of another route has another count).
The frames after it, both sides idling (`btlroute.py --idle-results`: no press after the fight's last turn; 520 game frames after `card type sarcana`): non-idle RpRandom draws per 40-frame window retail 283 / 0 / 0 / 828 / 108 / 90 / 48 / 60 / 117 / 96 / 36 / 84 / 90 (1,840 in all), port 302 / 0 / 810 / 108 / 102 / 36 / 60 / 147 / 66 / 48 / 96 / 117 / 60 (1,952): the same steady respawn rate (48 particles of 120-179 frame lives: retail 154 respawns in 480 frames), the card frame's 336-draw burst at +132 game frames in retail and at +94 in the port (the Shuffle Time intro is 38 frames shorter in the port: disc again).

### Neutral when unused (the pre-push guard)
`tools/p3/prepush.sh --force --strict --control 6712780` on `dca1f58` (every binary-affecting change of this branch; the later commits are tools and docs): **`PREPUSH PASS: 2 route(s) x lx,w32,w64: ... vs control: identical`**: `ng` (74 steps, final flip 53,529, audio `e261520cc756`) and `visit` (28 steps, 5,410, `e09594fbdab7`) are step-, flip-, state- and audio-identical to the base commit on Linux i386, win32 and win64 (evidence `<evidence>/prepush3.out`, `.../matrix/prepush-20261207-1904*`).
Against the moved `origin/main` (`6f80c0d`, class 27's Persona-select fix) the same smoke set shows DIFFs (93 and 230 state lines): that is main's own change, not this branch's (the Linux-only guard of `1414a37` against `6712780` is identical, `prepush2.out`).
The file form of `rngload` / `P4PC_RNG_LOAD` reads a file on the machine that runs the game (a remote run has only its route: use `rng` lines); its parser is checked by `selftest.py` against a fake guest.

### Left open / the next lane
* A Skill command (tried on 2F enemy 4, 1 foe): after `down` (the wheel's cursor 1, read from `BcmWork`) and a Cross the retail game opens the skill list with the target cursor up (action state 6, menu state 1; the first Cross of a save also shows a help page, `push kai page button!!`), but five blind variants of the next Crosses (30 to 60 vsyncs apart, with and without a second `down`) were ignored: the cast never started (SP stayed 57). It needs a state probe (BcmWork flags / `pendingDestroy` per vsync) instead of a blind tape.
* More fights: other floors and levels, Item / Persona commands (the tape is Attack only), a Shuffle Time, a thunder skill (the stale-byte effects), a fight of the Monorail or a boss. The pipeline (`btlretail.py fight`, `rngstate.py roll`, `btlroute.py --rolls --end`) is per fight; the port run takes ~3-5 minutes on <shared-host>.
* Aligned results screens: the drops are RpRandom draws after the fight (the idle draw index differs by the 5-frame offset); the end states above match because both fights dropped nothing.
