# A 60 Hz update mode for the field (EXPERIMENTAL): `P4PC_FRAMERATE=60`

fps2, Orpheus branch `feat/fps`, 2026-12-09. Owner rules (12/9): a higher rate is wanted only if it works; **no rate increase that does not lower latency**; the default stays 30 and
byte-identical (every matrix set identical to a control); anything higher is labelled EXPERIMENTAL.

**What it is.** The game's own loop runs at 30 updates a second because Persona 3 counts everything in updates (`kwlnUpdate` = one flip = 1/30 s). With `P4PC_FRAMERATE=60` the update loop
runs at 60 Hz **while the hero is free in the field** and every task the mode knows runs on both updates of a 1/30 s pair; the game's own 30 Hz tick (events, timers, random draws, input
edges, the sound server) happens once per pair. Anywhere else (a menu, an event, a battle, a task the mode does not know) the game is the plain 30 Hz game, exactly as without the option.
Nothing is interpolated: the second update of a pair is a real update of the converted tasks, with the live pad.

## 1. Why: the latency of the 30 Hz game, measured

The 30 Hz game samples the pad once per update (33.3 ms), and the hero's walking has one more update of lag in it (below). Measured with `P4PC_LATENCY_TRACE` (docs/platform/latency.md) on the
the maintainer's PC (a recent NVIDIA laptop GPU, Windows x64, hidden window, DWM's real blank, 240 Hz panel, render thread, `fps-walk.route`, 1,700 steady frames):

| stage (ms, mean / p50 / p95) | 30 Hz |
|---|---|
| pad read to the frame's handoff (the game thread's work) | 1.8 / 1.1 / 4.1 |
| handoff to swap call (render thread) | 0.3 / 0.3 / 0.5 |
| swap call to return | 1.7 / 1.0 / 6.4 |
| swap return to the blank | 2.4 / 2.4 / 4.2 |
| **pad read to the blank** | **6.2 / 5.4 / 13.0** |
| input to the next pad read (half an update, not seen by the trace) | 16.7 mean, 33.3 max |

Where the time goes for a stick pushed at a random moment: **E 16.7** (the wait for the next pad read) **+ 33.3** (the hero's velocity is set in update u, the collision controller task
(priority 10) runs before the pad task (priority 11) and applies it in update u + 1: measured below) **+ 6.2** (the pipeline) = about **56 ms mean** to the picture that shows the hero moving.
The pipeline is already short; the two large terms are the 30 Hz update period. On the <picture-host>'s Wayland the swap returns early (the compositor queues; 95% of swaps under 1 ms): there the
blank is only inferred and no photon latency can be read.

**The mode** removes the two large terms in two steps. (1) The pad is read live every 16.7 ms (E: 16.7 to 8.3 mean). (2) The hero's step, which the 30 Hz game applies one update after it is decided (the collision controller task
runs before the pad task), is **applied in the update that decides it**: the pad task calls the controller's own update function right after `CtlMoveForward` (`k_vpad.c`; the controller's own slot of the next update finds nothing dirty and does nothing).
The 33.3 ms of lag at 30 would still be 16.7 ms at 60 without it; with it there is none. (`P4PC_DT_NOLAG=0` keeps the 30 Hz order: the lag update.) Measured, scripted `hold up` from standing (`fps-walk.route`, hold decided at tick 868, the
mean difference between consecutive presented frames, pixels 0-255; presented frame 926 is the tick update and 927 the sub-tick update of that pair):

| | frames around the press |
|---|---|
| 30 Hz | 965: 0.124 .. 968: 0.157, **969: 0.276** (`hold right`, tick 968; the update after the pad read) |
| 60 Hz mode, lag update (`P4PC_DT_NOLAG=0`) | 924: 0.002, 925: 0.006, 926: 0.001, 927: 0.000, **928: 5.696** (the update after the one that reads the pad) |
| 60 Hz mode (default) | 924: 0.002, 925: 0.006, 926: 0.001, **927: 0.232**, 928: 5.703 (the update that reads the pad: the hero's first step; the camera follows in the next) |

(a sharp turn, `hold right` while walking up, shows its first change in the update that reads the pad in both, 1127 in `fps-walk.route`: the turn on the spot is the rotate task, now converted.) The first changed picture is **the update that reads the pad**
at 60 with no lag update, **33.3 ms after the press at 30** (one update later than the read). With E and the pipeline (7.2 ms mean with two presents a tick: `pad->blank` 7.2 / 5.5 / 18.2 over all frames of the 60 run, 5.5 / 5.5 / 10.0 over the
frames of the mode: no added delay):

| | E | response lag | pipeline | mean pad-to-picture |
|---|---|---|---|---|
| 30 Hz | 16.7 | 33.3 | 6.2 | **about 56 ms** |
| 60 Hz mode, lag update (`P4PC_DT_NOLAG=0`) | 8.3 | 16.7 | 7 | about 32 ms |
| **60 Hz mode (default)** | 8.3 | 0 | 7 | **about 15 ms** |

This is an estimate from measured parts (E is half the update period by construction, the response is the frames above, the pipeline is the trace), not a photon measurement: there is no photon clock on any host. What the zero lag changes in
the game: the hero's position is one update (half a tick) ahead of where the 30 Hz game has it when the field event task (hit boxes, prompts) and the model draw read it, as the first walk's half-tick lead; the camera's chase (a task that runs
before the pad task) follows one update later (inside its dead zone: no visible difference).

## 2. Design

### 2.1 Updates: tick and sub-tick (the structure is Izanagi's delta time for Persona 4, `docs/platform/delta_time.md` of Izanagi; the code here is new)

* `kwlnUpdate` begins with `p4dt_begin_update()` (`src/platform/dt.c`). At 30 (the default) it changes nothing: `p4_dt = 1.0f`, `p4_dt_ticks = 1`, `p4_dt_active = 0`.
* In the mode the updates alternate **tick, sub-tick, tick, ...** (not measured from a clock: each update is paced by one VBLANK, the flip's wait, 1/60 s of the scheduler's clock in every run, so
  the virtual clock and real time see the same sequence). The mode turns on or off only at a tick update, and only while the **roster allows**: the field root is alive, the hero is free
  (`field event` work: type 1, no input lock, no object script, no battle; `player pad proc` work: state 1, not in a controlled mode) and **every task alive is known** (`P4PC_DT_LOG=1` names the first task of each name that keeps it off).
* A **tick update** is the game's update: the disc and sound services, `H_Pad_Update`, every task in the task list, the flip. A **sub-tick update** runs the roster's tasks only (`kwlnTaskUpdate`: a
  task not on the roster returns at once), none of the services, no `H_Pad_Update`, no staged-task start delays, no destroy delays, no frame counters (`gFrameCount` counts ticks), no
  `RpRandom` of the show-raster task, and the flip (`func_004d9460`: present and wait, none of the harness hooks).
* **The rule for converted state** (Izanagi's): continuous quantities are written `x = x + v * p4_dt` (two statements, bit-exact at `p4_dt == 1.0f`), discrete ones (counters, waits, random draws,
  triggers, one-shot work) run only when `p4_dt_ticks != 0`.
* **`p4_dt` is per task.** `kwlnTaskUpdate` hands each task `0.5` if it is on the roster as converted (CONT) and `1.0` otherwise (tick-only tasks), so an unconverted task, and the shared helpers
  it calls (`K_FldFrame_CtlMoveForward`: an NPC's mover is tick-only and moves by its whole step), behave exactly as at 30 Hz. A converted task runs on both updates with 0.5 and
  advances a tick by 1.0 over the pair.
* **The pad.** `kwlnTaskUpdate` copies the cooked pad (`gWorkPads`, made by `H_Pad_Update` at the tick) into `gPads` for each task. In a sub-tick update `p4dt_pad_overlay` puts the **live**
  sticks and held buttons of port 0 (one `scePadRead` per update) over that copy and clears the edges (a press is seen once, by the tick). `gWorkPads` is not touched, so the next tick's edge
  detection is the 30 Hz game's.
* **Pacing and the sound server.** `kt_flips` (`p4pc_flip_count`) counts **ticks**: the flip counter of every harness, route, capture and state line means game ticks at any rate, and the input
  script's clock (`p4dt_input_clock`) names the tick in a sub-tick update, so a script's decisions are made once, at the tick, from the game's state at 30. A sub-tick flip is `present + wait for the next
  VBLANK`. `ADXM_WaitVsync` (the end-of-update handshake that makes an update span two vsyncs) returns at once while the mode is on: each update is paced by its flip and the CRI server's passes go on
  without waking the game thread; a plain update after the mode takes the handshake as before.
* The hooks in the decomp are `config/mirror_fixes.txt` rows tagged `[60 Hz mode]` (the units are matching decompilation; nothing in `decomp/` changes): `kwlnUpdate`, `kwlnTaskMain`,
  `kwlnTaskUpdate`, the show-raster task, `mdlManager.c` (animation), `k_vpad.c` (the hero's pad task), `k_fldFrame.c` (the collision controller).

### 2.2 What is converted (the field's free roam) and what stays on the tick

| System | Where | Conversion |
|---|---|---|
| the hero's walk / run | `K_VPad_UpdateTask` ("player pad proc"), `K_FldFrame_CtlMoveForward` / `CtlMoveInDir` | the velocity of a step is `speed * p4_dt`; the odometer (`requestedDistTotal`) and the footsteps' sounds (`K_Footstep_Update`) count the whole tick's on the tick update; the heading follows the live stick each update |
| the camera | "field camera controler" (`FldCamera_UpdateFieldCameraControlerTask`), "field camera rotation" | the chase is stateless (it moves exactly the excess beyond its dead zone): no conversion, runs every update; the L1/R1 / right-stick turn is `step * p4_dt`; the rotation to the hero's heading (`K_FldCamera_UpdateFieldCameraRotationTask`, a sine ease over `duration` ticks) keeps its frame in half-ticks: the same angles at the ticks, a step every update |
| NPCs, enemies, followers: walking and turning | "collis mover" (`K_FldFrame_UpdateCollisMoverTask`: one per character/NPC resource, the state machine that walks a queue of points; the thinkers (`ene think proc`, `supporter proc`, `npc think proc`, the scene scripts) queue the points on the tick) | on the roster: a step is `duration * p4_dt` (`CtlMoveForward`), the turn before a walk (`angleStep`) and a turn in place are `angleStep * p4_dt` per update, the walk's step count and the look-around wait are counted in **half-ticks** (`frameCount = 2n + 1`, `frame` in halves: at 30 the same number of updates and the same bits), the idle delay counts ticks; the animation speed is the unchanged `mdlAnimSetSpeed` (the animation step is `p4_dt`) |
| model animation | `mdlManager.c` `mdlAnimSlotUpdate` (called from the draw: **drawing a model advances it**) | the skeleton's step is `gFrameDuration * speed * p4_dt`, the cross-fade `+ 1/frames * p4_dt`, the restart of a looping clip when it wraps (`mdlAnimSlotLoopCallback`) `gFrameDuration * speed * p4_dt` into the clip (it was a whole tick: one skipped pose per stride, below), the look-at ease of a head (`blendRotFactor` of the rest per update) `1 - sqrt(1 - f)` in a 60 Hz update; the material/track clock, the motion data's effects and the cue state (`mdlUpdate`) step on the tick update only |
| the 3D draw | the 3D brackets, the scene draw tasks (`draw opac field` .. `draw trans NPC(sort)`), the shadow passes, the root's 2D/3D-on-2D/etc draw brackets and `<<< show raster >>>` | on the roster (CONT): they draw every update; they advance only what the rows above convert |
| the HUD | `h_area_panel_draw_proc`, `CalenderDraw`, `H_DayPartsDraw/Pos`, `field icon draw`, `draw command`, `field filter`, `SceneManager Draw`, a Tartarus floor's party panel and map tasks | on the roster (CONT) **with the assumption that they hold no per-update counter in a steady free roam: AUDIT PENDING** (below) |
| the model-effect render tasks | `effect_back`, `effect_attach`, `effect_3d`, `effect_front`, `effect_custom`, `effect_2d`, `effect_bustup`, `effect_fade` | on the roster: **they must run every update**: the model draws queue their effects into per-layer pools and these tasks drain them (a Tartarus floor hung at its first sub-tick update without them: the pools piled up) |
| everything else alive in a field | `field root`, `field event` (hit boxes, prompts, talk), the script tasks (`*_init`, `*_upstair`, every event script: known by `scrScriptProcess`), `SceneManager Task`, the thinkers (`ene think proc`, `supporter proc`, `npc think proc`: decisions on the tick), fades, loaders, the message manager (idle), `effect_program`, `epl(kosaka)` (the effect player: its stream is stepped on the tick and drawn every update) | tick-only (OK): they run on the tick update with `p4_dt = 1.0` as at 30; **hit boxes, prompts, the enemies' decisions and the particle effects are therefore 30 Hz** |

### 2.3 The per-update quantities of the decomp (the systematic list)

`tools/p3/dt_scan.py` (a census, not a proof; output in `<evidence>/dt-scan.txt`/`.tsv`) lists the lines of the decomp that count in updates. In the 64 files of the
field, the engine, the model manager, the scene, the events and the HUD: **212 frame-counter increments** (`timer++`, `frame--`, `elapsed += 1`), **3 float step accumulations**, **30
uses of the frame clock** (`gFrameDuration`, `gFrameCount`, `1.0f / 30.0f`), **364 random draws** (311 of them in the model effect system), **46 speed / step constants** (`gFld*`), **192
task creations**. Per kind:

* `gFrameDuration` (`1/30`, `mdlManager.c`): the animation step; converted at its four advance sites; the duration/frame conversions (`duration / gFrameDuration`) keep 1/30.
* `gFrameCount` / `gFrameCount2`: ticks (`kwlnUpdate`); `y_timeLimit.c`'s time-limit clock and `K_Support`'s 900-frame periodic task use it.
* task counters (`task->timer`, `runningDelay`, `destroyDelay`): ticks.
* `RpRandom`: the show-raster task's per-update draw is on the tick; the rest are in tick-only tasks (effects, enemies, the calendar).
* the field pad constants `gFldPadCameraTurnStep` (converted), `gFldPadRunSpeedScale` / `gFldPadDefaultMoveSpeed` (the speed is a distance per tick: converted at the one use, `CtlMoveForward`).

## 3. Proof (what has been run)

All runs: the lx binary of the branch on the run hosts (`rrun.sh`, `P4PC_TURBO=2`: the virtual clock, no draws, unless a picture is named) or the win64 exe on the maintainer's PC (`lrun.sh`, hidden window). Evidence:
`<evidence>/60hz/` (state logs, latency CSVs, frames, the RAM diff).

**Default unchanged: the full matrix, all sets, three targets.** `tools/p3/matrix.sh --set all --targets lx,w32,w64` on `673e45c` (the code of this branch; the later commits are documents) against the control `origin/main` `a72f4e5` (evidence: `<evidence>/matrix30head/`,
3,623 s): **MATRIX PASS: 95 routes x lx, w32, w64 (283 runs of the commit): every route ends as expected, 0 TRAP lines, cross-target identical (largest flip difference 0, state lines and audio equal), and vs the control: identical**
(every flip, state line and audio hash; the pictures set's 7 shots too). That is the story, facility, daily, field and ui sets and the smoke routes (`ng` 74 steps, 53,529 flips; `visit` 28 steps, 5,410 flips). `tools/p3/prepush.sh` (smoke set, Linux + win32 + win64) passes on the pushed commit
(below). At 30 the new code is `p4_dt = 1.0f`, `p4_dt_ticks = 1`, `p4_dt_active = 0` and every converted expression is `x * 1.0f`, `x += 2` against `>= n * 2` (the half-tick counters), or `if (1)`.

**The same route reaches the same game state at 60 as at 30, at the same wall-clock speed.**

* `fps-walk2.route` (1F Lounge, 15 continuous holds, no prompts; `P4PC_DT_HERO=1` logs the hero's position at every tick): both runs exit at **flip 1,718**; the mode was on from tick 810 to the end (908 ticks).
  Over 1,719 ticks the hero's position (x, z) in the **default 60 Hz mode** differs from the 30 Hz run by a median of **0.0** and a mean of **7.3** units (one tick of walking is 13-18), 646 ticks by more than 5 units and 138 by more than 20 (the hero is
  one update ahead: its step is applied in the update that decides it; the differences are at the starts of the holds and at wall contacts); a maximum of 483 at tick 821, where the hero first appears after the load. **With `P4PC_DT_NOLAG=0` (the 30 Hz order:
  the lag update) the mean is 3.8 units and one tick differs by more than 20.** **Final position: (255.68, 0, -1644.12) at 30; (255.86, 0, -1644.30) at 60, with and without the lag update**: 0.26 units after 1,650 walked.
* `fps-walk.route` (walk + COMMAND menu): 42 state lines each, 34 of 36 flips in common identical, the 2 others differ in the hero's position only (11 and 20 units, at a stick change), the same final tick (1,958).
* Wall-clock speed, real time (`rrun.sh`, no `P4PC_TURBO`, `p4pc dt:` stats lines): **29.9 ticks/s with 56.5 updates/s** over a window of 600 ticks of which 533 were in the mode (60.0 updates/s in the mode, 30 outside); on the maintainer's PC
  29.5 / 30.1 ticks/s (RTX, DWM). The `p4diag` flip rate stays 30 (flips are ticks).
* The RAM image of the standing hero at tick 860 of `fps-walk.route`, 30 against 60 (`tools/ram_diff.py`, 8,126,464 words): **9,122 words differ, 3,973 of them within 4 ulp; the integer counters among them: one symbol, `sCalendarMoonBlinkCount`
  (0x20 against 0x28)**: the calendar widget's moon blinks by counting its draws, a counter stepped inside a draw function: found by this diff, fixed (`datCalendar.c`, counts ticks). This diff is the audit for a CONT task's hidden counter:
  run it for every scene the roster is extended to (the rest of the differing words are floats of the camera and hero timing and 16 heap words that are not in any named symbol).
* Audio of `fps-walk.route`: the same length (13,555,940 bytes = the same game time); **identical for the first 34.7 s, then different while the hero walks** (118 windows of 0.1 s, diff RMS 844 against a signal RMS of 3,963: the footsteps' sounds
  are decided on ticks from the animation's frame windows (`K_Footstep_Update`) and the animation phase at a tick differs by up to half a frame when the hero starts or stops half a tick earlier: footsteps shifted by about a tick).
* **Across targets at 60:** `fps-walk2.route` at 60 on Linux i386, win32 and win64 (Wine): the hero's position at each of the 1,719 ticks is **bit-identical on the three** (`P4PC_DT_HERO=1`), and the route ends at flip 1,718 on all.
* **NPC/enemy movers** (`collis mover`): a Shadow of a Tartarus floor (`tartarus-blocks.route`, `P4PC_INPUT_STATE_LOG=3` `[enemies]` lines) walks the same path at the same speed at 60 as at 30 (positions 30 ticks apart: (3174,4774) -> (3140,4740) at 30,
  (3168,4768) -> (3140,4740) at 60, the same end point; no double speed).
* Pictures (<picture-host>, 10 consecutive presented frames of the walk, `p60_sheet.png`): every frame complete (scene, hero, HUD, area label); mean frame-to-frame difference uniform, 0.09 (at 30 the same scene changes by 0.19 per frame).

**Latency** (section 1): the first changed picture in the update that reads the pad (16.7 ms after the press at most, 8.3 on average) against one update later at 30 (33.3 ms); `pad->blank` unchanged by the mode (7.2 / 5.5 / 18.2 ms with two presents a tick against 6.2 / 5.4 / 13.0).

**Frame pacing on a real GPU** (the maintainer's PC, a recent NVIDIA laptop GPU, 240 Hz panel, DWM blanks, 1,301 blank-to-blank intervals in the mode): mean 16.57 ms, p50 16.67, p95 20.97, p99 24.9, max 25.0 (no long frame); the spread is the
240 Hz quantisation of 60 Hz presents (intervals of 12.5 / 16.7 / 20.8 / 25 ms). <picture-host> with the carry pacing and the render thread: 29.2-30.0 ticks/s with some 100 ms frames when two runs shared the laptop (not isolated).

**The switches between 60 and 30 (field to menu and back): pacing and audio** (the maintainer's PC, win64, hidden window, DWM, 240 Hz; `fps-toggle.route`: walk in the lounge, open the COMMAND menu, page it, close it, five
times: **27 switches in 88 s**, the mode dropping for single ticks at several of them; `P4PC_LATENCY_TRACE` blank times, `trans.py`/`hitch.py` in the evidence directory; the same route at 30 as the control):

| | 60 Hz mode | 30 Hz (same route) |
|---|---|---|
| carry pacing (the player default): blank-to-blank intervals after the load | mean 23.4 ms, **9 of 2,536 over 50 ms (0.35%)**, max 62.5 | 22 of 1,872 over 50 ms (1.18%), max 60.3 |
| carry: inside the mode (1,514 intervals) | 16.81 mean / 16.67 p50 / 22.8 p95 / 33.2 p99 (one 60 Hz frame missed: 1.9% of the intervals, the 240 Hz quantisation and the DWM), max 45.9 | |
| carry: the 8 intervals on each side of each of the 27 switches (216 on the 60 Hz side) | **17 of the 216 60 Hz-side intervals are over 29 ms (7.9%, against 1.9% inside the mode): a switch costs about 0.6 repeated 60 Hz frames** (a one-tick drop of the mode is itself a 33.3 ms interval; the first update after a camp opens is 41-46 ms); worst 45.9 ms; the 30 Hz side: **0 of 216 over 45 ms**, worst 43.8 (the 30 run's camp opens: 41-60 ms) | |
| audio (`p4diag: audio`, SDL dummy device with the mixer's real-time callbacks, and the mixer's WAV dump) | late 0, slow 0, lock-waits 0; **one stream gap of 10.6 ms, at the title-to-load (t = 29 s), before the first switch**; no silence and no click that the 30 run does not have (the 7 silences and the largest sample jumps of the dump are the same sounds) | the same: one 10.6 ms gap at the load (18 s) |
| legacy pacing (`P4PC_PACING=legacy`: the harness default; a player run is carry) | in the mode a 60 Hz frame is missed every 11th frame in standing stretches (3.6% of the intervals over 29 ms; the pairs' waits jitter): 4.1% of the flips take 3 ticks in the area against 1.6% at 30; no audio glitch (one gap, 10.6 ms against 32 ms at 30) | |

**Repeated on the landed build** (`22cd9b9`, carry pacing, the same route, the PC busier: the 30 Hz control itself had twice the long frames): after the load, intervals over 50 ms: **60 Hz 24 of 2,536 (0.95%) against 30 Hz 44 of 1,872 (2.35%)**; in the mode
16.82 mean / 16.66 p50 / 29.2 p95 (5.2% over 29 ms); 19 of 216 intervals on the 60 Hz side of the 27 switches over 29 ms (8.8%); audio: one 10.6 ms stream gap at the load in the 60 run and none in the 30 run, `late=1 slow-renders=1` in both
(background load), nothing at a switch; `pad->blank` over all frames 5.91 / 4.92 / 15.09 ms.

The switch itself costs nothing extra: the first plain tick after the mode is a normal 33.3 ms interval, the first updates after the mode turns on are 14-19 ms. `ADXM_WaitVsync` (the sound server's handshake) returns at
once while the mode is on and takes its sleep again at the first plain tick: no stream gap came out of it in 27 switches.

**The walking animation (12/13).** Players reported the walking animations as broken at 60. The per-update animation log of a diagnostic build (`P4PC_DT_ANIM=1`: every `mdlUpdate` with the clip, its time, the cross-fade, the position and the facing; `P4PC_DIAG_STICK=M` plays a route's d-pad holds on the left stick at deflection M, as a pad player walks) found one defect of the mode: a looping clip that wraps was restarted one whole tick into the clip (`gFrameDuration * speed`, the 30 Hz step), so at 60 the update of the wrap moved the clip by two half-steps (the run clip of the school's 2F hallway: t 0.66667 -> 0.03333 in one update) and the clip drifted half a tick against the 30 Hz game every cycle: a hitch in every stride of a walk, a run or an idle. On `fps-dorm.route` (the lounge, stick at walking deflection), the clip time at the tick updates, 60 against 30, in 60 Hz updates: before 0 to +4 with whole-cycle slips (-60..-62), after 0 or -1 (the half-update lead of section 1) at all 198 samples. The look-at ease (a head turning to a target) was the other per-update quantity of the draw left unconverted (heads turned about 1.8 times as fast). Not found: a model updated twice or not at all in a pair (every model once per update, `p4_dt` 0.5 on both in the mode), a facing that differs from the motion beyond what the 30 Hz game does (wall slides), a walk/run switch or cross-fade that differs; the movers of NPCs, Shadows and followers step on every update (a Shadow: 175 tick and 165 sub-tick moves), so the old option text ("NPCs and enemies still move in 30 Hz steps") was wrong and is changed.

**The route matrix at 60 (informational: the same routes with `P4PC_FRAMERATE=60`, lx, against the 30 Hz control; the story, field, facility, daily and ui sets, 94 routes).** A route is a script tuned to the 30 Hz game's tick phase (`teleport`
then a one-tick `nudge`, `hold down 8`, `talk until`, a fixed hold into a hit box), and the 60 Hz hero is half to one step ahead, so **84 of the 94 routes end as at 30 and 10 do not**. The 10 are not mode bugs; each family was
reproduced as a phase effect:

* **A thin trigger box missed at the tick samples** (a door's, a talk prompt's; `tga`, `tgb`, `slhie`, `w4dor` = `dorm-explore.route`, `w4sch`, and the first 25 routes of the first run: they all share the classroom 2-F door and the school lobby's
  centre exit). The door's route step `hold down 8` (a hold of N ticks into the box) passes for N = 5, 6, 7 at 60 and 5-8 at 30, and fails at 9 and 10 at both; the lobby exit entered from the standing point z = 1480..1530 passes for z <= 1505 at 60 and for
  z <= 1520 at 30 (`fps-door2.route`, `ROUTE_PARAMS="Z=<z>"`): the window moves by about one step, the 60 hero's lead. With the door tweaks (hold 7, z = 1490; **a throwaway commit, not in the repository**) the 25 routes continue to
  their real ends. A box thinner than a step (25 units at a run) is as easy to miss at 30 with another phase.
* **A battle that goes another way** (`bt`, `gc`, `l10`, `sl69`, `sl69d`: `lost@3` where the 30 Hz run wins, `exit 7`, `assert date=6/9`): the route arrives at the fight at another tick (the hero's lead), so the random numbers drawn in the field before it
  (the show-raster task draws on every tick) and the encounter's parameters differ; the battle itself is the plain 30 Hz game.

Of the 84 that end alike, 17 are flip-for-flip identical to the control (the mode never turns on in them), 59 differ in flips only (the largest difference per route: median 3 flips, up to 93: the hero's lead and the shorter waits), and 8 took
another branch of a conditional step on the way (a fight pick, a talk prompt that was not there yet: `fnb`, `sl51`, `vfuse`, `w4kyo`, `w4twn`, `w4lei`, and two with other state lines, `hall`, `nl47`) and still ended.

## 4. Known issues and limits

* **Hit boxes, prompts and the thinkers run on the tick.** The hero walks at 60 Hz but the field event task (`field event`: the hit boxes, the talk and door prompts, the enemy-touch test) is sampled once per tick, as at 30: a thin trigger box
  (a door's, 20-40 units deep against a 25-unit step) is as easy to step over at 60 as at 30, but **the phase differs**: the hero responds half to one step earlier, so a route that walks into a box by a fixed number of ticks lands on
  different samples (the matrix classification below). Enemies and followers decide on the tick and move at 60.
* **The collision sweep is 3 substeps of half the distance at 60.** A doorway corner that jams a 30 Hz step can be slid into by a half step (Izanagi found the same in Persona 4: his fix tests the 30 Hz reach and moves by the resolved share). Not seen in the
  walk routes (the hero's tick positions match 30 exactly in a nudge, per-update log `P4PC_DT_HERO=-1`); not done.
* **The display.** The mode presents 60 frames a second paced by the clock; a display that is not 60 Hz (or a multiple: 120, 240) without variable refresh shows them unevenly (a 144 or 165 Hz panel holds a frame for 2 or 3 of its refreshes: 12.1 / 18.2 ms at 165 Hz), and V-Sync Off tears: walking looks less smooth there than the game is.
* **Particle effects are 30 Hz** (`epl(kosaka)`, the model effect system's VU step has no time argument: one call is one frame): their state advances on the tick and is drawn on every update. **Footstep sounds** are shifted by about a tick against the 30 Hz run.
* **The HUD** tasks are on the roster on the assumption that a steady free roam holds no per-update counter in them. The RAM diff of 30 against 60 (`fps-audit.route` / `fps-audit-early.route`, then `smallint.py` of the evidence directory: the differing words that
  are small integers on both sides) found one such counter (the calendar's moon blink, fixed) in the lounge and nothing else in the lounge (twice: 12 and 150 ticks after control), the dorm entrance, a Tartarus floor (twice) and the Tartarus entrance; what is left
  is a heap block's allocation serial, an audio scratch buffer and one sort order. A HUD that animates while the mode is on in a scene class not listed (the area label sliding in after a zone change was in the early dump) can still be wrong: run the audit there.
* **The mode is on only while every task alive is known and the hero is free**: the lounge, dorm, school, town floors and Tartarus floors are on for most of a walk; an event, a menu, a message window, a battle, rain, a loading screen or an unknown task turns it off
  at the next tick (the game is then the plain 30 Hz game). An input lock of one tick (crossing some hit boxes) is a one-tick drop: one 33 ms frame between 16.7 ms ones (`P4PC_DT_ON_DELAY` lengthens it; not useful). Tasks seen and not on the roster: `H_DrawMaestro`
  (a transition overlay), the title's `op`, the camp menu's tasks, the cut-in tasks.
* **Rates above 60** (90, 120, 144) are not supported (the pairs are fixed: one update per VBLANK).
* The mode does nothing for latency where it is off (menus, events, battles, the first update after each) and **the gain there would be small** (section 5).
* Real-time pacing is the scheduler's 60 Hz VBLANK per update: a display that is not 60 Hz sees the usual repeat/skip (docs/platform/video_presentation.md "Pacing"). With the legacy pacing the mode misses a 60 Hz frame in 3-4% of the intervals (above); the carry pacing, which the
  player run uses, is clean (1.9%, the 240 Hz quantisation). The display-phase alignment of the update (a late start) that would take 2-3 ms off the pad-to-blank is not done.
* The input script clock is the tick; `P4PC_CAPTURE_FRAMES` counts presented frames (updates), so a capture list needs the mapping `presented = flip + (flip - first mode flip)` while the mode is on.
* `P4PC_FRAMERATE` / `video.framerate` is read once at the first update; x64, win32 and Linux build and run the same (the matrix and prepush above).


## 5. Estimates (events, menus, battle) and what each would buy

**The latency value first** (the maintainer's rule: a higher rate only where it lowers latency). The hero in the field is the large case because its answer has one more update in it than the rest:

| Input | 30 Hz game | 60 Hz | Gain |
|---|---|---|---|
| the hero's walk, the camera (the mode, done) | E 16.7 + response lag 33.3 + pipeline 6.2 = **56 ms** | E 8.3 + 0 + 7 = **15 ms** (32 ms with `P4PC_DT_NOLAG=0`) | **41 ms** |
| a menu cursor, a page change, a dialogue advance, a battle command-wheel cursor | E 16.7 + pipeline 6.2 = **23 ms** (the task reads the pad and moves in the same update) | 8.3 + 7 = **15 ms** | **about 8 ms** |
| a press that starts something (talk, open the COMMAND menu) | the same 23 ms | needs the edge at 60 too | about 8 ms |

(The pad read is the start of the update, the task answers in it, the next frame shows it. The hero's velocity is set by the pad task and applied by the collision controller one update later.) So the menus, events and battles buy **about 8 ms** each,
and cost the estimates below, against 41 ms for the field mode. A menu/event/battle at 60 also needs the pad layer at 60: `H_Pad_Update` runs once per tick (the edges, and the repeat timers 7 and 3 of `H_Pad_UpdateDirectionalButtonRepeat`, are counted in
updates: they would be doubled and the edges latched per task: a tick-only task would see the edge of a sub-tick one tick late, a converted one at once).

Evidence for the estimates: Izanagi's delta time for Persona 4 took **33 commits over 6 days (12/2-12/7), ~3,400 added lines and 169 `[delta time]` rows in `config/mirror_fixes.txt`** for the free roam, dungeon floors, events and message windows, the camp
menu, the persona page, the calendar changes, the rain and the fades; battles, shops, communities and most menus stayed at 30. This branch did the field (framework, hero, camera, animation, NPC/enemy/follower movers, a roster of ~125 task names across the
lounge, dorm, school, town and a Tartarus floor) in two days of work, because the P3 structure is the same (draw tasks that advance animation, a per-task update list, a flip per update) and the framework is Izanagi's design.

| Scope | What it needs (P3 sites seen) | Estimate | Risk | Latency it would buy |
|---|---|---|---|---|
| **events and message windows** (cutscenes, dialogue) | the event player (`evtEvent` frame counter and `waitFlags`: ticks), the BF script tasks (already tick-only), the text engine (`frFontDrawList`: the glyph reveal happens in the draw call), `CalcMsgMng`/`DrawMsgMng` (state on the tick, draw each update), `SceneManager` resources (`MT_Scene_UpdateRes`: moves with `moveSpeed` per frame and `skipFrames`), filters/fades (`fadeCalc`/`fadeDraw`), the event camera | **5-8 days** | medium-high (draw functions that step their own counters need the speculative-callback copy of Izanagi's slice 5; message waits must stay on the tick) | about 8 ms on a dialogue advance; nothing for a cutscene |
| **menus** (the COMMAND menu, shops, title, save/load) | the camp is 26,000 lines in 6 files (`h_camp.c`, `_h_camp_*.c`): a state machine per page (`h_campUpdateTask` 20+ states, `h_campUpdateRootDrawTask`), tweens in `gCampTransitions` and counters (`work->frame`, `timer`) stepped inside the draw tasks, the pad's edges and repeats; the root page is the first slice (the other pages are not on the roster, so the game falls back to 30 on entering them) | **6-10 days** for the camp, +1-2 per page; the shops and the title separately | high (every callback is bespoke) | about 8 ms per cursor move |
| **battle** | the command wheel and panel (`bcmUpdate`, `bp*`), the camera (`bcm*`), the battle effect system (`mdlEffect`: 311 random draws, its own timelines), cut-ins, TV static, turn timing and hit windows | **2-3 weeks** for a battle at 60, or **3-5 days** for the command wheel's cursor only | very high for the full battle (every effect type); the wheel alone is tractable | about 8 ms on the wheel's cursor |

Recommendation: ship the field mode as an experimental option (done: the hero's 41 ms); **do not convert menus, events or battles for latency** unless the maintainer wants the 8 ms there (about 3 weeks for the three); the field's polish (NPC walks that
the scene scripts drive, the hit boxes sampled at 60, 60 Hz particle effects) is worth more per day.
