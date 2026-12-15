# orpheus-mods: the author tool (order 1, lane D1 data-only + docs stubs; owner decisions N3, N4; order 2, lane the file-mod tool work: whole-file mods, play, the frozen tool)

Status: **order 1, lane the tool work** (branch `a work branch` on `the mods branch` + `a work branch` + `the proof harness branch` 48d01e1). The
no-gameplay deliverable of owner decision N3: a checker, a before -> after preview from the player's own disc, the plan explanation with
the D4 pick prompt, a packer and generated docs, **with no game change at all** (no file under `src/`, `include/` or `cmake/` changes).
Sources: `<work>/modapi3/DESIGN-v2.md` §4 (tooling), §2.6 (data layer), §6 + §7.3 N3/N4; REVIEW §1 (examples), §6.1 (calculus), §8
row 1; stage-0 review `<work>/stage0rev/REVIEW.md` §5 item 4 (the tool work exit criteria).

## 1. What it is

`tools/p3/orpheus_mods/` (Python 3.11+, standard library only; `python tools/p3/orpheus_mods COMMAND`, or the single file
`orpheus-mods.pyz` that `orpheus_mods bundle OUT` makes with the schema and the catalogue inside, for the release). No Orpheus build is
needed to run it.

| Command | Does |
|---|---|
| `new NAME [--template number\|names\|countdown]` | a mod folder from a template: `number` is the two-file Agi mod (`mod.toml` + `data/skills.toml`), `names` example 05, `countdown` example 06. No `Play.cmd` (launch scripts are made on the player's machine and never packed: `play` is order 2) |
| `check [MOD...] [--disc ISO]` | parses `mod.toml`, `data/*.toml`, `text/*.toml`, scans scripts; lowers the data patches to the IR of `docs/p3/MODAPI-DATA.md` §2; plans them with the game's planner (below); prints every problem as `SEVERITY mod file:line text [CODE]` with a suggested fix; refuses every member this build does not offer for (target, profile) **by name, with the lane that adds it**; previews each patched value `pristine -> final` from the disc with the rules the game checks and how to undo it |
| `plan [MOD...] --explain [--pick ROW FIELD MOD]` | what combines, in which order, who wins each value and why (the game's own `--explain` text, byte for byte), the D4 prompt in text form, and `--pick` writes the player's choice record `choice ROW FIELD DIGEST MOD` to the choices file; `plan --input FILE` plans a raw plan input as `p3pc --orpheus-mods plan --input` does |
| `pack [MOD]` | a reproducible zip (sorted entries, fixed dates) of the mod's own files only with `orpheus-pack.txt` (each file's sha256) and the package digest (sha256 of that manifest); refuses launch scripts, programs, `files/` (whole game files), game data and saves, links, case aliases, oversize; refuses a mod with errors |
| `doctor [MOD...]` | Python, data schema and catalogue identity, disc identity, profile/target, common mistakes (unpacked into an extra folder, `.toml.txt`, a downloaded `Play.cmd`, UTF-16, case of folder names); paths hidden unless `--show-paths` |
| `docs --out docs/mods [--check]` | generates `docs/mods/` (below); `--check` = CI |

Exit codes: 0 = fine (check: playable in this Orpheus), **3 = valid but not playable yet** (planning and preview only: today every data
member), 1 = refused, 2 = usage. `--profile` defaults to **player** and is always explicit in the tests (stage-0 review: never infer a
profile); `--target` defaults to the machine.

## 2. The planner: the game's answers, not a second resolver deciding Play

`planner.py` is a line-by-line port of `src/platform/mod/modplan.c` (input parser, resolution order, refusal texts, canonical plan and
closure, hashes, `--explain`), reading the schema from `config/modapi/schema/schema.txt` (its sha256 is the `MS_SCHEMA_SHA256` of the
game) and the catalogue from `config/modapi/capabilities.tsv`. It never decides Play: the game plans again at boot and its answer wins.
Two guards keep the two equal:

- **Parity test** (`tools/p3/tests/orpheus_mods/parity.py`, `tools/p3/tests/orpheus_mods.sh` per target): the C planner
  (`modplan_test --explain`, `MODPLAN_CANONICAL=1`: what `p3pc --orpheus-mods plan --explain --canonical --input` prints) and the port
  plan the whole planner corpus (62 cases), every plan input the tool's cases lower (39) and a seeded fuzz set (1,000: valid and
  invalid rows, fields, operations, values at and past every bound, scales, expectations, exclusive patches, real and stale picks,
  relations, ranks, some file/rules sources and malformed lines); exit code, explain text, canonical plan and parse errors must be
  byte-identical. A difference is a bug in the port.
- **`--game-planner CMD`** (`check`, `plan`): the same lowered input through the game's planner at run time (`"p3pc --orpheus-mods plan
  --explain --canonical --input {}"` or `"modplan_test --explain {}"`); any difference is `GAME_PLANNER_DIFFERS` and the tool's answer is
  not trusted.

The lowering (`lower.py`): `data/<table>.toml` (the file name picks the table; `[Skills.Agi]` / `[Journey.Agi]` name it explicitly), a
section is a row by name (`[Agi]`, matched to the permanent key `skill/agi`; a name several rows share is a warning naming the keys) or
by key (`["key:skill/agi"]`); `Field = v` is `set`, `Field.set/.add/.scale = "N/D"/.atLeast/.atMost`, `Field.expect = v` (the disc value
the author saw: `expect=`), `exclusive = true` on a section; serials in file order, `at=FILE:LINE`; dependencies `needs`/`after`/`before`/
`conflicts` become `requires`/`after`/`before`/`incompatible`. The pristine values are the disc's (`disc.py`: ISO 9660 -> `BTL.CVM`
(0x1800-byte CVMH header + ISO 9660) -> `BATTLE/SKILL.TBL` bank #1, the layout of `schema.txt`; names from `MSG.TBL` bank #1; identity
by the executable's SHA-1 as `check_iso.py`); the plan's `disc` line carries the executable's sha256 as the gate's. Without a disc the
patches are still checked; the planner's "no pristine value" becomes the note `DISC_MISSING` and no hash is shown (no lock without media).

## 3. Availability (what `check` refuses by name)

From the catalogue: `Data.Skills.Power` (`data.skills.power`: lane A3) and `Data.Skills.Name` (`data.skills.name`: lane A4) are
unavailable on every target and profile, so every data mod ends **CHECKED, NOT PLAYABLE YET** (exit 3). Script members (`caps.PLANNED`,
DESIGN-v2 §3.3-3.8) carry the order and lane that will add them; providers in `uses` are checked against the catalogue for the profile.
Tables other than `Data.Skills`, fields without an exposure row, groups, new rows (F8), The Answer, `data.luau` (B1), `[settings]` (X24),
`[tables]`, dialogue (F9) and an unproven `save = "cosmetic"` are each refused with their own code. This lane adds **no catalogue row**:
the tool is not a member a package asks for, and `Mod:Has` needs the script host.

## 4. Docs and examples (N4)

`docs/mods/` is generated (`orpheus-mods docs`): index, getting started, commands, `members.md` (catalogue + planned members with
lanes), `errors.md` (every code with a real example from the test corpus), `data-skills.md` and one page per schema field with its when
badge, access, range, bytes, availability per (target, profile), purpose, readers, the constraints, and a **runnable example**
(`docs/mods/examples/pages/skills-*/`) with the exact `check` output (test pristine values). The three first-slice examples are corrected
in `docs/mods/examples/` (01 Stronger Agi, 05 skill names only, 06 countdown only; what changed: `docs/mods/examples/README.md`); the
E: originals stay as the design sketches.

## 5. Tests

- `tools/p3/tests/orpheus_mods/run_tests.py`: 78 golden cases (`cases/<name>/cmd`, the mod folders, `expected.txt` = stdout + exit of
  each command, `plan-input.txt` = the lowered IR): the examples, positive plans (calculus from three mods, coalescing, nested tables),
  the D4 flow (conflict -> prompt -> `--pick` -> OK -> a third entrant asks again; a wrong pick; a stale pick explained), `new`, `pack`
  (reproducible digest; refused contents; refused errors), `doctor`, `plan --input`; **the error corpus: every one of the 55 codes of
  `lower.ERRORS` has a case** (the runner fails on a code no case shows); `docs --check`; the bundled `.pyz` answers a case identically.
- `parity.py` (above). Test pristine values: `tools/p3/tests/orpheus_mods/pristine.txt` (shaped like the media's; Agi 40 is the decomp
  docs' public example), never disc data.
- `tools/p3/tests/orpheus_mods.sh` (in `modproof_host.sh`): the tests, then parity against the C planner built for x64, lx, w64 and w32.

**Results (12/13).** <shared-host>-vps, p4pc-ci image (Python 3.13), `orpheus_mods.sh x64 lx w64 w32` with 300 fuzz inputs: 78 cases ok, parity
401 inputs x 4 targets, 0 differ (evidence `<evidence>/remote-<shared-host>-orpheus_mods-4targets.log`). Windows (Python
3.12, gcc 64-bit modplan_test): 78 cases ok; parity 1,101 inputs (1,000 fuzz), 0 differ. Real disc (the maintainer's own Persona 3 FES USA
image, read only): the three examples and the Power page example checked with `--game-planner` = the C planner, no difference;
`Skills.Agi.Power 40 -> 60`, `Skills.Bufu.Power 40 -> 55` (`local-real-disc-checks.txt`). No modproof game run: no game byte changes
(`git diff --stat` of the lane over `src include cmake CMakeLists.txt` is empty), and until lane the proof runner revision lands a modproof PASS is smoke
only (stage-0 review §2).

## 6. Not done here (honest limits)

- No game effect and no game test: `play`, `test`, the dev inspector and hot reload are later lanes (D1 Play order 2, D3 order 3).
- Lists, groups, other tables and text spans wait for their schema rows; names are validated for bytes and ASCII only (A4 checks the
  font and every formatting buffer).
- Scripts are scanned for API members by pattern (strings and comments skipped), not parsed: the capability ceiling of DESIGN-v2 §2.4 is
  the script host's (B1/B2b). `data.luau` is refused, not run.
- The choices file is the tool's (`orpheus-mods.choices`); the launcher's lock format is not defined yet (stage-0 review: bound locks
  are withheld when media is absent).
- Python 3.11 must be present on the player's machine (owner question: ship the `.pyz` with an embedded interpreter, or build the tool
  in C on modplan.c for the release).

## 7. Order 2 (lane the file-mod tool work, D1/D2 + the the beginner test fixes): whole-file mods, `play`, one executable, runnable docs

Owner 12/14: file-mod compatibility ships early (v0.3.5) with every rules/script capability UNAVAILABLE for the player; this lane's file-mod
parts are written for that release. Base `b5d49da47` (the mods branch), branch `a work branch`. The novice baseline (`<work>/novice1/REPORT.md`,
0 of 6) named the gaps; each item below says which fix it is.

**The game's CLI names the files it will not read (fix 1).** `p3pc --orpheus-mods check` keeps its verdict line (scripts read
`^OK .* plan HEX content HEX`) and adds the count of files of the file layers (Aemulus folder, Reloaded-II mods) that replace a game file,
against the disc a start would mount (`--iso FILE`, `P4PC_ISO`, `iso` under `[game]`): `WARN` replaces `OK` (exit 3) when none does.
`plan --explain` adds "Files and the disc": every unused file with its reason and fix (archive-member folders grouped per folder:
"edits inside the disc archive X; only Aemulus's Build merges those"; one folder too deep; `.tbp`; `.flow`/`.msg`; `.pnach`; `.IRX`; not a
disc path) and "files added after this plan are not used". Code: `src/platform/mod/modgate.c` (`file_use*`, the CLI only; a start is
unchanged: its log already had `mods: replaces` / `holds edits inside the disc archive`). Test: `modgate_test cli-files 0..2` x
`check|plan` over a synthetic disc index (`P3GATE_TEST` hook), in `tools/p3/tests/modgate.sh`.

**The tool does the same for a folder of game files (fixes 1, 2, 4).** A folder without `mod.toml` (and without `data/*.toml`,
`text/*.toml`, `.luau`, or a `mod.toml` one level down, which stay the data checker's mistakes) is a whole-file mod:
`orpheus-mods check FOLDER [--disc ISO]` prints the game's lines with the game's words (`filemods.py` mirrors `file_use`).
`extract GAME/PATH --out FOLDER` copies a file from the player's own disc to its disc path (`--list NAME` finds paths; `disc.py keys()`
walks the ISO and the three CVMs as the game's VFS spells them), `edit FILE --at OFFSET --s16 V | --text T --size N` changes a copy with
before -> after (range and room checked; nothing changes on an error), `skills [NAME]` lists id, name, Power and their offsets. This is
the headless "Unpack Base Files" for one file; a headless Aemulus Build (`--build-packages`) is NOT done (it is a merge of archive
members: a later lane).

**`orpheus-mods play FOLDER` (D2).** Runs the game's `check` first (REFUSED stops; WARN stops unless `--anyway`), then a developer's start
(no mods arguments: `p3gate_classify` refuses dev for a manager's start) with `P4PC_MODS_DIR`, `P4PC_MODS_PROFILE=dev`, `P4PC_SAVE_DIR` = a
save folder of the run's own and `P4PC_MODS_STATE_DIR` = the run folder; after the game ends: the admission receipt (`admission.txt`) and
what changed (`mods: replaces` / `mods: the game reads` / the summary line of the log). The game decides everything; `play` only starts it.

**`--texture-dump FOLDER` + `texture-pack` (fix 5).** `p3pc --texture-dump FOLDER` is `P4PC_TEXTURE_DUMP` for one run (off in safe mode);
the dump now also writes `textures/p4tex-v1/pcsx2-names.txt` (`<P4TEX-V1 key> <PCSX2 name>`, computed at the dump with the texture pack's
own `p4gl_texreplace_raster_key`), and `orpheus-mods texture-pack DUMP KEY --out PACK` copies the PNG under that name: a one-texture
PCSX2-layout pack the existing reader matches (docs/p3/TEXTURE-REPLACE.md "Recolour one texture").

**One executable per platform, no Python (D1 packaging).** `tools/p3/orpheus_mods/freeze.py OUT --check`: PyInstaller 6.22.3 `--onefile`
(GPL-2.0-or-later WITH the Bootloader exception: the bootloader may ship inside a program under any licence; the tool stays MIT; CPython
PSF-2.0) with the four config/modapi data files inside; `--check` runs the frozen program over the 80 golden cases (`run_tests.py --tool`)
and every runnable docs example: the answers must equal the source tree's. Windows: Python 3.12.10, `orpheus-mods.exe` 8.6 MB, 80/80 cases,
9/9 docs commands. Linux x64: built in the p4pc-ci image (Python 3.13.5, the glibc floor of the game's own Linux build), 8.5 MB, 80/80,
9/9, and it runs outside the container (`env -i`) on the host. Piped output is UTF-8 on every system (a frozen program ignores
`PYTHONIOENCODING`).

**Runnable docs.** `tools/p3/tests/orpheus_mods/docs_examples.py` runs every ```` ```console ```` block of the player pages
(`docs/FIRST-MOD.md`, `docs/MODS.md`, `docs/p3/TEXTURE-REPLACE.md`): `$ orpheus-mods ...` lines and their exact output, in one scratch folder
per page, against a synthetic disc image it builds (ISO 9660 + three CVMs; SKILL.TBL and MSG.TBL at the retail sizes and bank layout with
Agi 40 at 0x532, its name at 0x2c7; zero bytes elsewhere; accepted only with `ORPHEUS_MODS_TEST_DISC=1`). Pages prepare inputs with
`<!-- docs-example: file PATH = TEXT -->` / `dump ...`. `tools/p3/tests/orpheus_mods.sh` runs it after the golden cases; `docs/mods/` stays
the generator's (`docs --check`). The `p3pc` lines of the pages are not run there (they need the game); their text is the
`modgate_test cli-files` strings.

**Docs (fixes 2, 3, 5).** `docs/FIRST-MOD.md` (new): how a file mod works, the what-lives-where table (skill power, skill name, shop price,
a dialogue line, the party panel; which work as file mods today and which need Aemulus's Build, a texture pack or the API), two worked
examples (Agi 40 -> 60 in SKILL.TBL at 0x532; Agi renamed in MSG.TBL at 0x2c7), what WARN means, sharing. `docs/MODS.md`: "whole files
only" (archive members, `.tbp`, `.flow`/`.msg`) moved to the top of "What does not work" with how to tell a raw package from a built output
and a runnable `check` example; the tested table has a "Raw package (no Build)" column (New Moon: tables only; Colorful Partypanel:
nothing read); the `check` section describes the count, WARN and `--iso`. `docs/p3/TEXTURE-REPLACE.md`: "Recolour one texture".

**`play` for data mods (the publisher work's interface).** A folder with mod.toml is lowered as `check` does and played through the data publisher:
the run folder gets `data-recipe.txt` (`orpheus-data-recipe 1` + the `schema`, `source data`, `patch`, `choice` lines of the lowered plan
input; no `pristine` lines) and the dev-profile start gets `P4PC_MODS_DATA` = that file, `P4PC_MODS_DATA_SHA256` = its sha256. A game
without the publisher answers OFF and play does not start. Checked with a stand-in game only (the publisher work not pushed yet); text patches come
from the publisher work's lower.py (`text.skill.name`).

**Proofs (real disc, <build-host>, Linux x64 f6d4a0368; evidence `<evidence>/`).** Gate host test x64/lx/w64: every line
ok incl. `cli-files 0..2 check|plan` (`remote-<shared-host>-modgate-x64-lx-w64.log`). `p3pc --orpheus-mods check/plan --explain` on the beginner test's raw
Colorful Partypanel: WARN 0 of 38, four archive folders named; TV.TXT: WARN; the Agi folder: 2 of 2 (`remote-<build-host>-p3pc-check-plan.txt`).
Battle route (the beginner test's): SKILL.TBL with Agi 40 -> 60 makes the first hit 34 -> 42 (control 34 with the same binary, dump on and off);
MSG.TBL with Agi renamed shows "Fire Spark" in the COMMAND menu's skill list (`remote-o2p-agi-*`). Texture dump of the battle route: 69
textures, `pcsx2-names.txt` with 69 names; five Tartarus floor/wall PNGs turned into a pack by `texture-pack`, inverted, played with
`P4PC_TEXTURE_PACK`: `5 found, 5 replacement uploads`, 78,315 pixels of the battle wheel shot changed (`remote-o2p-tex-battle*`). Interface
pictures (the party panel) are NOT in the dump at this commit: 2,222 uploads of unknown provenance are excluded (owner question; later
closed later: untraced interface uploads are dumped with origin `unknown`, a P4TEX-V1 key name and a `pcsx2-names.txt` line). `orpheus-mods play` (the
frozen Linux tool, hidden, one game slot): check OK 2 of 2, admission receipt `state armed, profile dev, mount committed`, the game read
SKILL.TBL and MSG.TBL (`remote-<build-host>-orpheus-mods-play.txt`).

**the beginner test (the the beginner test harness re-run against these docs and the frozen tool, 1.08 CU): 2 of 6, was 0 of 6.** Agi (first hit 34 -> 45) and
rename (the skill list) succeed in 8-9 steps; panel gives up correctly (the check's reason and FIRST-MOD's "not yet"); New Moon is
reported as partial with the reason instead of "works"; shop price and the dialogue line have no route yet (the API rows). Report:
`<work>/o2-play/novice2/REPORT.md`.
