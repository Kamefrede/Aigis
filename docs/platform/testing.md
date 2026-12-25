# Testing and harnesses

[Platform index](../platform.md) · [Contributing](../../CONTRIBUTING.md)

## Headless execution

Build and run tests in the `p4pc-ci` container as described in
[BUILDING.md](../../BUILDING.md). `sh tools/ci_tests.sh build` runs the suite;
`ctest --test-dir build --output-on-failure` runs the configured tests directly.
Tests requiring game data or external reference captures may skip when those
inputs are absent. A missing input is not evidence that the corresponding game
behavior passed.

For unattended game runs use script input (`P4PC_INPUT=script`), isolated writable
saves and a bounded deadline. Use `P4PC_CONFIG=none` to avoid changing personal
settings. `P4PC_HIDDEN_WINDOW=1` requests a hidden Windows GL context;
`P4PC_OFFSCREEN=1` omits swaps and may change edge pixels. Do not submit game
data, captures, memory dumps or saves to the repository.

## Viewer and renderer smoke

The viewer loads and renders game models from a user-supplied disc image. The
`render_smoke` test requires a graphics context, `P4PC_ISO` and `P4PC_ELF`.
Renderer configuration and diagnostics are described in
[renderer documentation](../renderer_port.md).

## Captures and diagnostics

`P4PC_CAPTURE_FRAMES` selects presented frames, and `P4PC_CAPTURE_PNG` names
the output pattern. `P4PC_DUMP_TASKS_FRAMES` requests task-tree dumps.
`P4PC_DUMP_RAM` and `P4PC_DUMP_RAM_AT` capture guest memory for diagnosis;
`P4PC_DUMP_RAM_MAX_MB` bounds disk use. These outputs can contain game data and
should remain private. For profiling controls see [performance](performance.md).

## Title and battle drivers

`P4PC_AUTOPRESS_NEWGAME` and `P4PC_AUTOPRESS_LOAD` drive the title menu using
scripted input. `P4PC_TITLE_WATCH_OPENING=1` allows the opening movie to finish.
These controls are intended for bounded automated runs, not normal play.

`P4PC_TEST_ENCOUNTER=<number>` makes every Shadow of a Tartarus or Abyss floor that encounter, so the next fight is any battle of the
game: its enemies, arena, boss script and music all follow from the number. Only a run with `P4PC_INPUT_SCRIPT` reads it.
`tools/p3/routes/encounter.route` reaches such a floor and plays the fight. The Journey reads `ENCOUNT.TBL` and The Answer
`ENCOUNT_F.TBL`: the numbers of `GameIds/encountIds.h` hold for both up to 0x1ae, while 0x1af to 0x1b4 are empty rows in The Journey,
so those need a save of The Answer. A number whose row is empty crashes the game when the floor is made.

The Answer's bosses, by their rows of `ENCOUNT_F.TBL` (The Journey's rows of the same numbers are other or empty fights):

| Number | Foes | Arena | Started by the script of |
|---|---|---|---|
| 0x1af | Metis | f230_002 | not a field script |
| 0x1b1, 0x1b2, 0x1b3 | Akihiko and Ken, Junpei and Koromaru, Yukari and Mitsuru | f239_001 | not a field script |
| 0x1b4 | Erebus | f239_005 | not a field script |
| 0x1eb, 0x1ee, 0x1f1 | Immortal Gigas and three Visceral Maya; Harem Dancer and two Merciless Maya; Cowardly Maya, Crying Table and Wondrous Magus | f271_001 | f071 |
| 0x1ec, 0x1f0 | Brilliant Cyclops; Primitive Idol, Wrathful Book and Shouting Tiara | f272_001 | f072 |
| 0x1ed, 0x1f3, 0x1f6 | Death Castle and two El Dorado Beast; Spastic Turret and two Slaughter Drive; Kaiden, Tenjin and Onnen Musha | f273_001 | f073 |
| 0x1ef, 0x1f4 | Brave Wheel, Judgement Sword and Ice Raven; Conceited Maya | f274_001 | f074 |
| 0x1f2, 0x1f5 | Neo Minotaur; Rebellious Cyclops and two Acheron Seeker | f275_001 | f075 |

The Shadow can move out of a swing before it lands. The route then swings again, ten times at most (0x1eb and 0x1f2 took seven).

`P4PC_TEST_SKILLS=<first>-<last>` shows the game's skills, one a turn: each action of the hero becomes the next skill of the list, at the
targets of the skill's own row, with no cost and no check of his Persona. A comma list of numbers and ranges works too. Every other turn
ends at once. No skill fells, ails or buffs anyone, so none ends the fight or changes the next one. A range leaves out the unused rows and the skills
without an effect of their own (`kSkillsLeftOut` in `src/platform/p3_test_hooks.c`). A single number is always cast. The log has
`p3 test: skill 0x2c at flip 4210` as each skill starts. A skill that runs for 1500 flips is ended, with a `hung` line. Only a run
with `P4PC_INPUT_SCRIPT` reads the variable. `tools/p3/routes/spells.route` plays the fight, with `P4PC_TEST_ENCOUNTER=0x2ce` (three giants).

For mod testing, [`p4mod test`](https://github.com/Raikaru/Izanagi/blob/main/docs/modding/p4mod.md) provides boot, new-game and
battle scenarios. The [native battle simulator](battle_sim.md) describes the
worker and its limits; a simulator result alone does not establish PS2 parity.

## Fps per area

`tools/p3vita/perf-areas.py ORPHEUS_LOG` turns the `p4diag: perf` lines of a `P4PC_DIAG=1` run into one table: total flips, wall seconds
and fps, then flips, wall seconds, fps and game-thread busy ms per flip for every area, in the order the run reached them. Fps is flips over
wall seconds, so a long area weighs more than a short one. The table is printed and saved as `perf-areas.txt` beside the log. The Vita3K
harness and `scenario.sh` both run it at the end, so their numbers line up. Windows under 30 flips print no perf line and are not counted.

## Disk layout

Everything a run or build writes lives under `~/.cache/p3vita/`, on one disk the whole machine shares; running it full has crashed
the host before. Shared once, never copied:

- Vita3K: our fork's build from `tools/p3vita/build-vita3k.sh`, the default `VITA3K_APPRUN`. It lives outside this folder, in
  `~/.cache/vita-shared/vita3k/` (clone, Qt and build), shared with the other Vita projects on the machine.
- The toolchain prefixes: `ffmpeg/`, `pcsx2/`, `retail/`.
- The retail ISO: symlink it into a Vita3K root or a run folder, never copy it (4.6 GB).

A task (one issue) gets one folder, `~/.cache/p3vita/work/<issue>/`, for its build directories, Vita3K roots
(`P3VITA_VITA3K`) and runs. When the task ends, it copies what the issue needs as proof (the logs and screenshots it cites) to
`~/.cache/p3vita/evidence/<issue>/`, then deletes its work folder and its worktree. A build directory is cheap to recreate,
so nothing keeps one past its task.

Our fixes to Vita3K and Vita3K's dynarmic are patch series in `tools/p3vita/vita3k-patches/` (`vita3k/` on the upstream commit
`build-vita3k.sh` pins, `dynarmic/` on the `external/dynarmic` commit it pins), one patch per fix. `build-vita3k.sh` fetches the upstream
commit and applies them. A fix changes as a patch: make it in a clone of that commit, `git format-patch` it into the series.

## Vita3K harness

`tools/p3vita/vita3k-headless.sh` drives Vita3K on Xvfb; its header lists the commands and settings. Vita3K renders on the host GPU
through Mesa's D3D12 driver (`GALLIUM_DRIVER=d3d12`), still on Xvfb with no window on the desktop. The harness names the driver
because Mesa otherwise picks one by itself. The harness logs the GPU from the Vita3K log (`GPU = ...`) when the session ends. It then
copies that session's `orpheus.log` beside `vita3k.log` in the Vita3K root and prints its fps per area.

The harness needs the system Mesa at 26.2.6 or newer. Older Mesa deadlocks Vita3K's render thread on a mutex inside the
d3d12 driver (#64): `d3d12_bo_new()` reclaims retired buffers while the slab manager holds its mutex, and freeing a retired slab
takes the same mutex again. Mesa 26.2.6 fixed it. On an RTX 3060 the full smoke route runs about six times faster than on llvmpipe,
Mesa's CPU rasteriser, with the same exit flip, audio hash and checkpoints.

Vita3K's OpenGL backend mirrored a scissor (the GXM region clip) inside a render target drawn with a positive viewport y scale: it
clipped rows `[H - max - 1, H - min - 1]` instead of `[min, max]`. The Vulkan backend and the GL viewport both use the region's own rows.
A patch of the series fixes it. The region clip names surface rows, so the hardware needs no change.

### Checkpoint reference set

The reference set is one host-GPU run of the smoke route, `tools/p3/routes/newgame-4-18-exit.route`, flattened with
`tools/p3/routes/flatten.py`. It lives in `~/.cache/p3vita/evidence/71/reference/`: `shot_<flip>.png` for each checkpoint, `audio.txt`,
`env.txt` (the game's settings of the run), `run.sh` (the script that made it), `orpheus.log.gz` and `perf-areas.txt`. The run sets `P4PC_TURBO=1`, `P4PC_TRAP_CONTINUE=1`,
`P4PC_INPUT_STATE_LOG=1`, `P4PC_DIAG=1`, `P4PC_AUDIO_HASH`, `P4PC_CAPTURE_PNG=.../shot_%d.png` and
`P4PC_CAPTURE_FRAMES=400,2400,11900,16554,21323,21429,27000,37731,45994,47150,53528`.

To check a change, run the route the same way and compare its captures against the set:

    tools/p3vita/shots-cmp.py ~/.cache/p3vita/evidence/71/reference RUN_DIR

It prints the differing pixels and the largest channel difference per checkpoint, and compares the audio hash. When a change moves the
picture on purpose, a new run replaces the set.

The Linux build renders on llvmpipe, as its 32-bit Mesa has no d3d12 driver. Against the reference set, its captures differ by
rounding: most pixels by at most 8 levels, at most 180 per capture by more, on edges. Flip 45994 is the exception: the set's Vita run lost the
bodies of the two Cowardly Maya over their pools, which the Vita's shadow draws no longer do since they stopped copying the target (#63). `~/.cache/p3vita/evidence/71/linux-compare/` holds that run and its table.

## Scenarios

`tools/p3vita/scenario.sh NAME [--vita] [--record]` loads a game save, reaches one scene and measures it. The run goes under
`P4PC_TURBO=2`, which draws nothing, to the route's `measure` step. From there every frame is drawn, unpaced, until the route's `exit 0`.
The scene comes after a few seconds of game time. The summary, at most 40 lines, gives pass or fail, the fps per area and the costs after
`measure` (`perf-areas.py`, the slow and hitch counts of the `p4diag: perf` lines), the shots against the scenario's reference
(`shots-cmp.py`) and the run's folder. PASS needs the route's `exit 0`, no `TRAP` line and a clean exit. The game is killed after 10 minutes.
`--record` makes the run's shots the reference. `--vita` runs the VPK in the headless Vita3K on the host GPU, with the save copied into its root; the Vita build makes no VPK until it has its GPU driver ([BUILDING.md](../../BUILDING.md)). `P3VITA_SCENARIO_ENV` adds
`NAME=VALUE` lines, space separated, to a `--vita` run's `env.txt`, such as `P3VITA_DIAG=heartbeat,memory` ([diagnostics](diagnostics.md#ps-vita-development-diagnostics));
the run's `heartbeat.log` is copied beside its `orpheus.log`.

| Scenario | Save | Scene |
|---|---|---|
| `title` | none | the title menu and The Journey list |
| `dorm` | `dorm-4-18-evening` | the 1F Lounge, 4/18 Evening, the hero walking |
| `tartarus` | `tartarus-entrance-4-20` | the tutorial floor, Thebel 2F |
| `battle` | `tartarus-entrance-4-20` | the tutorial floor's first fight, start to end |
| `party` | `tartarus-entrance-4-20` | PARTY CONTROL (`P4PC_PARTY_CONTROL=1`): Yukari and Junpei commanded in the tutorial fight |
| `sheet` | `dorm-4-7-evening` | the 1F Lounge, 4/7 Evening, and the sign-in sheet's menu (the smoke route's flip 21429 checkpoint, #63) |
| `rooftop` | `dorm-4-7-evening` | the first fight, two Cowardly Maya on the roof in the 4/9 Dark Hour, start to end; its `maya` shot is the smoke route's flip 45994 checkpoint (#63) |
| `town` | `dorm-4-21-evening` | Paulownia Mall, 4/21 Evening, the hero walking |
| `boss` | `tartarus-entrance-4-30` | the Thebel 5F guardian of 4/30, the fight's first 900 flips after the first wheel |
| `movie` | none | the opening movie under the tick clock (`P4PC_MOVIE_CLOCK=tick`): shots `ten` and `thirty` 300 and 900 flips in, then Start skips it |
| `date94` | `entrance-1-31` | an Adamah fight, 1/31 Dark Hour: the hero's wheel and a Morning Star cast (`wheel`, `cast45`, `cast75`: the DATE shadows, the crystals and the cast's swirl, #94) |

`tools/p3vita/make-saves.sh [NAME...]` makes the saves from New Game by the repo's routes, each from the one before it (`--list` shows the
chain): `dorm-4-7-evening` (the first sign-in sheet, from New Game in about 30 s), `dorm-4-18-evening`, `tartarus-entrance-4-20` (before the tutorial floor), `tartarus-entrance-4-20-return` (after it:
`save-entrance-4-20-return.route` plays its two scripted fights and the escape point), then the upstream routes `save-lounge-4-21.route`,
`save-lounge-4-25.route` and `save-entrance-4-30.route`. The whole chain takes about a minute and a half. They live in
`~/.cache/p3vita/saves/<name>/mc0/` (`P3VITA_SAVES`). Rebuild them after a change to the game's logic. Never commit them. The reference shots
live in `~/.cache/p3vita/scenario-ref/<name>/<linux|vita>/` and the runs in `~/.cache/p3vita/work/scenarios/`.
A run's folder is `<name>-<linux|vita>-<date>-<time>-<pid>`, so two runs of one scenario never share a folder. Each run starts its own Xvfb
display: `P3VITA_DISPLAY` picks it, for Linux runs (default `:93`) and `--vita` runs (default `:97`) alike. Runs that overlap, such as two
agents' runs, each need their own display, for example `P3VITA_DISPLAY=:94 tools/p3vita/scenario.sh dorm`. `make-saves.sh` honours it too.

## PS Vita hardware runs

`tools/p3vita/run-vita-hw.sh OUT ROUTE [ENV_LINE...]` runs the port once on a real Vita through vita-agent-use; its header lists the inputs
and the evidence it collects. A crash is a result, not a failure: the dump path is in `run.json`. A run never uses `screen capture` (#43),
and it ends by its route, a crash or vita-agent's own timeout.

`tools/p3vita/hw-suite/finish-session.sh OUT` is the whole session in one command: the replay bench, every scene's route, the opening movie, the
load and audio runs, a player's first start (the shader cache emptied) and the next one, 40 minutes of play in real time, then `OUT/report.md` with
one answer per question and what is left for a person's hands (`hw-suite/by-hand.md`). Its header has the minutes of each part. Each run may take
270 s, but for the long play and the routes its `limit` names (rooftop 900 s: no save lies between 4/7 evening and its fight on 4/9).
`P3VITA_HW_LONG=0` leaves out the long play. The scenes `nyx`, `spells`, `takaya` and `answer` carry their own test hooks (`scenario.sh`'s fourth field,
`prototype-session.sh`'s `hooks`).
Some captures also run the bench's queued variants (`bench queued-NAME:`, asked for by a word in bench.txt): every program in floats, each
shadow map in a scene of its own, the steam by its other routes, and a program change at every draw. Section 11 of the report turns them into
what an instruction, a small scene, a haze route and a program change cost. Each is the wall time between two variants, both issued behind
a long scene: the bench's `gpu` starts when the CPU has issued the frame, and misses the scenes the GPU has drawn by then.

`tools/p3vita/hw-suite/fake-agent/vita-agent` stands in for the console: `FAKE_VITA_ROOT=$(mktemp -d)
VITA_AGENT_USE=tools/p3vita/hw-suite/fake-agent tools/p3vita/run-vita-hw.sh OUT ROUTE` runs with generated logs, to test hardware code
without a Vita.
