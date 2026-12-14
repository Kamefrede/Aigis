# The mod API: the three common contracts (Agreements A v1, B v1, C v1) and their owners

Status: **recorded, proposed private contracts** (stage 0a of the public mod API, lane the join, branch `the mods branch`). They are the
interface the parallel lanes build against (stage 0b proof harness, then A1-A4, B1-B3, C1, D1-D3, E1 and the Nyx proofs E0b/c/d). They
are **not** an exported FFI and nothing here is a modder promise. Today only the parts marked *exists* below are code; everything else is
a contract to build to. Sources: the maintainer-approved design `<work>/modapi3/DESIGN.md` (decisions D1-D6), its Astra review
`<work>/an API review/REVIEW.md` (§5 = A, §6 = B, §7 = C, §8 order of work), the seam ledger `<work>/modapi2/SEAMS.tsv` (X01-X33). The as-built
contract of the existing code is [MODAPI.md](MODAPI.md); the proofs are [MODAPI-PROOF.md](MODAPI-PROOF.md).

A contract changes only by a new version of its agreement (A v2 ...), recorded here with what changed, why and which lanes must follow.
A lane that needs something an agreement does not give asks for a version, it does not fork one.

## 1. Owner decisions recorded

| # | Decision (owner, 12/13) | Where it binds |
|---|---|---|
| D1 | Breadth through a **preview tier** next to a stable tier; Roblox-shaped Luau API (PascalCase services, `:Connect`, rules) and TOML data patches | every lane; preview is a compatibility label, never permission to ship an unproved seam (review §0) |
| D2 | Activation stays **outside the game** (launcher / CLI / profile); no MODS row when mods are off (`P3MOD_HARD_OFF_STRICT`) | the gate (`modgate.c`), D1/E1 |
| D3 | **Cosmetic** mods use normal slots, **gameplay** mods managed slots with explicit copy-in/export (`P3MOD_SEPARATE_MANAGED_SLOTS`). Cosmetic is a *noninterference contract*, not a file type or an author's claim (review §3.2) | C v1, A2 classification |
| D4 | Same-field data conflict: the **player picks once**, recorded in the lock; `after` is an order hint, not consent | B v1 §6.1 "Choice is consent", A2 |
| D5 | Script runtime error: the **whole mod stops at the next safe point**, game continues, player told; native providers keep their reviewed fallback | A v1 item 6 vs D5 shutdown (kept separate), B1/B3 |
| D6 | Provider order after the preview: `travel` + menus, `inherit`, `direct`, then Nyx's | §5.3 planning |

D7-D13 of the design and Nyx Q2+ are **not** approved; nothing here assumes them. A Config page edits options, never the active plan:
gameplay changes take effect only at a new authorized launch or load with the appropriate migration.

## 2. Versions: one number per format, never shared

| Format | Current | Owner (file) | Changes when |
|---|---|---|---|
| Public authoring API (`api = 1` in `mod.toml`, `min_api`) | **none shipped** (design only) | D1 tool + generator (future) | a member is added (minor) / broken (major). No public guarantee from `api = 1` in an unproven preview. |
| Provider ABI (`P3M_ABI_MAJOR.MINOR`) | **0.3** (the fact-broker work: the `facts` event, `P3MHostV0.raise_fact` for fixtures) | `include/p3mod/abi0.h` | a context, callback or event appears (minor, appended fields) or moves (major) |
| Site ABI (`P3M_SITE_ABI`) | **4** (the fact-broker work: `p3m_barrier`, `p3m_fact`, bit 32 `P3M_ON_FACTS`) | `include/p3mod/site_bridge.h` | a bridge declaration a game unit gets changes |
| Capability catalogue (decision/event names, `p3m_on` bits) | joined, see §3 | `p3mod_host.c` kDecisionNames/kEventNames, `site_bridge.h` P3M_ON_* | a capability is added; rows are append-only |
| Rules package format (`orpheus-mod=`) | **0** | `p3mod_host.c` p3mod_parse_package | a key is added (and the parser refuses it before) |
| Launch plan canonical format (`MP_PLAN_FORMAT`) | **1** | `src/platform/mod/modplan.c` | a record or field changes; the hashes change with it |
| Plan input corpus format (`orpheus-plan-input`) | **1** (provider rows gained EVENTS and `fixture`, `limit fixtures=`; the data-schema work added `limit data=`, `scenario`, `schema`, `pristine`, `source data`, `patch`, `choice`; old files still parse) | `modplan.c` mp_parse_input | |
| Data records of a plan (`data N ...`: patches, pristine values, resolved values, picks) | **1** (`MP_DATA_FORMAT`; absent when no data source is selected, so every other plan keeps its bytes) | `modplan.c` serialize_data ([MODAPI-DATA.md](MODAPI-DATA.md)) | a record or a field of them changes |
| Data schema (`orpheus-data-schema`, `config/modapi/schema/schema.txt`) | **1** (generator rev 1, decomp gate 612); its sha256 is in every data plan, a D4 pick is keyed by its binding + semantic revisions | `tools/p3/modschema_gen.py` (A1) | regenerated at every decomp pin with `--diff`; the format number changes when a row kind changes |
| Selector set (what safe mode / a refusal clears) | 11 variables (`modgate.c` kSelectors) | the gate | a new way to select a mod appears: it joins the set **in the same commit** |
| Persistence formats (managed pair, `Mod.Saved`, lock file, id map) | managed pair **1** (internal, C1a: P3MW `p3.pair`, `p3.pair.parts`, `p3.pair.current`, `p3.pair.journal` v1, [MANAGED-SAVES.md](MANAGED-SAVES.md)); `Mod.Saved`, lock file, id map: none yet | C v1 (C1) | a field or a file of a generation changes; old pairs are refused (`VERSION`), never guessed |
| Agreement A / B / C | **v1.1 / v1 / v1.1** (this page; the minors are §12 K12.3-K12.4) | this page | §11 |
| **Contracts bundle** (what a client negotiates) | **contracts 1.1** = A v1.1 + B v1 + C v1.1 (since the join, `MC_CONTRACT_MINOR` 1; 1.0 = A v1 + B v1 + C v1 was the proof harness work) | this page (parent decisions 12/13 and 12/14) | a client (stub, harness, Nyx proof, a later lane) declares the bundle, not three versions; the bundle lists the agreement versions it contains. **Different major: refused. Newer minor than the host: refused. Older minor: accepted** (only for what it declares) |
| **Wire format** of A/B/C values | **P3MW 1**: a domain/version tag, then little-endian fixed-width fields, length-delimited strings and sequences, keys sorted and unique, an absent optional field is **absent** (never zero, never a sentinel); no padding, pointers or platform-size fields | the proof harness work codec (parent decision 12/13) | a field is added or a meaning changes (with a bundle minor or major) |

A newer minor than the host is refused, an older one is accepted only for what it declares. Version, size, required features and
capacities are negotiated **before** arming (A v1 wire rules).

### 2.1 Profiles (parent decision 12/13)

Every run has exactly one **profile**, fixed before arming and part of the execution fixture. A profile decides which catalogue members
(providers, decisions, events, later services) are *available*; an unavailable member is refused at check and at arm exactly like an
unknown one (check = arm).

| Profile | What it is | Test fixtures | Dev tooling |
|---|---|---|---|
| `player` | a player's start (the launcher, a mods launch, a plain start) | **never** | no |
| `dev` | `orpheus-mods play`, the dev profile (marked on screen, own saves, never a reference run) | no (unless the run is also a proof) | yes |
| `proof` | route matrix, harness evidence runs, Nyx proofs | allowed | as the proof declares |
| `stub` | host-only tests with stub transports (no game) | allowed | n/a |

The join's `allow_fixtures` (planner `MpInput.allow_fixtures`, host `g_p3mod_fixtures_allowed`, today `!p4cfg_player_run()`) is the first,
binary form of this: it becomes a **property of the profile** (player: never; proof, stub: allowed; dev: not unless proof). the proof harness work
implements the profile in code; until then the binary flag stands.

**Provider availability is per profile** (parent decision 12/13: provider ids are catalogue members): a provider that is not available in
the run's profile can never arm, whatever the package says, and the check/arm path refuses it like any unavailable member (with a negative
test per provider and profile).

| Provider | player | dev | proof | stub |
|---|---|---|---|---|
| `orpheus.noop` | yes | yes | yes | yes |
| `orpheus.demo-damage` | **no** | yes | yes | yes |
| `orpheus.fixture-stall` | **no** | no | yes | yes |

**In the game since e9784f7:** `P4PC_MODS_PROFILE` = `player` (default) / `dev` / `proof` selects the profile (a selector: safe mode and
Off clear it; `proof` is refused in a player's start; `stub` and unknown names are refused); `p3mod_admit` asks `mc_check` (modcaps.c,
generated from `config/modapi/capabilities.tsv`) for the provider, every claimed decision and every observed event, at plan time and at
boot. The table rows are the catalogue's; `trace` and `rand` are dev + proof too, so a player run observes battle.begin/end only.
`tools/p3/matrix.py` and `modproof.py` give a run that names a package `P4PC_MODS_PROFILE=proof` unless it says otherwise.

## 3. Capability catalogue of the joined build (exists)

One table per build. The package parser, the planner (`p3gate_catalogue` rebuilds the planner's provider rows from the linked registry),
the gate's admission (`p3mod_admit`) and the site generator (`modapi_sites.py call_capability`, manifest `cap` rows) all read the same
names and bits; `modgate_test catalogue` fails when the planner's static rows (used by `--orpheus-mods ... --input`) differ from the
registry.

| Kind | Name | Index / bit | `p3m_on` bit | Callback | Since | Notes |
|---|---|---|---|---|---|---|
| decision | `damage.before_clamp` | 0 | 2 `P3M_ON_DAMAGE` | `damage_before_clamp` | 0.1 | positive-only demo transform, not the signed X03 contract |
| decision | `fixture.order_hold` | 1 | 16 `P3M_ON_FIXTURE` | `order_hold` | 0.2 | **test fixture only**: providers flagged `P3M_PROVIDER_FIXTURE`, refused in player runs |
| decision (catalogue only) | `ai.tables` | - | - | - | plan 1 | reserved: owns product `battle.ai`; no provider; a package claiming it is refused |
| event | `battle.begin` | bit 0 | 1 | `event` | 0.1 | |
| event | `battle.end` | bit 1 | 1 | `event` | 0.1 | |
| diagnostic | `trace` | bit 2 (`P3M_DIAG_TRACE_BIT`) | 4 `P3M_ON_TRACE` + 8 | none (out-of-band log) | 0.1 | **not a delivered event** |
| event | `rand` | bit 3 (`P3M_EV_RAND`) | 8 `P3M_ON_RAND` | `event` | 0.2 | observe only. `P3M_EV_COUNT` is 2: never index names by the count (the host has a compile-time check) |
| event | `facts` | bit 4 (`P3M_EV_FACT`) | 32 `P3M_ON_FACTS` (+ 4 and 8 for the battle facts' trace sites, no trace lines unless `trace` is observed) | `event` | 0.3 | the published facts of the capture-only broker (B2a, MODAPI.md "The fact broker"); proof/stub profiles only. Each kind is a member `fact.<kind>` (names: `p3mod_broker.c` kKindNames; `modcaps_gen.py` cross-checks them); `field.enter`/`field.exit` a pair, `field.teardown` the raw diagnostic (§13.2); a provider delivery is logged `ret ev fact.<kind>` after the callback returned |
| any | - | - | 1 `P3M_ON_ANY` | - | - | a package is active |

Linked providers: `orpheus.noop` (owns `damage.before_clamp`; observes battle.begin, battle.end, trace, rand, facts), `orpheus.demo-damage`
(`damage.before_clamp`; trace), `orpheus.fixture-stall` (fixture; `fixture.order_hold`; battle.begin, battle.end, trace, rand),
`orpheus.fixture-facts` (fixture; no decision; battle.begin, battle.end, facts: the broker's in-game negative tests).
Site rows by bit (manifest `cap`): 1 → 4 rows, 2 → 1, 4 → 23, 8 → 31 (+ 227 draw sites), 16 → 2, 32 → 6 (the fact-broker work).

## 4. Single owners

Each concern has exactly one owner. Everyone else is a client of it and never writes its state.

| Concern | Owner | Today | Contract |
|---|---|---|---|
| **Sites** (where the game asks: placement, drift, completeness) | the checked generator `tools/p3/modapi_sites.py` over `config/modapi/sites.tsv` + `rand_sites.tsv`; rows reviewed by hand | exists (61 rows, 227 draw sites; site ABI 3) | every new site is a reviewed row guarded by one catalogue bit; no line/address sites; a new hook outside the generator is a review failure |
| **The plan** (what runs: sources, order, claims, hashes, refusals) | `modplan.c` (pure) driven by `modgate.c` (the only arming point) | exists for whole-file layers, texture pack, one rules package | B v1's recipe extends the same plan; nothing arms outside `p3gate_resolve` |
| **Admission of a rules package** | `p3mod_admit` (host), called by the gate at plan time and by `p3mod_boot` at arm time | exists (check = arm since the join) | only init and Config rows can still fail at boot; `p3gate_after_rules` disarms then |
| **Lifetimes: generations** (table/text/AI products, leases, retirement) | the publisher (B v1) | none (the gate freezes whole-file bytes only) | `beginLoad/publish/pin/release/retire` |
| **Lifetimes: handles, epochs, tickets** | the broker (A v1) | `P3MEpoch {run, battle, serial}` only | `Bind/Epoch/Unit`, invalidation at fences |
| **Lifetimes: slot transactions** | the state coordinator (C v1) | internal only (C1a `managed_pair.c`, `-DP3_MODSAVE_INTERNAL`); player builds: `mod_save_transport.h`, the do-nothing form | `begin/route/poll/seal/publish/recover` |
| **Persistence** (what survives a save/load) | the state coordinator (C v1); card transport owns routed handles and file operations only, never the decision to publish | none: ABI 0 writes no save data | participants registered at preparation; managed pair only |
| **Clock** (the logical time gameplay may see) | the broker (A v1): the logical **simulation** tick counted at A's barriers | none public; `p4pc_flip_count` (presented flips) is used privately by the gate's boot record only | `Game.Frame` = recorded logical tick, never wall or presentation time; pause, disk stalls, console and retry UI excluded. Native timer leases (X31) are C v1 §7.2's clock authority |
| **Per-frame gate poll** (`p3gate_poll`, the texture pack work) | the gate, on the game thread once per frame | landing on feat/texnative (the texture pack work) | posts drift stops recorded by worker threads (texture pack) to the game thread; it is **not** an A barrier and runs no mod code |
| **Read fences** | table/product loads: the publisher (B) holds the game read fence; state operations: the coordinator (C) holds the state fence; callbacks: the broker (A) | none | lock order: state fence → generation lease → ordered slot locks; callbacks never run under any of them and never reacquire |
| **Randomness** | natural draws: the game (observe only, E0a2 consumer identity); mod streams: the script host (stream v1, A v1 §7) | consumer identity exists (observe only) | no mod draws from `datCalcRand`/RpRandom; no reseed on retry |
| **Script VM, per-mod data, mod RNG** | the script host (B1) | none | stopped mods (D5) recorded by A and C |

## 5. Agreement A v1: broker, decisions and attempt boundary

Covers B2 + X08/X09/X14/X25/X30/X31. Text = review §5, recorded verbatim in substance; numbered items are binding.

**Wire rules (all three agreements).** Encoded as P3MW 1 (§2), negotiated as the bundle `contracts 1.1` (1.0 clients are accepted for what they declare). Types are wire meanings: `uN/iN` fixed width, `H` SHA-256, counters checked u64 (no wrap), `K`
bounded canonical key, `Seq<T>` counted bounded copy; canonical bytes are domain/version tagged, length-delimited little endian, sorted
unique keys, no padding, pointers or platform-size fields. `Result<T>` = success or a typed refusal `{code, owner, phase, key?, expected?,
actual?}` with private evidence kept apart from player-safe text. Version, size, required features and capacities are negotiated before
arm. Internal tokens are unforgeable; no 64-bit id is coerced to a Luau double. One logical game-owner thread commits; async workers
only turn immutable inputs into staging mailboxes keyed by generation/request token: no callbacks, no completion-order gameplay. No
state change or callback on the render, file, audio, input or watchdog threads. **The off path bypasses preparation, queues, clocks,
participants and slot discovery: zero additional game work beyond the dormant `p3m_on` tests.**

```text
Bind = {session:u64, plan:H, content:H, scenario:K, generation:u64}
Epoch = {bind:Bind, run:u64, attempt:u64, battle:u64, worldRevision:u64}
Unit = {battle:u64, slot:u16, incarnation:u64, form:u32}
Root = {battle:u64, admission:u64}; Origin = {root?:Root, parent?:u64, kind:K, owner:K}
Fact = {epoch:Epoch, tick:u64, capture:u64, origin:Origin, site:K, kind:K, payload:Value}
PublicEvent = {sequence:u64, kind:K, view:Snapshot, cause?:PublicId, data:PublicValue}
Action = {ticket:PublicId, owner:K, expected:Scope, deadline:Barrier, args:PublicValue}
Receipt = {ticket:PublicId, status:Applied|Rejected|Cancelled, actual?:PublicValue, reason?:K}
Decision = {site:K, scope:Scope, input:FrozenView, proposal:Value, budget:u32}
Scope = {epoch:Epoch, relevantRevisions:Seq<Pair>, subject?:Unit, lease?:Token}
reserve(origin, limits) -> Result<Token>       capture(token, fact) -> Result<void>
accept(token, admission) | cancel(token, reason)     close(root, outcome, finalCounts)
decide(Decision) -> Defer | ValidatedValue | Fault(owner, code)
request(Action) -> Result<Ticket>              barrier(kind, tick) -> Result<BatchDigest>
freeze(epoch) -> Result<DrainFence>             invalidate(fence, reason) -> void
```

1. **Producers own truth.** Main/order reserve serial and bounded storage before synchronous init; nested observations carry the token.
   Accept only after the actual branch, turn and READY publication; cancel abandoned reservations (private diagnostic, no phantom
   TurnStarted). Busy head and pre-fight rotation do not advance the clock. On acceptance release the admission header, then buffered
   children in capture order (reserved FIFO regions; later dependent facts wait behind unresolved headers). TurnStarted at regular
   acceptance, ActionStarted at committed intent (skip/cancel explicit), sealed fields never revealed there. Init is not intent.
   Interrupts link/suspend, never a second paid root. Identities `(root, child, packetSerial, resultOrdinal)`, independent of reused
   addresses. Custom native, BF, direct scene and orphan/system causes have typed origins or are unsupported, never guessed from the
   current actor. Snapshot before mutation where needed, outcomes after application; proposed ≠ applied ≠ observed. No LastActor-only
   dedup (A,A and A,B,A).
2. **Native settle is not the queue drain.** Register child/packet work before enqueue; retire on applied or explicit cancellation, also
   during terminal flush. Seal the producer set, latch finish exactly once after END waits, resolve descendants and pending counts, close
   the root once (settled, interrupted-final, skipped, aborted); ActionFinished carries outcome/detail, never inferred from finish
   (MODAPI.md "Action over": finish ≠ settle). Scheduler debits at its reviewed native edge, not in a subscriber. Started on committed
   roster/encounter; explicit roster deltas. Real win latch, rewards and caller disposition captured separately. Ended = immutable final
   receipt once at the resolved exit (escape, scripted loss, defeat, timeout, forced exit, no-return, no-award reasons); a held retry
   loss is **not** Ended. Absent data is marked absent, not zero. No queued reward crosses a failed or replaced attempt.
3. **Three audiences.** Raw trace and secrets stay with native owners; trusted decision scopes by purpose; public by positive typed
   projection **before** allocating public ordinals, quotas, logging or waking subscribers. No private ids, digests, task positions,
   receipt reasons, targets, skills, forecasts, conditional menus, ordinal gaps, callback counts or timing as side channels. Only the
   charging source + a generic public fact until execution or public interruption. Hash public transcripts on hidden twins (including
   inspector, replay, AI, notifications, cues, menus, held input). **Blindness is not promised by filtering events alone**: a
   Nyx-qualified profile restricts or excludes truth catalogs, replacement AI, attack-specific hooks, file overrides, unconstrained HUD,
   private BF commands and early `DamageRule`; a privileged inspector is never in reference play.
4. **One pump, never nested.** Named barriers need linked-site evidence: post-both-packet-pumps with tasks quiescent; field control
   regained with no transition/cutscene/loader; pre-teardown after the final flush; load/title boundary. Not a host flip, not a worker
   completion, **not `p3gate_poll`**. Per barrier: commit native latches and the stop set → seal the current FIFO and a read revision →
   iterate fact sequence, plan ordinal, registration serial over a fixed subscription list → validate staged intent, flush eligible
   writes in ticket order → publish copies to the next queue only. Callbacks read historical event values plus an explicitly marked
   current snapshot, never live state; a mod's journal sees its own prior staged writes only. Registration during dispatch refused; a
   scene continuation resumes at most once per later eligible barrier with a lease. Host writes during flush feed the **next** batch;
   no second drain in a tick. No nested gameplay decision during script evaluation (no mutating getter, synchronous event, recursive VM
   or formula). Duplicate pumps by tick/domain refused. Off/safe and title respected even when work is pending.
5. **Requests aren't writes.** Enqueue returns a ticket or an immediate refusal, never an `added` amount. Bind expected run/attempt,
   object incarnation and relevant stock/party/field revision; revalidate at the named commit, no retargeting. Default field-only, short
   explicit expiry; battle→field needs an explicit qualified caller-return lease. Recheck caps, stock, currency owner, locks, exact vs
   partial (default exact), reserve all linked effects first; one receipt per accepted ticket. On invalidation settle cancelled tickets
   internally, never across epochs. Snapshots stay historical; live handles expire on leave, slot reuse, morph or generation change;
   saves hold typed keys, never handles. Causation tracked across batches: no `Changed → Give → Changed` loop (self-repeat refused by
   default, chain length, per-origin fanout and age capped incl. cross-mod cycles). Expected rejection ≠ script budget poison. Mandatory
   event/receipt storage pre-reserved; plans exceeding burst bounds refused; mandatory overflow after visibility = invariant stop.
6. **Decisions and E0b.** A host site runs a synchronous, no-yield, read-only reducer; apply once or DEFER exactly once (today:
   `DEFER/ACCEPT/ERROR` of ABI 0). An independent checked BF task may wait across pumps with a pinned generation + its own typed
   continuation, deadline, PC, journal, owner and scope, **not** a suspended public rule. Stage vars, flags, costs, exposures, private
   draws, intent and facts with read-your-writes; no shared RNG to undo. Revalidate the lease on resume; at commit validate targets,
   costs, response and publish once. Before visible effects: discard on failure, try the complete pristine graph once through all
   safety checks, then a legal reviewed skip or a controlled stop. An escaped command marks an irreversible edge before issue. Never
   replay a spawned scene. No mod observer inside this journal. **E0b fallback is separate from D5 script shutdown.**
7. **Replay channel.** Record route, build, plan, inputs/delays, save pair, actual clocks and all natural draws (stream, consumer,
   ordinal, origin, bound, pre/post, result: the E0a2 consumer identity is the start), tasks, interrupts, packets and terminal/return
   receipts to privileged bounded evidence. Pin effect four words, prior percent, RpRandom 31 words + 2 indices, MT 624 + index and
   private streams; record the first divergence. Mod stream v1: SHA-256 over domain + length-prefixed run seed / mod id / name + LE64
   counter, first LE32 word; bounded integers by rejection on full multiples of the span; Fisher-Yates over dense copies; test vectors
   in fixtures. Proof: two fresh workers, shuffled sequence and after another plan; busy, yield, cancel, A/B/A, forced, terminal,
   reentrant attempt, stale worker, queue max+1, fault-after-effect. An unknown consumer or a diagnostic drop fails the proof.

**What exists toward A:** the E0a trace (capture only, out-of-band, `trace` diagnostic bit), the E0a2 consumer identity of every battle
draw (observe only), epochs `{run, battle, serial}`, synchronous `DEFER/ACCEPT/ERROR` decisions, "action over" = settle (checker-enforced).
`p3mod_emit` calls **one** linked observer directly: that is not a broker. No root callbacks, no barrier, no ticket.
**the fact-broker work (B2a, capture only):** `p3mod_broker.c` captures public facts at their settle points into one bounded queue per epoch and
publishes them in one order at three named barriers with reviewed sites (`tick` = end of `kwlnTaskMain`, `title`, `load`) to the trace
and a linked observer: items 1 (reserve before init, accept at publication, cancel without a phantom event, settle after finish), 2 (one
close per root incl. terminal and teardown, Ended once) and 4 (one pump, never nested; nested raise to the next batch; duplicate pump
refused; teardown at title/load) as far as capture goes; overflow stops the subscriber or the broker, never the game. Still no script
delivery (B2b), no request/ticket (item 5), no decision journal (6), no replay channel (7), no public projection review (3) beyond
id-free payloads; the logical tick is the broker's own until X22/X31 share a clock. MODAPI.md "The fact broker". The tick barrier is
accepted provisionally as item 4's post-both-packet-pumps barrier (§13.1, Astra review pending); `field.enter`/`field.exit` are a pair
(§13.2).

## 6. Agreement B v1: one publisher, many products

Covers A1-A4 + X17 + E0b. Review §6, binding.

```text
Product = {media:H, scenario:K, container:K, member:K, descriptor?:u16, block?:u16}
Layout = {schema:H, stride:u32, count:u32, size:u32, align:u32, fieldMasks:Seq<Mask>, readerSet:H}
Patch = {owner:K, serial:u32, source:Location, product:Product, row:K, field:K,
         selector?:K, expected:H, op:Op, value:CanonicalValue, exclusive:bool}
Recipe = {orderedPackages:Seq<Package>, schema:H, settings:H, choices:Seq<Choice>,
          map:IdMap, inputs:Seq<ProductDigest>, patches:Seq<Patch>, bf?:CheckedInputs}
Frozen = {bind:Bind, recipe:H, products:Seq<OriginalAndFinal>, ir?:GraphSet, map:IdMap, claims:Seq<Claim>}
prepare(Recipe, PristineReader, Limits) -> Result<OwnedFrozen>
beginLoad(Frozen, reason, ReaderFence) -> Result<LoadToken>
source(LoadToken, Product, OriginalDigest, Layout) -> Result<BorrowedBytes>
loaded(LoadToken, Product, witness) -> Result<void>
publish(LoadToken, PostprocessWitness) -> Result<GenerationLease>
pin(Bind, readerKind) -> Result<Lease>    release(Lease)    abort(LoadToken)    retire(Bind)
```

**Owner and ordering.** The host publisher owns immutable buffers, schemas, origin chains and checked graphs. The data author, the BF
linker, texture/VFS and native projection are clients, not parallel loaders with their own priority. All output namespaces are indexed
by canonical product and actual covered bytes/semantic aliases (enclosing archives, embedded BMDs, alternate spellings). Whole-file vs
descendant, opaque vs checked and two incompatible owners are refused **before mount** (the gate's `CONFLICT_PRODUCT` is the first
instance). No cascading reads of another mod's partially patched values. The full plan digest (diagnosis) differs from the gameplay
content digest (normalized inputs, schema/semantic revisions, ordered gameplay closure, effective settings, decisions, row map, resolved
bytes, banks/policy, relevant native versions; no machine paths, staging or session counters). Only proven noninterfering cosmetics stay
outside the content digest. Saves, replay and retry refer to that identity; build and session tokens bind execution. A generation number
alone is not compatibility.

1. **Prepare, no readers.** Authenticate media + final executable binding, scenario path and original product hash from pristine
   source. Validate enclosing lengths, counts, strides, endian, alignment, offsets, ranges and expected values with checked arithmetic
   (C layout is not writer authority). Reject unresolved aliases, mixed union arms, overlapping masks, reserved/sentinel/opaque values,
   unreviewed reader sets and stale plans. Decode once, validate the final graph, produce same-size staged images; exact diff of
   writable bits only, padding untouched. Literal originals and the original BF fallback graph stay pinned. Staging complete (generated
   script output, resources, every expected product) before exposure. Background prepare on frozen copies only; worker completion order
   never feeds recipe order.
2. **Load, fenced.** The game read fence is acquired before the first pointer write **or pool reset**. `battle.c:760-922`
   (`btlLoadResourceDesc`/`btlLoadResourceDescs`/`btlUpdateTableReloadTask`) reuses `gBtlResCdvd`, assigns pointers as each block copies,
   consumes source `align16(size+4)` but destination `align16(size)`, loads eight descriptors sync or by polling. Validate terminator,
   count, destination footprint and exact source bounds first; pending IO bound to token, scenario and descriptor; a repeated unfinished
   poll is inert. At the normal source handoff supply matching immutable bytes for the copy: no resize, no second pool, no premature
   destroy. `Kernel/h_fileSetup.c:78-139` sequences item → battle → startup data; `Main/g_data.c:654ff` (`datLoadHelpAndItemTables`) parses
   item/help separately: stage the same scenario generation before the first item reader. `btlInitAnswerPlayerRecord` (`battle.c:834`)
   mutates derived records: compare after that pass. **If an uncontrolled task can observe partial tables or a stale cache, no live
   publish there**: clean restart with a verified boot path, or refuse. A pointer flip cannot atomically replace the in-place pool.
3. **Publish, lease, fail.** After every witness and postprocess, publish coherent bindings and the host read snapshot at one quiescent
   boundary, then release the fence. Leases carry the physical load epoch. No scripts/worker callbacks under the fence. Pins start at
   lookup and outlive the caller through async task/packet/cache release; drain old readers before reusing storage. Reload rebuilds from
   pristine with the identical frozen recipe. Fault before touching the live pool: release staging in reverse, old generation intact;
   **after** the first in-place write: readers stay blocked and a verified coherent prior set is reconstructed if proved, else abort and
   restart clean. Never mixed, never a silently skipped edit, never a save. Empty/identity uses the original load path; compare logical
   bytes and pointer targets.
4. **E0b integration** (Nyx). One link unit = scenario-correct AICALC #15 records + #16 party and #17 enemy graphs + command schema and
   private remaps, related messages/policy/native boss bindings. Journey and `_F` are not substitutes. Validate conditions/skip groups,
   selector arguments, zero sum vs no valid target, inclusive weight boundary; no unexamined #2 data. Graph slots and original calls kept;
   checked host IR grows only in its own bounded storage, never retail blocks. Transitive closure resolved (unchanged callers, named
   packet, cached event index, tactic name, numeric refs). Fallback pins **all pristine**. Fixed 502-table holes and signed reserved
   ranges kept; host 0x1000-0x1fff, symbol-remapped private 0x2000-0x7fff in the checked dispatcher only. No unchecked bytecode. X29
   native bosses stay separate.

**Patch calculus (§6.1, binding for A2):** permanent keys distinct from names and ordinals; explicit `Patch.Set/Add` in `data.luau`;
canonical order DAG → normalized id → source key → operation serial; equal *set values* coalesce, two `add 2` mean +4; D4 winner among
distinct sets first, then exact bounded rational product with one truncation toward zero, exact signed add, then clamps
(`5 × 3/2 × 2/3 + 1 = 6`); reject crossed bounds, zero denominators, overflow incl. final encoding; untouched packed bits preserved.
`after` orders only; a recorded choice is keyed by the complete normalized conflict set and re-asked on a relevant delta. Lists by unique
pristine slot identity + expected value. **Rows are a budget, possibly zero**: SKILL #1 and command records are 464 active of 624 ids and
that is *not* 160 free spells; zero allocatable until a per-scenario attested compatible intersection exists. Text: MSG #1 = 624 × 19
bytes; #4 is a 285-message BMD; help is `help/datSkillHelp.bmd`; text-span-only edits with a byte-for-byte token skeleton.

**Gate B** (before A3 lands): CLI vs boot canonical diff parity, permutations, conflicting aliases, absent media, one-bit drift, corrupt
descriptor size, repeated and cancelled poll, wrong scenario, first-read witnesses, title/reload twice, stale pin, fault after descriptor
7, the actual effect and an original-vs-changed BF edge. The joined proof changes exactly one field and one helper in one generation,
then refuses either invalid half **without exposing the other**.

**What exists toward B (the data-schema work, order 1):** the generated schema (A1) and the patch calculus with D4 picks in the launch planner (A2),
planning only: [MODAPI-DATA.md](MODAPI-DATA.md). The planner refuses a data source in every game start (`UNAVAILABLE`) until the publisher
(A3) exists. **Before that:** the gate resolves before mount, hashes every planned file, freezes whole-file bytes (identity checks on every
open; a texture pack's identity only from the texture pack work) and refuses an opaque replacement of an owned product (`battle.ai`). There is no
publisher, no Product/Layout schema, no generation and no lease.

## 7. Agreement C v1: state participants, managed publication and retry

Covers C1 + E0c/E0d. Review §7, binding. One state coordinator, **two transports**: the durable pair (save/load, never replay memory)
and volatile O/B checkpoints (restart from an authored checkpoint, never exported, never a save). They share ownership, validation,
staging and epoch fencing, not payloads or permissions. One exclusive state operation at a time (load, restore, title, table
transition included). Staging can request B's prepared generation; commit at the same game-owner barrier before any reader. No callbacks
under transaction locks.

```text
Slot = {profile:K, namespace:Ordinary|Managed|Dev, card:K, kind:K, index?:u16, scenario:K}
Pair = {slot:Slot, lineage:OpaqueId, generation:u64, parent?:H, format:u32,
        gameContent:H, map:IdMap, image:H, ico:H, sys:H, parts:Seq<Part>, manifest:H}
Part = {owner:K, schema:u32, required:bool, size:u32, hash:H, bytes:Blob}
Use = ManagedSave | ExactLoad | Adopt | Migrate | Export | RematchB | OperationO
Participant = {owner:K, version:u32, uses:Mask, maxBytesByUse:Limits, after:Seq<K>,
    capture(use, frozenView, out) -> Result<void>,
    validate(use, ownedInput, scratch) -> Result<void>,
    stage(use, scratch, arena) -> Result<Prepared>,
    commit(Prepared) -> void, abort(Prepared) -> void}
begin(Slot, Use, expectedGeneration?, Epoch) -> Result<Txn>
route(Txn, fileKind, offset, count) -> Result<StageHandle>
poll(Txn, operationId, transportStatus) -> Pending | Failed | Complete
seal(Txn, fence) -> Result<Verified>     publish(Verified) -> Result<DurableReceipt>
prepareLoad(Txn, consent?) -> Result<ReadyWorld>    apply(ReadyWorld, fence) -> void
recover(Slot) -> Result<LastCoherent>    abort(Txn) -> Aborted | AlreadyCommitted | RecoveryRequired
```

**Ownership.** Core owns slot identity, controller consent, immutable verified bytes, scratch retail projection, manifests and
transaction state. Card transport owns routed handles and durable filesystem operations, **not** the decision to publish. Participants
register at preparation (no-state declarations by use, or full coverage), DAG order with stable owner tie-break, unique field ownership,
one cross-validator. B owns map/graph identities; X22 owns confirmed run lineage; X26 effective progress; A callback fences, admissions
and the registry of pending work; the script host per-mod data and RNG. **No arbitrary script save callback.** A missing/duplicate/unknown
required participant, an incompatible version, an over-budget capture, unowned mutable state or a nonempty uncheckpointable queue blocks
the capability. All sections decoded, validated, reserved and cross-checked before commit; commit is an infallible swap (no allocation,
I/O, fallible extension work or script). Abort releases in reverse. Lock order: state fence → generation lease → ordered slot locks.

- `Mod.Saved`: managed only, namespaced by mod id + schema, bounded copy-on-write values (bool, exact integer, bounded UTF-8, dense
  arrays or sorted string maps), canonical format, **64 KiB serialized per owner**, depth/node/key/plan limits, validated before granting
  mutations; versioned pure bounded migrations with consent. Memory/Shared reset on new run and load. Includes stream versions, run seed,
  counters, latched settings, stopped mods and dependency contracts. A logical clock used in decisions must be restorable or excluded.
- The manifest holds image + both icon hashes, the participant directory, canonical payload checksums, schema/dependency/rules/table/bank
  digests, projection version and the complete row map; it excludes itself. Hashes detect damage, not authenticity or history. No local
  battle credit, pending charge, timer, VM, live lease or O/B in a durable pair.

**Durable lifecycle (§7.1).** (1) Route by intent before location mutation: `mc.c:285-301` and `:658-681` call `datBuildSaveImage` also
during load; managed names, recovery and side effects wholly segregated from ordinary and off paths; unproved SaveG/Answer/profile =
explicit refusal everywhere; no raw fallback on a routing miss; owned bytes, lock and nonce pinned across every async poll, stale
completions ignored. (2) Prepare only at an allowed save boundary after a broker drain; scratch retail image (US 36,182 bytes + original
`icon.ico`, `icon.sys`), never temporary live writes; space for backup/temp/journal checked. (3) Publish:
`locked → durable pending(old,new,txn) → private staging → verified → durable commit decision → installed → acknowledged → cleanup`;
game success suppressed until partner files, manifest and marker are complete (`Kernel/h_memcard.c` `H_Memcard_StepSave` 231-745, poll
168); atomic journal; no "two renames are atomic" assumption; adapted and proved per OS incl. Android kill/suspend. (4) Recover before any
managed access; never synthesize a mixed pair, never "latest timestamp"; no managed scan in safe/off mode. (5) Load: verified copy,
everything validated before mutation, B prepared, old universe frozen, applied once, then `Loaded` or `NewGame` (real fresh entry only);
`kwlnResetGameDataForNewCycle` (`kwln.c:537`, called from `datCalendar.c:5783`) and the calendar clear-before-prompt are not consent.

| Input | Allowed behaviour |
|---|---|
| 1 matching managed pair, proved continuity, compatible content | exact restore incl. effective values, stopped mask, counters |
| 2 changed ordinary image or absent continuity | explicit labelled adoption → **new** managed generation; no stale extras |
| 3 ordinary slot, no block | ordinary play or explicit copy-in; never a silent upgrade |
| 4 missing required / unknown / corrupt managed block | preserve; refuse armed resume |
| 5 explicit verified full-pair copy | fork lineage at next publication |

Export: separate ordinary destination with overwrite consent, normalized image + icons only, disclosed losses, no orphan additive ids;
no safe projection → no export, warned **before** enabling such content.

**Volatile transport (§7.2, E0d).**

```text
Checkpoint = {kind:O|B, bind:Bind, lineage:OpaqueId, loadEpoch:u64, key:K,
              caller:CallerSpec, clock:ClockState, parts:Seq<Part>, digest:H}
captureAnchor(kind, verifiedSite, fence) -> Result<Checkpoint>
hold(callerLease, terminalReason, observedCause) -> Result<Hold>
prepareRestore(Hold, Checkpoint, draft?) -> Result<ReadyAttempt>
commitAttempt(ReadyAttempt, fence) -> NewEpoch     giveUp(Hold) -> void
```

The native controller owns two immutable RAM checkpoints (8 MiB budget each, excluding reloadable assets) plus one working draft: no
file, no pointers/task or VM stack. **O** at a proven field resume label, **B** just before `btlStart` (`battle.c:344`) changes state.
Freeze/drain A at each anchor or refuse before entry. A suspended `scene:Battle` Luau stack is **not** checkpointable by copying
`Mod.Saved`: typed continuations + stateless re-registration, or the profile is excluded from retry. A D5 fault after capture invalidates
O/B. Latch before destructive cleanup; hold before `k_event.c` postbattle/PAC and `admini.c` completion polls; clock authority stores
absent/active, seconds, subsecond, state, pause/freeze, start, transitions, digits/pulse (29/30 decrements on the first active tick). No
autosave or external commit across the reversible span. Test: three losses then victory, missing part, stale lease, two draft cancels,
field timeout, last-tick tie, waiting on a menu, operation restart after pickups, zero off-path activity.

**What exists toward C:** in player builds nothing (`src/platform/memcard/mod_save_transport.h` is the do-nothing form;
`save_transaction.c` `p4_save_slot_index` knows numeric slots 0-15 only; `ps2_memcard.c` calls recovery at card open). Behind the
internal flag `-DP3_MODSAVE_INTERNAL` (C1a, `a work branch`, [MANAGED-SAVES.md](MANAGED-SAVES.md)): the native durable pair
(`managed_pair.c`: registry, `begin` = Mkdir intent, `route` = Create/Write, `publish` with the eight edges, `abort`, `recover`,
`prepareLoad`/`apply`, the five load cases' C1a subset) with dummy participants, and the routing of the game's memory card for dev/proof
plans; proven on the host (crash matrix, refusals, ordinary card untouched) and in first game runs (one save route, lx and w64). Still missing: the pre-location save
route and the apply barrier in the game (`mc.c`, C1b/X22), adoption/export/migration/fork, `Mod.Saved`, `Mod.Profile` (no Use yet), the
volatile transport.

## 8. Where the Nyx proofs plug in

Nyx's Revenge proofs are clients of these agreements, not forks (review §8 row 0b: E0b/c/d start from this contract after shared trace
qualification). The separate Nyx readability/public-pin prerequisite (gate-612 signoff) stands.

| Nyx proof | Plugs into | Through |
|---|---|---|
| **E0b** checked BF / AI IR | B v1 item 4 (one link unit in the publisher's generation, pristine fallback) + A v1 item 6 (journal, continuation, DEFER-once) | `prepare/beginLoad/publish/pin` for the graphs; `decide` for dispatch; replay channel A item 7 |
| **E0c** progression participants (true HP/SP, effective level 150, unlocks, bank gauge, dry count, visit/refill, private inventory/builds, traits, Direct/rotation, persistent knowledge) | C v1 participants on the durable pair | `Participant` registered at preparation; X26 owns effective progress, X22 run lineage |
| **E0d** retry (O/B) | C v1 §7.2 volatile transport + A v1 freeze/invalidate fences | `captureAnchor/hold/prepareRestore/commitAttempt`; A `freeze(epoch)` at each anchor |
| X14 event copies with private filtering | A v1 items 1-4 | the same broker; private payloads never in public events |
| X25 natural draw identity | A v1 item 7 | E0a2 consumer identity (exists, observe only) |

## 9. Site, load, poll, teardown and entry inventory of the joined tree (no new callbacks)

What exists at `the mods branch`, so that the next stages place their barriers, fences and participants on named places. Orpheus code by
file:function (line at the join commit); decomp anchors at gate 612 (submodule 5979435).

**Process entry and arming (Orpheus, `src/loader.c` main):**

| Order | Site | What it does today | Owner after the agreements |
|---|---|---|---|
| 1 | `p4gl_texpack_cli`, `p3gate_cli` (loader.c:157-160) | Manage commands; arm nothing | the gate (CLI = same `p3mod_admit` and catalogue as a start) |
| 2 | `p3gate_begin` (loader.c:163) | safe mode before any argument/setting/folder; installs the file layers' guard | the gate |
| 3 | `textures_arg`, `textures_from_settings` (loader.c:164-165), `p4iso_mods_select` / mods launch (loader.c:170-192) | selection only (respect safe mode) | selectors join kSelectors in the same commit |
| 4 | `p3gate_resolve(path)` (loader.c:195) | resolve before mount, hash, plan, arm whole or nothing; boot record thread `boot_watch` (600 presented flips) | the plan owner; B v1 `prepare` will run here (no readers yet) |
| 5 | `p3mod_boot` + `p3gate_after_rules` (loader.c:207-208) | arms the frozen package bytes the gate planned; init + Config rows; disarm on refusal | host admission; A v1 negotiation (version/size/capacities) belongs here |
| 6 | `p4settings_init` (loader.c:210), `p4pc_start` (212) | Config rows; the game starts | - |

**Loads and mounts:** `sceCdInit` → `p4mods_register` (`src/platform/files/sce_cdvd.c:30`): the file layers join the VFS (guard checks
each layer against the plan, `mods_folder.c:548-575`) and every open (`mods_folder.c:446-450`); texture pack reads through
`p4gl_texreplace_guard` / `p3gate_texture_file` (texnative: worker threads `p4gl_texpack.c:762`, results polled on the render side
`p4gl_raster_texpack_frame`, `p4gl_context.c:1261`). Game table loads (decomp): `btlLoadResourceDesc` (`battle.c:760`, sync boot) and
`btlLoadResourceDescs` (802), `btlBootInit` (872), `btlUpdateTableReloadTask` (884) and the Journey/Answer reload task creators (907, 916),
`btlInitAnswerPlayerRecord` (834); `hmallocCreateHonpenFileSetupTask` and its update (`Kernel/h_fileSetup.c:81-114`, created from
`Main/OpEd/op_root.c:469`); `datLoadHelpAndItemTables` (`Main/g_data.c:656`, from `kwln.c:1099` `kwlnInitSubsystems`) and
`datParseItemTblFile` (690). **These are B v1's fence points; none has a mod site today.**

**Polls (game thread unless noted):** the order head `btlOrderUpdate` (sites `fixture.hold.*`, `trace.stall.*`); the battle task
phases `btlUpdateTask` / `btlUpdateDraw3DTask` (`battle.c:132`, `160`; 21 `own.*` scopes); packets `btlPacketUpdateList` /
`btlPacketRegister`; the memory card `H_Memcard_PollCommand` (`h_memcard.c:168`) with `H_Memcard_StepSave` (231) / `StepLoad` (817) /
`StepSlotScan` (991) / `StepBootAreaCheck` (1150); the gate's boot record (`boot_watch`, an SDL thread reading `p4pc_flip_count`; it only
writes `mods-boot.txt`); **`p3gate_poll`** (the texture pack work: once per frame on the game thread, posts worker-thread drift stops; not an A
barrier). Worker threads with no game state: texture pack workers, disc IO (`io_worker.c:63`), sound pacer, render thread: **no mod
callback may ever run there** (A wire rules).

**Teardown and transitions:** `btlDestroy` (`battle.c:275`, site `battle.end`), `btlStop` (202), `btlDestroyTask` (196);
`btlCheckBattleEnd` (413), `btlCanReviveOnDefeat` (490); script battles `btlScrCmd_CALL_BATTLE` (506, trace site) and
`adminiSeqCallBtl` / `adminiSeqCheckBtl` (trace sites); `K_FldEvent_UpdateFldEventTask` (trace site); title/new game:
`gmRootUpdate` (`Main/Game/gm_root.c:33`), `gmRootStartOpeningTask` (149), `gmRootStartCalendarTask` (162); new cycle
`kwlnResetGameDataForNewCycle` (`kwln.c:537` ← `datCalendar.c:5783`); save build/apply `datBuildSaveImage` (`g_data_2.c:237`, called from
`mc.c:287`, `:669`), `datApplySaveImage` (373, from `mc.c:678`), `datVerifySaveImage` (409); process exit (`p3mod_reach_log` atexit when
the trace is on).

**Entry sites of the mod API (placed by the generator):** 61 rows: `battle.begin` (`btlStart`), `battle.end` (`btlDestroy`),
`resolve.enter/leave` (`btlTargetCalcActionResults`), `damage.before_clamp` (`datCalcCalcDamage`), 33 `trace.*`, 21 `own.*`, 2
`fixture.hold.*`; plus 227 draw sites in 81 functions (`rand_sites.tsv`). The manifest's `cap` rows count them by capability bit.

**Placed by the fact-broker work (site ABI 4, bit 32):** `facts.tick` (`kwlnTaskMain`, the tick barrier), `facts.title`
(`gmRootStartOpeningTask`), `facts.load` (`datApplySaveImage`), `facts.calendar.day` (`clndStartDay`), `facts.field.enter`
(`K_Field_UpdateRootTask` START_CONTROL), `facts.field.exit` (`K_Field_DestroyRootTask`: the raw teardown; the broker derives the
`field.exit` of the entered field from it, §13.2).

**Missing for the agreements (to be placed as reviewed rows by their lanes, not here):** A's remaining named barrier evidence (a
battle-only post-both-packet-pumps point with tasks quiescent is subsumed by the tick barrier; field control regained as a *barrier*;
pre-teardown after final flush as its own barrier), B's reader fence around the table loads, C's save routing
before `datBuildSaveImage` location mutation and the load apply point, X22's confirmed new-game/cycle entry.

## 10. The join (stage 0a) and the open seam for feat/texnative

`the mods branch` = main 5902a792f (v0.3.3) + `feat/texnative` ab8f888 (which contains `feat/modgate` f4659a5) + `feat/modapi-the E0 follow-up` 661b1f3,
plus the join fixes:

- **One capability catalogue** (review §3 "join blocker"): the planner's catalogue lists the 0.2 providers (fixture-stall, observers,
  `fixture.order_hold`); the gate rebuilds the provider rows from the linked registry (`p3gate_catalogue`) and the test requires both to
  agree; event names are indexed by bit (compile-time check), never by `P3M_EV_COUNT`.
- **Check = arm**: the gate admits a rules package with the host's own `p3mod_admit` (parse, linked provider, ABI, fixture, claims,
  callbacks, observers, setting descriptors), the planner refuses an observer the provider does not take (`refuse-observes*.plan`), and
  `p3mod_boot` arms the **frozen bytes** the gate planned (no second open of the package file). `modgate_test parity` runs ten packages
  through plan and boot: armed exactly when active.
- **The stall fixture stays proof-only**: `P3M_PROVIDER_FIXTURE`; refused in player runs (planner `allow_fixtures`, host
  `g_p3mod_fixtures_allowed`).
- **No selector leak**: stale secondary selectors with no source are cleared at Off (`modgate_test stale`); a checked plan never runs
  beside a developer override directory (`override-checked`).
- **Generator**: every site row must be guarded by exactly one defined `P3M_ON_*` bit and call only declared bridge functions; the
  manifest gets `cap` rows.
- **Stage 0b merged** (`the proof harness branch` 7f64b7a: P3MW codec, capability manifests, contracts 1.0, stubs, golden transcripts,
  `modproof.py`) and **profiles in the game** (e9784f7, §2.1). Proof: MODAPI-PROOF.md "Stage 0a: the join".

**Texture packs and real-time load timing** (the texture pack work measurement): at real time with a pack on, the Velvet Room route shifts by a
constant 2 flips from one disc load onward (same steps; off runs agree); turbo / virtual-clock runs are identical. Recorded as
**presentation-only timing**: wall-clock texture loading changes how long a load takes in real time, which already varies by host and
disk, and real-time runs are not reference runs. The rule it implies for every cosmetic class (D3 noninterference): gameplay may only
see the logical simulation tick (§4 Clock), and a cosmetic's noninterference proof runs under the virtual clock (turbo), where a pack
must be identical to no pack. A cosmetic that changes the logical tick or a draw under the virtual clock is not cosmetic.

`feat/texnative` keeps moving (the texture pack work: texture sources identity-only in the plan, the gate hash cache in a player config, worker
drift stops posted to the game thread through the additive `p3gate_poll`). Its tips merge into `the mods branch` as they land; the seam is
`src/platform/mod/modgate.c` (texture source scan, `p3gate_texture_file`, cache) and `src/render/p4gl_texpack.c`. The join changed
`modgate.c` only in `add_rules`, the catalogue, `build_input`'s first lines and `p3gate_resolve`'s Off branch and checked-mode check.

## 12. Stage-0 review P0 clauses (lane the proof runner revision: **contracts 1.1** = A v1.1 + B v1 + C v1.1, in force since the join; P3MW 1 clarified)

Source: the Astra stage-0 review `<work>/stage0rev/REVIEW.md` (§3 "cross-owner hole", §3 stub P0s, §4 "freeze a common meaning", §5
item 3). Clause ids (`K12.x.y`) are stable: a lane cites them, a later version supersedes them by id. Until incorporated here, the prior
review's omitted clauses it lists (A: §5 seal/late descendants/cut, allowlists before public ids; B: §6/6.1 refusal suite; C: §7.1
literally) **remain required** by reference to `<work>/an API review/REVIEW.md`; the summaries above are an index, not the spec.

**Version.** K12.2-K12.4 add operations and states (drain receipt, release, phases, tokens): that is a minor of A and C and of the bundle,
**contracts 1.1**. The stubs implement them (a fix branch); the joined build of order 1 (the join, `the mods branch` a7792c623) bumped
`MC_CONTRACT_MINOR` to 1 in one commit with the capability golden (`tools/p3/tests/modproof/golden/capabilities.txt`: every manifest says
`minor=1`; a 1.0 client is GRANTED, a 1.2 client refused `NEWER_CLIENT`) and `modproof.py` `CONTRACT = (1, 1)`. What 1.1 advertises is
the stub mechanism of K12.3/K12.4 (freeze, checked drain receipt, release, new epoch; save/load phases with operation tokens), proved by
the goldens `joint-handshake`, `stub-bounds`, `save-load-cancel` on four targets; no native owner implements them yet (the B2a broker is
capture only and has no freeze; C1a's pair has no phase tokens in the game).
K12.1 changes no byte of P3MW 1: it makes the existing limits binding and both codecs identical.

### K12.1 P3MW 1: one meaning, exact limits (both codecs, byte for byte and refusal for refusal)

1. **Keys** are 1..63 bytes, each in `[a-z0-9._:-/@+]`, tested byte by byte with an explicit length (`mw_key_ok`; `modwire.key_ok`).
   No regular expression decides a key (`re.match(...$)` accepted `ack\n`). A text that is not such a key is not representable in P3MW 1:
   UTF-8 text (names, maps keyed by text) needs a new value tag and therefore **P3MW 2**; it is never squeezed into a KEY or BYTES.
2. **Document limits**, checked before a byte is scanned or written past them: `MW_DOC_MAX` = 1 MiB per document (header included),
   `MW_NODES_MAX` = 65,536 values per document (root included; the aggregate work budget), `MW_COUNT_MAX` 4096 per container,
   `MW_BYTES_MAX` 65,536 per BYTES value, depth 8 (root = 1). A domain's own caps (64 KiB `Mod.Saved` per owner, the plan caps) are
   checked in addition and before allocation; the O/B checkpoint (8 MiB **total** per checkpoint, §7) is **not** one P3MW document: it
   is a bounded chunk/reference format of its own, to be specified with E0d (a version of C), never a document over the limit.
3. **Refusals** are typed `(code, offset)`: `SIZE`, `MAGIC`, `FORMAT`, `DOMAIN`, `TRUNC`, `SHAPE`, `NODES`, `TAG`, `BOOL`, `KEY`, `ORDER`,
   `LEN`, `COUNT`, `DEPTH`, `TRAIL`, in byte order (the first problem met wins). The offset is part of the meaning: C and Python give
   the same code at the same offset for every document of the strictness corpus (`modwire.py --write-corpus`: every key byte, prefix
   order, NUL/LF, 63/64, signed bounds, mixed bad fields, every truncation, the depth/count/length/size/node boundaries;
   `modstub_client corpus`, every target). An encoder refuses what it cannot carry with the same typed codes (never another exception).
4. **Identity is bytes.** A digest is SHA-256 of the document bytes. The canonical text is a diagnostic; it prints an I64 with its sign
   (`+5`) so it never equals a U64's text, but no comparison, lock or cache key may use it.
5. **Versions.** An unknown `(domain, version)` is refused (`UNKNOWN_DOMAIN`), never read as its neighbour. A numeric field with a
   narrower meaning than u64 (u32 counts, versions) is range-checked by its schema; a record that needs "no state" says so explicitly
   (absence of a required participant record blocks, it is not an empty one).

### K12.2 Binding preimages (A Bind, B content, C pair; review §4 "Plan 1 and p3.plan@2 aren't equivalent")

Four digests, each a SHA-256 over a **domain-separated canonical P3MW document**, computed in this dependency order; each document
names what it excludes, and a consumer **recomputes** a digest from the bytes it actually uses before acting on it. A supplied `Bind` is
never trusted: it is checked against these.

| Digest | Domain | Contains | Never contains |
|---|---|---|---|
| `recipe` | `p3.recipe` | the authored selection: package ids + versions + content digests, choices (D4), effective gameplay settings, the profile's catalogue revision | paths, timestamps, session, generation, host |
| `content` | `p3.content` | the RESOLVED gameplay closure: `recipe`, normalized products (original + final hashes per product), decisions with owners, row map, stop/dependency closure, schema/semantic revisions | anything cosmetic, paths, session, generation, the plan digest |
| `plan` | `p3.launch` | `content`, the cosmetic set (texture/files winners by hash), target, build (executable sha256), media identity (disc product + hash), scenario, profile | session, generation, wall clock, local cache rows |
| `bind` | `p3.bind` | `plan`, `content`, scenario, session (fresh per launch), generation (published B generation) | — (it is the execution identity; it is never stored as content) |

`Bind.plan` is the digest of the `p3.launch` document, which does not contain `Bind`; `session` and `generation` enter only `bind`. The
same recipe on two fresh sessions or two paths gives equal `recipe`/`content`/`plan` and different `bind`. A local identity cache
(stat rows, texture times) is a speed-up under the digests, never a preimage. Until A2 implements this, plan format 1 (`modplan.c`) is
the only launch identity and `p3.plan@2` is a **stub envelope**, not a resolver (§4 review); no lock, save or replay may cite a stub digest.

### K12.3 Cross-owner handoff: freeze, checked drain, release or new epoch (A v1.1 + C v1.1)

`freeze → invalidate` only throws an attempt away. A successful non-destructive save or checkpoint, and a refused or cancelled load,
must continue **the same world**. The handshake:

1. **Owner and locks.** The state coordinator (C) owns exclusion. Lock order: state operation → B read lease/fence → ordered slot locks.
   One non-reentrant game-owner thread runs the handshake; no VM or user callback runs, and nothing waits on a worker that needs one of
   those locks, while it is held. A native participant's prepare/swap is a participant call, not an event callback.
2. **Freeze** (A): a single-use, incarnation-qualified fence; while frozen nothing moves: capture, accept, cancel, retire, close,
   terminal, reserve, request and pump are all refused `FENCED` (native producers are paused by the coordinator, not dropped).
3. **Drain receipt** (A): `{attempt, fence, publicSeq, worldRevision, lastTick, serial, openRoots, tickets, held, queued, state}` where
   `state` digests every ordinal. `clean` = no open root, ticket, held or queued fact. A save/checkpoint needs a clean drain; with
   outstanding work it is refused (or waits for the next barrier), never captured half-way.
4. **Release** (A): `release(fence, receipt)` resumes the **same** attempt: every token, ticket and ordinal goes on; it is refused when
   anything moved since the receipt (`DRAIN_CHANGED`) and the fence is spent (a second release or a later invalidate with it:
   `BAD_FENCE`). Used after a non-destructive save, a refused load, a cancelled load.
5. **New epoch** (A): `invalidate(fence)` after a successful load/restore: the attempt increments, tickets are cancelled internally
   (never delivered across epochs), roots dropped, no subscriber or work of the dead attempt survives; tokens of it are `STALE_TOKEN`.
6. **Visibility point.** generation (B publish), attempt (A invalidate), caller, clock and world revision become visible **together** at
   the commit barrier of the load, before any reader or callback of the new world; a prospective bind (B prepared, not published) is
   never visible; a published generation, a physical load epoch and a session are distinct (a same-content reload is a new load epoch).
7. **Ordinals.** Reset by a new epoch: public sequence of the attempt's facts, tick ownership, ticket ids' validity. Restored by a load:
   world revision and every participant's state (from the pair). Minted afresh: attempt, load epoch, session (per launch), fence.
   A teardown and a post-packet barrier in the same tick: the terminal flush publishes first, Ended once.
8. **Phases and tokens** (C): `begin(save) → publish` (phase SAVE) and `prepare_load → apply | cancel_load` (phase LOAD_READY) each carry
   an operation token; a call in the wrong phase is `PHASE`, with another token `STALE_OP`. `prepare_load` validates the **complete**
   directory (unknown, duplicate, missing required, over-budget parts, every part) before anything is committed and keeps an immutable
   prepared copy; `apply` commits that copy, once.
9. **Joint test** (binding for the first native A+B+C owner): `tools/p3/tests/modproof/golden/joint-handshake.txt`: pin B, active root +
   pending ticket, save refused on an outstanding drain and the same attempt resumed, a clean-drain save then a release, a load prepared
   on B + C then cancelled (prior world unchanged), the load again succeeding with one visible swap and a new epoch, then every stale
   completion (B witness, C apply with the cancelled and the applied token, the spent fence, attempt-1 token) refused and nothing of
   attempt 1 published in attempt 2. A native owner must reproduce it byte for byte or version this clause.

### K12.4 Stub bounds and transaction phases (what a stub may claim)

- **A**: every mandatory fact (header + finish per root, retire per child, Ended once per attempt) is reserved with its root before
  anything is visible; an optional capture past `AB_FACTS_MAX` is refused `CAPACITY`, never dropped; a barrier seals its batch in
  scratch (`AB_BATCH_BYTES`) and commits ordinals, tick, world and tickets only after the encoding succeeded (an encoding failure moves
  nothing); a mandatory fact without its slot is a broken invariant: fail-stop (`BROKEN`), never a silent drop. A closed parent takes no
  child. Golden `stub-bounds`: the limit, +1, an encoding failure, the full batch.
- **C**: text is appended with a bounded helper that refuses truncation; ids are kept whole (63 bytes; `P3Refusal.owner` too); a part is
  captured into scratch within the physical **and** the declared budget; a capture failure aborts the transaction whole (no partial
  candidate, no busy flag); a decided pair whose manifest does not verify is `quarantined`, never installed.
- A stub is a mechanism test of these rules, not the native owner; `retry-stale-token`'s `inventory.give` at `post-packets` shows ticket
  sequencing only, not an allowed action.

### K12.5 Errata of §2/§3/§10 (the joined tree at d2f509556)

- The profile is decided by `mc_check` at check and arm for every provider, decision and event (§2.1), and launch authority is **not**
  `!p4cfg_player_run()` (stage-0 review §1: fixed by lane the stage-0 fixes on `a fix branch`); a binary profile flag is not authority.
- `modgate_test parity` runs **18** packages through resolve → boot (not ten), and that is resolve→boot parity, not CLI→launch.
- The selector set is 11 ordinary selectors **plus** the developer override; what the plan hashes (every planned file) is not what the
  game later re-reads (identity checks; the review's "identity cache is not frozen content", K12.2).
- Production provider rows have **no** `stub` profile; noop is player/dev/proof, demo-damage dev+proof, fixture-stall proof only, no
  Android provider (§3 table = `config/modapi/capabilities.tsv`, the generator's cross-check is the authority).

## 13. Parent decisions recorded at the order-1 join (the join, 12/14)

Recorded by the parent under the maintainer's 12/14 blanket OK; each is binding for the lanes until superseded here.

### 13.1 The broker's tick barrier = A's "post-both-packet-pumps, tasks quiescent" barrier (ACCEPTED PROVISIONALLY)

The B2a broker publishes at `facts.tick`, the end of `kwlnTaskMain` (decomp `src/Kernel/Kwln/kwlnTask.c:705`, FUN_001949e0) before its
`return true`. Agreement A item 4 names "post-both-packet-pumps with tasks quiescent" as a barrier; the parent accepts `facts.tick` as that
barrier **provisionally**. Evidence:

- **Every task of the tick ran, none runs.** `kwlnTaskMain` is the task system's whole frame: it promotes the staged list, runs
  `kwlnTaskUpdateAll` (every running task's update), then the destroy list (destroy callbacks, detach, free). The barrier is after all three;
  the EE task system is single-threaded (no task update or destroy is in progress there). Its only caller is `kwlnUpdate`
  (`kwln.c:1196`, FUN_001983a0), once per frame after `H_Cdvd_Read` and `H_Pad_Update`.
- **Both battle packet pumps ran.** The battle's packet lists are pumped inside battle tasks: `btlUpdateTask` (`battle.c:113`) pumps
  `BTLPACKET_TYPE_0` first and `BTLPACKET_TYPE_1` last, `btlUpdateDraw3DTask` pumps `TYPE_3D`, `btlUpdateDraw2DTask` `TYPE_2D`: all task
  updates inside `kwlnTaskUpdateAll`, so all of them precede the barrier in the same tick.
- **Game runs.** The B2a armed case: transcripts identical across lx/w32/w64/l64 on ng, visit, fn430, l10, s2425 and the game identical to
  its control (the fact-broker work modproof-3, smoke; the format-2 rerun on the joined HEAD: MODAPI-PROOF.md "Order 1 join"); host tests refuse a
  nested and a duplicate pump.

**An Astra review must confirm it** before A treats it as final; open points for that review: (1) the frame-end calls after the barrier
(`func_0010bf70`, `func_004c7cf0(1)` in `kwlnUpdate`) are unnamed: they must be shown to mutate no game state a fact or a callback reads;
(2) the port-2 debug combination (L1+SELECT+START) replaces `kwlnTaskMain` with `func_001e7720` for that frame (no barrier: the tick does
not advance); (3) the tick counts every `kwlnTaskMain` pass, loading and paused frames included, so it is the broker's logical tick, not
X22/X31's clock; (4) staged tasks with a running delay and tasks created by destroy callbacks run in a LATER tick (their facts publish
later, never inside this batch); (5) host threads (render, audio, disc IO, texture workers) run beside the EE thread but hold no game
state (A wire rules). Until confirmed, B2b may build on this barrier but must not cite it as a reviewed A barrier in a public promise.

### 13.2 `field.enter` / `field.exit` are a PAIR for consumers; the raw teardown is `field.teardown`

B2a captured `field.exit` at every `K_Field_DestroyRootTask` (any field root torn down, event and transition maps included), so most exits
had no enter (the fact-broker work's armed runs, lx: ng 6 enters / 49 exits, l10 17 / 38, s2425 24 / 38, fn430 7 / 6, visit 2 / 1). Decision: for consumers the two are a pair. In `p3mod_broker.c`
(the join, derived in the broker, the sites unchanged):

- `field.enter` (a major, b minor) when the player takes control of a field (`facts.field.enter`, START_CONTROL done) and no field is
  entered, or another field is; control regained in the field already entered (after an event) is **not** a new enter (counted
  `field recontrol` in the summary).
- `field.exit` (a major, b minor, c why) exactly once per enter, for the **entered** field: c = 1 its root was torn down
  (`facts.field.exit` with the same major/minor), 2 another field took control first (no teardown of this one was seen), 3 the epoch
  ended (title/load barrier: captured before the barrier, so it publishes in the OLD epoch; a pair never spans epochs). Never for a
  field the player did not enter. A battle that tears the field root down is a leave (the field is entered again after it).
- `field.teardown` (a major, b minor): the raw teardown of every field root, a **diagnostic** kind (catalogue row
  `fact.field.teardown`, proof/stub; fact kind 13 of `abi0.h`, a catalogue value inside provider ABI 0.3).

Test: `modapi_host_test` (a teardown of a field never entered, recontrol, another root torn down, the entered root torn down, a second
teardown, another field taking control, the title closing the entered field in the old epoch). In the game: the format-2 armed case
requires `fact.field.enter`, `fact.field.exit` and `fact.field.teardown` deliveries on s2425 and compares the transcript across targets.

### 13.3 Managed saves: a slot whose pair failed verification refuses saves, with a "repair slot" path; adoption is explicit

(the managed-save work C1a's open questions.) (1) A managed slot whose pair fails verification refuses every further save into it (C1a already refuses:
`INTEGRITY`, no generation stacked on a pair that does not verify; `RECOVERY_REQUIRED` for an unverifiable decided generation) with a
plain message naming the **last good generation** and a **repair slot** action (CLI first, `orpheus-mods save repair`, launcher later)
that keeps the last good pair and discards only the unverifiable one; other slots stay usable. (2) Adoption (an ordinary save copied
into a managed slot, a new lineage) is explicit only, never automatic: an `orpheus-mods save adopt` CLI command first (fixtures, advanced
players), a launcher action later. Both commands are C1b work: neither exists yet (MANAGED-SAVES.md "Decisions").

## 11. Changing these agreements

Version bump here first, then code. Each bump lists: the item changed, why (evidence), the lanes that must follow, and the proof that
closes it. Until a stage proves an item on a fixture, the item is a contract, not a capability: no public member may be advertised from it.
