# Managed saves: the managed pair (order 1 lane C1a)

Status: **internal** (first game runs: §6). Branch `a work branch`. The native durable transport of Agreement C v1
([MODAPI-CONTRACTS.md](MODAPI-CONTRACTS.md) §7, review §7.1) with **dummy participants**, plus the routing of the game's memory card
into it, built only with `-DP3_MODSAVE_INTERNAL=ON` (CMake option, **OFF** in every player build). No public member uses it; the
capability catalogue makes it available to the linked test client only (§6). The volatile retry transport (§7.2, E0d), `Mod.Saved`
(C1b), real participants (E0c), adoption/export/migration and `Mod.Profile` (decision N2; Agreement C v1 has no Use or transaction
for it yet, so it is deferred and not smuggled through this pair) are **not** here.

## 1. What a pair is, and where it lives

A pair is one generation of a managed slot: the ordinary PS2 save image exactly as the game wrote it (the data file
`BASLUS-21621Save<N>`, `icon.ico`, `icon.sys`), the mod sidecar (`orpheus.parts`: one part per participant) and the manifest that binds
them (`orpheus.manifest`). Managed slots have their own namespace, never an ordinary card folder:

```
<save root>/orpheus-managed/v1/<key>/mc0/journey-<NN>/
    current                p3.pair.current v1   {dir, generation, manifest}: the ONE atomic switch
    journal                p3.pair.journal v1   {dir, manifest?, new_generation, nonce, old_dir?, old_generation, old_manifest?, state}
    g<gen>-<nonce>/        a generation: the three game files, orpheus.parts, orpheus.manifest
```

`<key>` = `P4PC_MODS_MANAGED_SAVE` when it is a canonical key, else the run's profile (`dev` / `proof`). Formats (P3MW wire format 1,
canonical bytes, `src/platform/mod/modwire.c`):

| Domain | Fields |
|---|---|
| `p3.pair` v1 (manifest; its SHA-256 is the pair's identity and excludes itself) | `files` [{hash, name = image/icon.ico/icon.sys, size}], `format`=1, `generation`, `lineage`, `parent`? (the previous manifest), `parts` [{hash, owner, required, schema, size}] sorted by owner, `slot` {card, index, kind=journey, namespace=managed, profile}, `use`=managed_save |
| `p3.pair.parts` v1 (sidecar) | `parts` [{bytes, owner}], same order as the manifest; each part ≤ 64 KiB and ≤ its participant's declared budget |
| `p3.pair.current` v1 | `dir`, `generation`, `manifest` |
| `p3.pair.journal` v1 | `state` pending \| decided; `manifest` only when decided; `old_*` absent when there was no pair |

The lineage is opaque (SHA-256 of a `p3.pair.lineage` record of card, slot, profile and the first transaction's nonce: no path, clock
or machine), kept by every later generation; `parent` is the previous generation's manifest.

## 2. Publication (a save)

The game's save (`Kernel/h_memcard.c` `H_Memcard_StepSave`: GetInfo, Search, Mkdir, Create + Write of the data file, `icon.ico`,
`icon.sys`, then the final poll) is routed by intent (`src/platform/memcard/managed_route.c`):

| Edge | Done by | What is durable afterwards |
|---|---|---|
| locked | the game's **Mkdir** of the slot folder (`mpr_begin`) | the slot folder's interprocess lock (`p4_os_directory_lock`); recovery ran first |
| pending | same | `journal` = pending(old, new, nonce), written via `journal.next` + file sync + durable replace, **before** any staging exists |
| staging | same | the private generation folder `g<gen>-<nonce>` (folder synced); the game's Mkdir completes (EEXIST when a pair exists, as retail) |
| (route) | the game's **Create**/**Write** | each file staged at the game's offsets; a file the old generation has is seeded with its **verified** bytes (retail `r+b` semantics) and reported EEXIST; a retried Create never re-seeds; offsets/lengths bounded; a file outside {image, icon.ico, icon.sys} or no open transaction = refused (no raw fallback) |
| verified | the **Write that completes the file set** (`mpr_publish`) | the image passes the retail checks (`p4save_image_validate`); participants captured in sealed order within budget; `orpheus.parts` and `orpheus.manifest` written; every file synced, the folder synced, the whole generation re-read and compared with the owned bytes |
| decision | same | `journal` = decided(+manifest), durable replace |
| installed | same | `current` → the new generation, durable replace |
| acknowledged | same | only now does that Write complete with success, i.e. the game's final poll says "saved" |
| cleanup | same | the old generation (only the names a generation holds) and the journal removed, folder synced |

A failure before the decision cancels idempotently (`mpr_abort` → `aborted`: the staging folder and the pending journal go; the old pair
and its manifest are untouched, so the next save is still the child of the same generation). A failure at or after the decision is
reported to the game as a failed save but is **not** undone (`already-committed`): the next card access finishes it. An ambiguous
decision write leaves a journal that recovery resolves (pending → old, decided → new). A declined overwrite, a read, a format or a new
Mkdir abandons an unfinished save the same way.

Durability per OS (`managed_pair_fs.c`): file bytes `p4_os_sync_file`; folder entries `fsync` of the folder on POSIX (Linux, Android),
none on Windows (NTFS journals metadata; the two switches use `MoveFileEx(MOVEFILE_WRITE_THROUGH)` through
`p4_os_replace_file_durable`). Nothing assumes two renames are atomic: the only switches are single-file replaces.

## 3. Recovery and loads

**Recovery before any managed access** (card open, every Search/Read/Mkdir, `mpr_begin`, `mpr_status`, `mpr_prepare_load`):
no journal → stray temps (`journal.next`, `current.next`) removed, clean; pending and `current` = the old pair (or absent) → the
owned staging folder removed, `restored-old`; decided and `current` = old or new → the new generation **verified against the journal's
manifest**, `current` installed if needed, old generation removed, `finished-new`. A torn journal or `current`, a pending journal whose
`current` is neither, an unverifiable decided generation → **preserved**, `RECOVERY_REQUIRED` (saves and loads of that slot refused).
Recovery is repeatable: a kill at any of its operations leaves a state the next recovery resolves the same way (§5). No managed scan
runs in safe mode, Off, a refused plan or a player run (the routing is not active there at all).

**Loads** (`mpr_prepare_load`, then `mpr_apply`): `current` → manifest (hash = `current`'s) → the slot it names must be this slot
and profile → every file's size and hash → the sidecar's every part's size and hash → every part validated by its participant in
scratch. Only then are the participants committed (infallible, sealed order). Refusals keep everything byte for byte and touch no
participant; the player text (`mpr_refusal_advice`) says nothing was changed or deleted and names the retail path (play the ordinary
card without mods):

| Input (review §7.1 table) | C1a behaviour | Code |
|---|---|---|
| 1 matching pair | exact restore of the image + parts | — |
| 2/3 ordinary slot, or ordinary bytes identical to a managed image | never attached; the managed slot has no pair | `NO_PAIR` |
| 4 corrupt image / sidecar / manifest, external image | preserved, armed resume refused | `INTEGRITY` |
| 4 missing required part | preserved, refused | `PART_MISSING` |
| 4 unknown required part | preserved, refused | `UNKNOWN_PART` |
| 4 part of another schema version (no migration in C1a) | preserved, refused | `VERSION` |
| 4 a participant refuses its record | preserved, refused | the participant's code (`PART_INVALID`) |
| unknown **optional** part | loads; the part is carried byte for byte into the slot's next generation (never dropped) | — |
| a generation folder without `current` (orphan) | not adopted ("never latest timestamp") | `NO_PAIR` |
| 5 a loose copy of another slot's folder | refused (a verified explicit copy that forks the lineage is C1b) | `SLOT_MISMATCH` |
| a save over a pair that fails verification | refused: no generation is stacked on it | `INTEGRITY` |

## 4. The game routing (internal builds only)

`ps2_memcard.c` hands every libmc2 operation to `managed_route.c` when `p4_mcm_active()`: `-DP3_MODSAVE_INTERNAL=ON` **and**
`P4PC_MODS_PROFILE` = `dev` or `proof` after the gate resolved (the gate clears it at Off, on any refusal and in safe mode; it is never
inferred). Then the game sees **only** the managed card: the ordinary card is not created, recovered, read or written (dev/proof runs
never write ordinary slots). `P4PC_MODS_MANAGED_SAVE` joined the gate's selector set (`modgate.c` kSelectors; `modgate_test stale`
sets it with a stale profile and requires both cleared at Off). Journey slots `BASLUS-21621Save0..15` only; SaveG (Answer), the
alternate ids 99998/99999, other games' folders and Format are refused. Participants in the game: `orpheus.test.saves` (required: a
save counter record) and `orpheus.test.build` (optional) — test records, nothing of the game's state. Participants are committed at
the verified full read of the data file; the game-owned apply barrier (`datApplySaveImage`, `mc.c:678`) and the pre-location save
route (`mc.c:285-301`, `:658-681`) are **C1b/X22**. The game's own retries (Create/Write after EEXIST) and cancellation are handled as
in §2; the libmc2 operations complete synchronously here, so the transaction's owned bytes and nonce live across every poll of one
save (there is no async completion to go stale).

Evidence lines (stderr): `p3pc: managed save: namespace ...`, `... published slot N generation G manifest <16 hex>`,
`... loaded slot N generation G`, `... <op> REFUSED <code> ...` + the advice (a read of an empty managed slot, `NO_PAIR`, is
not logged after 9b4c840: the slot list reads every slot). `P4PC_MODS_MANAGED_SAVE_TEST_STOP=<edge>` (internal
builds) ends the process right after that publication edge, for kill tests in game runs.

## 5. Proof (host)

`podman run --rm -v "$PWD":/s -w /s -e CONTROL_REV=<base> localhost/p4pc-ci bash tools/p3/tests/managed_pair_host.sh` (x64, lx, w64,
w32 under Wine) and `tools/p3/tests/managed_pair_android.sh` (arm64-v8a, NDK r27c, API 29, static, run under qemu-aarch64; no device).
`tools/p3/tests/managed_pair_test.c` runs on the target's real file system through a fault-injecting wrapper of the native
primitives; its transcript (`tools/p3/tests/managed_pair/golden.txt`) is byte-identical on all five.

- **Crash matrix:** at **every** mutating operation of a save (36 without an old pair, 42 with one) a KILL, a TORN kill (half a
  write, then death), NOSPC (once), EIO (once) and FULL (the disk full from that op on): 390 injections. After recovery the slot holds
  exactly the old pair (or none) or exactly the new pair — every byte of the three files, every part, the generation — and nothing else;
  a save the game was told succeeded is always the new one, a failure before the decision always the old one; the ordinary card is
  byte-identical; the player's retry then publishes and loads. For every kill, the recovery that follows is itself killed at **each**
  of its operations (982 recovery kills) and must reach the same outcome as the uninterrupted recovery.
- **Edges:** killed after verified → `restored-old`; after decision / installed / acknowledged → `finished-new`.
- **Cancellation:** cancel or kill after each of the 7 game steps before the final poll → the old pair, the slot folder clean; two
  precommit cancels keep generation 1 and its manifest, the next save is generation 2 with `parent` = that manifest and the same
  lineage (same epoch).
- **Retries / routing:** repeated Create (EEXIST, not re-seeded) and Write; a file outside the set, out of bounds, no transaction →
  refused. A second process asking for a slot in transaction → `BUSY` (the test re-runs itself; not under qemu).
- **Refusals:** every row of §3's table, each checked to leave the managed card byte-identical and no participant mutated; registry
  refusals (duplicate, after seal, the actual cycle, a 70,000-byte budget), a bad image, an over-budget capture, a required participant
  without `managed_save`.
- **The device** (`managed_route_test.c`, `ps2_memcard.c` driven in h_memcard.c's order): the **ordinary card** produced by the base
  commit's `ps2_memcard.c`, this branch's without the flag, and with the flag under no plan / `player` / a lone
  `P4PC_MODS_MANAGED_SAVE` / an empty profile is the same tree on every target (`e2da2e47...`); `ps2_memcard.o` compiled without the
  flag is byte-identical to the base commit's on every target (compiled out). With the flag and `proof`: save, load, overwrite, load
  return the right bytes, the pair is in the namespace, the ordinary card is never created, SaveG and a write with no save open are
  refused, an abandoned save leaves the last published pair.

## 6. Proof (game runs, internal builds)

`a work branch` 9b4c840 built with `-DP3_MODSAVE_INTERNAL=ON` (rbuild on <shared-host>: lx `85964023...`, w64), route `sl421`
(save-lounge-4-21: load slot 1 of the Tartarus Entrance fixture, play to the 4/21 lounge, Save -> slot 1, overwrite Yes), the same
binary twice per target: ordinary (the fixture card, no plan) and managed (a proof plan arming the noop package, the fixture provisioned
as a managed pair by `managed_pair_test provision`: an explicit test-fixture copy-in outside the game, generation 1, the game's two
dummy participant records). Evidence `<evidence>/game/`.

- lx and w64: ordinary and managed runs end `exit 0` at flip 9,970 with the same 60 steps, the same 543 state lines (digest per target)
  and the same audio hash; the managed run logs `loaded slot 0 generation 1` and `published slot 0 generation 2 manifest e8e450861e6e1e5e`
  (the same manifest on both targets).
- The managed run's card afterwards (`--save-out`): the ordinary `mc0` byte-identical to the fixture (never touched); journey-00 holds
  `current` + generation 2 only (generation 1 and the journal cleaned up); its image is byte-identical to the image the ordinary run
  saved (`4f0a2244...`), icons identical; `managed_pair_test verify` loads it: generation 2, `orpheus.test.saves = 1`.
- Kills in the game (`P4PC_MODS_MANAGED_SAVE_TEST_STOP`): the process ends right after `verified` → the card holds the pending journal,
  `current` → generation 1 and the staged generation 2; recovery gives generation 1 (the fixture image, counter 0) and removes the
  staging. Right after `decision` → recovery finishes generation 2 (the saved image, counter 1). (Recovery here ran in the verify tool on
  the fetched card: the same `mpr_recover` code the game runs at card open.)

Not proven here (honest limits): routes beyond `sl421` (one save, one load, lx and w64 only; no w32/l64 game run); power loss (only process death: the OS page cache survives a kill; the
fsync order is reviewed, not tested); native Windows (Wine only) and an Android device (qemu only; suspend/kill on a device untested);
a disk full that persists into recovery (recovery then refuses and retries at the next access); Answer/SaveG, export, adoption,
migration, the 120→99→120 projection, clear-save/cycle consent. The modproof matrix was not run for this increment, and until
`a fix branch` lands a modproof PASS would be smoke only, not release evidence.

## 7. Decisions (parent, 12/14, under the maintainer's blanket OK; recorded at the order-1 join, the join)

1. **A slot whose pair failed verification refuses further saves into it**, with a plain message naming the **last good generation**
   and a **repair slot** action that keeps the last good pair (and discards only the generation that does not verify). Other slots stay
   usable. Exists: the refusal (§3: `INTEGRITY` for a save over a pair that fails verification, `RECOVERY_REQUIRED` for an unverifiable
   decided generation). To build (C1b): the message naming the last good generation and the action, first as a CLI command
   (`orpheus-mods save repair <slot>`), later in the launcher.
2. **Adoption is explicit, never automatic.** Copying an ordinary save into a managed slot (a new lineage) is a command:
   `orpheus-mods save adopt` (CLI first, for tests/fixtures and advanced players; `managed_pair_test provision` is today's test-fixture
   form), a launcher action later. A managed run never adopts an ordinary save by itself (§3: an ordinary slot stays ordinary play).
3. The contracts these build on are **contracts 1.1** (MODAPI-CONTRACTS.md §12: K12.3 checked drain + release, K12.4 save/load phases
   with operation tokens); the native pair implements neither yet: the game route of C1b must (a save at a clean drain, a refused or
   cancelled load releases the same world).

The capability rows stay as proved: `state.managed_pair` and `pair.manifest` are `stub`-only; `state.managed_route` is available nowhere;
player builds compile none of it (`-DP3_MODSAVE_INTERNAL` OFF).
