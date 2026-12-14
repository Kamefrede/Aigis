# The launch planner's corpus

Inputs of `src/platform/mod/modplan.c` (`mp_parse_input`), run by `tools/p3/tests/modplan_test.c` (`tools/p3/tests/modgate.sh`). Every
file is one case; its `expect` line says what the planner must answer. Each case is also planned again with its sources and files
reversed and in 24 shuffled orders: the plan hash, the content hash, the result and the refusal text must not change.

`p3pc --orpheus-mods plan --explain --input FILE` (or `modplan_test --explain FILE`) prints the plan of one input.

## Format

One record per line, fields separated by spaces; `#` starts a comment line.

| Line | Meaning |
|---|---|
| `orpheus-plan-input 1` | first line |
| `disc ID SHA256` | the disc profile (`SLUS-21621`, the executable's sha256 or `-`) |
| `setting KEY VALUE [cosmetic]` | a frozen setting; `cosmetic` ones stay out of the content hash |
| `limit legacy=N textures=N rules=N fixtures=N` | what the build can arm (default 1 each; 0 = no limit); `fixtures=1`: a proof run, which admits a test fixture provider (default 0: a player run refuses it) |
| `lock SHA256` | the plan this selection was locked to (a different plan is refused `LOCK`) |
| `provider ID DECISIONS [EVENTS [fixture]]` | a synthetic provider for the catalogue (tests only: the real ones are linked); EVENTS: what a package of it may observe (`-`: nothing) |
| `decision NAME PRODUCTS` / `product NAME KEYS` | catalogue rows: which products a decision owns, which keys a product is |
| `source KIND ID VERSION [field=value ...]` | KIND `legacy` / `files` / `textures` / `rules`; fields `rank`, `label`, `requires`, `incompatible`, `after`, `before` (comma lists of ids), `provider`, `owns`, `observes`, `package` |
| `file KEY SIZE SHA256` / `file KEY @TEXT` | a file of the last source (`@TEXT`: the size and sha256 of TEXT) |
| `limit ... data=1` | plan data packages (CLI and tests; default 0 = every game start until the publisher, lane A3: a data source is refused `UNAVAILABLE`) |
| `scenario NAME` / `schema SHA256` | the scenario (`journey`, the only one with a schema) / the data schema the patches were checked against (another one: `DATA_STALE`) |
| `pristine ROW FIELD=VALUE...` | pristine values of a row as the media has them (the gate reads them at prepare; in the corpus they are test inputs, not retail data) |
| `source data ID VERSION [...]` | a data package; then `patch SERIAL ROW FIELD OP VALUE [at=FILE:LINE] [expect=V] [exclusive]` lines, OP `set add scale atLeast atMost` (scale VALUE `N/D`) |
| `choice ROW FIELD DIGEST OWNER` | a recorded D4 pick: for exactly the conflict set DIGEST (printed by `--explain`), OWNER's value wins |
| `expect ok [MODE]` / `expect CODE WORD...` | the answer; every WORD must appear in the refusal (the packages it names) |

Codes: `INPUT DUPLICATE_ID ALIAS MISSING INCOMPATIBLE CYCLE LEGACY TEXTURES RULES PROVIDER CONFLICT_DECISION CONFLICT_PRODUCT LIMIT LOCK`
(the gate adds `DRIFT SOURCE BOOT`), and for data packages `CONFLICT_FIELD DATA_KEY DATA_VALUE DATA_SEMANTIC DATA_STALE UNAVAILABLE`.

**Golden plans.** A case `NAME.plan` with a `NAME.golden` next to it must also produce that canonical plan byte for byte (every `data-*`
case has one: golden inputs -> golden plans, versioned by the plan's `data 1` record and the schema hash inside). The golden of a refused
case is the plan text the refusal was computed on. `MODPLAN_BLESS=1` writes missing goldens of `data-*` cases, `MODPLAN_BLESS=2` rewrites
differing ones: review the diff before committing (a changed golden is a changed plan for every player with that selection). The data
cases are described in [docs/p3/MODAPI-DATA.md](../../../../docs/p3/MODAPI-DATA.md).
