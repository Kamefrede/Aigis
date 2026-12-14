# The Orpheus mod API: the contract as built (ABI 0 spike)

Status: **development spike, not a modder API.** This page says what the code on `the mods branch` (the join of `feat/modgate` / `feat/texnative`
and `feat/modapi-the E0 follow-up` on main v0.3.3, stage 0a of the public API) does, and what it doesn't promise. The three common contracts every
later stage builds to (broker, publisher, state: Agreements A v1, B v1, C v1), the single owners and the site inventory are in
[MODAPI-CONTRACTS.md](MODAPI-CONTRACTS.md). The plan it implements is `<work>/modapi2/REVIEW.md` §6 rows 1 and 2 (the ABI-0 registry spike and the E0a trace). The
earlier design `<work>/modapi1/DESIGN.md` applies where the review doesn't override it. The first client is Nyx's Revenge
(`<work>/smtvhard/DESIGN-v2.3.md`). Proof and measurements: [MODAPI-PROOF.md](MODAPI-PROOF.md).

## What exists

| Part | Where | What it does |
|---|---|---|
| Build switch | `cmake/p3/070-mirror.cmake` option `P3_MODAPI` (default ON) | ON: the mirror gets the checked sites and the host is linked. OFF: the generator pass doesn't run, no host file is compiled, and the mirror is the one without the mod API. |
| Site generator (`bridge.generate`) | `tools/p3/modapi_sites.py`, a pass of `tools/gen_port.py mirror --modapi` | Places the rows of `config/modapi/sites.tsv` into the decomp **mirror** (never into the decomp), and marks every draw site of `config/modapi/rand_sites.tsv` (see "RNG consumer identity"). |
| Site bridge | `include/p3mod/site_bridge.h` (site ABI 4) | The only declarations a game unit gets. Only 32-bit integer scalars cross. |
| Host | `src/platform/mod/p3mod_host.c` | Opt-in package, digest, linked provider, exclusive owners, Config leaf, out-of-band log. |
| Bridge | `src/platform/mod/p3mod_bridge.c` | Turns site scalars into typed ABI-0 contexts; validates results; fails closed. |
| Registry | `src/platform/mod/p3mod_registry.c` | The linked providers: `orpheus.noop`, `orpheus.demo-damage` and the test fixture `orpheus.fixture-stall`. |
| Trace | `src/platform/mod/p3mod_trace.c`, `tools/p3/modapi_e0a_check.py` | The E0a battle trace and its root ledger checker (step 2). |
| Fact broker (B2a) | `src/platform/mod/p3mod_broker.c` | Capture only: public facts recorded at their settle points, one bounded queue per epoch, published in one order at named barriers to the trace and a linked observer. No script gets anything yet. See "The fact broker". |
| Provider ABI | `include/p3mod/abi0.h` | ABI 0: fixed-width typed values, `size`/`version`, decision and event masks, `DEFER`/`ACCEPT`/`ERROR`. |
| Assumed owner decisions | `include/p3mod/policy.h` | One constant per assumption (see "Assumptions"). |
| Mods gate and launch planner | `src/platform/mod/modgate.c`, `modplan.c` | The one admission point and off switch of every mod kind (file layers, texture pack, this API): safe mode, resolve before mount, all-or-nothing arming, drift stop, `--orpheus-mods check/plan`. See "The launch plan". |
| Capability catalogue | `p3mod_host.c` (names by bit), `p3gate_catalogue`, `p3mod_admit`, manifest `cap` rows | One table of decisions, events and `p3m_on` bits per build, read by the parser, the planner, the gate's admission and the site generator (MODAPI-CONTRACTS.md §3). |

## Turning it on (outside the game)

Hard off is the default. The only thing that turns the mod API on is a package named **outside the game**, through the
environment (a launcher, the command line or a profile sets it):

```
P4PC_MODS_PACKAGE=/path/to/package.txt      (or inline:<the package text>)
P4PC_MODS_SHA256=<sha256 of the package bytes, 64 hex>
P4PC_MODS_LOG=/path/to/mod.log              (optional, dev/proof only; otherwise the lines go to stderr, prefixed `p3mod:`)
P4PC_MODS_TRACE=1                           (optional, dev/proof only; one out-of-band line per decision and event)
P4PC_MODS_PROFILE=player|dev|proof          (optional, default player: a REQUEST; the launch decides whether it is granted)
```

**Profiles** (docs/p3/MODAPI-CONTRACTS.md §2.1). The capability catalogue (`config/modapi/capabilities.tsv`, `modcaps.c`) says per
member on which targets and in which profiles it is available. `player` (the default) admits `orpheus.noop` with `battle.begin` /
`battle.end` / `damage.before_clamp` only; `dev` adds `orpheus.demo-damage`, `trace` and `rand`; `proof` (route matrix and harness runs,
never a player's start) adds the stall fixture. `stub` is the test client's and is refused by a game. An unavailable provider, decision
or event is refused like an unknown one, by the same `mc_check` at plan time and at boot. `tools/p3/matrix.py` and `modproof.py` give a
run that names a package `P4PC_MODS_PROFILE=proof` unless it says otherwise.

**Who may have a profile (the stage-0 fixes).** The profile is a request; the launch grants it (`modgate.h` `p3gate_classify`), never ambient
settings (an SDL audio driver, `P4PC_CONFIG`, a test switch: before the stage-0 fixes `!p4cfg_player_run()` was the only test, so a player's start with
a custom config could inherit `proof`):

| Request | Granted when | Otherwise |
|---|---|---|
| `player` (or none) | always | - |
| `dev` | a plain start or an explicit executable (`p3pc <ELF>`), never `--mods`, Aemulus's PCSX2 arguments, Reloaded-II or an unknown start. The run's saves are never the player's memory card: when `P4PC_SAVE_DIR` is unset or is (holds, lies in) the ordinary card, it is moved to `<settings folder>/save-dev` | the whole set is refused |
| `proof` | a plain start with the harness's private capability: `P4PC_MODS_PROOF` names a file whose text is exactly `orpheus-proof-capability 1\nsave <P4PC_SAVE_DIR>\n`, and that save folder is isolated from the ordinary card. `rrun.sh` writes it beside every proof run; a release never has one. The game clears `P4PC_MODS_PROOF` at once (a child or a restart never inherits it) | the whole set is refused |

`P4PC_MODS_TRACE` and `P4PC_MODS_LOG` are dev/proof diagnostics: a player run clears them (and the host ignores them in the player profile);
a mod log inside (or holding) the save folder refuses the set. `modgate_test classify` covers every launch kind × request × capability ×
save folder; `modgate_test escalate <kind>` runs the proof-only stall fixture with a proof request from a plain start without the capability,
`--mods`, Aemulus, Reloaded-II, an explicit executable, an unknown start, `SDL_AUDIODRIVER` set, `P4PC_CONFIG` set, a capability for another
save folder and one whose save folder is the ordinary card: every one refused whole, the host never active, the developer override gone.

**The host arms only an approved plan.** `p3mod_boot` arms the bytes the gate planned (`p3mod_set_package`), once: there is no second
read of `P4PC_MODS_PACKAGE` (a package the gate did not approve is refused), the approval is consumed by the boot, and a refused plan
revokes it and resets the host's profile to player.

A package is at most 4 KiB of `key=value` lines (or `;`-separated). The first line must be `orpheus-mod=0`. Unknown keys,
duplicate keys and missing required keys are refused. A line that **starts** with `#` is a comment. There are no comments after
a value: a `#` there is part of the value and is refused. The end of each line is trimmed.

| Key | Required | Value |
|---|---|---|
| `orpheus-mod` | yes, first line | `0` |
| `id` | yes | 1..63 of `a-z 0-9 . - _`. Starts and ends with a letter or digit, no `..`, not a reserved file name (`con`, `prn`, `aux`, `nul`, `com1-9`, `lpt1-9`, also before a `.`) |
| `version` | yes | a canonical decimal 1..4294967295: digits only, no sign, no leading zero. Parsed identically on 32- and 64-bit targets |
| `provider` | yes | the id of a provider **linked** into this executable |
| `owns` | no | comma list of the decisions the package owns: `damage.before_clamp`; `fixture.order_hold` (test fixture only, see "Fixtures") |
| `observes` | no | comma list of `battle.begin`, `battle.end`, `trace`, `rand`. `trace` is a diagnostic flag, not a delivered event (`P3M_DIAG_TRACE_BIT`); `rand` delivers every battle draw with its consumer id (`P3M_EV_RAND`); `facts` the published facts of the broker (`P3M_EV_FACT`, proof profile only) |

This exact example runs. These are the bytes the digest covers:

```
P4PC_MODS_PACKAGE='inline:orpheus-mod=0;id=example.demo;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=trace'
P4PC_MODS_SHA256=c0ddc7930b2b103ce9009478551295907ae8f8c43d5dd60550a4e039b7969cb7
P4PC_MODS_PROFILE=dev
```

`orpheus.demo-damage` takes `trace` but not `battle.begin`/`battle.end`. `orpheus.noop` takes all three.

The host refuses the package, logs why and stays hard off in these cases:

- the digest is missing or doesn't match;
- the text doesn't parse;
- the provider isn't linked;
- the provider's ABI is a different major version, or a newer minor version than the host;
- the package claims a decision or event the provider doesn't take;
- the provider, a claimed decision or an observed event is not available in the run's profile on this target (`mc_check`);
- the provider is a test fixture (`P3M_PROVIDER_FIXTURE`) and the profile is not `proof`;
- the provider's `init` fails.

**Check = arm.** Every check above except the provider's `init` and its Config rows is one function, `p3mod_admit`, which the launch plan
(`p3gate_resolve`, `p3pc --orpheus-mods check`) calls at plan time and `p3mod_boot` again at arm time: a plan the gate arms is never refused
at boot for a reason the plan could see. The host arms the package **bytes the gate planned** (`p3mod_set_package`): the file is not opened a
second time, so a package replaced between the plan and the boot cannot slip in.

`P3MOD_REFUSAL_EXITS` turns refusal into exit status 3 instead.

With no `P4PC_MODS_PACKAGE`, `p3mod_boot()` does one `getenv` and returns. Nothing is read or registered, and nothing is
allocated. Every site's guard `p3m_on(bit)` is false.

Three states, told apart:

- **never enabled**: no package named; nothing is printed.
- **refused attempt**: a package was named and refused. One `p3mod: package refused: ...` line goes to stderr and the game runs
  hard off.
- **active**: one `p3mod: package ... active` line. Only then is `P4PC_MODS_LOG` opened (never a path inside `P4PC_SAVE_DIR`)
  and the decision log switched on.

Every provider setting descriptor is validated **before** the provider's `init`. If one of its Config rows can't be registered,
the whole package is refused.

## Sites: where the game asks

A site is one reviewed line inserted into the mirror:
`/* p3mod:site <id>#<n> */ if (p3m_on(<bit>)) <bridge call>;`. Each row of `config/modapi/sites.tsv` is placed only if all of
these still hold on the final mirror text:

- **owner**: the mirror unit, after the unity parts are pasted in;
- **marker**: `// FUN_<addr>` appears exactly once in that unit and in exactly one unit of the whole mirror. A function replaced
  by `overrides/<addr>.c` is refused;
- **signature**: the return type, name and parameter types. Parameter names aren't compared, so a readability rename isn't
  drift;
- **anchor**: one whitespace-normalised statement, found exactly `count` times in the body. Every occurrence gets the call;
- **context**: a 16-hex sha256 of each occurrence plus the two non-blank lines before and after it;
- **names**: every identifier of the call, except bridge names and struct members, exists in the unit. The compiler checks
  members.

Line numbers and addresses alone are never used. The pass runs after the late fixes, the widescreen rows and the zero
initialisers, and before `contracts.finish()`. After the RenderWare clean step it checks that every placed site is still in the
text that gets compiled, exactly once. Any failure stops the build, even with the mirror contracts off. The message names the
check that failed and shows the text that's there now.

`build/gen/modapi_manifest.tsv` lists every placed site (unit, function, occurrence, line, anchor/context/call hashes), every
`skip:` row with its reason, and an `abi` row (the site ABI and the hash of the declarations).

Ninja reruns the mirror when the table, the generator or the bridge header changes. `--modapi` is on the command line, so
switching `P3_MODAPI` also reruns it. The mirror cache is bypassed today (`cmd_mirror`), and its key function lists the
generator for when it comes back.

A site sits **inside** the function body, so every way into the function (a direct call, a function-pointer table, an alias
thunk) passes it exactly once.

Rebasing onto a new decomp: run `python tools/p3/modapi_sites.py check --decomp DIR`. Where only the context changed,
`rekey-apply --decomp DIR` rewrites just the context column of rows whose owner, marker, signature and anchor cardinality still
match, and prints old and new context for review. Signature, anchor and name drift are never rewritten automatically.

### The sites of the spike

| Site | Function | Kind |
|---|---|---|
| `battle.begin` | `btlStart` after `BTL_FLAG_ACTIVE` | epoch: battle serial +1, event |
| `battle.end` | `btlDestroy` before teardown | event (end mode) |
| `resolve.enter` / `resolve.leave` | `btlTargetCalcActionResults`, around the two `datCalcCalcDamage` calls of one result row | the caller states purpose RESOLVE and the hit index |
| `damage.before_clamp` | `datCalcCalcDamage`, after the formula's `work` and before the 31000 cap, the floor and the spread | **decision** (X03 shape) |
| `trace.*` (33 rows) | order admission, action states, completion, finish, terminal, results, hits, result and One More packets, the battle RNG, the callers | E0a observers (step 2) |
| `own.*` (21 rows) | the 14 phases of the battle task (`btlUpdateTask`, `btlUpdateDraw3DTask`), the main state's init/update (`btlMainUpdateState`), a packet's update and registration (`btlPacketUpdateList`, `btlPacketRegister`) | the maintainer scopes of the RNG consumer identity |
| `fixture.hold.*` (2 rows) | `btlOrderUpdate`, before the queued and the regular head's busy test | the stall fixture's decision (test only) |
| draw sites (`rand_sites.tsv`, 81 functions, 227 calls) | every `datCalcRand` call of the game | the site of each battle draw |

## The ABI-0 provider contract

- **Linked only.** A provider is C code in `p3mod_registry.c`, compiled into the executable and reviewed with it. There is no
  loader and no downloaded binary. A package selects one provider by id and which of its decisions it owns. Nothing else about
  a provider can be set from outside.
- **Typed, fixed-width.** Contexts are structs of `uint32_t`/`int32_t` that begin with `size` (and `version` where they can
  grow). A `P3MValue` is 16 bytes: `{type, key, int64 v}`. No pointer into game memory reaches a provider, and no host pointer
  reaches the game.
- **One exclusive owner per decision.** In ABI 0 a single package is active, and it owns what it claims. Claims are checked
  against the provider's `decisions` mask and the decisions this build has sites for.
- **DEFER / ACCEPT / ERROR.**
  - `DEFER` leaves the game's value as computed. `damage.before_clamp` is a transform stage: the site runs after the original
    computation, which therefore ran exactly once.
  - `ACCEPT` is validated: the size, and the value in `[1, 1000000]`.
  - `ERROR` and an invalid `ACCEPT` fail closed: this call keeps the game's own value, the decision is withdrawn from the
    provider for the rest of the process (its `p3m_on` bit is cleared), and the reason is logged. `P3MOD_ERROR_EXITS` turns this
    into a controlled stop (exit 4).
- **Purpose comes from the caller.** `damage.before_clamp` gets `purpose = RESOLVE` only inside the `resolve.enter`/`leave` scope
  of `btlTargetCalcActionResults`. Every other caller of `datCalcCalcDamage` is `UNKNOWN`: the AI estimates, the previews, the
  camp skill use and the result screen. `options & 1` isn't used as a purpose (REVIEW §2, X03).
- **Epochs.** `P3MEpoch{size, run, battle, serial}`: `run` is 1 for the process, `battle` counts `btlStart`s, and `serial`
  counts decisions in the battle.
- **Threads.** Callbacks run on the game thread, synchronously, without re-entry, and must not call into the game.
- **Settings.** A provider can declare toggles (`P3MSettingV0`). While its package is active, each becomes one Config row
  through `p4_settings_register`. Storage is host-owned and lasts for the session only. With no package there is no row.

### The linked providers

| Id | Owns | Behaviour |
|---|---|---|
| `orpheus.noop` | `damage.before_clamp`; observes `battle.begin`, `battle.end`, `trace`, `rand` | always `DEFER`; observes and does nothing (proof B / identity) |
| `orpheus.fixture-stall` | `fixture.order_hold`; observes `battle.begin`, `battle.end`, `trace`, `rand` | **test fixture, not a mod**: holds every queued head and every third regular head of a battle for 24 polls (see "Fixtures") |
| `orpheus.demo-damage` | `damage.before_clamp`; one setting "Demo: double damage" (default On) | `RESOLVE` + HP channel + party source + enemy target: `work × 2` (capped at 1,000,000 before the game's own 31000 cap). Everything else `DEFER`s. No random draw is added or skipped: the 95-105 % spread draw is after the stage (proof C) |

## Assumptions (owner decisions not yet taken)

Each is one constant in `include/p3mod/policy.h` and can be reversed there.

1. **Strict hard off** (`P3MOD_HARD_OFF_STRICT`). Mods off means the retail-identical port. Mods are managed outside the game,
   through the environment variable a launcher, CLI or profile sets. There's no permanent MODS row; Config rows exist only for
   an active package's own settings.
2. **Linked, reviewed native providers only** (`P3MOD_LINKED_PROVIDERS_ONLY`). There's no dynamic loading and no downloaded
   binary. Phones later get data and scripts only.
3. **Separate managed save slots** (`P3MOD_SEPARATE_MANAGED_SLOTS`). ABI 0 writes no save data at all.
4. **A small, stable catalog with no raw interface** (`P3MOD_NO_RAW_INTERFACE`). Only the typed contexts of `abi0.h`.
5. A refused package runs hard off rather than exiting (`P3MOD_REFUSAL_EXITS 0`).
6. A provider error fails closed and the game continues (`P3MOD_ERROR_EXITS 0`).
7. One package at a time. A second package would need an order and conflict rules (REVIEW §1); ABI 0 doesn't need them.
8. Settings last for the session only: there's no persistence key for mod settings yet.

## Open points (design notes, not decided here)

- **"Fail closed" is not one policy across layers** (review <work>/modapirev1/REVIEW.md §4.6). This spike has three behaviours:
  - a refused package runs hard off;
  - a provider error keeps retail and withdraws the decision;
  - a site drift stops the build.

  Other layers differ again:
  - the file-mod layer may continue without an invalid folder;
  - an Aemulus build lets survivors win;
  - Izanagi sometimes uses last-writer-wins;
  - Nyx §4.3.1 allows package-order procedure wins.

  The intended direction: an explicit new plan for survivors, overlapping gameplay ownership blocked by default, the stricter BF
  rule. `damage.before_clamp`'s positive-only accepted `work` and its HP/SP context are a demo, not the signed, ordered,
  purpose-specific X03 contract. A post-apply event or helper can't replace X09 scheduling or X12 payment authority.
- **Nyx's Revenge UI follows DESIGN-v2.3, not the older threat UI** (review §4.7):
  - no "stop it +5", no enemy meter, no future target, element or warning art;
  - setup ends the enemy side and permits a genuine party response;
  - release happens on the source's next qualifying slot, or is cancelled, with no retarget;
  - an ordinary qualifying win gives +20;
  - `0x1007` is reserved, `INTENT_CHARGE(patternId)` stays private, and `IS_CHARGING` is public only as specified;
  - same-screen hidden-plan twins and a viable blind defense are required.

  Nothing in ABI 0 implements any of this; it constrains what later commands and events may expose.
- **An interrupt root isn't a claim about icon debits**, and the maintainer of a draw (below) is a scheduling fact, not a payment.

## RNG consumer identity (X25)

Every battle draw has a **consumer id**: the pair (site, owner).

- **Site.** Every `datCalcRand` call of the game is a draw site. `config/modapi/rand_sites.tsv` lists every game function that calls
  it: 81 functions, 227 calls at gate 612. The mirror pass rewrites each call `datCalcRand(X)` of a listed function to
  `datCalcRand(p3m_on(8u) ? p3m_rand_site(SITE, PURPOSE, X) : (X))`. `SITE` is the row's stable `cid` × 256 + the call's ordinal
  in the function, in text order; `PURPOSE` is the row's class (`formula`, `ai`, `order`, `voice`, `camera`, `setup`, `turn`,
  `reward`, `anim`, `skill`; `P3M_RANDP_*`). `X` is evaluated exactly once on either branch, and before the mark is set, so the
  bound and the drawn value are the game's own. With mods off the rewritten call is the original call behind one `p3m_on` test.
  A row is checked like a site row: owner, marker, signature, the number of calls and a hash of the lines that hold them.
- **Static completeness.** The pass refuses the build when a compiled unit has a `datCalcRand` call in a function with no row:
  a new or moved draw can't go unnoticed. `python tools/p3/modapi_sites.py rand-init --decomp DIR` rewrites the table for a new
  decomp. It keeps every row's id, purpose and status, gives new functions new ids and prints every drift for review.
  `rand-check --decomp DIR` only checks.
- **Owner.** The innermost logical owner that runs when the draw happens:
  1. an action's state update or state init (`action`, the action id). A child is an init that runs inside another action's update.
  2. a packet's update (`packet`, the packet's uid). The uid is the serial `btlPacketRegister` gives it. The trace records who
     registered the packet, so the checker gives the packet's draws to that root.
  3. a step of the main battle state (`main`, state × 2 + 1 for the init, + 0 for the update).
  4. else the phase of the battle task (`phase`: 1 rush toggle, 2 packets 0, 3 main, 4 actions, 5 order, 6 lights, 7 units,
     8 sound records, 9 effects, 10 camera, 11 voice, 12 sound, 13 packets 1, 14 the 3D draw task's packets);
  5. else `outside` the battle task (other tasks, battle creation).
- **What a provider gets.** A package that observes `rand` receives `P3M_EV_RAND` after every draw. The event has 8 typed values:
  site, purpose, owner kind, owner id, phase, bound, value, and the draw's ordinal in the battle. It is observe-only in ABI 0.2:
  no provider can replace or skip a draw yet. A provider that wants randomness of its own must use its own generator (REVIEW X25).
  The consumer id is what a later `rand.*` decision or a separate stream would be keyed on. `observes=rand` alone turns on only the
  consumer-identity sites (bit 8), not the trace (bit 4).
- **Runtime completeness.** A draw whose call was not marked reaches the trace with `site=0`. `tools/p3/modapi_e0a_check.py`
  refuses it as an unknown draw site, together with:
  - a site id the table doesn't have;
  - a draw in a packet that was never registered;
  - a gap in the draw ordinals;
  - a scope stack that overflowed;
  - a log whose draws have no consumer identity.
- **Not covered.** The effect generator's own direct callers (`effMiscRand` outside `datCalcRand`: particles, camera shake, about
  100 per battle draw) are counted (`amb=`), not identified. RpRandom (Shuffle, fusion) isn't traced. A draw identifies the
  function and the ordinal of its call, not the C expression.

## Action over: what a provider may rely on

The trace has two ends of a root, and they differ (MODAPI-PROOF.md "Step 2", finding "A finish is not the end of an action"):

- **finish** (`btlOrderFinishAction` / `btlOrderFinishExtraTurnStep`) means **the order may admit the next head**. READY is
  published in the action's END update. The action then still runs its ENDHOME tail: the walk home, a rotate packet, their draws
  and packets. Most admissions happen inside that tail.
- **settle** means **the action is over**. It is the first change of the finished root's action to STANDBY, DEAD or EXIT after
  its finish.
- **terminal**: when the battle is decided at the end of an action, that action's root closes at the terminal. Its tail may
  still be running at battle.end. That is the only root that may end unsettled.

A provider (and every later scheduler event, X09) may rely on these, and the checker enforces them on every log:

1. every root closes exactly once (finish, extra-turn finish, interrupt finish, terminal or teardown);
2. every closed root settles before battle.end, unless the battle had a terminal;
3. **an action is never admitted again before its previous root settled**: "action over" always comes before the action's next turn;
4. what runs between finish and settle (an update or init of that action, and the packets it registers) belongs to the closed root,
   never to the root admitted in the meantime.

"Finish" must not be used as "action over" (for a payment, a counter or a UI change). Use settle. In ABI 0.2 no provider receives
root events; from ABI 0.3 the capture-only broker publishes `action.settled` by exactly this rule (proof profile only, "The fact broker"); this is the contract those events will have, and the one the trace already obeys.

## Fixtures

`orpheus.fixture-stall` is a **test fixture**, linked like every provider but not a mod (flag `P3M_PROVIDER_FIXTURE`: the launch plan and the
host refuse it in a player run; proof runs, which are not player starts, admit it). It owns `fixture.order_hold`, which is
asked from two sites in `btlOrderUpdate`, before the game's own busy test of the queued and of the regular head. ACCEPT returns
from `btlOrderUpdate` exactly as a busy head does: READY stays set and nothing is admitted. It holds every queued (interrupt) head
and every third regular head of a battle for 24 polls.

The fixture never touches the head's state. It only makes the busy-head branch reachable, because on retail data that branch is
not reachable in practice (MODAPI-PROOF.md "Stalled order head"). It changes the battle's timing and therefore its draws, so a
fixture run is compared only with itself across targets, never with the control. A held poll is traced as a stall marked `held`,
and the checker requires the held head to be the next admission of its branch.

## The fact broker (B2a: capture only)

Lane the fact-broker work (order 1, row "B2a" of `<work>/an API review/REVIEW.md` §8), Agreement A v1 items 1-4 of
[MODAPI-CONTRACTS.md](MODAPI-CONTRACTS.md) as far as capture goes. **Capture only:** no script receives a fact (that is B2b), no request,
no ticket, no decision. Native owners settle; the broker records the public fact they settled, later. Code: `src/platform/mod/p3mod_broker.c`;
proof: [MODAPI-PROOF.md](MODAPI-PROOF.md) "B2a".

**Turning it on.** A package that observes `facts` (provider ABI 0.3: `orpheus.noop` takes it). The member `facts` and every fact kind
`fact.<kind>` are catalogue rows (`config/modapi/capabilities.tsv`); in this increment they are available in the **proof** (and stub)
profile only, never `player` or `dev`. At arm the broker asks the catalogue for each kind on (target, profile): a kind that is not
available is never captured. With no such package the six broker sites are behind `p3m_on(32)` (`P3M_ON_FACTS`) and nothing runs.

**Capture.** A fact is a typed immutable record `{kind, run, battle, tick, values}` captured by its native owner at its settle point:

| Kind | Settle point (site) | Payload (`a`, `b`, ...) |
|---|---|---|
| `epoch.begin` | after the title / load barrier (`facts.title`, `facts.load`) | the reason (2 title, 3 load) |
| `battle.begin` | `btlStart` after the active flag (`battle.begin`) | start info present |
| `battle.end` | `btlDestroy` before teardown, after every root closed (`battle.end`) | end mode, roots that never settled |
| `turn.started` | the order's accepted admission after `turnNo++` (`trace.adm.commit`) | turn, interrupt |
| `action.settled` | "Action over" above: the first STANDBY / DEAD / EXIT of the finished root's action (`trace.state.*` after `trace.finish*`); else closed once by the terminal or the teardown | turn, interrupt, outcome (1 settled, 2 terminal, 3 aborted), closing (1 finish, 2 interrupt finish, 3 extra turn, 4 terminal, 5 teardown), final state (absent unless settled), result packets applied, their HP sum, their SP sum |
| `battle.phase` | the main battle state's init (`own.main.init`) | the state |
| `calendar.day` | `clndStartDay`, before the everyday script (`facts.calendar.day`) | days since 4/5, time of day |
| `field.enter` | `K_Field_UpdateRootTask` START_CONTROL done: the player has control (`facts.field.enter`). A **pair** with `field.exit` (the join, MODAPI-CONTRACTS.md §13.2): one entered field at a time; START_CONTROL again in the entered field is no new enter | field major, minor |
| `field.exit` | the ENTERED field is left, once per enter: its root torn down (`facts.field.exit` with its major/minor), another field taking control first, or the title / load barrier (captured before it: published in the old epoch). Never for a field the player did not enter | major, minor, why (1 torn down, 2 another field, 3 epoch end) |
| `field.teardown` | `K_Field_DestroyRootTask` (`facts.field.exit`): **any** field root torn down, event-scene and transient roots included: a DIAGNOSTIC kind (the fact-broker work's finding: most teardowns have no enter) | that root's major, minor |
| `menu.open`, `shuffle.time`, `level.up` | **no reviewed site yet**: names of the catalogue, UNAVAILABLE, never captured | - |

The battle facts follow the root ledger of `tools/p3/modapi_e0a_check.py`: reserve at `adm.reserve` (before the synchronous init), accept
at `adm.commit`, close at a finish / interrupt finish / extra-turn finish / terminal, settle at STANDBY / DEAD / EXIT; a result packet
applied while the root is open or in its tail belongs to it (`pkt.apply`'s source action). A reservation never committed is cancelled
privately (no phantom `turn.started`); a startup rotation (a finish with no root) is nothing. An admission of an action whose previous
root has not settled is logged (`F action N admitted again ...`): the "action over" contract says it never happens.

**Publication: one pump per barrier, never nested.** The named barriers with a reviewed site:

| Barrier | Site | What holds there |
|---|---|---|
| `tick` | `kwlnTaskMain` before its `return true` (`facts.tick`) | every task of the game tick ran (staged, running and destroy lists; both battle packet pumps run inside the battle tasks); no task is running. The broker counts these: the **logical tick** of a fact |
| `title` | `gmRootStartOpeningTask` before `kwlnInitGameData` (`facts.title`) | the title boundary: teardown of the epoch |
| `load` | `datApplySaveImage` before the chunks are applied (`facts.load`) | the load boundary: teardown of the epoch |

At a barrier the queue is sealed (what was captured before it, in capture order), each fact gets the next public ordinal of the epoch
(1, 2, ... no gap) and goes to the fixed subscriber list as a `const` copy: the trace (one `p3mod: E <seq> r=<run> t=<tick> b=<battle>
<kind> a=.. b=..` line: no presentation time, so it is the transcript compared across targets) and the package's provider
(`P3M_EV_FACT`, values `P3M_FACTV_*` of `abi0.h`; the test observer), which is a DELIVERY only when its callback returned: the line
`p3mod: ret ev fact.<kind> b=<battle> n=<seq>` follows it (with `P4PC_MODS_TRACE` or `trace`; the `E` line is the trace subscriber's
publication, a diagnostic and the transcript). The barrier `tick` is accepted provisionally as Agreement A's post-both-packet-pumps,
tasks-quiescent barrier (MODAPI-CONTRACTS.md §13.1; an Astra review must confirm it). A title or load barrier first publishes the old epoch's facts,
then the epoch changes: run + 1, ordinals restart at 1, open roots dropped, and the new epoch's first fact is `epoch.begin`.

**Rules, each with a negative test** (`tools/p3/tests/modapi_host_test.c`; in a game run the proof fixture `orpheus.fixture-facts`):

- a fact raised while a batch is delivered is queued for the **next** batch, never delivered inside the current one (`F nested raise`);
- a barrier reached during a delivery is refused (`F refused NESTED_PUMP`); a second barrier of a domain in one tick is refused
  (`F refused DUPLICATE_PUMP`) and does not change the epoch;
- a fact at an unknown site is refused and never queued (`F refused UNKNOWN_SITE`);
- **overflow fails closed**: a batch larger than a subscriber's quota (the provider: 32) stops that subscriber, which never gets a partial
  batch (`F STOP SUBSCRIBER`); a full queue (128 facts between two barriers) stops the broker: every subscriber, the pending facts
  discarded unpublished (`F STOP OVERFLOW`). The game always continues, unchanged.

`orpheus.fixture-facts` (proof only, `P3M_PROVIDER_FIXTURE`) uses the host's `raise_fact` (ABI 0.3, refused to any provider that is not
a fixture): inside its first `battle.begin` delivery it raises a fact at site 999 and one `fixture.echo`, inside its first `battle.end`
delivery 200 echoes. A summary line `F summary: ...` (counters incl. `discarded` and `field recontrol`, not a witness) is written at exit.

**What B2a does not do.** No script, no ticket, no write, no decision; no public projection review beyond the payloads above (they carry
no action ids, targets, skills or AI intent); no X22/X31 clock lease: the logical tick counts `kwlnTaskMain` passes, including loading and
paused frames, and is the broker's own (Agreement A's clock owner) until X22/X31 share it. Shuffle Time, level up and menu open/close are
unavailable. E0a2's consumer identity is not extended: the facts do not cover all draw streams or packet drops. The lane's own modproof
run was format 1 (smoke); the format-2 release set on the joined HEAD is in MODAPI-PROOF.md "Order 1 join".

## What this does NOT promise

- **No public API or ABI.** ABI 0 is private. Ids, field order and names may change before a public ABI 1.
- **No Luau, no dynamic loader, no general data schema, no table overlays, no VFS edits, no save participants, no retry, no BF
  linking.** Those are REVIEW §6 rows 3-10.
- **No sandbox.** A linked provider is trusted process code.
- **`damage.before_clamp` is not "all damage".**
  - It sees formula HP/SP damage that enters the modifier block: not fixed damage, percentage damage, healing or items
    (`DAT_DAMAGE_SKIP_MODIFIERS`).
  - It runs before the REPEL-kind constant 500, which it doesn't change.
  - The reflection rate (`btlTarget.c`, `* rate`) is applied after it.
- **Not every route is proved.** No claim about routes or targets beyond those listed in MODAPI-PROOF.md.
- **No randomness ownership.** `rand` is observe-only; a provider can't replace, skip or reseed a draw in ABI 0.2.
- **The trace isn't a replay.** It records the logical events and the draws of the shared battle generator. Each draw has its
  consumer id (call site + logical owner, "RNG consumer identity"). RpRandom (Shuffle, fusion) isn't traced. See
  MODAPI-PROOF.md "Step 2" for exactly what the ledger proves.

## The launch plan: one gate for every mod kind (contract)

Code: `src/platform/mod/modgate.{c,h}` (the gate), `src/platform/mod/modplan.{c,h}` (the planner, pure C, shared by the game and the
CLI). Tests: `tools/p3/tests/modgate.sh` (the planner corpus `tools/p3/tests/modplan/` with permutations, and the gate scenarios on x64,
i386 and win64 under Wine). Player view: [docs/MODS.md](../MODS.md) "One switch for all mods". This implements REVIEW
(`<work>/modapirev1/REVIEW.md`) �2 "Proposed joining contract" items 1-3 and 5 for whole-file layers and rules packages; no data-patch
merging, no plugin SDK, no Luau.

### Kinds and trust tiers

| Kind | Selected by | Tier | In the content hash |
|---|---|---|---|
| `legacy`: one Aemulus output folder | `P4PC_MODS_DIR` (`--mods`, Aemulus's `-elf` launch, `[mods] folder`) | trusted external build: its sources and their conflicts are invisible; at most one | yes |
| `files`: each Reloaded-II mod with game files | `P4PC_RELOADED` (`--reloaded`, `[mods] reloaded`, a launch by Reloaded-II) | admitted package: id, version, every file hashed by Orpheus | yes |
| `textures`: one texture pack folder | `P4PC_TEXTURE_REPLACE` | admitted, presentation only (renderer key space; no game state) | no (plan hash only) |
| `rules`: one rules package | `P4PC_MODS_PACKAGE` + `P4PC_MODS_SHA256` | admitted: digest, linked provider, owned decisions | yes, with the provider's setting defaults |

### Modes

- **Off**: no selector set. `p3gate_resolve` does four `getenv`s and returns; nothing is read, hashed or written; the guard makes the file
  layers register nothing. This is the retail-identical port (proof: the route matrix, MODAPI-PROOF.md "The gate").
- **Safe mode** (`--safe-mode` anywhere on the command line, or `P4PC_SAFE_MODE=1`): decided by `p3gate_begin`, the first thing `main` does
  after `--help`/`--version`/`--import-save`/`--orpheus-mods`, before the PCSX2 arguments are interpreted, before `orpheus.ini`'s
  `[mods]` is read and before any folder is scanned. It clears every selector, the inherited environment included
  (`P4PC_MODS_DIR P4PC_RELOADED P4PC_RELOADED_APP P4PC_TEXTURE_REPLACE P4PC_MODS_PACKAGE P4PC_MODS_SHA256 P4PC_MODS_TRACE P4PC_MODS_LOG
  P4PC_MODS_LOCK P4PC_OVERRIDE_DIR`), so the run is Off with every selector set. `--safe-mode` is removed from `argv`; the restart path
  keeps it.
- **Manage**: `p3pc --orpheus-mods check|plan [--explain] [--canonical]` makes the SAME selection a start makes (`p3gate_select_launch`:
  `--mods`/`--reloaded`/`--textures` select as that start would, `[mods]` and `[textures]` of `orpheus.ini` included), the same profile
  decision, the same post-plan checks (a checked plan beside a developer override) and predicts the boot record's verdict; `--safe-mode` /
  `P4PC_SAFE_MODE=1` answer `OFF safe`. It arms nothing and writes nothing (the settings file is loaded read-only: never created; the hash
  cache is read only). `--input FILE` is an authoring SIMULATION over synthetic providers (it prints `SIMULATION ...`): never a launch check.
  `modgate.sh` requires the CLI's verdict (plan hash or refusal) to equal the start's for every parity package.
- **Distinct reasons**: `p3gate_state()` is `off` (nothing selected), `safe`, `refused` (with the reason), `empty` (a selection with
  nothing to play: Off, nothing armed, watched or recorded) or `armed`; never three ways of saying "fine".
- **Legacy**: the armed plan holds the Aemulus output. **Checked**: the armed plan holds admitted packages only.

### Resolve before mount

`p3gate_resolve(elf)` runs after the selection (`p3gate_select_launch`, after the settings file is loaded: an ini-only `[textures] pack`
counts) and before the VFS mounts (`sceCdInit`), the mod API boots (`p3mod_boot`) and the first texture upload:

1. Every selected source is scanned whole or refused (the file layers with `p4mods_stage`: the index is KEPT and is the layer that mounts;
   the pack recursively; a folder that cannot be listed, a name or path too long, more than 16 (pack) / 24 (layers) folders deep, a file
   the plan cannot record refuse the source: no partial scan) and every file hashed (SHA-256). A cache (`mods-hashes.tsv` next to `orpheus.ini`, keyed by path, size, modification and change time; not
   part of the plan) avoids re-reading unchanged files.
2. `mp_resolve` builds the plan (below). A source that cannot be read, a refusal, a lock mismatch (`P4PC_MODS_LOCK`) or two unfinished
   starts with the same plan (`mods-boot.txt`: a start completes after 600 presented frames) **disarm everything**: all selectors are
   cleared, the guard registers no layer, the player gets one message (player runs), the log one `REFUSED <CODE>: <reason>` line. A rejected
   rules package therefore never leaves a legacy layer active.
3. Otherwise the whole plan is armed, `launch-plan.txt` (canonical) and `launch-plan-explain.txt` are written next to `orpheus.ini` and the
   log gets the mode, the sources and the three hashes.
4. `p3gate_after_rules()` after `p3mod_boot()`: if the host refuses the package the gate admitted, everything is disarmed too.

**The mount fence.** The layers that mount are the indices the plan was made from (staged at resolve), all of them in plan order or none:
a planned folder renamed or removed before `sceCdInit` still mounts its planned index, and its first read stops the game (never a silently
dropped layer); a file added after the plan is not in the index and is never served. After the mount `p3gate_commit_mount` compares the
mounted set (count, positions, providers, keys and sizes: `p4mods_set_digest`) with the plan's; any difference (a layer the VFS refused,
lost staging) stops the game before the first read, and `sceCdInit` fails rather than mounting a subset. Then `admission.txt` (beside
`orpheus.ini`) is the admission receipt: state, launch, profile, nonce, plan/content/fixture hashes, disc bound/unbound, the mounted set,
rules active, and the texture pack's start (`on`, `off (the original textures are shown: why)`: the pack readers take the plan's folder
only, `p3gate_texture_root`, and report their start). A refusal writes the receipt with its reason. The boot record (`mods-boot.txt`)
carries the start's nonce; its completion watch starts only after the mount was committed, and a completion whose record is another
start's is not counted. The record is best effort (a crash-start guard, not a lock): a start that cannot write it says so.

**Frozen bytes.** While armed, the mods layer calls the guard before each layer joins the VFS (its mount position, file count, keys and
sizes must equal the plan's) and on every resolve of a file (size, modification and change time must equal the ones hashed). The texture
pack calls `p4gl_texreplace_guard` before reading a replacement. A difference stops the game (`STOP (DRIFT)`, exit status 5, a message)
before the changed bytes are returned: another Aemulus Build mid-run cannot change content silently. Limit: the check is the file's
identity, not a re-hash per read; a same-size rewrite within the file system's time resolution that keeps both times is not detected.

### The plan

- **Load order**: a stable topological sort of `requires`/`after`/`before`; ready sources by selection rank (Aemulus 0, Reloaded-II
  mods 1.. in Reloaded-II's order, the pack 1000, rules 2000), then kind, then ASCII id, then version and content. Never the discovery
  order: the corpus re-plans every case reversed and in 24 shuffles and requires the same plan, result and refusal text.
- **Products, not file names**: every file is keyed by its canonical product key (upper case, `/`, no `./`, no `;1`, `BTL.CVM/` and
  `BTL:` = `BTL/`, `DATA.CVM/` and `VOL:` = `DATA/`, `BGM.CVM/` = `BGM/`, `CDV:` = the root; `..`, `.`, unknown devices refused). Two
  files of one source that are one product are refused (`ALIAS`).
- **Whole-file winners**: a file in several layers is won by the later layer; identical bytes are credited to all of them.
- **The catalogue** is the build's: `mp_input_init` holds the static rows (what `--input` corpus files plan against) and the gate replaces
  the provider rows by the linked registry's (`p3gate_catalogue`); `modgate_test catalogue` requires both to be equal. A provider row says
  what it can own and observe and whether it is a test fixture (refused unless the input allows fixtures: never in a player run).
- **Ownership**: a rules package owns decisions; a decision owns products (catalogue in `mp_input_init`: `damage.before_clamp` owns no file;
  `ai.tables`, reserved for the AI seams, owns `battle.ai` = `BTL/BATTLE/AICALC.TBL` + `BTL/BATTLE/AICALC_F.TBL`). A file layer that
  replaces any key of an owned product is refused `CONFLICT_PRODUCT`, naming the layer, the rules package, the key, the product and the
  decision. Two rules packages owning one decision: `CONFLICT_DECISION`.
- **Other refusals**: `DUPLICATE_ID`, `MISSING` (a requirement not selected), `INCOMPATIBLE`, `CYCLE`, `LEGACY`/`TEXTURES`/`RULES` (more than
  this build arms: one each), `PROVIDER` (not linked, a decision it cannot own, an event it does not take, a test fixture in a player run), `INPUT` (a malformed key or hash), `LOCK`. The first
  refusal in canonical order is reported; it names both packages.
- **Canonical serialization**, format 1: one record per line, a tag then fields as `<length>:<bytes>`, fixed order (header, mode, disc,
  settings by key, sources in load order with their file-list digest, rules and relations, files per source by key, winners, `end`). No
  absolute path, no time.
- **Three hashes**: *content* = the canonical text without the mode, presentation-only sources and cosmetic settings (save compatibility:
  a texture update does not change it); *plan* = the whole text (support); *execution fixture* (format 2: every field NUL-delimited and streamed whole into the
  digest, never truncated) = the plan hash + the build id + the target and width + the granted profile, the launch kind and the disc
  binding + the run settings that decide a run (`P4PC_TURBO`, the virtual clock, resolution, aspect, frame rate, trace, the profile request,
  video driver; the input script and the settings file in use by their bytes). A plan with a legacy source is never a reference fixture.

**Selectors.** Safe mode clears every selector (`kSelectors`, now with `P4PC_MODS_PROOF` and `P4PC_TEXTURE_CACHE_MB`) and the texture
dump tooling (`P4PC_TEXTURE_DUMP`), and forbids the developer override directory for the process (`vfs_developer_forbid`). At Off (no
source selected) the secondary selectors that could only act with a source are cleared too, so no later reader acts on a stale one; the
developer override directory stays there (a developer's run: the log says it is not the reference Off). EVERY refusal clears every selector
including `P4PC_OVERRIDE_DIR` and forbids the override for the process (an actual VFS read is tested), drops the staged layers and revokes
the host's approval. A selector that cannot be cleared (the environment write fails or does not read back) stops the start. A selection the
launch cannot honour (an Aemulus folder that is Orpheus's own folder, now checked by the gate for the start and the CLI alike) refuses the
whole set instead of starting with the rest. A lock must be exactly 64 lower-case hex digits. A lock or a proof run needs the disc bound (the
executable readable: otherwise `disc unbound` and no usable hash). A **checked** plan never runs beside a developer override directory.

### Not in this contract (yet)

Data-patch merging (tables, messages, BF), archive members, `.tbp`/`.flow`/`.msg`, more than one rules package, Reloaded-II's own
dependency metadata beyond what `reloaded.c` resolves, a settings schema, in-game UI (strict hard off: no MODS row), Android selection.
