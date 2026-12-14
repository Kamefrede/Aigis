# The mod API's data layer: the generated schema (A1) and the patch planner (A2)

Status: **order 1, lanes A1 + A2** of the public mod API (lane the data-schema work, branch `a work branch` on `the mods branch`). **Planning only**: the
schema and the calculus exist, nothing is written to the game. The publisher that arms a planned data change is Agreement B's
(`MODAPI-CONTRACTS.md` §6), lane A3 (order 2). Until then every game start refuses a data package `UNAVAILABLE` (fail closed, never a
silently skipped edit), and `Data.Skills.Power` stays unavailable in `config/modapi/capabilities.tsv` for every target and profile.
Sources: `<work>/modapi3/DESIGN-v2.md` §2.6, §3.2, §3.4; review `<work>/an API review/REVIEW.md` §6.1 and §8 ("Generation and launch
corrections"); Agreement B v1 (binding). What exists for modders today: nothing; for the next lanes: the schema, the IR and the planner.

## 1. The schema (A1)

`tools/p3/modschema_gen.py` generates `config/modapi/schema/schema.txt` (canonical, tab separated; its sha256 is **the schema hash** every
data plan records) and from it `src/platform/mod/modschema_table.inc` (the planner's built-in schema). It reads the decomp **at the pin**
(the `decomp` submodule, gate 612 = `5979435`) and two curated files:

| Input | What is taken | Never |
|---|---|---|
| `include/GameIds/{skill,item,persona}Ids.h` | the id enums, **filtered** (below) | an assignment taken as an id because it is in the enum |
| `include/Battle/btlSkillData.h` | the `BtlSkillData` layout: each member's offset is computed from the types and must equal the header's `// 0xNN`; the size must equal the registry's stride | the C layout as writer authority (A3 validates the media's bytes) |
| `docs/data-tables-battle.md` (generated at the same pin) | the binding: `SKILL.TBL` (Journey) / `SKILL_F.TBL` (Answer), bank #1, `464 × 44`, struct `BtlSkillData`; the row count must equal `SKILL_ACTIVE_COUNT` | an address (the `0x7ce3f8` pointer is not the record) |
| `src/**/*.c` | the **readers** of every curated field (typed member reads: `gBtlSkillTable[..].power`, `skill->power` of a `BtlSkillData *`, a `(BtlSkillData *)` cast) | — |
| `config/modapi/schema/fields.tsv` (curated) | per field: member, product, struct member, write/read, range, **purpose, exact readers, test**, evidence | a writable field with any of purpose / readers / test missing (the generator fails) |
| `config/modapi/schema/constraints.tsv` (curated) | the cross-field constraints (§3) with their evidence | — |

**Id-enum filtering** (REVIEW §8: 628 / 1,006 / 259 assignments are not usable ids). The generated headers end with a block of commented
bounds (gen_game_ids.py appends them); every name in it is a `count` (`*_COUNT`), a `range-end` (`*_END`: one past the last id) or a
`range-bound` (`*_FIRST` / `*_LAST`: `ITEM_FIRST = 4000` is not an index). Among the ids: an `alias` is a second name of one value; an
`unnamed` row has no text of its own (`SKILL_008`: no permanent key); a `sentinel` is a placeholder (`*_DUMMY`) or `SKILL_FOR_DEBUG`; a
`dup-text` row repeats an earlier row's text (`SKILL_MARAGIDYNE_050`: usable, but its name is ambiguous, so its key carries the id suffix
of the generated identifier); a `gap` is a value of a range nobody assigns. At gate 612:

| Family | Assignments | Usable ids (of them repeated text) | Filtered |
|---|---:|---:|---|
| skill | 628 | 494 (84) | 2 count, 1 range-end, 1 range-bound, 1 sentinel, 129 unnamed |
| item | 1,006 | 736 (0) | 6 count, 6 range-end, 6 range-bound, 10 sentinel, 242 unnamed |
| persona | 259 | 190 (0) | 1 count, 2 range-bound, 66 unnamed |

Keys are permanent and separate from names and numbers: `skill/agi`, `item/weapon/imitation_katana`, `persona/orpheus`. A skill id from
`0x1d0` (`skill/resist_slash`) is a passive: it has a name and attributes but **no SKILL #1 row**, so no `Power`.

**The fields of this pin** (`schema.txt` `field` rows):

| Field | Member | Access | Range | Readers at the pin (the generator finds exactly these) |
|---|---|---|---|---|
| `Power` | `data.skills.power` (SKILL #1 +0x12, s16) | **write** (planned; armed by A3) | −32768..32767 + constraints | `datCalcCalcDamage` (datCalc.c:1700), `datScriptEvalTerm` (datScript.c:235, term 19), `datIsMaxPercentFullHealSkill` (g_data_2.c:1496) |
| `EffectKind` | `data.skills.effect_kind` (+0x11) | read (constraint input) | 0..255 | 8 functions |
| `Flags` | `data.skills.flags` (+0x00) | read (constraint input) | 0..255 | 25 functions |
| `SpPower` | `data.skills.sp_power` (+0x16) | read (no exposure row yet) | s16 | 2 functions |
| `Name` | `data.skills.name` (MSG.TBL #1, 19 bytes) | read (A4 adds it) | — | — |

Only Journey is bound (`skills.journey`); `skills.answer` is in the schema with `available=no` (Journey and The Answer are not
substitutes, Agreement B v1 item 4). A typed-read scan does not find a raw-offset read; that is why every writable field also needs a
game test (A3: example 01's controlled Agi hit against the control).

**Revisions and the diff.** `schema.txt` starts with the pin, the generator revision and four revisions (`ids`, `layout`, `binding`,
`semantic`: a hash of each section), so a pin bump says which part moved. **Regenerate at every pin bump** and review the diff:

```
git show HEAD:config/modapi/schema/schema.txt > /tmp/old-schema.txt
python tools/p3/modschema_gen.py --diff /tmp/old-schema.txt               # regenerate from the new pin and print what changed (+/- rows: ids, layout, fields, readers, constraints)
python tools/p3/modschema_gen.py --check                                  # CI (modproof_host.sh): stale = exit 1; without decomp/ it checks the table against schema.txt
python tools/p3/modschema_gen.py --selftest                               # the filters and checks on synthetic headers (CI)
```

A new or vanished reader of a writable field **fails** the generator until the curated reader set is reviewed (a writable field never
silently gains a consumer). A removed or renamed id shows as `-`/`+` rows; old packages naming it are refused `DATA_KEY` by name.

## 2. The patch IR and the planner (A2)

Data packages are planned by **the existing launch planner** (`src/platform/mod/modplan.c`): one resolver for whole-file layers, rules
packages and data patches, one canonical plan, one load order (`requires`/`after`/`before`, then rank, kind, id). A data package is a
source of kind `data` whose operations are the **typed patch IR** that `data/*.toml` and `data.luau` lower to (the lowering is the D1
tool's; the IR is the contract):

```
patch SERIAL ROW FIELD OP VALUE [at=FILE:LINE] [expect=V] [exclusive]      OP = set | add | scale (N/D) | atLeast | atMost
```

The planner computes **from the pristine values only** (`pristine ROW FIELD=V`; the gate reads them from the media at prepare, A3), on
every plan, so adding and removing a package gives the earlier plan back byte for byte (no reapplication to patched data).

**Per (row, field), in this order** (REVIEW §6.1, DESIGN-v2 §2.6):

1. **D4 winner among distinct `set` values.** Equal set values coalesce (every setter is credited). Two packages setting different
   values is `CONFLICT_FIELD` unless the input carries the player's **recorded pick** for exactly that conflict set. One package setting
   one field to two values is its own error (`INPUT`). An `exclusive` operation and any other package touching the field is
   `CONFLICT_FIELD` with no pick (an inseparable bundle has one owner).
2. **The exact product of every `scale`** (bounded rationals, |N|, |D| ≤ 10^6, reduced as they multiply), applied to the base with
   **one truncation toward zero** at the end: `5 × 3/2 × 2/3 + 1 = 6`, not 5.
3. **The exact signed sum of every `add`**: two independent `add 2` mean +4.
4. **The clamps**: the highest `atLeast`, the lowest `atMost`; crossed bounds are refused naming both packages.
5. **The schema range** of the field: outside it is refused (`DATA_VALUE`), never clamped or wrapped. Overflow of any exact intermediate
   (64-bit, checked) and a zero denominator are refused.
6. **The cross-field constraints** on the merged rows (§3).

Each patch is also checked on its own first: the row key exists and is an addressable id (not unnamed, sentinel, alias, count or bound),
the skill has a SKILL #1 row, the field exists and is writable, `set`/`atLeast`/`atMost` values are in range, `expect=` equals the
pristine value (else `DATA_STALE`: made for other data), serials are unique per package. `new:` rows are `UNAVAILABLE` (zero
allocatable until F8). A plan input naming another schema hash (`schema SHA256`) is `DATA_STALE`; a scenario other than `journey` is
`UNAVAILABLE`.

**D4 picks are consent, `after` is order.** A conflict refusal prints the **conflict digest**: sha256 over the schema's binding and
semantic revisions, the scenario, the row, the field, the pristine value and every setter's (package id, version, value), sorted by id.
The launcher asks the player once and records `choice ROW FIELD DIGEST OWNER` in the lock; the winner's value is then the base and every
other package's `add`/`scale`/clamps still apply (`--explain` marks the losing set "not picked"). A third entrant, a new version of a
setter or a changed value gives another digest: the pick is **asked again** (the refusal says so). A pin bump that only moves ids or
readers keeps the binding/semantic revisions and the picks. A package that loads after every other setter by its own `after` /
`requires` (or their `before`) is only the **suggested default** in the prompt ("the launcher suggests its value"); it never resolves the
conflict (owner decision D4 as corrected by DESIGN-v2 change 9).

**The canonical plan.** A plan with no data source keeps its exact bytes (the 26 earlier corpus cases have the same plan and content
hashes as before this change). With one, before `end`:

```
data 1 <schema sha256> journey                           the data format (MP_DATA_FORMAT) and the schema
patch <ord> <serial> <row> <field> <op> <value> <expect|-> <exclusive|->    every operation in canonical order: row, field, load position, serial
at <ord> <serial> <file:line>                            support only: in the full plan, not in the content closure
pristine <row> <field> <value>                           every pristine value the plan read
value <row> <field> <pristine> <final> <ords>            every resolved value and its contributors
choice <row> <field> <digest> <owner>                    a recorded pick the plan used
```

The content closure (save compatibility) has the schema, the normalized operations, the pristine values and the results; a moved source
line changes the plan hash only. `p3pc --orpheus-mods plan --explain --input FILE` (or `modplan_test --explain FILE`) prints each value as
`pristine -> final` with every contribution, and for a conflict the exact `choice` line the launcher would record.

**Refusal codes** (appended after the gate's, earlier codes keep their numbers): `CONFLICT_FIELD`, `DATA_KEY`, `DATA_VALUE`,
`DATA_SEMANTIC`, `DATA_STALE`, `UNAVAILABLE`; `INPUT` and `LIMIT` as before. Every refusal names the packages, the row, the field, the
values and the source lines (`a.mod (set 60 at data/skills.toml:3); b.mod (set 80 at data/balance.toml:12)`). The first refusal in
canonical order is the one reported, independent of the input's order.

## 3. Cross-field constraints (`constraints.tsv`)

| Id | When (merged row) | Rule | Why (decomp at the pin) |
|---|---|---|---|
| `power.percent` | EffectKind 8, 9, 10, 11 | 0..100 | datCalc.c:1727-1740, 1781-1794: `(current or max × power) / 100` |
| `power.random` | EffectKind 15 | 1..32767 | datCalc.c:1724 `datCalcRand(power)` |
| `power.signed` | EffectKind 1, 2, 3, 4, 5, 12, 13, 14 | 0..32767 | a negative power is not "less damage" (REVIEW §6.1) |
| `power.unread` | EffectKind 0, 6, 7, 16 | unchanged | datCalcCalcDamage does not read power for these kinds |
| `power.weapon` | Flags has 0x2 and EffectKind 1, 2, 12, 14 | unchanged | datScript.c:231-233: term 19 reads the attack stat for weapon skills |
| `power.fullheal` | EffectKind 11 | `sameclass 100` | g_data_2.c:1490-1500: 100 is the full-heal class `pb_main.c` tests |

A constraint whose inputs (e.g. the row's pristine `EffectKind`) are missing refuses the plan (`INPUT`): the planner never guesses a row.

## 4. Tests

- **Host corpus** (`tools/p3/tests/modgate.sh`, x64 / lx / w64; the CI test script runs the same corpus): 36 `data-*` cases next to the
  26 earlier ones, **6 positive** (`data-ok-*`: example 01's Agi set, the full calculus from three packages, coalescing, a recorded
  pick, heal constraints that hold, a data package beside files + textures + rules) and **30 negative** (`data-refuse-*`: conflict,
  conflict with `after`, stale pick by a third entrant and by a new version, exclusive, self-conflict, duplicate serial, unknown row,
  unnamed row, sentinel, passive, count, read-only, unknown field, range, final range, zero denominator, crossed bounds, overflow, the
  four semantic constraints, stale expect, stale schema, unavailable without planning, The Answer, a new row, no pristine value, a
  missing constraint input). Each case has a **golden plan** (`.golden`, byte for byte on every target: golden inputs -> golden plans)
  and is planned again reversed and in 24 shuffles of its sources, files, **patches, pristine rows and picks**: the plan, the content
  hash, the code and the refusal text must not change. Units: `5 × 3/2 × 2/3 + 1 = 6`, one truncation (7 × 1/2 = 3), +2 +2 = +4,
  clamps, rebuild from pristine (add a package, remove it: the first plan again), a moved source line keeps the content hash,
  `UNAVAILABLE` without planning, overflow, a plan without data keeps its bytes.
- **Schema**: `modschema_gen.py --check` in `modproof_host.sh`; the generator fails on a layout offset mismatch, a stride/count
  mismatch with the registry, an unknown bound, a duplicate key, a writable field without purpose/readers/test and a changed reader set.
- **Game** (`config/modapi/proof/o1-data.json`, `tools/p3/modproof.py run --increment the data-schema work`): the planner is linked into every game,
  so the release-evidence set proves the change is invisible there (compiled-out, hard-off with hostile stale selectors, safe, armed
  pass-through, the demo's intended change, player profile, bad package; runtime failure and rollback as at 0b); `intended-data` is
  UNAVAILABLE (no game build plans data) with the corpus as its proof. Results: MODAPI-PROOF.md.

## 5. Not done here (honest limits)

- **No game effect**: no publisher, no read fence, no media read of pristine values (A3); the gate never builds a data source, and if one
  reached the planner without `data_planning` it is refused, never skipped.
- One writable field (`Power`, Journey). Lists (`append/remove/replace` by unique pristine slot), groups (`group:` expansion on pristine
  membership), names/text spans (A4, F9) and every further field need their own exposure rows, reader sets and tests.
- The reader scan finds typed reads only. Formula slots (`datScriptRunFormula`) read Power through term 19 in whatever formula the
  table selects; the game test of A3 is what proves the consumed effect.
- The TOML/`data.luau` lowering to the IR, the launcher's pick prompt and the lock file format are D1's and the launcher's; this lane
  defines the IR lines, the digest and the `choice` record they must produce.
- Pristine values in the corpus are test inputs shaped like the media's, not retail data (no disc data in the repository).
