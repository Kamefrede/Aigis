# Proving a mod API increment with one command (stage 0b)

Status: **stage 0b of the public mod API** (lane the proof harness work, branch `the proof harness branch` on `the mods branch`; harness format 2 by lane the proof runner revision, `a fix branch`: the stage-0 review's P0 fixes). This is the harness every
later lane (A1-A4, B1-B3, C1, D1-D3, E1, the Nyx proofs E0b/c/d) uses to prove its increment, plus the canonical codecs, capability
manifests and contract stubs those lanes build against. The contracts themselves are [MODAPI-CONTRACTS.md](MODAPI-CONTRACTS.md)
(Agreements A/B/C v1: the doc wins over anything here); the as-built API is [MODAPI.md](MODAPI.md); the proofs are
[MODAPI-PROOF.md](MODAPI-PROOF.md). Source of the requirements: `<work>/an API review/REVIEW.md` §8 rows "0b proof harness" and "Release
evidence per increment".

## 1. The one command (harness format 2, lane the proof runner revision: the stage-0 review's false-green paths closed)

```
python tools/p3/modproof.py run      --increment 0b --out DIR [--commit REV] [--control REV] [--cases a,b] [--routes r] [--targets t] [--release]
python tools/p3/modproof.py evaluate --out DIR [--oracle FILE] [--release]      # strictly offline
python tools/p3/modproof.py freeze   --increment 0b --out DIR [...]             # only the frozen inputs
```

From the PC (Git Bash, a tools copy of the commit under test: `git archive REV tools/p3 config/modapi | tar x`, then
`MATRIX_REPO=<repo>`; there is no Orpheus checkout on the maintainer's PC) or from any checkout with the remote
hosts' keys. Every build and game run is remote (`matrix.py` → `rbuild.sh`, `rrun.sh`; Wine for the Windows targets).

| Step | Writes | Reads | Rule |
|---|---|---|---|
| **freeze** | `DIR/inputs.json` + `inputs.sha256` | the manifest, git (commit, control, trees, the commit's route files flattened exactly as the matrix does, the commit's catalogue and harness files), the saves | written once; a later run re-derives it and refuses any difference (`the inputs changed since ...: a new run needs a new --out`). Pins the manifest **bytes**, commit/control + trees, every route's row, blob and flattened text (sha1 = the matrix's run key, sha256), saves, packages, every case's full effective environment (profile included), the catalogue (the tools copy must equal the commit's), target flags, the sha256 of the harness and runner files at the commit and in the tools copy, contract/wire/receipt versions and the **scope** (a narrowed `--cases/--routes/--targets` is recorded and can never earn a release verdict) |
| **run** | `DIR/mx/<case>/` (one `matrix.py` run per case) and `DIR/artifacts/<case>.json` (once) | inputs.json | always `--routes-from new` (both sides run the commit's flattened route); the first case gets a **fresh** control (`--no-run-cache`); a case with `control: commit` runs the commit as its own control. The artifact pins the capability-gate prediction per target, the sha256 of `matrix.json`, of every run output and audio line, and for a build variant its cmake flags, binary sha256 and whether it contains the mod host's log strings. A case directory is never run twice into the same `--out` |
| **evaluate** | `DIR/judgments/<stamp>-<an earlier batch>/` (`summary.txt`, `judgment.json`, `receipts/<case>/{new,ctl}/*.p3mw` + `receipts.tsv`) | only DIR (and `--oracle`) | no git, no build, no host. Refuses: `inputs.json` ≠ `inputs.sha256`; another harness format; artifacts of other inputs (mixed fixture); a missing or changed run file; a `matrix.json` that pins another commit/control/tree; a run of another flattened route or environment; another binary for the same role + target between cases (mixed pins); a control with an environment. `--oracle` may fix expected metadata only: other cases, environments or builds need new runs |

`summary.txt` line 1 is the **smoke** verdict (`MODPROOF SMOKE PASS|FAIL|INCOMPLETE ...`: did what ran pass), line 2 the **release** verdict
(`MODPROOF RELEASE PASS|UNMET (unmet: ...)`): PASS only when every release role (`modproof_schema.RELEASE_ROLES`) has a case that
PASSED on the full scope; an UNAVAILABLE or DEFERRED role, a subset, a role not run and unmeasured evidence (shots, ordinary card trees,
Android device, native Windows) are named. Exit 0/1/2 by the smoke verdict; `--release` exits 3 unless the release verdict is PASS.

### The manifest schema (`p3.proof/2`, `tools/p3/modproof_schema.py`)

Closed and versioned: an unknown field, a duplicate JSON key or case id, a wrong type, a target/profile/role typo, a member that is not in
the catalogue, a regex that does not compile is refused before anything is built. Meaning is validated too:

- the fixture splits its routes into **battle routes** and **unchanged routes** (reviewed route facts); an intended change accounts for
  every route, may only change battle routes and keeps every unchanged one identical (the two earlier false 0b manifests, kept in
  `tools/p3/tests/modproof/manifests/`, are refused; their oracle in this schema is refused too: `ng is a battle route`);
- an intended change names its **first changed site** (an ACCEPT) and the case it diverges from (the armed noop run);
- an active case names its package (exact id + digest), and **every claimed callback** of that package (owned decisions, observed
  events; `trace` is a diagnostic) has a required delivery with a minimum ≥ 1; a delivery the package cannot receive is refused;
  required and absent sites may not overlap;
- a refused case names its exact refusal line (regex) and, when the capability gate is the reason, `gate: {code, member}`;
- a case whose role's capability is missing is `unavailable: {why, refusal: {code, member}}`: it runs only as its negative test (if it
  has an environment) and its release role stays UNMET;
- every release role is a case or `deferred` with its reason;
- (the join, for the B2a broker) `deliveries_more: [{deliveries, routes}]` adds delivery groups with their own routes (e.g. the
  field and calendar facts on s2425 only), closed and checked like `deliveries`; `log_present_routes` (a list or `battle_routes`) limits
  `log_present` to routes where the line must appear (a fixture that acts in battles only); a package that observes `facts` claims the
  deliveries `fact.<kind>` and must require at least one.

Needs are derived, not copied: the provider, owned decisions and observed events of a case's package come from the package parser
(`parse_package`: every field once, known keys only), plus the case's own `needs`. Do not copy a manifest by hand; write the cases of
your increment and let the schema refuse what does not hold.

### How a later lane proves its increment

1. Add `config/modapi/proof/<increment>.json` (`p3.proof/2`): the release roles as cases (or deferred with a reason), your cases as
   `extra` or as the role they prove; `python tools/p3/modproof_schema.py check FILE`.
2. Every member your cases use gets a row in `config/modapi/capabilities.tsv` (§3); a member you have not built stays `-`: its case is
   `unavailable` with the expected refusal, never a PASS.
3. New evidence lines: a delivery is logged **after** the callback returned (like `ret ev`/`dec`), never before a subscription test;
   teach `parse_run` the line as a delivery or a diagnostic, never an enabled bit.
4. `bash tools/p3/tests/modproof_host.sh` in the p4pc-ci image, then `python tools/p3/modproof.py run --increment <yours> --out DIR`.
   Cite DIR's `inputs.json` sha256 and the judgment directory in your MODAPI-PROOF.md section.
5. If you replace a stub (§5) by a native owner, its golden transcript must still come out byte for byte, or the agreement gets a new
   version first (MODAPI-CONTRACTS.md §11, §12).

## 2. What counts (the judge)

| Check | Rule |
|---|---|
| a run counts | the matrix ran it (`status done`), the game's **process exit code** is 0 (`game_rc`, not the script's `exit` text), it ends as its route says, 0 TRAP lines, nonempty step and state ledgers, an audio hash, no withdrawal/loss/exhaustion line. Both sides |
| the control | valid as above, clean (status off, no `p3mod:` line), **identical in every case that ran it** (a control that differs between cases = contaminated or non-deterministic: FAIL) |
| identity (`vs_control: identical`, every unchanged route) | every step's (flip, label) in order, the final flip, every `[state flip=` line, the audio stream hash, the end, the TRAP count. Two missing audio hashes are **not** equal |
| across targets | in **every** case: the same identity + equal delivery counts + equal status + the same **fact transcript** (sha256 of every published `p3mod: E` line in order: ordinal, epoch, logical tick, battle, kind, payload; no presentation time) against the first target |
| intended change | every changed route differs from the control on every target, every unchanged route is identical; on each changed route and target the first line of the decision/trace stream (`dec` + `T` lines) that differs from the armed noop run is an **ACCEPT** of the named site whose input (`in=`) equals the noop's **DEFER**, and no step or state line before that flip differs from the control |
| deliveries | **callback returns** only: `p3mod: ret ev <event>` (written after a subscribed provider's event callback returned; `p3mod_emit`) and `p3mod: dec <decision> ... <ACCEPT|DEFER|ERROR>` (after the decision callback returned; counted as `<decision>` and `<decision>.<outcome>`). At least the minimum on every target of every delivery route; `deliveries_absent` must be 0 (the noop never ACCEPTs or ERRORs) |
| diagnostics | `p3mod: ev` (a capture: written before the subscription test, so it proves no delivery) as `ev.<event>`, `p3mod: T` as `trace.<kind>` (`trace.rand` also counts draws), `p3mod: E` (a fact published to the broker's trace subscriber, written before the provider's callback) as `pub.fact.<kind>`. Recorded in the receipt, never a witness. The provider's fact delivery is its `p3mod: ret ev fact.<kind> b= n=` line (after the callback returned), a delivery `fact.<kind>`. The broker's own `p3mod: F ...` lines are judged by the manifest (`log_absent` / `log_present`), never as loss lines |
| active run | the package line names the exact id and digest prefix, the gate's `plan ARMED` line the case's profile, a plan sha256 line exists |
| refused run | the gate's `REFUSED ...` line matches the case's exact refusal (a generic "refused" never satisfies another test) |
| compiled-out | no `p3mod:` line and no armed plan in any run (any is a runtime activation), and the variant binary contains none of the mod host's log strings |
| availability | the gate is predicted with the case's **own** profile on every target; an unexpected refusal or grant is a FAIL (never UNAVAILABLE); a partly available case is a FAIL |

Not judged (named in the release verdict): pictures (no picture route in the 0b fixture), ordinary card trees, Android devices, native
Windows. A cached control is marked `source=cache` in its receipt (with the matrix run that made it); a fresh one `fresh`.

**The run cache** (`matrix.py`): a run is cached only when it is clean (no `--run-env`); its key includes the role's full effective
environment, and a cached control is used only when its record says `clean`, an empty environment, the very key and the output's
sha256 (`--no-run-cache` never uses one). So a modded run of a binary can never be the control of the same binary (case
`control-after-plan` proves it on the game).

### Receipts (`p3.receipt` v2)

`case mode role target route end ends rc flips traps steps_n steps states_n state audio? shots? plan? out binary flat status refusal?
source fixture deliveries diagnostics draws?` (MODAPI-CONTRACTS.md K12.1 wire; `modcodec.c` validates: role `new|ctl`, source
`fresh|cache|reuse`, `flat` 20 bytes, `refusal` iff refused, sorted nonzero rows, no delivery in a run that did not end). v1 (stage 0b)
still decodes: the 108 receipts of the 0b join run are kept byte for byte in `tools/p3/tests/modproof/receipts/` and decoded by C on
every target and re-encoded by Python in the host test.

## 3. Capability manifests

`config/modapi/capabilities.tsv` (generated into `src/platform/mod/modcaps_table.inc` by `tools/p3/modcaps_gen.py`, `--check` in the
host test) adds **availability per target and profile** to the build's ONE capability catalogue (MODAPI-CONTRACTS.md §3). It never
defines a name: `modcaps_gen.py` fails when a decision/event/diagnostic row disagrees with `p3mod_host.c` (`kDecisionNames`,
`kEventNames` by bit) or the planner's catalogue-only decisions (`modplan.c`, `ai.tables`). Rows also cover formats (`wire.p3mw`,
`plan.launch`, `plan.v2`, receipts, participant records), the stub contracts (profile `stub` only) and the planned public members of
the design (unavailable everywhere until their lane: `battle.damage_rule`, `mod.saved`, `data.skills.power`, ...). Nothing is `stable`.

Targets `lx l64 w32 w64 android`; profiles `player dev proof stub` (`proof` = the harness's private fixtures, e.g. the stall fixture;
`stub` = the linked test client, never a game binary).

`src/platform/mod/modcaps.c`: `mc_check(request, target, profile)` is the ONE answer for check (CLI) and boot (host), so they cannot
disagree. A request is `{client, contract major.minor, wire format, needs[{id, minRevision, optional}]}` (wire doc `p3.need` v1).
Refusals, in canonical order (version first, then needs sorted by id, so a shuffled request gives the same first refusal):

| Code | When |
|---|---|
| `OLD_CLIENT` | contract major older than the host's, or a wire format older than `MW_FORMAT_MIN` (refused before its needs are read) |
| `NEWER_CLIENT` | a newer major, a newer minor, or a newer wire format |
| `DUPLICATE_NEED`, `UNKNOWN_MEMBER`, `UNAVAILABLE` (member + owner lane + target/profile), `REVISION` | per need |

An optional need that is not available is granted as **absent** (the client must guard it), never silently present.
`mc_manifest(target, profile)` writes the available members as a canonical `p3.caps` document (golden `capabilities.txt` holds four).
`modproof.py` has a Python twin of `mc_check`; the host test requires both to answer every need document identically.

Contract version: **1.0** = Agreements A/B/C v1 (`MC_CONTRACT_MAJOR/MINOR`). The private formats (provider ABI 0.2, site ABI 3, plan
format 1, rules package 0) are never negotiated by a client.

## 4. Codecs

`src/platform/mod/modwire.{c,h}` (C, allocation-free) and `tools/p3/modwire.py` (Python, the same bytes): the **P3MW wire format 1** is the
concrete form of the agreements' wire rules — `"P3MW" u8 format, K domain, u16 version, root record`; tagged values U64 / I64 / BOOL /
KEY / HASH / BYTES / REC (sorted unique keys) / SEQ, little endian, no padding, no pointer or platform-size field; absent data = absent key.
The decoder accepts **only canonical bytes** (unsorted or duplicate keys, a bool other than 0/1, an unknown tag, a bad key byte, counts,
lengths or nesting past the limits, a document over `MW_DOC_MAX` (1 MiB) or `MW_NODES_MAX` (65,536 values), a trailing byte: refused),
so equal values have equal bytes and equal SHA-256. Errors are the typed refusal `{code, owner, phase, key?, expected?, actual?}`
(`P3Refusal`; `owner` holds a full 63-byte id). **C and Python mean the same** (MODAPI-CONTRACTS.md K12.1): keys are tested byte by byte
with an explicit length in both (no regex), both writers refuse `SIZE`/`NODES`, both readers refuse them before the scan, and the
strictness corpus (`modwire.py --write-corpus`, 433 documents) gets the same code at the same offset from `modstub_client corpus` on
every target. The C reader walks containers with a linear iterator (`mw_iter`/`mw_next`), never a re-walk per index.

`src/platform/mod/modcodec.{c,h}`: closed schemas + semantic checks for

| Domain | Record |
|---|---|
| `p3.plan` v2 | Bind + contributors (id, kind, frozen order, version, digest) + composite decisions (site, `exclusive`/`reducer`, owners). Refuses ORDER, DUPLICATE_ID, UNKNOWN_OWNER, MODE, CONFLICT_DECISION (names both owners), a reducer whose owners don't follow the frozen order, and a format-1 document as OLD_CLIENT. Host boot integration is stage 1 (A2): today the game arms plan format 1. |
| `p3.receipt` v1 | the stage-0b harness receipt: case, mode, target, route, end, exit, flips, traps, state, audio?, shots?, plan?, draws?, status, fixture, witnesses (sorted, nonzero). Read only (archived receipts) |
| `p3.receipt` v2 | the harness receipt of format 2 (§2 "Receipts"): ROLE, SOURCE, FLAT, REFUSAL, DELIVERY_UNENDED, WITNESS_ORDER/ZERO refusals |
| `p3.action.receipt` v1 | Agreement A `Receipt`: ticket, status applied/rejected/cancelled; applied carries `actual`, the others a `reason` |
| `p3.participant` v1 | Agreement C `Participant` without callbacks: owner, version, required, uses with byte budgets (64 KiB per owner for saves, 8 MiB for O/B), sorted `after`, no self edge |
| `bind`, `epoch` | Agreement A `Bind`, `Epoch` (wire keys `world_revision` etc.) |

Cross-language: `modstub_client vectors` writes fixed documents; `modwire.py --check-vectors` decodes, re-encodes (same bytes) and
dumps (same canonical text). `modwire.py --write-fixtures` writes good and bad receipts the C validator must accept / refuse with the
expected code, on every target.

## 5. Stubs and the golden cross-interface transcripts

`src/platform/mod/modstub.h` + `modbroker.c` (A), `modpub.c` (B), `modstate.c` (C): in-memory stubs that keep each agreement's
ownership, ordering, refusal and epoch rules. **Not linked into the game**; `tools/p3/tests/modstub_client.c` links them. Each
transcript is printed by `modstub_client golden NAME` and must equal `tools/p3/tests/modproof/golden/NAME.txt` byte for byte on x64,
lx, w64 and w32 (`MODPROOF_BLESS=1` rewrites them from the first target: review the diff before committing).

| Transcript | Shows |
|---|---|
| `plan-refusal` (staged plan refusal) | a plan v2 with two owners of an exclusive decision refused naming both; check and boot give the same capability refusal; a publisher recipe whose second half is stale is refused **whole**, staging released in reverse, readers still see the pristine generation; a publish without every product witness refused; the valid half as a new recipe publishes generation 2 |
| `child-interrupt-terminal` | reserve before init, captures held behind the unresolved header, accept releases header then children; packet work registered before enqueue; an interrupt suspends its parent (linked, not a second paid root); close refused while suspended / while a child is pending; one retire, one close; one pump per tick; a cancelled admission publishes nothing; the terminal flush cancels children explicitly, closes the root `aborted` once, Ended once |
| `save-load-cancel` | participant registry: duplicate owner, registration after seal, the **actual** cycle (`a>c>b>a`); publication edges `locked → pending → staging → verified → decision → installed → acknowledged → cleanup`; a kill before the decision: begin refused until recovery, abort = `recovery-required`, recover = `restored-old`; a live predecision abort = `aborted` (idempotent); a kill after the decision: abort = `already-committed`, recover = `finished-new`; a load cancelled after preflight and a load refused by one invalid part both leave the prior world unchanged; apply commits in sealed order |
| `generation-retire` | pins refused under the load fence; the old generation retires only when its last reader releases; storage reuse refused while pinned; a stale lease refused for read and release; a same-content reload gets a new load epoch |
| `retry-stale-token` | freeze refuses new requests and pumps; invalidate with a wrong fence refused; invalidate starts attempt 2 and cancels attempt 1's tickets internally (never delivered across epochs); every attempt-1 token refused as `STALE_TOKEN` (close, capture, a child seeded from it); in attempt 2 the first ticket applies and the second, bound to the old world revision, is rejected `stale-revision` |
| `stub-bounds` | the broker filled to exactly 128 facts (Ended + header/finish + 31 children + captures), +1 capture and +1 reservation refused `CAPACITY` (never dropped), a barrier whose batch does not encode moves nothing (queue, seq, world, tick), the full batch seals; the state stub with eight 63-byte ids (seal order whole), a part over its declared 32 bytes aborts the whole transaction, the retry starts from begin |
| `joint-handshake` | MODAPI-CONTRACTS.md K12.3 on A + B + C: a save on an outstanding drain refused and the SAME attempt released (tokens still valid, the ticket applies), a clean-drain save then release, a load prepared on B and C then cancelled (prior world and generation unchanged), the load again: one swap (B generation 2, C apply, A attempt 2), then every stale completion refused and nothing of attempt 1 published in attempt 2 |
| `capabilities` | four manifests (l64/player, w32/proof, android/player, lx/stub) and every refusal of §3 incl. old and newer clients and an old wire byte |

## 6. Host test

```
podman run --rm -v "$PWD":/s -w /s localhost/p4pc-ci bash tools/p3/tests/modproof_host.sh [x64 lx w64 w32]
```

`modcaps_gen.py --check` (incl. the catalogue cross-check); per target `-Werror` build of the client, `units` (codec, schema, plan,
participant, action receipt, catalogue, writer SIZE/NODES and iterator checks), the eight transcripts, the vectors, the Python fixtures
through the C validator, the 108 REAL archived receipts through the C validator (their bytes pinned by `receipts/0b-e9784f7.sha256`), the
strictness corpus (C = Python, code and offset), the Python/C capability parity; then `modwire.py --check-vectors` and `--check-corpus`,
the real receipts re-encoded by Python, `modproof_schema.py selftest` (21 negative manifests incl. the two earlier false 0b manifests) and
`modproof.py selftest` (the judge's negative tests: an altered middle flip, a control without audio, a crashed process, an empty ledger,
a wrong refusal, an `ev` capture without its return, a noop that ACCEPTs, another package's digest, an unexpected refusal, partial
availability, an earlier divergence, a change on the unchanged route, a compiled-out activation, ...). Exit 0 = PASS.

## 7. Not done here (honest limits)

- The stubs are not the native owners: no game site calls them, no barrier, fence or participant exists in the game (MODAPI-CONTRACTS.md
  "What exists toward A/B/C"). `runtime-failure` and `rollback` are UNAVAILABLE for game runs at 0b (release roles UNMET): no linked
  fault provider, no managed pair. Their negative tests: a package naming the unlinked `orpheus.test-faulty` must be refused with that
  exact reason and the run identical to the control; rollback is refused by the capability gate (its stub behaviour is the
  `save-load-cancel` and `joint-handshake` transcripts). No mid-run withdrawal/D5, no durable rollback is proved.
- Deferred roles (0b.json `deferred`): `failed-last-mount` (the fence of a fix branch is joined, but its injection hook exists only in
  `P3GATE_TEST` builds: proved by `modgate_test mount-fail`, not by a game run) and `arm-then-disable` (needs a two-start runner: rrun.sh
  starts the game once per run directory).
- The proof profile needs the harness's capability (a fix branch): `rrun.sh` writes `proof.cap` for the run's own scratch card whenever
  `P4PC_MODS_PROFILE=proof`, so every matrix/modproof proof run has it; `P4PC_MODS_PROOF_WITHHOLD=1` withholds it (case
  `profile-escalation`: an inherited proof profile must be refused).
- The cache fix makes old run-cache entries unusable by design (the key changed): the first runs of every control are fresh again.
- `mc_check` is not yet called by the gate/host at boot (the join's `p3mod_admit` is the admission point; wiring the catalogue's
  availability into it is the next increment's change, with `modgate_test parity`).
- The fixture is provisioned by the matrix's own path (route texts by commit, saves copied by `rrun.sh`); there is no separate remote
  fixture store. Pictures (`pic1`) are not in the 0b set; Android is not run (build only elsewhere); Wine is not native Windows.

## 8. Result of the 0b set on the mods branch (12/13)

(History, joined from the proof harness branch 48d01e1 through a work branch: a run of the **format 1** harness, which the stage-0 review
found to have false-green paths; it is SMOKE evidence only. The format 2 results are in MODAPI-PROOF.md.)

`python tools/p3/modproof.py run --increment 0b --commit 21c24f5 --cases hard-off,armed,intended,bad-package,safe,runtime-failure,rollback,compiled-out`
(tools of 3a9065a; the game sources of 21c24f5 are those of 8623dc9 + files no target compiles), control = merge base 5902a792f,
routes ng / visit / fn430 on lx, w32, w64, l64. Evidence `<evidence>/0b-run2b/` (`summary.txt`, 96 receipts,
all accepted by the C validator; the matrix directories).

`MODPROOF PASS 0b commit 21c24f5ec control 5902a792f fixture 35052024e3a5: hard-off PASS, armed PASS, intended PASS, bad-package PASS,
safe PASS, runtime-failure UNAVAILABLE (negative PASS), rollback UNAVAILABLE, compiled-out PASS`

- hard-off (7 stale selectors set), safe (safe mode + demo package + missing folders), bad-package (zero digest), the runtime-failure
  negative (a package naming `orpheus.test-faulty`) and compiled-out (`-DP3_MODAPI=OFF`): identical to the control on all 12 runs each,
  with the expected status lines and no forbidden line.
- armed (noop): identical to the control, identical across targets including witness counts; e.g. fn430: battle.begin 1, battle.end 1,
  damage.before_clamp 84 (all DEFER), 714 traced draws; visit: 2 / 2 / 50 / 413; ng: 1 / 1 / 9 / 132.
- intended (demo-damage): changed on every route as intended and identical across targets: ng 53,063 flips (control 53,529), visit 3,727
  (5,410), fn430 8,017 (12,713), the same as MODAPI-PROOF's gate-601/612 delta; ACCEPT witnesses on every route.
- The first evaluation (`0b-run2/summary-first-manifest.txt`) said intended FAIL because the manifest listed only visit and fn430 as
  changed routes: ng's first battle has party hits on Shadows, so the expectation was wrong, not the run; the manifest was corrected
  (3a9065a) and the same runs re-evaluated. The runtime-failure negative was re-run with the corrected package (`orpheus.test-faulty`).
