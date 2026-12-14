# The mod API spike: proof (step 1 ABI-0 registry, step 2 E0a trace, the gate, stage 0a join)

What was run and what it shows, for [MODAPI.md](MODAPI.md). Evidence: `<evidence>/` (matrix directories,
summaries, run outputs), scratch in `<work>/modapi-e0/`. Every build and game run was remote (<build-host> / <shared-host> through
`tools/p3/matrix.py`, `rbuild.sh`, `rrun.sh`). Nothing was built or run on the maintainer's PC.

## Proof modes (names used everywhere below)

| Mode | What runs | How |
|---|---|---|
| **baseline** | the control: `origin/main` without the branch | matrix `--control` (66e0dca12 for gate 612; d0a3ddbb3 for the first pass at gate 601) |
| **compiled-out** | the branch with `-DP3_MODAPI=OFF`: no site placed, no host file compiled | `rbuild.sh --cmake -DP3_MODAPI=OFF` |
| **hard-off** | the branch as built (sites compiled in), no package named | matrix commit, no run environment |
| **identity** | the branch with package `proof.b`: provider `orpheus.noop` owns `damage.before_clamp` (always DEFER), observes battle.begin/end and the trace; every site live, the decision log on | matrix commit, `--run-env P4PC_MODS_PACKAGE=... P4PC_MODS_SHA256=... P4PC_MODS_TRACE=1` |
| **intentional-delta** | package `proof.c`: `orpheus.demo-damage` doubles party formula HP damage on enemies (purpose RESOLVE only), trace on | the same with the proof.c package |
| **negative control** | the inputs that must be refused or must fail: a wrong digest (refused → hard off), a faulty provider (withdrawn), drifted sites (build stops), broken trace logs (checker fails) | host test, generator self test, checker self test, the drift seen at gate 612 |

The earlier letters map as A = baseline, A′ = hard-off (the task's meaning), B = identity, C = intentional-delta.

The packages, exactly (`;`-separated text after `inline:`, digest = sha256 of those bytes):

```
proof.b  orpheus-mod=0;id=proof.b;version=1;provider=orpheus.noop;owns=damage.before_clamp;observes=battle.begin,battle.end,trace
         e2941945f069430a0ba2aba4db9d33ada8c8b39676188d46b51b08f4384c355b
proof.c  orpheus-mod=0;id=proof.c;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=trace
         483a214e04e34ebda086692ae29682ad52548b337d976dab60fde8689c316aa9
```

## Step 1: the ABI-0 registry spike

### Host and generator tests (no game)

`tools/p3/tests/modapi_host_test.sh` (p4pc-ci image) runs the following, all passing:

- `src/platform/mod/` built as a 64-bit and as a 32-bit program, which must give identical answers;
- `modapi_sites.py selftest`;
- `modapi_e0a_check.py --selftest`.

The host test covers:

- hard off (never enabled);
- the docs example extracted from MODAPI.md;
- refusal on a digest mismatch, an unlinked provider and an observer mismatch;
- canonical versions (refused: `-1 +1 01 0 4294967296 1x 0x10` and empty);
- ids (refused: `. .. a..b .a a. -a con nul.x com1 lpt9.mod Abc a/b`);
- the demo decision matrix (RESOLVE/UNKNOWN, HP/SP, party/enemy, setting on/off, scope closed, bounds);
- fail closed: a provider ERROR and an invalid ACCEPT each keep the value and withdraw the decision for good;
- the epoch is 0 outside a battle while the counter keeps counting;
- a nested RESOLVE is refused and the outer frame is restored;
- never-enabled vs refused-attempt state.

The generator self test checks that:

- a parameter rename isn't drift, and a retype is;
- context drift is detected; a duplicate marker is refused; an unknown name is refused;
- numeric suffixes are allowed; port hook lines and our own sites aren't counted as context;
- two neighbouring rows are both placed against the pristine text, in table order;
- an anchor under a preprocessor conditional is refused, and so is an owner that isn't compiled;
- `rekey-apply` writes nothing when one row refuses.

### Compiled-out = hard-off minus the sites (gate 601)

The `-DP3_MODAPI=OFF` build of 3e8b068 and an ON build were compared file by file (<shared-host>, `gen/decomp`). 874 of 883 mirror files
are byte-identical. The other 9 are byte-identical once the 35 inserted `/* p3mod:site */` lines and the declaration block are
removed. With the mod API compiled out, the mirror is exactly the one without it. This was measured at gate 601. The pass and the bridge are the same at 612, and the comparison wasn't rebuilt there. The manifest of that ON build is
`modapi_manifest-601.tsv` in the evidence directory.

### Identity on the route matrix

The routes, all `--strict` against baseline:

- **ng**: New Game → 4/18, the first battle;
- **visit**: Thebel 2F, two fights;
- **fn430**: the forced night: the 5F guardian with the All-Out Attack;
- **l10**: the Emperor and Empress boss;
- **shf0**: a fight plus Shuffle Time;
- **cfgcamp**: Config with the PC rows;
- **pic1**: first-battle screenshots on the GPU host.

For every route and target the matrix checks that it ends as specified, has 0 TRAP lines, has flip difference 0 across targets,
and has identical state lines and audio hash, both across targets and vs baseline.

| Pin | Mode vs baseline | Targets | Result | Evidence |
|---|---|---|---|---|
| gate 601 (3e8b068 vs d0a3ddbb3) | identity | lx, w32, w64, l64; 6 routes | **MATRIX PASS**, identical | `mx-B-1/` |
| gate 601 | identity, pictures | lx, l64; pic1 | **PASS**, 7 shots identical to baseline | `mx-B-pic/` |
| gate 601 | hard-off | lx, w32, w64, l64; 7 routes incl. pic1 | **MATRIX PASS**, identical, shots identical | `mx-Aprime/` |
| gate 612 (680fbca vs 66e0dca12) | identity | lx, w32, w64, l64; 7 routes incl. pic1 | **MATRIX PASS**, identical, 7 pic1 shots identical | `mx612-identity/` |
| gate 612 | hard-off | lx, w32, w64, l64; 7 routes incl. pic1 | **MATRIX PASS**, identical, 7 pic1 shots identical | `mx612-hardoff/` |

(pic1 l64 vs lx differs by one level in a few pixels on every build, baseline included: the matrix's KNOWN row for the 64-bit
Mesa driver. Each target is identical to its own baseline.)

### Negative control on the route matrix (gate 612)

The same proof.b text with a **wrong digest** (64 zeros), on ng, visit and fn430, lx and w64, `--strict` against baseline:
**MATRIX PASS, identical** (`mx612-negative/`). The log says `p3mod: package refused: digest mismatch ...; running hard off`. The
E0a checker refuses that log: no package line, no battle, no trace line. So a refused package is the retail-identical port, and
its log can't pass for a trace.

### Intentional delta (gate 601, lx)

proof.c on visit, fn430 and l10: the routes still end (exit 0, 0 TRAP) and the fights are shorter. visit ends at 3,727 flips
instead of 5,410, fn430 at 8,017 instead of 12,713, l10 at 33,885 instead of 36,508.

Every `damage.before_clamp` decision of the three runs was checked line by line against the rule: ACCEPT with out = 2 × in
exactly when the purpose is RESOLVE, the channel is HP, the source is a party unit and the target an enemy; DEFER with
out = in otherwise. 0 mismatches. The AI estimates (purpose UNKNOWN, party → enemy) DEFER.

Repeated at gate 612 on 680fbca (`mx612-delta/`, lx and w64): the same flips. The lx and w64 traces are identical event for event
(486, 990 and 1,049 events). The same 0 decision mismatches. The first difference from the identity trace is again the first
ACCEPT (events 37, 47, 48), and the spread draw right after it is identical.

Compared event for event with the identity trace of the same route, the **first** difference is the first ACCEPT in all three
routes (event 37, 47 and 48). The very next event, the 95–105 % spread draw `rand 11`, is identical, and only that hit's hpDelta
changes (−23 → −46, −33 → −67, −47 → −94). The state change after it is identical again. The change is exactly the intended
one, and it adds or skips no random draw.

### Android

The arm64-v8a `libmain.so` of 3e8b068 builds on <build-host> with all sites placed (`gen_port: mirror: placed 35 mod API sites`). This
is a build, not device evidence: no phone run was made.

### Rebase to gate 612 (cost measured)

`modapi_sites.py check` against the raw gate-612 decomp: 25 of 33 rows matched unchanged. The 8 drifts were reported precisely:
three renamed functions (`btlOrderFinishInterruptAction → btlOrderFinishExtraTurnStep`,
`btlTargetCreateActionPacket → btlTargetCreateOneMoreCountPacket`, `btlTargetStatePacketUpdate → btlTargetUpdateOneMoreCountPacket`),
`BTLACTION_FLAG_INTERRUPT → BTLACTION_FLAG_QUEUED_TURN` in two calls, and the context of five rows.

The fix was 4 rows edited by hand (the signatures and the flag) plus `rekey-apply` for 5 context hashes, with nothing refused.
The text rebase of the branch onto 66e0dca12 had no conflict. No anchor statement changed. The step-1 sites (battle.begin/end,
resolve.enter/leave, damage.before_clamp) re-anchored with no change at all.

## Step 2: E0a, the battle trace

### What is traced

38 sites in total: 5 step-1 sites plus 33 trace sites (`config/modapi/sites.tsv`, `trace.*`):

- **admission**: reserve before the synchronous init, for both the regular and the interrupt branch of `btlOrderUpdate`; commit
  after `turnNo++`; the stalled, queued, NULL and busy head polls;
- **states**: every state change of an action (immediate, zero-delay, expired delay);
- **completion**: `turnCount++`; finish and finish-interrupt / extra-turn; the terminal (`BTL_FLAG_ENDING`);
- **results**: `btlTargetCalcActionResults` (any caller), each result row after the rate;
- **packets**: the result packet copy (the binding point) and its application or drop; the One More count packet created and
  applied;
- **RNG**: every `datCalcRand` (bound, value, previous percent), the raw draws of the effect generator (shared state inside or
  outside `datCalcRand`, private states), and the actor (the action whose update or state init runs) of each draw;
- **callers**: field contact (`K_FldEvent_UpdateFldEventTask`) and its resume, the sequencer (`adminiSeqCallBtl`,
  `adminiSeqCheckBtl`), and the script command `CALL_BATTLE`.

`tools/p3/modapi_e0a_check.py` rebuilds the root ledger and refuses vacuous logs (see its header). `--coverage` lists every site
with its reach count.

### Results

Gate 612, 680fbca, identity mode (`mx612-identity/`, `mx612-identity-2/`). Checker command and minimums:

| Route | Battles | Roots (regular + interrupt) | Closes | Hits / packets created = applied | datCalcRand draws | Actor of the draws (own root / no action) | `--expect` | Verdict |
|---|---:|---|---|---|---:|---|---|---|
| ng | 1 | 9 + 0 | finish 7, extra turn 1, terminal 1 | 9 / 10 | 92 | 49 / 43 | battles=1,roots=1,hits=1,rand=10 | PASS |
| visit | 2 | 7 + 0, 22 + 0 | 5+1+1, 20+1+1 | 7 / 8, 18 / 23 | 139, 274 | 37 / 102, 90 / 184 | battles=2,roots=20,hits=20,rand=300,packets=20 | PASS |
| fn430 (guardian, All-Out) | 1 | 59 + 2 | finish 52, extra turn 8, terminal 1 | 59 / 67 | 714 | 165 / 549 | battles=1,roots=50,interrupt=1,hits=50,rand=500 | PASS |
| l10 (Emperor + Empress) | 1 | 32 + 0 | finish 20, extra turn 11, terminal 1 | 35 / 47 | 498 | 56 / 442 | battles=1,roots=25,hits=25,rand=400 | PASS |
| shf0 | 1 | 1 + 0 | terminal 1 | 1 / 1 | 17 | 4 / 13 | (with ng) | PASS |

0 violations and 0 validity problems in every log.

**Twice.** Each identity trace is the same event for event, flips included, on lx, w32, w64 and l64: ng 328 events, visit 1,032,
fn430 2,005, l10 1,462, shf0 45. A second lx run of visit, fn430 and l10 is the same again (`--same`).

**Coverage** (`--coverage config/modapi/sites.tsv` over the five lx logs): 34 of 38 placed sites ran. Never ran:
- `trace.state.delay0`: no zero-delay state change happened;
- `trace.actor.init.leave.delay0`: its pair;
- `trace.pkt.drop`: no result packet ran without a unit;
- `trace.caller.admini.resume`: in all 3 script battles the sequencer seemed to come back without passing `adminiSeqCheckBtl`.
  **Corrected in E0a2 §3:** it ran every time, and two port-side logging bugs hid it.

The reach counters are logged at every battle begin and end. The exit report never ran because `atexit` was registered
before the trace bit was set; this is fixed in E0a2.


### Findings

- **No missing or duplicate roots** in any checked battle. Every commit matches its reservation, every root closes exactly once,
  and every packet created is applied (none dropped). There are no finishes outside a root after the first admission, and no
  startup rotations in these battles.
- **A finish is not the end of an action.** `btlOrderFinishAction` publishes READY in the END update. The action then still runs
  its ENDHOME tail, and the next head is usually admitted **in the same frame**, while that tail is still running: 52 of 59
  regular admissions of the fn430 guardian fight, 20 of 32 in l10. So "the innermost open root" is not the maintainer of what happens
  next.

  With the actor recorded, no draw ran in a closed root's own tail. Between 23 % and 77 % of a battle's draws run outside every
  action update and state init: the main battle state, the order, the packets, the camera. Those carry no action today, which
  is the next consumer-identity gap: a packet's draws need the packet's action. A Press Turn scheduler that debits at finish must
  treat the tail as part of the closed root.
- **One More** is the extra-turn branch of `btlOrderFinishInterruptAction` (no interrupt flag). It closes the root, and the same
  action is admitted again as a **new** root: 8 times in fn430, 11 times in l10. The One More count packet runs as separate
  packet work (flags 0 / 1 / 2 all seen).
- **The All-Out Attack** is an interrupt root: the queued ROUNDUP head admitted through the interrupt branch, 2 in fn430. An
  interrupt root is a scheduling fact, not a claim about an icon debit.
- **The stalled head never occurred** in these routes: 0 stalled polls. Every READY poll found an admissible head (a STANDBY
  queued or regular head, never NULL). The stall sites are placed and reached on every poll (`--coverage`). A stall needs a fixture
  that holds READY while the head is busy: done in E0a2 §2.
- **Effect draws** (the shared effect generator outside `datCalcRand`) outnumber battle draws by about 100 to 1: 35,439 ambient
  vs 234 inside in visit battle 1 (E0a2 identifies the battle draws, not these). They share the generator with the battle formula. Any later change to particles or camera
  shifts the battle's random stream: X25 must isolate mod-on draws, as the review says.
- **Twice**:
  - identity traces are identical event for event, flips included, across lx, w32, w64 and l64 for every route;
  - two separate lx runs of visit, fn430 and l10 are identical event for event (gate 601: `mx-B-1` vs `mx-B-2-lx-r`);
  - gate 612: the same, on 680fbca (`mx612-identity` vs `mx612-identity-2`).

### Vacuity recheck (review finding, 12/13)

The first checker (before 680fbca) could pass a log with no battle. Every B/C trace run counted above had `P4PC_MODS_TRACE=1`,
so the battle events were present and every battle was really checked (ng 1, visit 2, fn430 1, l10 1, shf0 1). The `--same`
lines for **cfgcamp** (a Config route with no battle) compared two empty streams. They are vacuous and are not counted as E0a
evidence.

## The mods gate and the launch plan (lane the mods gate work, branch feat/modgate)

The gate of [MODAPI.md](MODAPI.md) "The launch plan" on `feat/modgate` = `feat/reloaded` + `feat/aemulus` + `feat/modapi-e0` +
`feat/texreplace` + the gate, at gate 612 (main 66e0dca12). Evidence: `<evidence>/` (matrix directories, the
combined run, the refusal); scratch `<work>/modgate1/`. Builds and runs on <shared-host>, <build-host> and <shared-host>-vps; nothing on the maintainer's PC.

### Host tests (no game)

`tools/p3/tests/modgate.sh` in the p4pc-ci image, x64, i386 and win64 under Wine, all passing:

- `modplan_test` over the corpus `tools/p3/tests/modplan/` (20 cases: 5 accepted, 15 refusals, one per code: DUPLICATE_ID, ALIAS, MISSING,
  INCOMPATIBLE, CYCLE, LEGACY, TEXTURES, RULES, PROVIDER twice, CONFLICT_DECISION, CONFLICT_PRODUCT twice (one through a lower-case,
  backslashed `btl.cvm\...\aicalc_f.tbl;1` alias), INPUT, LOCK). Each refusal must name the packages it is about. Every case is planned again
  reversed and in 24 shuffles of its sources and files: same result, refusal text, plan and content hash (2,181 checks). Units: the canonical
  key, one changed byte changes both hashes and a lock on the old plan refuses the new one, a texture pack and a cosmetic setting change the plan
  hash but not the content hash. The plan hashes of every case are identical on the three targets.
- `modgate_test`, one process per scenario, with the real mods folder layer, VFS and mod API host: off (nothing read or written); safe and
  safe-env (every selector set, including a valid rules package and a developer override: all cleared before anything reads them, no layer,
  the mod API hard off, `--safe-mode` removed from argv); armed (Aemulus folder + texture pack + noop package: one legacy plan, files served,
  no absolute path in the plan); drift-open / drift-tex (a file rewritten after the plan: stop); drift-mount (a file added after the plan: since the stage-0 fixes the
  mount is the plan's own index, the file is never served); bad-folder (one missing
  folder: nothing armed, not the fine pack or package); bad-rules (wrong package digest next to a good Aemulus folder: no legacy layer left);
  rules-host-refused (the host refuses what the gate admitted: everything disarmed); boot (the record) and boot-run x4 (legacy, legacy,
  off, legacy: the third start after two unfinished ones is made without mods, once).

### Route matrix (gate 612: 54b12c5 vs control 66e0dca12, `--strict`, routes ng, visit, fn430, targets lx, w32, w64, l64)

| Mode | Run environment of the commit | Result | Evidence |
|---|---|---|---|
| **off** (nothing selected) | none | **MATRIX PASS**, identical to the control on all 12 runs (ng 53,529 flips, visit 5,410, fn430 12,713; audio equal) | `mx-off/` |
| **safe** (everything selected) | `P4PC_SAFE_MODE=1` + the demo-damage package proof.c (a potent selector, below) + `P4PC_MODS_DIR` (New Moon's Aemulus output on <build-host>) + `P4PC_RELOADED` + `P4PC_RELOADED_APP` + `P4PC_TEXTURE_REPLACE` (P3HD subset on <build-host>) + `P4PC_MODS_TRACE=1` | **MATRIX PASS**, identical on all 12; every log says `SAFE MODE` and `mods: safe mode: the mods selection is not read`, no p3mod line | `mx-safe/` |
| **identity** (a no-op plan) | the noop package proof.b (checked mode: the plan is armed, the provider owns `damage.before_clamp` and DEFERs) | **MATRIX PASS**, identical on all 12; every log says `plan ARMED: mode checked`; plan sha256 `c917a52ab55d4076...` and content sha256 `a25c9e9b3dd2a66d...` identical on the 4 targets | `mx-identity/` |
| potency of the safe-mode selector | proof.c alone (no safe mode), visit, lx + w64 | CHANGED as intended: 3,727 flips instead of 5,410 on both targets (the MODAPI-PROOF intentional delta), plan armed | `mx-potency/` |

(The off and identity runs also cover the Aemulus and Reloaded-II layers' own off path: their "mods off = unchanged" matrix had not been run by
lanes the Aemulus test/reloaded1.) Pictures (pic1) were not run.
The matrices ran on 54b12c5; the later gate commit e0f3101 only changes how the execution fixture hash counts the input script (by its bytes).

### Android

The arm64-v8a `libmain.so` of 71c3102 (the gate included) builds on <build-host> (`rb-android.log`: 30,235,776 bytes). A build, not device
evidence: Android has no mods selection yet (the gate compiles in and stays Off).

### All four kinds on one route (Linux x64 on <build-host>, the the P3HD measurements Tartarus route from fixture tartarus-entrance-6-6, every frame drawn)

`<work>/modgate1/combo-run.sh`; files `remote-modgate1-combo-l64.*`. Selected together: the Aemulus output of New Moon (122 files), Colorful
Partypanel as a Reloaded-II mod (synthetic Reloaded-II program folder, 4 files), the P3HD 0.14 subset of the P3HD measurements (5,361 files, the maintainer's pack,
never redistributed) and the noop rules package with the trace.

- One plan, armed whole: `plan: 4 sources, 5488 files hashed (275.3 MB) and 0 from the cache in 2868 ms`, `plan ARMED: mode legacy`, plan
  sha256 `a0bf18b8...`, content sha256 `1355c067...`, execution fixture `ec916898...` (`not a reference fixture: a legacy build`);
  `launch-plan.txt` (776 KB canonical) and `launch-plan-explain.txt` written.
- Every kind took effect: the game read New Moon's tables (SKILL, UNIT, MSG, PERSONA, EFFECT, AICALC.TBL ...) from the Aemulus layer and
  `DATA/CAMP/PTYPNL.PAK` from the Reloaded-II mod; 1,678 texture hits / 731 misses (`texrep.csv`); `p3mod: package proof.b v1 active` and
  the battle trace (`ev battle.begin`); `the start with this plan completed (600 frames)`; the route ends `exit 0` at flip 3,374, 0 TRAP lines.
- `p3pc --orpheus-mods plan --explain` on the same files (<shared-host>, l64 build) prints the same order; and with an AI rules package (synthetic
  provider owning `ai.tables`) added to those real files it refuses: `REFUSED CONFLICT_PRODUCT: legacy.aemulus (legacy) replaces
  BTL/BATTLE/AICALC.TBL as a whole file, but rules package example.ai owns that product (battle.ai ...)` (`plan-explain-aicalc-refusal.txt`).

## Step 2 closed (E0a2): consumer identity, stalled head, never-run sites, action over, overhead

Branch `feat/modapi-the E0 follow-up` (code at 086cc1c7e; the commits after it change only docs and the checker). Evidence:
`<evidence>/` (matrix directories; each has `the E0 follow-up/` with the extracted mod logs, the checker outputs
`check-<route>-<target>.txt`, the `--same` comparisons and the coverage). Scratch: `<work>/the E0 follow-up/`. The builds ran on <shared-host>-vps
(`ubuild.sh`, the shared <shared-host> flock) and through `rbuild.sh` on <build-host>/<shared-host>. The game runs went through `rrun.sh` on <shared-host>/<build-host>.

The packages (`;`-separated text after `inline:`; digest = sha256 of those bytes):

```
proof.b      orpheus-mod=0;id=proof.b;version=1;provider=orpheus.noop;owns=damage.before_clamp;observes=battle.begin,battle.end,trace,rand
             f68258c84c33540b0db6ca464c3835da6a0ddc485eef5765460cc97d2ebf3219
proof.n      orpheus-mod=0;id=proof.n;version=1;provider=orpheus.noop;owns=damage.before_clamp;observes=battle.begin,battle.end
             dbed4ab8b75bc66233f3bd028a15d90894abecc2563308e8e43e04d964e9f758
proof.stall  orpheus-mod=0;id=proof.stall;version=1;provider=orpheus.fixture-stall;owns=fixture.order_hold;observes=trace
             96b48ea577fed6af0a3a4092df31a36b113e242abcad4f9ba69a0ee9b41e6850
```

### 1. RNG consumer identity

What was built is described in MODAPI.md "RNG consumer identity":

- 227 draw sites in 81 functions, all rewritten by the mirror pass (`rabi datCalcRand 227` in the manifest);
- 21 owner-scope sites;
- the static completeness check;
- `P3M_EV_RAND`.

The checker now attributes every draw to a consumer id `function#ordinal@owner`. It keeps the per-battle ledger
`(ordinal, consumer, bound, value)` and prints its sha256. It refuses a draw at an unknown site, a site id the table does not
have, a draw in a packet that was never registered, a gap in the ordinals and a log without consumer identity.

**Every draw attributed.** Identity mode (proof.b), gate 612, 086cc1c7e, lx. The same numbers hold on w32, w64 and l64: the logs are identical.

| Route | Battle | Draws | Attributed | Consumer ids | Own root | Tail | Child | Packet | Main step | Phase | Outside (AI task) | Close → settle max (flips) | Ledger sha |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| ng | 1 | 92 | 92 | 87 | 49 | 0 | 0 | 35 | 5 | 0 | 3 | 100 | 43deed1f3f6ccbbc |
| visit | 1 | 139 | 139 | 106 | 37 | 0 | 0 | 59 | 16 | 4 | 23 | 114 | 5cc221cd6baf9e94 |
| visit | 2 | 274 | 274 | 163 | 90 | 0 | 0 | 63 | 10 | 14 | 97 | 98 | f4bd479e6ba11965 |
| fn430 | 1 | 714 | 714 | 403 | 165 | 0 | 0 | 235 | 18 | 6 | 290 | 100 | 43986d7302d1f59b |
| l10 | 1 | 498 | 498 | 243 | 56 | 0 | 0 | 180 | 5 | 10 | 247 | 27 | a53e6f118be34068 |
| shf0 | 1 | 17 | 17 | 15 | 4 | 0 | 0 | 6 | 4 | 3 | 0 | 102 | d52a116ffcd1f350 |
| pic1 | 1 | 78 | 78 | 73 | 42 | 0 | 0 | 28 | 5 | 0 | 3 | 100 | 51e6a271d4d03545 |

Draws outside a battle: none of the routes has a `datCalcRand` draw outside a battle at an unknown site (the checker counts and
refuses those too). Draw-site coverage over the lx logs: 40 of 227 sites in ng and visit (`mx-identity/`), 50 of 227 in fn430,
l10, shf0 and pic1 (`mx-identity2/`). No unknown id was marked anywhere.

Owners of the draws in visit (lx, battle 1 / battle 2):

| Owner | Battle 1 | Battle 2 |
|---|---:|---:|
| root (own action) | 37 | 90 |
| packet of a root | 56 | 59 |
| packet of no root (registered by the main state) | 3 | 4 |
| main-state step | 16 | 10 |
| battle task phase | 4 | 14 |
| outside the battle task | 23 | 97 |
| **total** | **139** | **274** |

Before this step, 102 and 184 of these draws were "no action". Now each has a site and an owner:

- the formation work packet (`btlFormationCreateWork#1@pkt…`, 37 draws in battle 1) belongs to the root that registered it;
- the animation cues (`mdlCueOwnerScheduleAnimCue`) are packet draws;
- the unit creation of the main state's init (`btlActionCreate#1@main4/init`) is a main-state draw.

"Outside the battle task" is almost entirely the enemy AI: `btlScrCmd_AI_RND`, the `btlAICommandPick*` functions and
`datCalcCalcDamage#2/#3` (the AI's damage estimates draw the 95–105 % spread too). It runs in the AI script's own task, not
inside `btlUpdateTask`. Its site and purpose are exact (`ai`, or `formula` for the estimate). Its owner is the task, not the
deciding action: **remaining gap** (<work>/QUEUE.md the E0 follow-up (c)).

**Identical across targets.** `--same` lx vs w32, w64 and l64, event for event with every draw's site and owner in it:

| Route | Events |
|---|---:|
| ng | 657 |
| visit | 2,272 |
| fn430 | 5,003 |
| l10 | 3,627 |
| shf0 | 94 |
| pic1 (lx vs l64) | 593 |

All are SAME. Two separate lx runs of visit on different hosts (`try4/` on <shared-host> and `mx-identity/`) are SAME (2,272 events).

**Negative control** (`negative/`: commit 19899dd30 on a work branch, not for merge; lx, visit and fn430, package proof.b).
Row 71 (`datCalcCalcDamage`, 3 calls) is marked `skip:negative-control`, so its calls stay unmarked. Both runs end exactly like
hard-off (visit 5,410 flips, audio e09594fbdab7; fn430 12,713, b5888c587a3a): marking a site changes nothing in the game.

The checker **FAILS** both logs. visit: 65 violations. fn430: 124 violations. Every one is "draw N (bound B) at an unknown site 0:
a datCalcRand call without a row in config/modapi/rand_sites.tsv". The draws of the other 226 sites still check, and the
ordinals stay continuous. The static half is tested in the generator's self test: a `datCalcRand` call in an unlisted function
refuses the build ("an unknown draw site"). So do a changed bound, an added call and a nested call.

### 2. Stalled order head

**Why it never happens on retail data.** An extra turn (One More) keeps the same action as the head, and READY is published in
its END update. But `btlActionInitStateEndHome` (btlAction.c:7163–7187 at gate 612) sends the action that is playing
(`action == btlOrderGetActionPlaying()`) **straight to STANDBY in the init**, so the head is admissible on the very next poll.
After a regular finish, the head is another action, which waits in STANDBY. The only remaining source is a head caught in
another state (BADDMG, WAIT, ENDURE) at the moment READY is published. No traced route has one (0 natural stall polls in the 10
traced battles, here and in step 2).

**The fixture.** `orpheus.fixture-stall` (MODAPI.md "Fixtures") holds the head exactly as the busy branch does: `return`,
READY still set. It holds every queued head and every third regular head for 24 polls. Only the timing changes, so the routes
end differently from hard-off (visit 4,891 flips instead of 5,410). The game still runs the route to its end (exit 0, 0 TRAP).

Fixture runs, proof.stall, on all four targets (`stall4/`), plus an earlier lx run (`stall-lx/`):

| Route | Battle | Roots (interrupt) | Closes | Held polls (regular / queued) | Draws, all attributed | Result |
|---|---:|---|---|---|---:|---|
| visit | 1 | 7 (0) | finish 5, extra 1, terminal 1 | 48 / 0 | 139 | PASS |
| visit | 2 | 16 (0) | finish 13, extra 2, terminal 1 | 120 / 0 | 210 | PASS |
| fn430 | 1 | 59 (2) | finish 50, extra 8, terminal 1 | 432 / 48 | 682 | PASS |
| l10 | 1 | 32 (0) | finish 20, extra 11, terminal 1 | 240 / 0 | 498 | PASS |

Every fixture log is SAME across lx, w32, w64 and l64 (visit 2,061, fn430 4,898, l10 3,758 events) and SAME between the two lx
runs. Every run ends with exit 0 and 0 TRAP lines, and its flips are identical across targets (MATRIX PASS, no control).

All of these pass with 0 violations, with the new rules enforced:

- every held stall is followed, on its branch, by the admission of **the held action** (admission order);
- every root closes once and settles;
- no duplicate or missing root.

The interrupt branch was held too: the two All-Out Attack heads of fn430 for 24 polls each, `held {'queued': 48}`. The
checker's self test has the negative cases: a held head followed by another head's admission, and a re-admission before
settle.

### 3. The never-run sites

- **`adminiSeqCheckBtl`** (`trace.caller.admini.resume`). It **runs**. In step 2 it was lost to two logging bugs of the port,
  not to the game:
  - the per-battle de-duplication of its line was keyed by the epoch battle, which is 0 after battle.end since 680fbca, so every
    line was suppressed;
  - the exit reach report was registered by `atexit` before `g_p3mod_on` was set, so it never ran.

  Both are fixed. The site now counts every poll and logs the first true poll per battle (`caller.resume 2 1`). Seen in ng (script battle 456: `script.battle 456` → `caller 2` → `caller.resume 2 1` at f=47200), and reached (`--coverage`) in
fn430 and l10. The sequencer resumes the field through `adminiSeqCheckBtl` like the other sequences. The QUEUE item of step 2 is
answered on the port side.
- **The zero-delay state-change pair** (`trace.state.delay0`, `trace.actor.init.leave.delay0`). **Unreachable on retail code.**
  `btlActionSetStateWithDelay` has exactly two callers, both with the constant delay 1: btlAction.c:982
  (`BTLACTION_STATE_CHANGEFORMA`) and btlAction.c:2330 (`BTLACTION_STATE_STARTHOME`). There is no other reference to the
  function, so no table or pointer reaches it either. The branch `delay == 0` (btlAction.c:7436–7447) is dead code in the retail
  program, whatever the data. The sites stay placed (they cost nothing). The coverage lists them as expected-never.
- **The packet drop** (`trace.pkt.drop`). **Not reached in any run, and not provably unreachable.** A result packet drops when its
  target action has lost its unit. Only `btlActionUpdateStateExit` clears `BTLACTION_ACTIVE_HAS_UNIT` (btlAction.c:7403).
  EXIT is entered in three places:
  1. an escaped action (btlAction.c:7146);
  2. a dead enemy after its DEAD fade (btlAction.c:7318);
  3. every action at the battle's fade-out (btlMain.c:1475). That one is followed at once by
     `btlPacketRequestExitCancellationAtHeads`: packets marked exit-cancel-eligible (`btlPacketCreate` sets the flag on every
     packet) are torn down without their update running.

  Reaching it would need a result packet aimed at an enemy that escaped or finished its death fade while the packet was still
  queued. Targeting skips dead units, and a hit's packets run within its own action's frames, before END. That is an argument,
  not a proof. A route with an escaping enemy hit by a multi-hit attack is the candidate fixture; it is still open.

### 4. Action over

The contract is in MODAPI.md "Action over". The checker enforces it on every log:

- every closed root settles (STANDBY/DEAD/EXIT) before battle.end unless the battle had a terminal;
- an action is never admitted again before its previous root settled;
- draws and packets of the closed root's action until it settles go to that root.

All logs here pass, and so did the step-2 logs re-checked with the new rules (old format: their only problem is the missing
consumer identity). Largest close → settle lag: visit 114 flips; fn430 and l10 below that (`action over` lines of each check).

### 5. Overhead

The off path is one `p3m_on()` test per site visit: about 30 owner/actor sites per battle frame, plus one per draw.

Game seconds of whole route runs on one host (<shared-host>), at P4PC_TURBO=2 (frames as fast as the host runs them). The flips are
identical in every mode (identity). Modes: **hard-off** (no package), **noop** (proof.n: noop provider, no trace), **noop + trace**
(proof.b: trace, rand event, decision log). The runs were interleaved (off, noop, trace, twice) while other lanes' builds and
runs shared the host. The repeats on <build-host> are in `ovh-*/` but are not comparable across hosts (2–3× slower there).

| Target | Route | Hard-off s | Noop s | Noop + trace s |
|---|---|---|---|---|
| lx | visit (2 battles) | 3.4 | 3.5 | 3.2, 3.5 |
| lx | fn430 (1 battle) | 6.7, 5.9 | 7.1 | 6.1 |
| lx | l10 (1 battle) | 14.8, 13.8 | 15.5 | 13.4 |
| w64 | visit | 11.1 | 10.8 | 10.3, 10.8 |
| w64 | fn430 | 16.8 | 17.5 | 14.0, 14.7 |
| w64 | l10 | 25.8 | 26.0 | 22.8, 23.2 |

**Result: the overhead is below the measurement noise.** Repeats of one mode on one host differ by up to 0.9 s (13 %), and the
full trace is never the slowest mode. So the per-battle cost of noop + trace is under about 1 s of turbo time per battle on these
hosts, which is the noise; no smaller bound is claimed.

The p4diag frame-time summaries in every run (`p4diag: summary area`) report frame times at 1 ms resolution. Battle frames
average 0.4–0.5 ms in every mode on <shared-host>, which is too coarse to separate the modes.

What the trace costs in output: proof.b writes one line per draw and per packet registration. A battle has 1,000–5,000 lines;
fn430 has 5,003 events (about 0.6 MB of out-of-band log). With `observes=rand` alone nothing is written, and the event is one
callback per draw.

Not measured: a frame-time tail at native speed (non-turbo, vsync), the GPU host, Android.

### 6. Hard-off and identity against the control (gate 612)

Commit 086cc1c7e against the control 66e0dca12, `--strict`, on lx, w32, w64 and l64. Routes: ng, visit, fn430, l10, shf0,
cfgcamp and pic1. The binaries:

- lx, w64 and l64 were built on <shared-host>-vps (`--bin`; sha256 lx 36bd79d5e9d0);
- w32 was built by the matrix on <shared-host> (sha256 1aea0907092c).

| Mode | Routes | Result | Evidence |
|---|---|---|---|
| hard-off | ng, visit | **MATRIX PASS**, identical to the control | `mx-hardoff/` |
| hard-off | fn430, l10, shf0, cfgcamp, pic1 | **MATRIX PASS**, identical, 7 pic1 shots identical | `mx-hardoff2/` |
| identity (proof.b) | ng, visit | **MATRIX PASS**, identical to the control | `mx-identity/` |
| identity (proof.b) | fn430, l10, shf0, cfgcamp, pic1 | **MATRIX PASS**, identical, 7 pic1 shots identical | `mx-identity2/` |

The identity mode now rewrites all 227 draw calls, runs the 21 owner scopes and delivers the rand event to the noop provider for
every draw. The route ends, steps, flips, state lines and audio are still identical to the control on every target. (pic1 l64 vs
lx differs by one level in a few pixels, as on every build: the matrix's KNOWN row.)

cfgcamp has no battle. Its E0a logs are refused as vacuous ("no battle"), as intended, and are not counted.

The host, generator and checker self tests (`tools/p3/tests/modapi_host_test.sh`, p4pc-ci on <build-host>) pass. The host test is built
64-bit and 32-bit, with the new cases:

- the rand event and the `rand`-only bits;
- the identity transform of `p3m_rand_site`;
- fixture.order_hold is refused for a provider without the callback;
- the stall fixture holds exactly the specified heads.

**Android: not rebuilt in E0a2.** The <build-host> build lock, where the p4pc-android image lives, was held by other lanes' builds for the whole window, and the image is not on <shared-host> or <shared-host>. The last Android build of the mod API is 3e8b068 (step 1). The new code is plain C99 in the shared units (no target-specific code), but that is not evidence: the arm64 build of feat/modapi-the E0 follow-up is open.

## Stage 0a: the join (lane the join, branch the mods branch)

`the mods branch` = main 5902a792f (v0.3.3) + `feat/texnative` (with `feat/modgate` f4659a5; ab8f888, then 3b55824, then e2a4419) +
`feat/modapi-the E0 follow-up` 661b1f3 + `the proof harness branch` 7f64b7a (stage 0b), plus the join fixes (MODAPI-CONTRACTS.md §10) and the game
profiles. The contracts are in [MODAPI-CONTRACTS.md](MODAPI-CONTRACTS.md). Evidence is in `<evidence>/` and the
scratch work in `<work>/mods3-join/`. All builds and runs were remote (<build-host>, <shared-host>); nothing was built or run on the maintainer's PC.

### Host tests (no game; p4pc-ci on <build-host>)

At e9784f7 (and again after each merge):

- `tools/p3/tests/modgate.sh x64 lx w64`: **all ok**.
  - `modplan_test` runs 26 corpus cases with 2,829 checks, including the new `refuse-observes`, `refuse-observes-unknown`,
    `refuse-fixture`, `refuse-fixture-owner`, `ok-fixture` and `ok-rand`. Plan hashes are identical on the three targets: the Wine CR LF
    no longer breaks the comparison.
  - Every `modgate_test` scenario passes, with these added: `stale`, `catalogue`, `override-checked`, `frozen`, and `parity 0..17`.
- `parity 0..17` (check = arm): each package is planned by the gate and then booted by the host, and must be armed exactly when the host
  makes it active. That is 18 packages × profiles:
  - in the `player` profile, `demo-damage`, the stall fixture and the trace/rand observers are refused;
  - the noop provider with battle.begin/end is accepted in `player`;
  - `demo-damage` is accepted in `dev`; the fixture is refused in `dev`;
  - the profiles `stub` and `bogus` are refused.

  The case that motivated the join is `p.obs`: demo-damage with `observes=battle.begin` was armed by the pre-join gate and then refused by
  the host. It is now refused by both.
- `tools/p3/tests/modapi_host_test.sh` (-m64, -m32): ok, with the profile refusals added. The site generator selftest is ok and adds the
  capability-bit checks: an undefined bit, a two-bit guard, an undeclared bridge function and an unguarded call are each refused, and
  every real row passes. `modapi_e0a_check` selftest: ok.
- `tools/p3/tests/modproof_host.sh x64 lx w64`: **PASS**.

### Clean control vs compiled-out (mirror text, lx; `compiled-out-mirror.txt`, `strip_sites.py`)

On <shared-host>, `~/orpheus/orpheus-matrix`:

- The control is main 5902a792f (`mx-ctl-lx`, p3pc cb84fd34306f). The compiled-out build is e9784f7 with `-DP3_MODAPI=OFF`
  (`mp-068e42fc-lx`). **All 887 `gen/decomp` files are byte-identical.**
- The ON build is 8623dc9 (`mx-new-lx`, 13e51180a419, the same sites). Against the compiled-out mirror, 867 files are identical and 20
  differ. All 20 are equal once exactly what the generator inserts is removed: the UNIT DECLS block, the `/* p3mod:site */` lines, and the
  draw-site rewrites `p3m_on(8u) ? p3m_rand_site(S, P, X) : (X)` → `X`.
- Manifest: `abi P3M_SITE_ABI 3` with 63 placements, `rabi datCalcRand 227` in 81 functions, and `cap` rows ANY 4, DAMAGE 1, TRACE 23,
  RAND 31, FIXTURE 2.

This is the gate-601 "compiled-out = hard-off minus the sites" comparison, rerun at gate 612 on the joined tree, now against the clean
upstream control as well.

### Route matrix

| Run | Commit vs control | Result | Evidence |
|---|---|---|---|
| hard-off (nothing selected) | 8623dc9 vs 5902a792f, `--strict`, ng/visit/fn430 × lx/w32/w64/l64 | **MATRIX PASS**: identical to the control on all 12 runs (ng 53,529 flips, visit 5,410, fn430 12,713; audio equal) | `mx-off/` |
| modproof 0b, the release-evidence set (`tools/p3/modproof.py run --increment 0b`) | e9784f7 vs 5902a792f, ng/visit/fn430 × lx/w32/w64/l64, profile proof | **MODPROOF PASS**: compiled-out PASS, hard-off (hostile stale selectors, the profile selector among them) PASS, safe (potent demo package + missing folders) PASS, armed (proof.b, every claimed callback witnessed, e.g. visit lx: battle.begin 2, damage.before_clamp 50 DEFER, 413 draws) PASS, intended PASS, **player-profile** (proof.c in a player run: `status refused`, identical to the control) PASS, bad-package PASS, runtime-failure UNAVAILABLE (negative PASS: `orpheus.test-faulty` refused on every target), rollback UNAVAILABLE (no managed pair) | `modproof-0b/summary.txt`, `receipts/`, `mx/` |

**One correction, stated plainly.** The first evaluation said **FAIL** (`modproof-0b/summary-first-evaluation.txt`, fixture ff1db45d).
The 0b manifest expected the intended change (demo-damage) only on visit and fn430. But ng also has a battle (New Game → the first
fight), and doubling party damage changes it: 53,063 flips instead of 53,529, the same on all four targets. The expectation was wrong, not
the run. `config/modapi/proof/0b.json` now lists ng in `changed_routes` and `witness_routes`. The same runs were re-judged with
`modproof.py evaluate`, with no rerun: **PASS**. The fixture hash is now 0dc7410d, because the manifest is part of it.

### Android

The arm64-v8a `libmain.so` of e9784f7 builds on <build-host>: 30,561,688 bytes, sha256 `97ff285d…` (`rb-android.log`). This is a build, not
device evidence. Android has no mods selection; the profile catalogue has no Android rows for the game members.

### Not proved by the join

- Device runs, native Windows (the Windows targets ran under Wine) and pictures (pic1).
- Any Agreement A/B/C behaviour in the game: the agreements are contracts and stubs (stage 0b) until their lanes land.
- The `--elf`-less CLI plan hash: it still differs from a start's disc profile (`disc_sha256 "-"`).
- Same-stamp rewrites between plan and use for file layers: the identity check, not a re-hash, is unchanged.
- The the texture pack work merges after e9784f7 (3b55824's successor e2a4419). These were proved by that lane's own strict matrix (pack unset, and
  safe + pack, identical on four targets) and by the host tests here after the merge. The modproof run above is of e9784f7.

## Stage 0 fix: the harness without false greens, on the joined HEAD (lane the proof runner revision, `a fix branch` 43727fd43)

`a fix branch` = `the mods branch` d2f509556 + the harness/codec/stub fixes (a718cb813) + `a fix branch` a59c06b2a (launch authority, proof
capability, all-or-nothing mount fence) + 43727fd43 (profile-escalation case, contracts §12, MODPROOF.md). Harness: docs/p3/MODPROOF.md
(format 2). Evidence: `<evidence>/`.

**Host tests on 43727fd43** (`host/`): `modproof_host.sh` PASS on x64, lx, w64, w32 (74 units; 8 goldens incl. `stub-bounds` and
`joint-handshake` byte-identical; vectors; 108 REAL archived receipts decoded by C on each target and re-encoded by Python; the
433-document P3MW strictness corpus: C = Python, code and offset; 21 negative manifests; 34 judge self-tests). `modgate.sh x64` PASS
on the joined tree, incl. `mount-fail`, `mount-lost`, `mount-moved` (the failed-last-mount fence) and `escalate` noarg / mods / aemulus
/ reloaded / elf / unknown / audiodriver / config / othersave / ordinary.

**The joined game run** `run2/` (inputs.json sha256 `f84617f0a7ca...`, frozen once; control = merge base 5902a792f; routes ng, visit, fn430
(battles) and chk (no battle); lx, w32, w64, l64; judged offline: `run2/judgments/20261213-214416-48ea83466432/`, receipts v2 of both roles):

| Case [role] | Verdict | What it shows |
|---|---|---|
| clean-on | PASS | the ON build with no selector = its FRESH control (16 control runs `source=fresh`), every step, state line and audio |
| compiled-out | FAIL in run2 (a judge bug), PASS in `run3-compiled-out/` | run2's artifact check counted the GATE's `plan ARMED` string, which a `-DP3_MODAPI=OFF` build keeps by design; the fixed harness counts the mod host's own strings (all 0, gate string 1, recorded per target) on the **same four binaries** (sha256 3ae44321ec6a lx, 07584a8e14c0 w32, 661b5381a530 w64, 92076d676c53 l64) and the runs are identical to the control with no `p3mod:` line. run3 is a SUBSET run (inputs `bbe14995c43d`), so it adds this case only, never a release verdict |
| hard-off | PASS | hostile stale selectors (incl. `P4PC_MODS_PROFILE=proof`, now with the harness capability): off, identical |
| safe | PASS | |
| armed | PASS | every claimed callback RETURNED on every battle route and target (e.g. ng lx: battle.begin 1, battle.end 1, damage.before_clamp 9 DEFER, 0 ACCEPT/ERROR); exact package/digest/profile/plan; identical to the control |
| intended | PASS | ng, visit, fn430 changed on all four targets, chk identical; the first difference from the armed run is the first ACCEPT with the noop's input and nothing earlier differs from the control: ng stream line 84 (flip ~46085) in=28→56, visit line 70 (~1655) 23→46, fn430 line 122 (~3040) 33→66, identical on every target |
| player-profile [profile-refusal] | PASS | `REFUSED UNAVAILABLE owner=proof.c phase=check key=orpheus.demo-damage ... /player`, the gate prediction with the case's own profile agrees |
| profile-escalation | PASS | an inherited `P4PC_MODS_PROFILE=proof` without the capability (`P4PC_MODS_PROOF_WITHHOLD=1`): `REFUSED SOURCE: P4PC_MODS_PROFILE=proof without the proof capability`, nothing armed, identical |
| bad-package | PASS | refused for the digest (exact line) |
| runtime-failure | UNAVAILABLE (negative PASS) | release role UNMET: only the unlinked-provider refusal is proved |
| rollback | UNAVAILABLE (gate) | release role UNMET |
| control-after-plan | PASS | after the armed and intended plans ran with this binary, the commit as its OWN control is clean and identical (its control runs were `fresh`: the cache-reuse branch of the fix was not exercised by this case; the modded runs were never cached by construction) |

Every control (16 route × target) is identical in every case that ran it (the judge checks it), and canonical semantics agree across
targets in every case. **Smoke: FAIL in run2 only by the compiled-out judge bug above; with run3 every case that ran passes.
Release: UNMET** — runtime-failure and rollback UNAVAILABLE; failed-last-mount DEFERRED for game runs (host test only) and
arm-then-disable DEFERRED (no two-start runner); shots, ordinary card trees, Android devices and native Windows not measured.

## Order 1, the data-schema work: the data schema (A1) and the patch planner (A2) (branch a work branch)

What it is: [MODAPI-DATA.md](MODAPI-DATA.md). **Planning only; no game write.** Evidence status: the stage-0 review
(`<work>/stage0rev/REVIEW.md` §2) found false-green paths in `modproof.py`; until lane the proof runner revision lands, the game runs below are
**smoke evidence, not release evidence**.

| What | Where / commit | Result |
|---|---|---|
| Host corpus: `tools/p3/tests/modgate.sh x64 lx w64` (p4pc-ci on <shared-host>) | 6e8c2c4b8 | rc 0: modplan_test 7,250 checks, 66 cases (36 `data-*` with byte-identical golden plans; 4 new catalogue/setting/self-edge refusals), reversed + 24 shuffles of sources, files, patches, pristine rows and picks; **plan hashes identical across lx, w64, x64**; every modgate_test scenario and parity case rc 0 |
| The 26 earlier cases | baseline e9784f7be vs e0a1ede68 | the same plan and content hashes, byte for byte (no data source = no data record) |
| Cross-target determinism caught a bug | 6e8c2c4b8 | a refused plan with a duplicate setting hashed differently on glibc and mingw (qsort of equal keys): settings now sort totally and a duplicate is refused |
| `tools/p3/tests/modproof_host.sh x64 lx w64 w32` | 6e8c2c4b8 | PASS: `modschema_gen.py --check` and `--selftest`, the golden `capabilities.txt` re-blessed for the two new stub-profile members (`plan.data`, `data.schema`: exactly that diff), codecs, transcripts |
| Schema generation from decomp `5979435` (gate 612) | `python tools/p3/modschema_gen.py --decomp <gate-612 checkout> --check` | ok, schema `5ccfb89410d239d6`; Power readers exactly {datCalcCalcDamage, datScriptEvalTerm, datIsMaxPercentFullHealSkill} |
| `modproof.py run --increment the data-schema work` (lx, w32, w64, l64 × ng, visit, fn430; control 5902a792f; builds on <shared-host>) | e0a1ede68, `<evidence>/modproof-o1data/summary.txt` | compiled-out, hard-off (hostile stale selectors), safe, armed pass-through, player-profile, bad-package PASS; runtime-failure UNAVAILABLE (negative PASS); rollback UNAVAILABLE; **intended-data UNAVAILABLE** (no game build plans data: the corpus is its proof); intended-rules FAILED only on the copied 0b expectation (`ng` is a battle route, fixed in 0b.json d2f509556) |
| intended-rules again with `changed_routes` ng, visit, fn430 | e0a1ede68, `modproof-o1data-r2/summary.txt` | PASS (the same flips and audio hashes as the join's 0b run: the planner change does not move the demo's intended change) |
| Android arm64 `libmain.so` | e0a1ede68 on <build-host>, `<work>/o1-data/out/libmain-android.so` (30,673,728 bytes) | built (build only, no device run) |

The game evidence is on e0a1ede68; 6e8c2c4b8 adds only refusals of malformed catalogue rows, duplicate settings, self edges and
malformed numbers in synthetic inputs (the game's catalogue passes: modgate_test armed/parity/catalogue rc 0) and is rebased on
d2f509556. Not proved: any game effect of a data patch (A3), media reads of pristine values, CLI-vs-boot byte parity for data (no boot
path exists yet), allocation-failure injection of the planner (review §4 P1: `build_refs`/`source_digest` still treat a failed allocation
as empty; open), the review's remaining `modplan.c` P1 items (relation truncation in `serialize`, the cycle report naming the actual
cycle, global sort contexts).

## Order 1 C1a: the managed pair, internal (lane the managed-save work, branch a work branch)

Everything is behind `-DP3_MODSAVE_INTERNAL` (off in player builds); the design, formats and limits are
[MANAGED-SAVES.md](MANAGED-SAVES.md). Host proofs on `a work branch` 9b4c840 (evidence `<evidence>/`):

- `managed_pair_host.sh` with `CONTROL_REV` = the mods branch d2f509556 on x64, lx, w64, w32: `managed_pair_test: ok (3241 checks, 0 failed)`
  on each, transcript identical to the golden file; the crash matrix (kill, torn, nospc, eio, full at each of 36 / 42 mutating
  operations: 390 injections, every outcome exactly old or exactly new, told-success always new, pre-decision failure always old,
  ordinary card byte-identical) and 982 kills inside the following recoveries (each the uninterrupted recovery's outcome);
  `managed_route_test`: the ordinary card of control / off / on-unselected builds identical (`e2da2e47...`, the same on all four
  targets), `ps2_memcard.o` without the flag byte-identical to the control's, the managed route ok (13 checks).
- `managed_pair_android.sh`: arm64-v8a (NDK r27c, API 29, static) under qemu-aarch64 on <build-host>: `ok (3237 checks, 0 failed)`, transcript
  identical except the interprocess probe line (qemu cannot start the second process), managed route ok.
- `modproof_host.sh` (the capabilities golden updated for the two new stub-profile rows) and `modgate.sh` (x64, lx, w64; `stale` now also
  sets `P4PC_MODS_MANAGED_SAVE`): PASS.

- Game runs (internal build of 9b4c840, lx and w64, route sl421, [MANAGED-SAVES.md](MANAGED-SAVES.md) §6): the managed run loads a
  provisioned managed pair, saves generation 2 (the same image bytes the ordinary run saves), ends at the same flip with the same state
  digest and audio as the ordinary run of the same binary; the ordinary card is untouched; kills after `verified` / `decision` recover to
  generation 1 / 2.

Not proved: game runs beyond sl421 on lx/w64, the modproof release set (not run; and smoke only until a fix branch), power loss, native
Windows, an Android device. The capability rows stay `stub`-only (`state.managed_pair`, `pair.manifest`); `state.managed_route` is
available nowhere.

## B2a: the capture-only fact broker (lane the fact-broker work, branch a work branch)

**Status: SMOKE, not release evidence.** The stage-0 review (`<work>/stage0rev/REVIEW.md` §2) found false-green paths in modproof
(provenance, control cache, identity strength, witnesses counted before the subscription test, UNAVAILABLE ≠ PASS). Until the harness
lane the proof runner revision lands, the PASS below is a smoke result. The contract is MODAPI.md "The fact broker". Evidence is in
`<evidence>/`. Builds and runs were remote (<shared-host>, <build-host>, <shared-host> podman); nothing was built or run on the maintainer's
PC. The tree proved is 3cb00544d: a work branch rebased onto a fix branch a59c06b2a, where the proof profile needs the harness
capability that rrun.sh writes.

### Host tests (p4pc-ci on <shared-host>; `host/`)

- `tools/p3/tests/modapi_host_test.sh` (-m64, -m32): **ok** (`ht2.log`). The broker block checks these:
  - the facts profiles: player and dev are refused, proof is armed;
  - hard off: nothing is captured or published;
  - a battle: phase, reserve, a startup rotation (a finish with no root), commit, packets during the root and its tail, finish, a
    non-settling state, then STANDBY settles with 2 packets, HP -42 and SP -2;
  - one total order with no gap, and the logical tick;
  - an unknown site is refused;
  - the terminal: an interrupt on top; a reservation that is never committed is cancelled with no fact; a terminal-closed root that is
    unsettled at the end is outcome 2; an open interrupt root at the teardown is outcome 3; Ended carries 2 unsettled;
  - an observer that raises and pumps inside its delivery: the raise is queued for the next batch, and both barriers are refused as
    nested;
  - the title barrier: the old epoch publishes, then run 1 starts with epoch.begin and seq 1; a duplicate title barrier is refused and
    does not change the epoch;
  - a subscriber over its quota stops alone and the trace goes on;
  - a full queue: STOP; 128 facts are discarded and nothing more is published;
  - raise_fact is refused for a provider that is not a fixture;
  - the fixture provider: unknown site, nested echo, flood and stop; it is refused in dev.
- `tools/p3/tests/modgate.sh x64 lx w64`: **all ok** (`modgate2.log`). This covers a fix branch's scenarios and the planner catalogue
  with `orpheus.fixture-facts`; the plan hashes are identical on all three targets.
- `tools/p3/tests/modproof_host.sh x64 lx w64`: **PASS** (`modproof_host2.log`). The golden `capabilities.txt` was re-blessed. Only the
  w32/proof and lx/stub manifests changed: they gained `facts`, the `fact.*` kinds and the fixture provider. modproof selftest: 23
  checks, including the fact-transcript cross-target failure.
- `modapi_sites.py selftest` ok (bit 32 is a capability bit now). `check --decomp` (pubrepo 5979435) places all six `facts.*` rows.
  `facts.load` sits in the unity unit `src/Main/g_data.c`: `g_data_2.c` is a part, and the first build said so.

### modproof (`modproof-3/summary.txt`, increment `the fact-broker work`)

`MODPROOF PASS the fact-broker work commit 3cb00544d control 5902a792f fixture 3c03283a1d91`, on routes ng, visit, fn430, l10 and s2425 (a field
and calendar route: four days, 4/21 → 4/25), × lx/w32/w64/l64, in the proof profile:

| Case | Verdict | What it shows |
|---|---|---|
| compiled-out (`-DP3_MODAPI=OFF`) | PASS | identical to the control; no `p3mod:` line |
| hard-off (hostile stale selectors, `P4PC_MODS_PROFILE=proof` among them) | PASS | identical, status off |
| safe (the facts package named) | PASS | identical, status safe, no fact line |
| **armed** (noop observes `facts`; the trace subscriber writes the transcript) | PASS | **identical to the control** (steps, flips, state lines, audio, end) on all 20 runs. The **fact transcript is identical across the four targets on every route**: ng b89bef76 (91 facts), visit 596f2c0a (89), fn430 217ac30d (150), l10 ad539ae8 (136), s2425 0208bd19 (68). Every claimed kind is witnessed on every target: battle routes `battle.begin/end`, `turn.started`, `action.settled`, `battle.phase`, `epoch.begin`; s2425 `calendar.day` 4, `field.enter` 24, `field.exit` 38, `epoch.begin` 2. No `F refused`, `F STOP`, re-admission or orphan commit line |
| **negatives** (proof fixture orpheus.fixture-facts) | PASS | identical to the control and across targets. On every battle route: `F refused UNKNOWN_SITE site=999`, `F nested raise ... queued for the next batch` (the echo is published one batch later: witness `fact.fixture.echo` 1), `F STOP OVERFLOW` at the first battle.end delivery. The game is unchanged after the stop |
| player-profile | PASS | the facts package in a player run is refused; the run is identical |
| bad-package (zero digest) | PASS | refused, identical |
| unbuilt-kinds (`fact.menu.open`, `fact.shuffle.time`, `fact.level.up`) | UNAVAILABLE | no reviewed site: the capability gate refuses them |
| runtime-failure, rollback | UNAVAILABLE | no faulting observer in a game build (the broker's fail-closed stops are the fixture's and the host test's); no managed pair |

Lane counts, lx (the same on every target): `turn.started` = `action.settled` on every battle route (ng 9/9, visit 29/29, fn430 61/61,
l10 32/32). Every admitted root closed exactly once, and no admission came before its previous root settled.

Two corrections, stated plainly:

1. The first judgement said FAIL. The negatives case required the fixture's lines on s2425 too, and s2425 has no battle, so the fixture
   never acts there. The manifest's expectation was wrong, not the run. `modproof.py` gained `log_present_routes`, the manifest sets it to
   the battle routes, and the same runs were re-judged with `evaluate`, with no rerun (`summary-before-evaluate.txt` is the first
   judgement). The fixture hash changed because the manifest is part of it.
2. An earlier tree (99bd7cad7) never built: the first mirror pass refused `facts.load` in the part file. The proof is 3cb00544d.

**Findings (not fixed here):**

- `field.exit` is any field-root teardown, including event-scene and transient roots. On ng it fires 49 times against 6 `field.enter`.
  Its payload for an event root is that root's own ids. The two kinds are not a pair. A paired "field left after control" needs either an
  "entered" latch in the broker or a site at the control-loss point; until then a consumer must not pair them.
- The logical tick counts `kwlnTaskMain` passes from boot, including loading and the title (it is about 333,000 at the first title in a
  turbo matrix run). It is deterministic across targets, but it is not X22/X31's clock.
- The fixture's stop leaves the rest of the run without facts by design. The broker's stop is per process (D5-like). It is not
  re-armed at the title.

**Not proved:** Android (no build of this tree), native Windows (Wine only), menu / Shuffle Time / level-up sites, the review §5 order-1
exit items beyond capture (stale tokens and holds and returns need tickets and B2b), a burst from real game sites (the overflow is the
fixture's), and pictures.

## Stage 0 fixes (the stage-0 fixes, a fix branch)

The Astra stage-0 review (`<work>/stage0rev/REVIEW.md` §1, §5 item 1) found the gate's launch authority, admission and mount open. Fixed on
`a fix branch` (a8a658d61 + a59c06b2a, on d2f509556); the behaviour is in [MODAPI.md](MODAPI.md) "Turning it on" and "Resolve before mount".

| Review blocker | Fix | Test (host, `tools/p3/tests/modgate.sh` unless named) |
|---|---|---|
| `!p4cfg_player_run()` was the only proof authority (any `SDL_AUDIODRIVER`, `P4PC_CONFIG`, test switch) | `p3gate_classify`: the launch grants the request; proof = plain start + the harness's capability file for an isolated scratch card (consumed); dev = plain/ELF start, saves moved off the ordinary card; mod-manager starts player only | `classify` (every launch × request × capability × save folder), `escalate` ×10 (no-arg, `--mods`, Aemulus, Reloaded-II, explicit ELF, unknown, `SDL_AUDIODRIVER`, `P4PC_CONFIG`, another card's capability, the ordinary card), `proof-ok`, `dev-saves`, `dev-mods` |
| the host re-read the package from the environment; refusals kept its frozen copy and profile | approval = the gate's frozen bytes, single use; revoked on refusal; one-hot profile; trace/log dev/proof only | `modapi_host_test.sh` (no approval, consumed, revoked, two-bit profile) |
| a planned layer could vanish at the mount (`sce_cdvd.c` ignored the result; Reloaded rollback) | the scan stages the indices that mount (all or none); `p3gate_commit_mount` compares the mounted-set digest with the plan's and stops; `sceCdInit` never mounts a subset | `mount-moved`, `mount-fail` (injected registration failure), `mount-lost`, `drift-mount` (an added file is never served) |
| `P4PC_OVERRIDE_DIR` survived refusals | every refusal clears every selector and forbids the developer root for the process (`vfs_developer_forbid`); setenv failures stop | `override-refused` (actual VFS read), `escalate` (override gone), `stale` |
| `[textures] pack` read before the ini was loaded; CLI selected differently | `p3gate_select_launch`: one selection for a start and the CLI, the settings loaded first (read-only for the CLI) | `selection`, `selection-error`, `cli N` = `parity N` plan hash or refusal for all 18 packages |
| partial scans, unchecked `mp_add_file`/settings, prefix-valid lock, empty Reloaded set armed | whole or refused; exact 64-hex lock; `empty` state is unarmed Off | `tex-deep`, `lock-bad` |
| boot record: any completion counted | nonce-qualified; the watch starts after the committed mount | `boot-nonce` |
| no final admission evidence | `admission.txt` after the mount: state, launch, profile, nonce, hashes, disc bound/unbound, mounted set, rules, texture start (the pack readers take the plan's folder only) | `receipt` |

Host results (<build-host>, p4pc-ci; logs in `<evidence>/`): `modgate.sh x64 lx w64` 249 lines rc=0, plan hashes identical
across targets (`modgate-a8a658d.log`; x64 again on a59c06b2a, `modgate-x64-a59c06b.log`); `modapi_host_test.sh` -m64/-m32 ok;
`mods_folder.sh x64,lx,w64` ok. Builds: lx of a8a658d61 (<shared-host>), the four modproof targets of a59c06b2a, Android arm64 `libmain.so` of
a59c06b2a on <build-host> (30,599,192 bytes, sha256 `37ffa795…`, `rb-android-a59c06b.log`: a build, not device evidence).

modproof 0b on a59c06b2a vs 5902a792f, ng/visit/fn430 × lx/w32/w64/l64 (`modproof-0b/`, fixture 9651d2c6a743), **SMOKE ONLY** until
a fix branch lands (its PASS paths are the review's §2 false-green paths): hard-off, safe, armed, intended, player-profile and bad-package
PASS; runtime-failure and rollback UNAVAILABLE (negatives PASS); compiled-out first INCOMPLETE (<shared-host>'s disk guard refused the w32/l64
variant builds: `summary-run1.txt` = `summary.txt`), then PASS on its own rerun (`summary-compiled-out.txt`). The armed proof runs show the
new launch path in the game on all four targets (Wine included): `plan ARMED: mode checked, profile proof, launch plain`, `disc bound`, the
capability written by `rrun.sh`, and `ADMITTED: the plan's 0 file layers are mounted (set sha256 … = the plan's)`; the player-profile
runs show `P4PC_MODS_TRACE / P4PC_MODS_LOG are ignored in a player run` and the refusal.

Still open from the review (not this lane's fix): modplan allocation-failure propagation and truncation (§4 P1), the renderer's
`noteReplaced`/pending-replacement hardening (§1 P1), Unicode roots and restart tests, Config rows as one transaction (`registerSettings`),
`p3mod_target` mapping unknown OSes to Linux, and the provider-only package × target matrix.

## Order 1 join (lane the join, `the mods branch`): contracts 1.1 and the format-2 release sets on the joined HEAD

`the mods branch` d2f509556 + `a fix branch` (a59c06b2a, docs 88787d309) + `a fix branch` cdf340a08 + `a work branch` ba6de3d03 + `a work branch`
aa9f9be47 + `a work branch` 3bd64bcad + `a work branch` 5901c4d5d / `a fix branch` 1d837a444 + `a work branch` 63930c992 + the dependency update's LodePNG
344647e (cherry-picked: only the LodePNG rows/test, not the dependency update's earlier miniz/FFmpeg/cbs commits). Then a7792c623 (code) and docs
commits. Evidence: `<evidence>/`.

**Conflicts and how they were resolved.**
- `config/modapi/proof/0b.json` (the tool work, the managed-save work carried the format-1 harness version): a fix branch's `p3.proof/2` kept (parent
  decision). `docs/p3/MODPROOF.md`: format 2 kept; the harness 48d01e1 result section joins as history marked format-1 smoke.
- the tool work carried the OLD the data-schema work (e0a1ede68/7a0fa9d8c): `modplan.c`, `modplan_test.c`, `modschema_gen.py`, `proof/o1-data.json` take
  a work branch. The tool's Python planner (`tools/p3/orpheus_mods/planner.py`, a line port of `modplan.c`) then disagreed with the game's
  planner on 46 of 405 inputs (the data-schema work 6e8c2c4b8's new refusals): ported (`check_catalogue`, total settings order, strict
  limit/rank numbers), parity back to 0 differ. The tool's `doctor` golden (57 catalogue members) and `docs/mods/members.md` regenerated.
- `tools/p3/modproof.py`: the fact-broker work had extended the format-1 harness (fact lines, transcript, witness groups, `log_present_routes`);
  ported onto format 2 (MODPROOF.md §1-2): the `E` line is a publication (diagnostic `pub.fact.<kind>` + the transcript), the provider's
  delivery is a new `p3mod: ret ev fact.<kind> b= n=` line written after its callback returned (`p3mod_broker.c`); the transcript is
  compared across targets in every case; `deliveries_more`, `log_present_routes`; the broker's `F` lines are no loss lines.
  `proof/o1-broker.json` and `proof/o1-data.json` rewritten as `p3.proof/2` (the schema refused both).
- `config/modapi/capabilities.tsv`: every lane's rows kept, `modcaps_table.inc` regenerated; the capabilities golden re-blessed once
  after the whole join. MODAPI-PROOF.md: every lane's section kept. `.github/actions/build/test.sh`, `third_party/README.md`: HEAD +
  the LodePNG row/test only.

**Contracts 1.1** (MODAPI-CONTRACTS.md §2, §12): `MC_CONTRACT_MINOR` 1 with the golden (`minor=1` in every manifest; a 1.0 client
GRANTED, 1.2 refused `NEWER_CLIENT`); `modproof.py` `CONTRACT = (1, 1)`. **Parent decisions** (MODAPI-CONTRACTS.md §13): the tick barrier
accepted provisionally as A's post-both-packet-pumps barrier (Astra review pending), `field.enter`/`field.exit` a pair +
`field.teardown`, managed saves repair slot + explicit adopt (MANAGED-SAVES.md §7).

**Host tests on a7792c623** (<build-host>, p4pc-ci podman; `host/`): `modproof_host.sh` x64 lx w64 w32 PASS (x64/lx in `ht-modproof`, w64/w32
rerun with `XDG_RUNTIME_DIR` set in `ht-modproof-w`: the first Wine run printed Wine's XDG warning into the C answers; 8 goldens incl. the
re-blessed `capabilities`, vectors, 108 real receipts, 433-document corpus, `modproof_schema` 27 negatives, `modproof` selftest 38
checks, orpheus-mods 78 cases + parity 405 inputs x 4 targets 0 differ); `modgate.sh` x64 lx w64 rc 0 (plan hashes identical);
`modapi_host_test.sh` -m64/-m32 ok (the field pair test included); `managed_pair_host.sh` x64 lx w64 w32 PASS; the Luau profile
(`tools/p3/luau/build.sh` l64 lx w64 w32 + `compare.py`): COMPARE PASS (units, scripts, corpus 10^6 pairs, vmcorpus, fpdirty identical
to the goldens on all four).

**Release set 0b** (`rel-0b/`, inputs `4ee804bd32ac`, judgment `20261214-001626-48ea83466432`; ng, visit, fn430, chk x lx, w32, w64, l64;
control 5902a792f): `MODPROOF SMOKE PASS`: clean-on, compiled-out, hard-off, safe, armed, intended (first change = the first ACCEPT on
every changed route and target: ng, visit line 70 in=23→46, fn430 line 122 in=33→66; chk identical), player-profile, profile-escalation,
bad-package, control-after-plan PASS; runtime-failure UNAVAILABLE (negative PASS); rollback UNAVAILABLE (gate).

**Release set the fact-broker work** (`rel-broker/`, inputs `bd6d9d5ad14f`, judgment `20261214-010302-d157817727cb`; ng, visit, fn430, l10, s2425 x
the four targets): `MODPROOF SMOKE PASS`: clean-on, compiled-out, hard-off, safe, armed, negatives, player-profile (`REFUSED UNAVAILABLE
... key=facts`), profile-escalation, bad-package, control-after-plan PASS; unbuilt-kinds UNAVAILABLE (gate); runtime-failure UNAVAILABLE
(negative PASS); rollback UNAVAILABLE (gate). armed: every fact kind a counted RETURN (`ret ev fact.<kind>`), the game identical to the
control, the transcripts identical across the four targets (ng `1b3ffefd7562` 96 facts, visit `37e2ad56c7e6` 90, fn430 `61e57e6e07bf`
156, l10 `e78e3e87a573` 152, s2425 `b83f096e0df5` 91). The pair on the lx armed runs: enter/exit/teardown ng 6/5/49, visit 2/1/1, fn430
7/6/6, l10 17/16/38, s2425 24/23/38: every exit follows the enter of the same field, no enter while one is open, no pair spans an epoch
(the one open field per run is the field the route exits the process in).

**Android**: arm64 `libmain.so` of 911f432cf (code = a7792c623) built on <build-host> (30,746,184 bytes; `rb-android.log`), build only, no device run.

**Release: UNMET for both** (honestly): runtime-failure UNAVAILABLE (no faulting provider in a game build: needs a D5 runtime path),
rollback UNAVAILABLE (no managed pair in game builds: C1b), failed-last-mount DEFERRED (host test only: `modgate_test mount-fail`),
arm-then-disable DEFERRED (no two-start runner), intended DEFERRED for the fact-broker work (capture only, by design), pictures, ordinary card trees,
Android devices and native Windows not measured.

**What is available per profile on the joined HEAD** (catalogue `config/modapi/capabilities.tsv`, the gate's `mc_check`):
- `player`: `orpheus.noop` with `battle.begin`/`battle.end`/`damage.before_clamp` (DEFER only), `plan.launch`, `wire.p3mw`; no fact,
  no script, no data, no managed save.
- `dev`: the player set + `orpheus.demo-damage`, `trace`, `rand`.
- `proof`: the dev set + the fixtures (`orpheus.fixture-stall`, `fixture.order_hold`, `orpheus.fixture-facts`), `facts` and every built
  fact kind (epoch.begin, battle.begin/end, turn.started, action.settled, battle.phase, calendar.day, field.enter/exit/teardown,
  fixture.echo), `receipt.proof`.
- `stub` (host only): the contract stubs (broker/publisher/state, `plan.v2`, receipts), `plan.data` + `data.schema` (A1/A2 planning),
  `script.*` (B1 restricted Luau, N1 decimals: linked into no game build), `state.managed_pair` + `pair.manifest` (C1a; the game route
  `state.managed_route` is available nowhere; internal builds only).
- Nowhere: `data.skills.power`/`name` (A3/A4), `mod.saved` (C1b), `battle.started`, `inventory.give`, `ui.notify`, the damage/reward
  rules, `fact.menu.open`, `fact.shuffle.time`, `fact.level.up`, `orpheus.test-faulty` (host-test builds only).

## Not proved here

- Device runs (Android), native Windows (the Windows targets ran under Wine), and real-Windows dynamic behaviour.
- Routes beyond the seven listed.
- Pixels of the identity and intentional-delta modes beyond pic1.
- A save, a reload, a title return: ABI 0 has none of them.
- Performance at native speed: only turbo route time was measured (E0a2 §5); frame-time tails, the GPU host and Android are open.
- A natural stalled head (only the fixture reaches the busy branch, E0a2 §2); the packet drop (§3); the maintainer of the enemy AI
  script task's draws beyond "outside the battle task" (§1); RpRandom and the effect generator's direct callers; randomness
  ownership by a provider (observe only).
