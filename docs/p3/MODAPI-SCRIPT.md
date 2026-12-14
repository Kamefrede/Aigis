# The restricted deterministic script profile (order 1: B1 interpreter prototype + E1 FP/budget experiments)

Status: **prototype, not linked into the game** (lane the interpreter work, branch `a work branch`). It implements DESIGN-v2 §2.4 ("Script layer:
the restricted deterministic profile"), REVIEW §3.1 ("determinism is a runtime property, not a lint"), D5 (whole-mod stop at the next
safe point) and owner decision **N1** (kid-friendly decimals if proven deterministic on every target, else integer-only). Game
bindings (`Game`, `Battle`, `Mod.Saved`, rules dispatch) are B2/B3; this lane delivers the interpreter, its tests and a host harness.

| Piece | Where |
|---|---|
| deterministic numbers (floor/ceil/trunc/round/sqrt, decimal parsing, game rounding, `Scale`, FP environment) | `src/platform/mod/script/p3num.{h,c}` |
| the profile host (one VM per mod, checker, library, budgets, sealing, streams, D5) | `src/platform/mod/script/p3script.{h,cpp}` |
| the VM changes (all under `#ifdef LUAU_P3_PROFILE`; upstream builds are unchanged) | `third_party/luau/**`, recorded as `third_party/luau_patches/0002-p3-restricted-profile.patch` |
| standalone build (profile VM + unmodified VM for the overhead bench), per-target build/run, cross-target comparison | `tools/p3/luau/{CMakeLists.txt,build.sh,run.sh,compare.py}` |
| harness + cases + golden transcripts | `tools/p3/tests/p3script_test.cpp`, `tools/p3/tests/p3script/*.luau`, `tools/p3/tests/p3script/golden/*.txt` |
| capability rows (available for profile `stub` = the linked test client only) | `config/modapi/capabilities.tsv` `script.*` |

## 1. The profile, as a modder meets it

A mod script is checked, compiled and run **in-process by the same host** (there is no external bytecode entry), so every refusal of
the checker is also enforced at the VM boundary: removed library members are absent at run time, not hidden.

| Area | Rule (refusal text is plain English with mod/file/line) | Enforced at |
|---|---|---|
| numbers (N1) | IEEE binary64, decimals allowed (`dmg * 1.3`); one rounding into the game: **nearest, ties away from zero**, `-0`→`0`, NaN/inf refused, range checked (`p3n_to_game_int`, `math.round` is the same rule) | VM (§2) |
| refused math | `x ^ y`, `math.sin/cos/tan/exp/log/pow/fmod/noise/...`, `math.randomseed`, `string.format` `%f %g %e %a %q`, `string.pack/unpack`, `buffer`, `vector` | checker + absent at run time |
| literals | at most one exact IEEE operation away from the decimal text (≤ 2^53 significant value, 10^±22): "Malformed number (Orpheus numbers have at most 15 significant digits...)" | parser (patched) |
| text ↔ number | `tonumber`, string coercion and the parser use `p3n_str2d` (no `strtod`); `tostring` uses Luau's own Schubfach printer (no `printf`); `string.format` is the host's own (`%d %i %x %X %s %c`, flags `-0`, width ≤ 99) | VM |
| iteration | lists (`ipairs`, `for i, v in list`) and `Data.SortedPairs(map)` (text keys, unsigned byte order); `pairs`/`next` refused; a direct loop that reaches a non-list key stops the script ("can't loop over a table with keys that aren't 1, 2, 3, ...") | checker + VM (`FORGLOOP` patch) |
| addresses / GC | `tostring` of a table/function without `__tostring`, `print` of one, `collectgarbage`, `gcinfo`, `newproxy`, `__mode`, `__gc`, `__iter` metatables (metatables are frozen when attached), `_G`, `getfenv/setfenv`: refused | checker + host library |
| coroutines, `os`, `io`, `debug`, `require`, `load*` | not available | checker + absent |
| randomness | `Random.Roll/Chance/Pick/Shuffle` (default stream), `Random.Stream(name)` objects (`s:Roll(...)`), `math.random` = default stream; never the game RNG | host |
| stateless | after the module body has run the mod is **sealed**: globals can't change, a function can't write a captured variable that outlives the call (closed upvalue), every table reachable from the module is frozen. A **rule** call additionally refuses Random | VM (`SETGLOBAL`/`SETUPVAL` patch) + host |
| budgets | per call (separate start-up and callback limits): **steps** (every dispatched VM instruction) and **work units** (allocations by logical size, pattern-matcher steps, native work of library calls by input size); real heap bytes are a separate hard cap = infrastructure stop | VM (§3) |
| D5 | any error or budget stop **poisons** the mod at once (sticky: `pcall` can't swallow a budget stop, every further instruction re-raises); at the next safe point the mod and its hard dependents stop: *"Moon Tracker's script stopped (main.luau:14): attempt to index nil with 'x'. Changes it already made and its data patches stay."* | host (`p3s_safe_point`) |

The transcript of all 39 cases (`golden/scripts.txt`) is the as-built behaviour, e.g. case 08 shows the twelve checker refusals of one
file, case 04 a runaway loop inside `pcall` stopped at its line, case 03 the stream draws and their counters.

## 2. N1: are decimals deterministic? **Yes, proven on all six builds.**

What makes them deterministic, by construction:

- **Basic operations only.** `+ - * /`, unary minus, comparisons are single IEEE-754 operations, correctly rounded on every target.
  The profile is compiled with `-ffp-contract=off -fno-fast-math` (no FMA contraction), i386 builds with `-msse2 -mfpmath=sse`
  (`p3num.c` refuses `FLT_EVAL_METHOD != 0` and `__FAST_MATH__` at compile time). `build.sh` disassembles the profile archives
  (VM, compiler, parser, host, p3num): **0 x87 arithmetic instructions** on lx/l64/w32/w64 and **0 fused multiply-add
  instructions** on all six builds (`out/isa.txt`).
- **No libm, no libc number code.** `floor/ceil/trunc/round` are bit manipulation, `sqrt` is the IEEE-exact hardware instruction
  (`sqrtsd` / AArch64 `fsqrt`), `%` and `//` use `p3n_floor`, `^` (pow) is refused (and never folded), decimal parsing is Clinger's
  exact fast path (one correctly rounded multiply/divide by an exact power of ten, else "too many digits"), printing is Luau's
  Schubfach (integer arithmetic). C casts of out-of-range doubles (undefined: x86 gives INT_MIN, AArch64 saturates) are replaced by
  defined saturating conversions in the VM (`luai_num2int/long/unsigned`).
- **NaN is canonical wherever it can be seen.** NaN sign/payload is *not* portable: x86 produces `-nan` for `0/0`, AArch64 `+nan`,
  and i386 even quiets a signalling NaN on a plain function return (x87 `st0`). The corpus shows it (`raw` lines differ between
  l64 and lx/w32 for neg/floor/ceil/round and between x86 and ARM for every NaN-producing class). Nothing in the profile exposes NaN
  bits: `tostring` prints `nan`, NaN can't be a table key, `math.sign(nan) = 0`, the game boundary refuses NaN, no float buffer or
  `string.pack`, and compile-time NaN constants are stored canonical so the **bytecode is identical** on every target.
- **The FP environment is forced** at every host entry (MXCSR = 0x1F80 / FPCR = 0: round to nearest, no FTZ/DAZ) and restored after,
  also on errors and budget stops (`p3n_fpenv_enter/leave`). `fpdirty` sets FTZ+DAZ+round-up first: the C corpus then changes
  (the environment matters) while the VM corpus through the host is unchanged.

The proof (`tools/p3/luau/build.sh`, `compare.py`): one golden transcript, byte-identical on every target after dropping the
informative `raw ` lines:

| Transcript | Content | sha256/16 of the canonical transcript |
|---|---|---|
| `corpus` | 1,000,000 operand pairs (random bit patterns incl. NaN payloads and sNaN, ±0, ±inf, denormals, min/max normal, 2^53±k, x.5 ties, short decimals k/10^j, huge values) through 17 classes: add sub mul div mod idiv neg sqrt floor ceil round, comparisons, game rounding, num2str, str2d round trip, Scale, and the kid case `stat * {1.3, 0.1, 0.25, 1.5, 0.8, 2.75, 0.333, 1.05, 0.9}` → game int: **20,000,000 results**, SHA-256 per class | `4f7d397a15a817f4` |
| `vmcorpus` | the same operations **through the interpreter** (`corpus.luau`, 20,000 pairs, register and constant opcode forms, library calls, `tostring`/`tonumber`, `string.format`, `bit32`, `string.sub` with wild indices, float `for` loops, NaN keys, `Scale`): 5,683,256 VM steps, every result into `TestHash`; plus the bytecode digest | `609f312551938d66` (the interpreter security review: strings length-framed in TestHash; before `21f644d62ef2d2c8`) |
| `fpdirty` | the hostile-environment check above | `add53d904a1fd1ac` (the interpreter security review: now also asserts the loaded bytecode digest) |
| `units` | fixed vectors (rounding, parsing, game ints, Scale, stream v1 words, D5 dependents) | `3913b62c8b85eec6` (the interpreter security review: stream words and int64 game bounds asserted) |
| `scripts` | the 39 behaviour cases (21-38: the the interpreter security review hostile cases, 39: forced stream rejection) + the checker output | `f78aa543aca57e89` |

Targets: **l64** (clang 19, x86-64 Linux), **lx** (i386, SSE2), **w64** and **w32** (llvm-mingw, run under Wine 10), **a64**
(Linux AArch64, static, qemu-aarch64) and **android** (NDK r27 arm64-v8a, `-static`, run under qemu-aarch64; no device).
See §5 for the AArch64 runs. Result: decimals are kept (N1 = decimal); the integer-only fallback exists as a host switch
(`p3s_host_set_numbers(P3S_NUMBERS_INTEGER)`: the checker refuses decimals and `/` and suggests `Scale(x, 13, 10)`, case 16; since the interpreter security review the VM enforces it at run time too: every arithmetic result and every number read from text must be a whole number within +-(2^53-1), case 32, §7).

What the proof does **not** cover: a real Android device or Apple CPU (qemu executes the AArch64 FP instructions in softfloat
with ARM semantics; it is evidence, not a device qualification), compilers other than the pinned ones, and libm functions (there are
none in the profile; adding `sin`/`exp` later needs our own implementations and a new corpus class).

## 3. Budgets inside the interpreter

- **Steps**: `VM_NEXT` decrements `lua_State::p3steps` at every dispatch (one instruction = one step, the same count on every target:
  every `steps=` in `golden/scripts.txt` is identical across targets). Below zero the host raises the stop with the line of the
  instruction; the counter stays negative, so the stop is sticky through `pcall`/`xpcall`.
- **Work units** (`global_State::p3work`): table creation/resize = slots, strings = 1 + bytes/16 per creation request (interned or not,
  so GC timing never decides), closures = 1 + upvalues, userdata/buffers = 1 + bytes/16, VM stack slots = 1 and call frames = 4 (stacks never shrink), each pattern-matcher step = 1, long text compares/sets/`%b`/plain-find candidates by length (§7), and library
  calls charge their input up front (`string.*` by length, `table.sort` n·log n, `unpack`/`move` by count, `table.*` by length).
  Allocation is metered by logical size, never pointer-sized bytes: the counts are identical on 32- and 64-bit targets.
- **Heap bytes** (the allocator's real bytes) have a hard cap; hitting it is an infrastructure stop (`P3S_INFRA`), never a branch.

Measured cost (best of 5, `p3script_test bench` vs `p3script_bench_vanilla` = the unmodified VM on the same bytecode; shared hosts,
±20 %):

| Target | arith loop ns/step (metered / upstream) | call loop | table alloc ns/work unit | string concat ns/work unit |
|---|---|---|---|---|
| l64 (<shared-host>, x86-64) | 1.38 / 1.09 | 1.71 / 1.67 | 6.9 (upstream 7.0) | 50 (upstream 54) |
| lx (i386) | 1.62 / 1.64 | 2.53 / 2.01 | 10.4 (12.3) | 68 (58) |
| w64 (Wine) | 1.41 / 1.21 | 2.21 / 1.69 | 7.0 (7.8) | 51 (63) |
| w32 (Wine) | 1.69 / (not captured) | 2.21 | 9.0 | 61 |
| a64 (qemu-aarch64 on <build-host>: emulation, not device speed) | 101 / 83 | 114 / 127 | 326 (379) | 1039 (1219) |
| android (static NDK binary, qemu-aarch64-static) | 35 / 32 | 41 / 36 | 603 (560) | 727 (667) |

So the meter costs about **0.1–0.5 ns per instruction** on desktop (≈ 0–30 % of a tight arithmetic loop, within noise for anything
that allocates) and nothing measurable per work unit (the charge is one subtract-and-branch). A 20,000-step callback is ≈ 30 µs.

## 4. Proof commands

```
# per target, in the p4pc-ci image (a64: an image with the aarch64 cross gcc + qemu; android: the NDK image + qemu on the host)
sh tools/p3/luau/build.sh l64 /w/b/l64 1000000         # also lx w64 w32 a64 android
python3 tools/p3/luau/compare.py b/l64/out b/lx/out b/w64/out b/w32/out b/a64/out b/android/out   # COMPARE PASS
bash tools/p3/tests/modproof_host.sh                      # capability catalogue + golden capabilities (script.* rows)
```

Evidence of the lane: `<evidence>/` (every target's `out/`, build logs, `modproof_host.log`). The the interpreter security review
rerun (all six builds from one tree, transcripts written by the program itself with `-o FILE` so wine/xvfb output can't
reach them, `COMPARE PASS` with the comparator unchanged): `<evidence>/b/` (`compare.txt`, every
target's `out/` incl. `stderr.txt` where the X-server lines now go, build logs).

**Release evidence (modproof.py) for this increment:** the profile is not linked into any game build: no active CMake file of the game
references `third_party/luau` or `src/platform/mod/script` (`tools/luau` is the P4 standalone project), so compiled-out, hard-off,
safe mode and rollback are the unchanged game by construction, and no game case can witness a callback yet. The capability rows are
therefore available for profile `stub` only (the linked harness), on the targets whose transcripts matched; player/dev/proof
availability comes with B2b, which links the host and then runs the full nine-case matrix.

## 5. AArch64 (linux-aarch64 and android-arm64 under qemu)

Both AArch64 builds give the golden transcripts byte for byte (`compare.py`: COMPARE PASS for all six outputs): `units`, `scripts`
(every step/work count included), `corpus` (20,000,000 results), `vmcorpus` (same bytecode digest `ecaab8a8...`, same
5,683,256 steps) and `fpdirty`. Only the informative `raw ` lines differ, as predicted: AArch64's default NaN is positive, x86's
negative (`raw vmcorpus` = `3c4c7a70...` on AArch64, `f335717e...` on x86-64). Build: a64 = clang 19 `--target=aarch64-linux-gnu`
static (image `p4pc-ci-a64-z1-20261113-clean`, qemu-aarch64 in it); android = NDK r27 clang, arm64-v8a, API 24, `c++_static`,
`-static` (image `p4pc-android-z1-20261113`), run by the host's `qemu-aarch64-static`. The android binary is not the game's APK and
ran on no device: the phone qualification of the profile stays with order 4's E1 (D9). That is why the capability rows list the four
desktop targets only; android joins after a device run.

qemu timings are emulation, useful only as a ratio: the meter costs about 10-20 % on the arithmetic loop there, nothing measurable on
allocation-heavy loops.

## 6. Limits and next steps

- Rules are stateless by sealing (frozen module, no global/closed-upvalue writes) plus "no Random in a rule"; host actions, events,
  `Mod.Saved`/`Mod.Memory` snapshots do not exist yet (B2b/B3) and must refuse themselves in rule mode the same way.
- The sealing freezes every table reachable from the module after load; mutable per-session state is meant to live in host stores
  (`Mod.Memory`, `Mod.Saved`) that B2b provides.
- `#t` on a table with holes returns Luau's border (deterministic for the same operation sequence, but surprising); `Random.Pick` and
  `Shuffle` refuse holes. A list built backwards (`t[3], t[2], t[1]`) may sit in the hash part and then can't be looped directly
  (deterministic refusal; `table.create`/in-order building avoids it).
- Per-tick and per-plan totals, worst-burst validation at plan time and the clock watchdog are B2b work on top of the per-call meters.
- The step meter costs a memory decrement per instruction; if B2b's burst numbers need it, a basic-block meter (charge at jumps and
  calls) is the next optimisation.

## 7. Containment audit (lane the interpreter security review, defensive review of our own sandbox)

Mods are untrusted input. The audit enumerated every global, library function, metamethod and VM path a script can reach
in this profile and asked of each: reachable? metered (steps and work units, including native work inside one
instruction or one library call)? deterministic on every target? Every issue found has a hostile case in the corpus
(`tools/p3/tests/p3script/21-sec-*.luau` ... `38-sec-*.luau`, pinned in `golden/scripts.txt`) that is refused or
stopped deterministically, and is fixed in `src/platform/mod/script/p3script.cpp` and the VM patch
(`third_party/luau_patches/0002`, every behavioural change under `#ifdef LUAU_P3_PROFILE`).

**Fixed (with the case that pins it):**

| # | Issue (before) | Severity | Fix | Case |
|---|---|---|---|---|
| 1 | a module table nested > 200 deep made the sealing pass raise a Lua error outside any protected call: `abort()` (game crash from a mod file) | crash | sealing is iterative over Lua tables (any depth), and every host phase (setup, `luau_load`, sealing, `lua_ref`, each call) runs under `lua_cpcall`: a Lua error there is a load/call failure, never an unprotected throw | 21 |
| 2 | a VM stack/frame allocation failure or the heap cap was a catchable `"not enough memory"`: `pcall` turned it into a branch, and whether it happened depended on pointer size (32- vs 64-bit builds diverge) | divergence | the cap is sticky like a budget stop (the next instruction re-raises; status `P3S_INFRA` even if the script returned); VM stack slots (1 unit) and call frames (4 units) are charged as work and stacks never shrink (the charge can't depend on GC timing); `p3s_mod_load` refuses limits whose cap is below `512 KiB + 16 x bytecode + 128 x (load_work + call_work)` so the work limit is always reached first; a call starts with a full collection when earlier garbage could bring the cap within its reach | 30, 36 |
| 3 | integer-only profile enforced by the checker only: `tonumber("1.5")`, `"1.5" + 0`, `math.sqrt(2)`, `math.pi`, `math.random()` returned decimals | contract | `global_State::p3intonly`: every arithmetic result (register, constant and slow paths, `for` bounds) must be a whole number within +-(2^53-1), text that reads as a decimal is not a number (`lua_tonumberx`, `tonumber`), `math.pi/huge` are absent, `math.sqrt`/`math.random()` refuse decimals, loaded constants are checked on the prototypes, host arguments are checked | 32 |
| 4 | text -> number scanned the whole text at every coercion (a 1 MB text of spaces: 2.9 s per callback at one instruction per `+`) and used `strlen` (embedded NUL differed from `tonumber`) | hang | `p3n_str2d` refuses text longer than 128 bytes in O(1); implicit and explicit conversion use the same length-aware parser | 25 |
| 5 | `utf8.len/offset/codepoint` were unmetered O(n) scans (6.1 s per callback) | hang | charged by length | 31 |
| 6 | long string order compares (`<`, `<=`, `table.sort` of texts) were O(n) per instruction | hang | the common length is work | 26 |
| 7 | pattern matching: a `[set]` is rescanned per character, `%b` scans to the end of the text per start position, a plain `find`/`split` is O(text x pattern) | slow (quadratic in the call budget) | each charged: set length per test, scanned length per `%b`, pattern length per candidate compare | 22, 23, 24 |
| 8 | `table.move`/`unpack` ranges >= 1e9 were charged 1 unit; `table.maxn/find/clear` and `Data.SortedPairs` scan the whole allocated table but were charged by the border | DoS | ranges charged (clamped, so a huge range stops at once); whole-table scans charged by allocated slots; SortedPairs sorts in Lua values (heap sort, each compare charged) | 27, 37 |
| 9 | `print` was unmetered and unbounded (200 MB of log from one callback) | DoS | work by text, one line <= 1000 bytes | 28 |
| 10 | `Random.Stream(name)` created unbounded host-side state outside the VM's memory cap, with a linear search per draw | leak | at most 64 streams per mod, creation charged | 29 |
| 11 | the stop text copied the whole `error()` argument (MBs) into the player message and log | DoS | the script's text is cut at 300 bytes | 33 |
| 12 | `0xFFFFFFFFFFFFFFFF` was parsed with `strtoull` and rounded to 2^64 (review §2.3) | contract | binary/hex literals are exact up to 2^53, else malformed | 34 |
| 13 | `--!optimize 2` / `--!native` / `@native` raised the host's O1 to O2 (builtin folding with the C library, inlining) | contract | the host's compile options are final | 35 |
| 14 | character classes and `upper/lower` used the C locale | determinism | ASCII byte rules (bytes 128-255 have no class or case) | 38 |
| 15 | array-index `int(indexd)` casts of NaN / out-of-range doubles (C++ UB; review §2.2); `^` handlers still called libm `pow`/`sqrt` (review §2.1); scalar `//`/`%` constant folding used libm `floor` | determinism | defined conversions; `^` raises; folding uses `p3n_floor` | (vmcorpus) |
| 16 | `p3s_check`/`p3s_bytecode_digest` ran without the FP guard; the digest was not of the loaded bytecode (review §2.5); `TestHash` strings were not length-framed (review §6.2) | proof | both guarded; `p3s_mod_bytecode_digest` = the bytecode actually loaded, compared in `vmcorpus` and `fpdirty`; strings framed by LE64 length | vmcorpus |
| 17 | budget stop named the outer `pcall` line (a sticky re-raise) instead of the line that ran out (review §5) | message | the first stop's location is kept | 04 |
| 18 | C++ objects (std::string/std::vector) were live across Lua errors (longjmp skips destructors; review §5) in `raise_located`, `p3_errfunc`, `print`, `string.format %s`, `SortedPairs`, sealing | portability/leak | char buffers and Lua values only on those paths | - |
| 19 | the harness accepted malformed directives as 0 (review §6.2); wine/xvfb lines landed in the transcripts (review §1: COMPARE FAIL (4)) | proof | strict directive parsing; `p3script_test -o FILE` writes each transcript itself, the runner's stdout goes to `runner.txt` | - |
| 20 | source size unbounded (parse + compile outside the meter) | DoS | at most 512 KiB per script (checker refusal) | - |

**Reachable surface and its status after the fixes** (steps = one per dispatched instruction; work = the unit schedule
of §3 plus the charges above):

| Path | Reachable | Metered | Deterministic | Notes |
|---|---|---|---|---|
| `os io debug coroutine require load loadstring dofile getfenv setfenv collectgarbage gcinfo newproxy _G _VERSION vector buffer integer pairs next` | no (checker + absent from the globals) | - | - | the script env's `__index` is the frozen globals table; `_G`, `getfenv` absent, so the env itself is unreachable |
| `assert error select type typeof rawequal rawlen rawget` | yes | steps | yes | O(1) |
| `rawset`, `setmetatable` on a frozen table | yes | steps | yes | `luaG_readonlyerror` (lapi checks `readonly`) |
| `setmetatable` with `__gc`/`__mode`/`__iter` | refused | - | yes | metatables freeze on attach |
| `getmetatable` | yes | steps | yes | string metatable is frozen (`luaL_sandbox`) |
| `pcall`/`xpcall`/`error` objects | yes | steps | yes | budget and memory stops are sticky (every further instruction re-raises; classification by the host flags, not by the error value); non-text uncaught errors are reported by type; text cut at 300 bytes |
| `ipairs`, generic `for` over a list | yes | steps | yes | a hash key in a direct loop is a runtime error (FORGLOOP) |
| `tostring`/`tonumber`/coercion | yes | work (allocations) | yes | host printer (Schubfach), bounded parser |
| `print` | yes | work (fixed) | yes | 1000-byte lines |
| `unpack`/`table.unpack`/`move` | yes | work by range (fixed) | yes | |
| `table.concat insert remove` | yes | work by border + output | yes | shifting is bounded by the border |
| `table.find maxn clear` | yes | work by allocated slots (fixed) | yes | |
| `table.sort` | yes | n log n + comparator steps + text compares (fixed) | yes | unstable, but one algorithm on every target (stability: B2b) |
| `table.create pack clone freeze isfrozen` | yes | work (allocation) | yes | `clone` of a frozen table is a writable per-call copy (no state survives the call) |
| `string.byte char len lower upper rep reverse sub split format` | yes | work by input + output | yes | `rep` with an empty text is O(1); `byte` results bounded by the C stack (8000) |
| `string.find match gmatch gsub` | yes | matcher steps + set/`%b`/plain charges (fixed) | yes | `pattern too complex` at depth 200 |
| `utf8.*` | yes | work by length (fixed) | yes | |
| `bit32.*` | yes | steps | yes | saturating conversions |
| `math.*` (profile versions) | yes | steps | yes | no libm |
| `Scale Percent` | yes | steps | yes | 128-bit integer arithmetic |
| `Random.*`, `math.random` | yes (not in rules) | 1 unit per draw | yes | SHA-256 per draw costs ~1 us for 1 unit (calibration: B2b) |
| `Data.SortedPairs` | yes | slots + compares (fixed) | yes | |
| metamethods `__index __newindex __call __eq __lt __le __len __concat __unm __add..__mod __tostring __metatable` | yes | steps (Lua) / C stack 200 | yes | chains limited to 100 (`MAXTAGLOOP`); `__namecall`/`__type` only act on userdata (none reachable); Luau has no `__close`; `__gc` refused |
| FASTCALL / GETIMPORT | compiled, never taken | - | yes | the env is never `safeenv` |
| `^` | refused (checker), VM handler raises (fixed) | - | yes | |
| deep recursion | yes | steps + stack/frame work (fixed) | yes | 20000 nested calls max (Luau) |
| string interning, table growth, closures | yes | work per request (not per allocation) | yes | GC timing never decides a count |
| GC | unobservable | (amortised in allocation work) | n/a | no weak tables, no finalizers, no addresses, no `collectgarbage` |
| compile | yes | source <= 512 KiB, parser recursion limit, upstream constant/register limits | yes | options pinned (O1, debug 1) |
| sealing | after load | - | yes | globals, closed upvalues, every reachable table (any depth) |

**Residual risks (for B2b):** the unit schedule is a policy, not a measured time bound (Random draws ~1 us/unit,
text work ~16 bytes/unit; a paced per-callback time budget/watchdog is B2b); GC marking work is amortised, not
metered; a closure that writes a captured local of an already-returned function *in the same call* is refused
(usability, deterministic); rules may still `print` (a side effect, not state); stable `table.sort`, list
invariants for sparse tables, rule-registration proof and stream journaling are review items listed for B2b; the
OOM-sticky path is not reachable from a script any more (the limits validation) and is therefore not covered by a
transcript, only by the code path; a work stop raised from a stack resize reports the step count of the call as the
whole limit (the deferred stop is taken at the next instruction).
