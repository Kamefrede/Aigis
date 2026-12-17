# Community PS2 saves as Orpheus fixtures (2026-12-07)

The year of the story from 7/7 to 1/31 costs hours of automation per month (a levelling route, the full-moon fights). Players have been sharing PS2 memory-card saves of
Persona 3 / FES for 15 years; `tools/p3/saveimport.py` turns them into the memory-card fixtures Orpheus already loads (`rrun.sh --save-in`, `<saves>/README.txt`),
so a smoke test can start from any day of the year: **52 fixtures (50 from the GameFAQs save archive, 2 from a Reddit thread), 7/20 to 3/31, PLv 25 to 99**; all load and walk on Linux and win64 (Wine), 0 TRAP lines; the fight sweep found two crashes.

**Game data stays private.** The downloaded saves are under `<<<<<community-saves>>>>>/`, the fixtures under `<saves>/` (index: `README.txt` there), never in a repo.
This document names them by GameFAQs id and says what they reach; it contains no save bytes.

## Where the saves come from

* GameFAQs "Persona 3 FES" and "Persona 3" save pages (`https://gamefaqs.gamespot.com/ps2/937269-shin-megami-tensei-persona-3-fes/saves`, `.../ps2/932312-shin-megami-tensei-persona-3/saves`)
  need a session for the download links; **the Internet Archive item `gamefaqs_savegames` has every file of them** (`ps2_savegames.zip`, 1.8 GB, folders
  `Persona 3_ Fes/` and `Persona 3/`, per container type, with the uploader's `description.txt`). The zip's central directory is read through HTTP range requests
  (`tools/p3/ziprange.py`: `curl -r`, 4 requests) and only the 89 members of the two folders are fetched (5 MB): no account, no 1.8 GB download. The **Reddit thread**
  "Looking for a Persona 3 FES for PS2 save file (around ...)" (r/PERSoNA `u38az6`, 2022) links a public Google Drive folder with two PCSX2 card images (`Mcd001.ps2`, 8 MiB with ECC) for 8/26 and 11/2,
  fetched from the folder's public file ids (no account): **two authentic FES saves at the Dark Hour with PLv 32 and 47** (`rd-*`; the cards' other directories, a Persona 4 save and PS2 system files, are
  skipped). **romsfun.com "4 Save Files"** (PCSX2 folders `ap00000001/2/3/11.zip`: "Save0 / Save1 / Save14 The Journey", one from the undub) answers **403 (Cloudflare) to a plain download**: not fetched, not worked around.
* The uploads are the GameFAQs contributors' own save data (FES NA / PAL, the original Persona 3 NA / PAL / JP). Files are the community's; a **fake** is among them
  (`23531.cbs` / `23532.sps` / `23533.xps` "100% Complete ... All Jutsu" is a *Naruto* save, `BESLES-55605NARUTO5`: the converter says "not a Persona 3 save directory").
  The Japanese Persona 3 uploads (`BISLPM-66445`) are another layout (the slot checksum of the NA/PAL layout fails) and are skipped.

## The save file (decomp: `src/Main/g_data_2.c` datBuildSaveImage writer, datVerifySaveImage check, datApplySaveChunk reader; `src/mc.c`; `src/Kernel/h_memcard.c`)

A save is the card directory `BASLUS-21621Save<N>` (N = slot 0..15: LOAD GAME shows N+1) with three files, `BASLUS-21621Save<N>` (the data, 36,182 bytes in FES),
`icon.sys` (964) and `icon.ico` (34,346). The directory of The Answer is `BASLUS-21621SaveG<N>` (`datGetScenarioMode() != 0`); an original Persona 3 save is `BASLUS-21569Save<N>`
(`gMcOtherGameSaveMode`, read only by NEW GAME's "Transfer your data?"). The data file:

| offset | size | |
|---|---|---|
| 0x00 | 4 | save type (3) |
| 0x04 | 0x34 | slot header (`DatSaveHeader`): days since 4/5 (s16), time of day (s16), play time in frames (u32, 30 per second), PLv (u8), difficulty (u8: 0 Normal, 2 Hard on the Hard-mode upload; 1 on other NG+ uploads), Persona id, name (2 x 0x12), field major / minor of the scene, **u16 byte sum of the first 0x32 bytes** (LOAD GAME zeroes a slot whose sum is wrong) |
| 0x38 | | records `(id u32, size u32, data)`: 1 name, 2 hero unit, 3 hero status, 5-7 equipment and items, 8-0xd calendar, 0xe/0xf/0x10 Personas and compendium, 0x11 flags (0x2c0), 0x12 money, 0x13 party ids, 0x15/0x16/0x17 saved field / dungeon floor, 0x18 char-id bits, 0x19 `auxData` (0x200), 0x1b `requestSlots` (Elizabeth's request slots), 0x1e/0x1f, 0x21-0x23, **0x24 scenario index (FES only)**, then ten party records 0x100 + 0x100 x i + 0..0xb, 0x1000 equipment stock, 0x1001 names |
| | | record **0x2000**: one byte, the **byte sum of everything between the slot header and this record** (checked by `datVerifySaveImage` at LOAD: "MEMCARD_LOAD CRC CHECK ERROR") |
| | 4 | -1 end marker |

`saveimport.py` re-implements exactly these checks (`P3Image`: header sum, body sum, record walk, 0x1000-byte minimum) and prints a one-line summary (date, time of day, PLv, field, play time).

## Containers (all stdlib; decoders re-implemented from the public formats, cross-checked with this repo's `src/platform/memcard/import_*.c`, which is the P4-profile importer of the same family)

| container | what | notes |
|---|---|---|
| `.psv` | PS3 / Apollo PS2 export | `\0VSP`, 0xA0-byte header + 60-byte file table; the PS3 signature (HMAC) is **not** verified (plain PS2 data) |
| `.psu` | EMS / uLaunchELF / mymc | 512-byte entries, 1 KiB padding |
| `.max` | Action Replay MAX | CRC32 (with the CRC field zeroed), LZARI (Okumura 1989, public domain; port of `import_max.c`) |
| `.cbs` | CodeBreaker | fixed-S RC4 output stage + zlib (the 256-byte table is a file-format constant) |
| `.sps` `.xps` | SharkPort / X-Port | length + rolling sum |
| `.ps2` `.vm2` `.bin` | PCSX2 card image, 8/16/32/64 MiB, 512-byte pages or 528-byte pages with spare ECC | FAT chains, directory entries and the game's checksums (page ECC is not a validity test: PCSX2 and Sony forms differ and erased/zero spare bytes are ordinary; counted only in a refusal) |
| `.VME` (`SCEVMC0.VME`) | PS3 "PS2 Classics" card (the PS3 version of FES; the three biggest uploads) | **AES-128-CBC, IV 0, restarted every 0x4000 bytes** (apollo-ps3 `ps2_crypt_vmc`: decrypting the file as one CBC chain garbles 16 bytes at every segment start, which shows as a bad checksum in a few saves), 0x4000 hash segment at the end; the card inside lists some directories and files twice (same name, same first cluster): de-duplicated |
| zip / folder / fixture tar | unwrapped by content | |

**The `.VME` key is a console key** (the PS3 PS2-Classics CEX VMC key, `ps2_key_cex_vmc` in `bucanero/apollo-ps3` `include/ps2_data.h`, published by flatz in 2013). It is **not in this repository**:
`--vme-key HEX`, `P3_VME_KEY` or `P3_VME_KEY_FILE` supply it (`vme-cex.key.hex` in `<<<<<community-saves>>>>>/`). Without it the zip's other members still convert and the `.VME` one says what is missing.

## Usage

```sh
python tools/p3/saveimport.py selftest                                    # encode -> decode round trips of every container (no game data)
python tools/p3/saveimport.py info  <<<<<community-saves>>>>>/raw/.../24308.zip   # the saves of a container: date, PLv, field, checks
P3_VME_KEY_FILE=<<<<<community-saves>>>>>/vme-cex.key.hex \
python tools/p3/saveimport.py convert FILE... -o <saves> --prefix gf- --dedupe [--p3 fes|raw] [--card] [--fix] [--answer yes|no]
python tools/p3/saveimport_smoke.py [--bin FILE | --win64] [--route tools/p3/routes/smoke-fight.route] FIXTURE.save.tar...    # rrun.sh per fixture, one TSV row each
```

`convert` writes one tar per save, `./mc0/BASLUS-21621Save0/{BASLUS-21621Save0,icon.sys,icon.ico}` (slot 1: `lib/load_slot1*.route` takes slot 1), `SaveG0` for The Answer, named
`<prefix><source>-<directory>-<month>-<day>.save.tar`; `--card` also writes one tar with all saves of a container as slots 1..N. A save whose checksums fail is **not converted** (`--fix` rewrites them:
a hand-edited image; the one such upload, `22900.zip` Save1, has a body sum that does not match: damaged). The tar layout is the one `tools/p3/oracle/runhook.py` stages as a PCSX2 folder card, so
the same fixture loads in retail (lockstep) too. `rrun.sh --save-in` / `lrun.sh --save-in` take it unchanged.

Routes: `tools/p3/routes/lib/load_slot1_any.route` (The Journey) and `load_slot1_answer.route` (The Answer: the first list's second entry) boot and LOAD GAME slot 1 and end at control, a battle or a
message page; `smoke-community.route` (`ROUTE_PARAMS="LOAD=any|answer"`) adds the shot, the COMMAND menu with the Status page, a walk; `smoke-fight.route` goes on to ONE Tartarus fight (the Entrance's
Clock gate and stairs up to a floor with a Shadow, or from the 1F lounge by the dorm door and Mitsuru's menu; Attack every turn, the wheel's remembered command is navigated away from). `log` lines say what
was reached (`SMOKE loaded / control / menu / walk / no-menu`, `entrance / floor / battle / fight-over`, `no-mitsuru`, `skip-place`, `battle-stuck`, `wheel-fail`). `probe-transfer.route` plays NEW GAME's
"Transfer your data?" Yes on an original-Persona-3 card (below); `smoke-newgameplus.route` plays the New Game+ start that the 4/7 "new cycle" saves begin with (the difficulty, the opening event, the name entry, the dorm lobby).

## Original Persona 3 saves, "transplanted" into the FES layout (`--p3 fes`, fixture prefix `gf-p3v-`)

FES's slot image is the original game's with **one record added**: 156 records in `BASLUS-21569Save<N>`, 157 in FES, the same ids and sizes, the extra one being 0x24 (the scenario index). Inserting
`(0x24, 4, 0)` before the party records and rewriting the two sums makes a valid FES save (round trip: an authentic FES save minus 0x24 plus 0x24 is byte-identical). One more field needs a value FES keeps and the
original never wrote: **`auxData[0x35]` is the dungeon floor** FES loads a save made in a dungeon with (`datCalendar.c` ~2366 reads it when record 0x17 is non-zero; `clndScrCmdStartSaveWindow` sets it at save time);
a transplanted 1/31 Dark Hour save without it loaded field `F000_000` ("`VOL:F000_000.PAC not found`", hang with no scene: found by swapping records of a loading save for the failing one's, then words of `auxData`).
`p3_to_fes` copies record 0x17 there. **Retail agrees** (the oracle, `tools/p3/oracle/runhook.py --card` with the fixture, the LOAD GAME script of docs/p3/ORACLE.md, the savestate at frame 6400,
`p2s.py`; `<evidence>/retail-loads.txt`): the retail FES loads the authentic 7/20 and 1/31 saves and the transplanted 10/3 lounge and 1/31 Dark Hour saves into the same day, time and scene
the port does (days 106 / 301 / 181 / 301, scenes 33_001 / 32_002 / 7_002 / 32_002), and the same 1/31 transplant with `auxData[0x35]` cleared ends in **no scene at all** (65535_65535, 54 tasks, no hero) in retail
too: the missing floor is the game's behaviour, not a port bug. The game state agrees as well: `state_diff.py` of the retail savestate against an Orpheus `P4PC_DUMP_RAM_AT=1000` dump of the same
transplanted 10/3 save (`state_diff-p3v-15537.txt`): `gGlobalWork`'s fields (calendar, items, Personas, compendium, every flag but one), `gPcs[1..10]`, `gMtScene` match; the differences are the RNG, the hero's name copy,
and the COMMAND menu the smoke route had open at the dump flip (the camp tasks, and the one flag, `FLG_HIDE_DATE_HUD`, the menu sets). **These are not authentic FES saves**: the story flags are the original game's (the FES Journey is the same story with additions, so flags added later in the table are 0).
They run as the game's own state (PLv 28-92, real party, real calendar) and are what covers the July-January stretch at "played" levels; a TRAP or a wrong scene from one of them is first a candidate
for "original flags in FES", then for a port bug. `--p3 raw` keeps the file as `BASLUS-21569Save0` instead: the **New Game "Transfer your data?" path** (`gMcOtherGameSaveMode`, `datApplyOtherGameSaveChunk`) loads it
in the port (probe `routes/probe-transfer.route` on `gf-p3raw-15541-Save10-12-2`: the slot scan reads `/BASLUS-21569Save0..15`, "Load this file?", then "Select a difficulty level.").

## The fixtures (52 in `<saves>/`: `gf-*` GameFAQs, `rd-*` Reddit; plus two `gf-p3raw-*` for the transfer probe)

`gf-<GameFAQs id>-<directory>-<M>-<D>`; "fight" = the `smoke-fight.route` outcome on Linux (i386, <shared-host>/<build-host>, `P4PC_TURBO=2`); every fixture also passes `smoke-community.route`
(load, control, COMMAND menu + Status, walk; **no-menu** on 3/3-3/4: the free day after the last boss has no menu in FES either, LP Archive "Persona 3 FES" update 118: "The main menu no longer exists").
Date and PLv are from the slot header; "Normal" = difficulty 0.

| fixture | date, time of day | PLv | scene | party (Tartarus, from the save) | kind | source (id, region, container) | smoke 1 | fight |
|---|---|---|---|---|---|---|---|---|
| `gf-17168-Save3-4-7` | 4/7 early morning | 99 | f255_255 | - | FES | 17168 NA PS3 PSV zip | ok | NG+ start > name entry > lobby |
| `gf-19847-Save2-4-7` | 4/7 early morning | 88 | f255_255 | - | FES (PAL) | 19847 EU PS3 PSV zip | ok | NG+ start > name entry > lobby |
| `gf-22900-Save3-4-7` | 4/7 early morning | 92 | f255_255 | - | FES | 22900 NA PS3 .VME zip | ok | NG+ start > name entry > lobby |
| `gf-23592-Save3-4-7` | 4/7 early morning | 99 | f255_255 | - | FES | 23592 NA PS3 .VME zip | ok | NG+ start > name entry > lobby |
| `gf-24308-Save3-4-7` | 4/7 early morning | 99 | f255_255 | - | FES | 24308 NA PS3 .VME zip | ok | NG+ start > name entry > lobby |
| `gf-p3v-15493-Save2-4-7` | 4/7 early morning | 99 | f255_255 | - | P3 orig. | 15493 NA MAX .max | ok | NG+ start > name entry > lobby |
| `gf-p3v-15755-Save2-4-7` | 4/7 early morning | 99 | f255_255 | - | P3 orig. | 15755 NA CodeBreaker .cbs | ok | NG+ start > name entry > lobby |
| `gf-p3v-16532-Save1-4-7` | 4/7 early morning | 99 | f255_255 | - | P3 orig. | 16532 NA PS3 PSV zip | ok | NG+ start > name entry > lobby |
| `gf-17221-Save2-7-20` | 7/20 afternoon | 99 | f033_001 | - | FES | 17221 NA PS3 PSV zip | ok | n/a (place) |
| `gf-24308-Save4-7-20` | 7/20 afternoon | 99 | f033_001 | - | FES | 24308 NA PS3 .VME zip | ok | n/a (place) |
| `gf-p3v-15540-Save2-7-20` | 7/20 afternoon | 28 | f033_001 | - | P3 orig. | 15540 NA X-Port .xps | ok | n/a (place) |
| `gf-p3v-15534-Save3-8-4` | 8/4 afternoon | 30 | f007_002 | - | P3 orig. | 15534 NA X-Port .xps | ok | no Mitsuru |
| `gf-p3v-15535-Save4-8-26` | 8/26 afternoon | 34 | f007_002 | - | P3 orig. | 15535 NA X-Port .xps | ok | no Mitsuru |
| `rd-u38az6-0826-Save0-8-26` | 8/26 dark hour | 32 | f032_002 | Aigis, Koromaru, Junpei | FES | Reddit u38az6 PCSX2 Mcd001.ps2 | ok | fight won |
| `gf-24308-Save5-9-3` | 9/3 evening | 99 | f007_002 | - | FES | 24308 NA PS3 .VME zip | ok | no Mitsuru |
| `gf-p3v-15536-Save5-9-11` | 9/11 evening | 40 | f007_002 | - | P3 orig. | 15536 NA X-Port .xps | ok | no Mitsuru |
| `gf-p3v-15537-Save6-10-3` | 10/3 evening | 45 | f007_002 | - | P3 orig. | 15537 NA X-Port .xps | ok | fight won |
| `gf-p3v-15538-Save7-11-1` | 11/1 afternoon | 51 | f007_002 | - | P3 orig. | 15538 NA X-Port .xps | ok | no Mitsuru |
| `rd-u38az6-1102-Save0-11-2` | 11/2 dark hour | 47 | f032_002 | - | FES | Reddit u38az6 PCSX2 Mcd001.ps2 | ok | fight won |
| `gf-24308-Save6-11-16` | 11/16 evening | 99 | f007_002 | - | FES | 24308 NA PS3 .VME zip | ok | no Mitsuru |
| `gf-p3v-15539-Save8-11-19` | 11/19 evening | 64 | f014_003 | - | P3 orig. | 15539 NA X-Port .xps | ok | n/a (place) |
| `gf-p3v-15541-Save10-12-2` | 12/2 evening | 64 | f007_002 | - | P3 orig. | 15541 NA X-Port .xps | ok | no Mitsuru |
| `gf-23592-Save0-12-30` | 12/30 evening | 99 | f007_002 | - | FES | 23592 NA PS3 .VME zip | ok | no Mitsuru |
| `gf-p3v-18119-Save2-12-30` | 12/30 evening | 67 | f007_002 | - | P3 orig. | 18119 NA CodeBreaker .cbs | ok | no Mitsuru |
| `gf-p3v-23524-Save0-12-30` | 12/30 evening | 99 | f007_002 | - | P3 orig. | 23524 EU X-Port .xps | ok | no Mitsuru |
| `gf-p3v-15542-Save11-12-31` | 12/31 afternoon | 68 | f007_002 | - | P3 orig. | 15542 NA X-Port .xps | ok | lounge event |
| `gf-23592-Save1-1-1` | 1/1 dark hour | 99 | f032_002 | Mitsuru, Yukari, Aigis | FES | 23592 NA PS3 .VME zip | ok | CRASH (Elizabeth request) |
| `gf-24308-Save7-1-6` | 1/6 afternoon | 99 | f007_002 | - | FES | 24308 NA PS3 .VME zip | ok | CRASH (font glyph pool) |
| `gf-24308-Save8-1-10` | 1/10 evening | 99 | f007_002 | - | FES | 24308 NA PS3 .VME zip | ok | fight won |
| `gf-p3v-15543-Save12-1-21` | 1/21 evening | 76 | f007_002 | - | P3 orig. | 15543 NA X-Port .xps | ok | no Mitsuru |
| `gf-17345-Save1-1-31` | 1/31 afternoon | 99 | f007_002 | - | FES | 17345 NA PS3 PSV zip | ok | lounge event |
| `gf-24308-Save9-1-31` | 1/31 afternoon | 99 | f007_002 | - | FES | 24308 NA PS3 .VME zip | ok | lounge event |
| `gf-p3v-15544-Save13-1-31` | 1/31 afternoon | 77 | f007_002 | - | P3 orig. | 15544 NA X-Port .xps | ok | lounge event |
| `gf-17130-Save0-1-31` | 1/31 dark hour | 99 | f032_002 | Mitsuru, Yukari, Aigis | FES | 17130 NA CodeBreaker .cbs | ok | CRASH (Elizabeth request) |
| `gf-19847-Save0-1-31` | 1/31 dark hour | 87 | f032_002 | Akihiko, Yukari, Junpei | FES (PAL) | 19847 EU PS3 PSV zip | ok | CRASH (Elizabeth request) |
| `gf-21868-Save0-1-31` | 1/31 dark hour | 99 | f032_002 | - | FES | 21868 NA MAX .max | ok | fight won |
| `gf-22900-Save0-1-31` | 1/31 dark hour | 76 | f032_002 | Mitsuru, Akihiko, Yukari | FES | 22900 NA PS3 .VME zip | ok | CRASH (Elizabeth request) |
| `gf-22900-Save2-1-31` | 1/31 dark hour | 92 | f032_002 | Koromaru, Aigis, Akihiko | FES | 22900 NA PS3 .VME zip | ok | CRASH (Elizabeth request) |
| `gf-23592-Save2-1-31` | 1/31 dark hour | 99 | f032_002 | Mitsuru, Koromaru, Aigis | FES | 23592 NA PS3 .VME zip | ok | fight won |
| `gf-24308-Save0-1-31` | 1/31 dark hour | 99 | f032_002 | Mitsuru, Yukari, Koromaru | FES | 24308 NA PS3 .VME zip | ok | CRASH (Elizabeth request) |
| `gf-24308-Save2-1-31` | 1/31 dark hour | 99 | f032_002 | Mitsuru, Yukari, Koromaru | FES | 24308 NA PS3 .VME zip | ok | CRASH (Elizabeth request) |
| `gf-p3v-15492-Save1-1-31` | 1/31 dark hour | 99 | f032_002 | Akihiko, Aigis, Junpei | P3 orig. | 15492 NA MAX .max | ok | fight won |
| `gf-p3v-15756-Save0-1-31` | 1/31 dark hour | 99 | f032_002 | Mitsuru, Aigis, Yukari | P3 orig. | 15756 NA CodeBreaker .cbs | ok | fight won |
| `gf-p3v-23527-Save1-1-31` | 1/31 dark hour | 99 | f032_002 | Yukari, Junpei, Ken | P3 orig. | 23527 EU X-Port .xps | ok | fight won |
| `gf-24308-Save1-3-3` | 3/3 evening | 99 | f007_002 | - | FES | 24308 NA PS3 .VME zip | ok | no Mitsuru |
| `gf-24308-Save10-3-3` | 3/3 evening | 99 | f007_002 | - | FES | 24308 NA PS3 .VME zip | ok | no Mitsuru |
| `gf-p3v-23530-Save2-3-3` | 3/3 evening | 99 | f007_002 | - | P3 orig. | 23530 EU X-Port .xps | ok | no Mitsuru |
| `gf-p3v-15545-Save15-3-4` | 3/4 evening | 92 | f007_002 | - | P3 orig. | 15545 NA X-Port .xps | ok | no Mitsuru |
| `gf-18286-SaveG0-3-31` | 3/31 evening | 82 | f004_010 | pc ids 2,5,9 | FES, Answer | 18286 NA PS3 PSV zip | ok | n/a (place) |
| `gf-19292-SaveG0-3-31` | 3/31 evening | 81 | f004_010 | pc ids 5,4,2 | FES, Answer | 19292 NA CodeBreaker .cbs | ok | n/a (place) |
| `gf-19847-SaveG6-3-31` | 3/31 evening | 83 | f004_010 | pc ids 2 | FES (PAL), Answer | 19847 EU PS3 PSV zip | ok | n/a (place) |
| `gf-22900-SaveG0-3-31` | 3/31 evening | 25 | f004_010 | - | FES, Answer | 22900 NA PS3 .VME zip | ok | n/a (place) |

*Source notes (the uploaders' own descriptions, `description.txt` of the archive):* 17221 "first day of the Yakushima vacation, NG+, PLv 99"; 17345 "last day, before entering Tartarus, all S.Links maxed";
17130 / 21868 "final save, max stats" / "The Journey NG+ Hard Mode" (difficulty 2); 22900 "two saves at the final battle, two NG+" (a PS3 PS2-Classics card of the same four slots plus a fresh Answer start);
23592 "4th save NG+, compendium 89%"; 24308 "slot 1: 1/31, PLv 99 with the Lucifer Blade ... slot 4: NG+" (a **12-slot PS3 card: the one ladder through the year**: 7/20, 9/3, 11/16, 1/6, 1/10, 1/31, 3/3);
18286 / 19292 "save before the final boss of The Answer"; 19847 PAL "The Journey and The Answer"; rojotrece's original-Persona-3 series (X-Port, 15534-15545) "Data 03 .. Data 15" at every month of the story;
18119 "12/30 saved one day before you determine your ending"; ColdDesire's "Weapon" series (23522-23530 and the same files as `.max` / `.sps` / `.xps`: 12/30, 1/31, 3/3 original-Persona-3 PAL saves).

## Social Links of the fixtures (w3routes, 2026-12-08)

`python tools/p3/slscan.py --summary` (or `FIXTURE.save.tar ...`) reads the Social Link block (save record 3, `DatSocialLinkBlock`, 0x508 bytes) and the flags (record 0x11) of every fixture on the local machine: the date, **the links with a rank-up due** (flag `0x400 + link * 0x20 + rank` of the next rank), **the reversed links** (flag `0x900 + link`; 20 of the community saves have one: Kenji + link 19 in 9 of them, link 13 in 5) and the ranks of the 30 links (`T` = 10). The link ids and what the routes made of them: docs/p3/INPUT-SCRIPTS.md "Daily life"; the traced coverage: names/trace/w3/README.md.

## What the smoke test found

Linux, `P4PC_TURBO=2`, one run per fixture (`<evidence>/`):

* **Load + control + COMMAND menu + walk: 52 of 52** (the four 3/3-3/4 saves have no menu, as the game; the 4/7 saves are New Game+ "new cycle" data: LOAD GAME starts the New Game+ sequence, so `smoke-community.route` plays it to the name entry only and `smoke-newgameplus.route` takes it through the difficulty, the opening event and the name entry to the dorm lobby: **8 of 8 on Linux and win64, 14,642 flips on both**, the carried-over PLv 88-99 hero in the party).
  **win64 under Wine (`rrun.sh --win64`, <shared-host> / <build-host>): 52 of 52, and every row (what was reached, the flip of the end, the last state line with the date and the party) is equal to the Linux row.**
* **One Tartarus fight, won: 9 saves** (`rd-u38az6-0826` and `rd-u38az6-1102`, the two authentic PLv 32 / 47 Dark Hour saves, `gf-21868`, `gf-23592-Save2`, `gf-24308-Save8`, `gf-p3v-15492`, `gf-p3v-15537` (10/3 evening: from the lounge by Mitsuru's menu), `gf-p3v-15756`, `gf-p3v-23527`):
  the Entrance, the Clock gate, the stairs, a Shadow touched first, Attack, the result screens and the Shuffle Time card, control back on the floor. On win64 the same nine win the fight at **the same flips as Linux**
  (1,976 / 1,978 / 4,434 / 1,800 / 5,034 / 2,358 / 2,897; the two Reddit saves 3,022 / 2,184) and the Elizabeth-request crash happens there too (`gf-24308-Save0-1-31`, win64: access violation reading 0xdda, the same address as Linux; `win64/remote-w4b-24308Save0131.out` in the evidence directory).
* **BUG 1, SIGSEGV when a Shadow dies while an Elizabeth request is active (7 of the 12 Dark Hour saves).** `btlActionInitStateDead` -> `datRequestCountEnemyDefeat` (`g_data_2.c`: for each of the three `requestSlots[i].value != -1`) ->
  `fclShopRequestWantsEnemyDefeat` (`fclShopMisc.c`) reads `gFclShopSlots[slot]` (0x007cd8f0), which is **NULL** in the port: fault address = `slot * 0x40 + 0x1a` (slot 55: 0xdda, 83: 0x14da, 53: 0xd5a, 6: 0x19a).
  The decomp has no writer of the pointer or of `gFclShopSlotCount` (0x007cd8f4). Repro: `gf-24308-Save0-1-31` + `smoke-fight.route` (flip ~1740). Saves with all slots -1 (the vanilla-transplanted 1/31s, 21868) fight fine. an earlier batch has it.
* **BUG 2, SIGSEGV in the font code on a message page** (`gf-24308-Save7-1-6`, 1/6 afternoon, 1F lounge, deterministic): after `lib/lounge_reenter.route` a lounge message opens (flip 1380), Cross (1418), then
  `frFontCreateGlyphNode` (`_frFont.c`: `glyph = fmGslContPopNode(gFrFontManager.glyphPool)` is NULL, `K_Assert` falls through, `glyph->character` writes at 0) from `frFontBuildTextSimple` / `itfMesMngRequestMessage`: the glyph pool
  is exhausted (a leak across pages, or a very long page). The same save on 11/16 (Save6) does not crash, and **the win64 build under Wine plays the same route through** (`smoke-fight.route`
  from this save: the lounge message, then `no-mitsuru` at flip 5,882): a Linux-i386-only difference. **Fixed (docs/p3/bug-classes.md class 29): not the pool and not a leak, a stack overflow of retail's own: the hero-name message tag `itfMesCmdInsertHeroFamilyName` prints the 8-byte first name 'Yuki' (+ NUL) into `char text[8]`, which retail's frame hides (the caller's dead `$s0` save slot) and the i386 frame turns into the low byte of the dispatcher's saved `%esi` (its text pointer): the dispatcher re-read the command stream until the 1,024 glyphs were out. Three rows of `config/mirror_fixes_late.txt` enlarge the buffers; the retail oracle uses 20 / 45 glyphs for the same message and so does the fixed port.**
* Not bugs (routes, nothing is wrong with the game state): four lounge saves time out in `lib/lounge_reenter.route` ("talk until field=f007_002 control": on 1/31 the dorm door leads to the Command Room, f007_006,
  three saves; the 12/31 one stays in the lounge with an event); 15 lounge saves stop at `no-mitsuru` (neither the sofa nor the armchair spot of 6/6 gives Mitsuru's menu: who sits where, and who takes you to Tartarus after Fuuka joins,
  is a per-day schedule that `lib/tartaros_mitsuru_try.route` does not know; it worked on 10/3 evening).
* The state log's `date=M/D` and the script's `date=` stopped at July (`d < 87 ? 6 : 7`): a 1/31 save logged `7/215`. Fixed in `src/platform/pad/input_script.c` (April 5 = day 0 .. 3/31 = 360, February 28 days).

## Coverage of the year (the gap list)

Existing fixtures end at **7/6** (`dorm-7-6-evening-strong2`, PLv 16; the 7/7 operation's door needs a party of three). The community saves add, by date (full moons: 7/7 Hierophant + Lovers, 8/6 Chariot + Justice, 9/5 Hermit,
10/4 Fortune + Strength, 11/3 Strega + Hanged Man, 12/2 Ryoji, 12/31 the choice, 1/31 Nyx; the Megami Tensei wiki "Full Moon Operations"):

| stretch | saves (PLv) | gap |
|---|---|---|
| 7/7-7/19 | none | the 7/7 operation, the school's last days before the break: nothing between the existing 7/6 and 7/20 |
| 7/20 Yakushima | 7/20 (28 original-P3; 99 FES x2) | |
| 7/21-8/3 | none | |
| 8/4-8/26, 8/6 operation | 8/4 (30), 8/26 afternoon (34, original-P3) and Dark Hour (32, authentic FES) | the 8/6 operation lies between them; 8/5-8/25 |
| 8/27-9/10, 9/5 operation | 9/3 evening (99 FES), 9/11 evening (40) | 8/27-9/2, 9/4-9/10 |
| 9/12-10/3, 10/4 operation | 10/3 evening (45), the evening before | 9/12-10/2 |
| 10/5-11/1, 11/3 operation | 11/1 afternoon (51), 11/2 Dark Hour (47, authentic FES: the night before) | 10/5-10/31; the 11/3 operation itself |
| 11/16-11/19 | 11/16 (99 FES), 11/19 evening (64), Kyoto trip (f014_003) | 11/4-11/15, 11/20-12/1 |
| 12/2-12/31 | 12/2 evening (64), 12/30 (67, 99 x3), 12/31 (68) | 12/3-12/29 |
| January | 1/6, 1/10 (99 FES), 1/21 (76), 1/31 (many, PLv 76-99: the lounge, the Dark Hour at the Entrance) | 1/1-1/5, 1/7-1/9, 1/11-1/20, 1/22-1/30 |
| 2/1-3/2 | (the game skips February) | |
| 3/3, 3/4 | free day (original-P3 x3, FES 99 x2), no menu | |
| 3/31 | The Answer (`SaveG0`): PLv 25 start, 81-83 before its last boss | The Answer's story between them |

Every month of July-January has at least one save; **no month is uncovered, but the stretches between the dates above are**, and the PLv 28-92 original-P3 series is the realistic one (the FES NG+ saves are PLv 99 with
maxed Social Links). What the routes still need: the 7/7 operation from the existing fixture; Tartarus from the lounge after the summer (Mitsuru's spot, Fuuka's menu); the Command Room days (12/31, 1/31).

## Test status and where the evidence is

Evidence: `<evidence>/` (the TSV and the `.out` of the sweeps, the crash logs, the commands). Linux i386 on <shared-host> / <build-host>; win64 under Wine on <shared-host> / <build-host> (`rrun.sh --win64`).
`tools/p3/saveimport.py selftest` needs no game data. The route files are state-keyed (docs/p3/INPUT-SCRIPTS.md): no coordinates other than the ones `lib/` already uses.
