# Video and presentation

[Platform index](../platform.md) · [INI persistence](settings.md) · [Renderer](../renderer_port.md)

## Settings

Defaults below are desktop defaults; Android/iOS use fullscreen and 4:3 fitting.
Environment overrides take precedence over the INI file.

- `video.fullscreen` / `P4PC_FULLSCREEN`: default 0 (mobile 1), borderless fullscreen.
  F11 or Alt+Enter toggles it during ordinary player input.
- `video.width`, `video.height` / `P4PC_WINDOW_W`, `P4PC_WINDOW_H`: default 640, 448;
  the resizable window's dimensions when not fullscreen.
- `video.resolution` / `P4PC_RESOLUTION`: accepts `native`, `native:N` (native, at most N
  times the original; N from 1 to 8), `WxH` (each dimension 1..16384, also subject to GPU
  limits), or `scale:N` (N from 1 to 8). Left out, a player run draws at `native:3` on a
  computer and `native:2` on a phone; a test or harness run at `scale:1`
  ([default resolution](#default-resolution)).
- `video.aspect` / `P4PC_ASPECT`: default `4:3`; `16:9` gives a horizontal-plus camera
  view with an unstretched interface, and `auto` follows drawable aspect, including ultrawide.
  Aspect and physical resolution are independent policies. **Persona 3 (EXPERIMENTAL):** `16:9` lays the game out for a 16:9 frame itself, after the community PCSX2
  widescreen patch (docs/p3/WIDESCREEN.md): a 16:9 view window built by the game, the 640x448 interface stretched over the wide frame with the patch's x constants and
  0.75 scales, no renderer-side camera widening, no 4:3 layout rules; `auto` does the same on a 16:9 window and keeps the horizontal-plus camera with a centred 4:3
  interface on any other shape. The layout rules and the horizontal-plus camera below are the Persona 4 port's.
- `video.cutscene_fov` / `P4PC_CUTSCENE_FOV`: default `matched`; only matters with a wide `video.aspect`. Event scenes (cutscenes,
  the cameras of `MT_Scene_UpdateCameraResource`) were staged for a 4:3 frame: the game parks characters just outside it, and a
  wider camera shows them walking in place. `matched` frames those scenes as PCSX2's widescreen patch does (its "zoom fix"
  divides the event camera's field of view by 1.2578125 at 16:9: the sides show the 4:3 picture's width plus about 4 %, the top
  and bottom are cropped). The factor is derived from the aspect so the width shown stays that of the 16:9 patch: the vertical
  view is `tan(fov/2 / 1.2578125) * (16/9) / aspect` (never wider than the scene's own), so 16:10 crops less, 21:9 and 32:9 crop
  more. `wide` keeps the full wide view for event scenes too. Field and battle cameras are never affected.
- `video.dynamic` / `P4PC_DYNRES`: default `off`. With `on` and `resolution = scale:2..8` the render scale moves between 1 and N
  (steps of 1/8) so that the GPU's time per frame stays under a budget of 22 ms (`P4PC_DYNRES_MS` changes it; the game ticks every 33 ms); see
  [Dynamic resolution](#dynamic-resolution). Ignored at `scale:1`, `native` and `WxH`.
- `video.feedback` / `P4PC_FEEDBACK`: default `native`. At an enhanced resolution (anything above the native sample grid: `scale:2` and up, `native:N`) the
  previous-frame copy that the afterimage and haze effects blend in, and that the blur effects read, is kept at the native sample grid (640x448, 853x448 at 16:9) by a LINEAR
  reduction, and the draws that read it sample it stretched, as the PS2 did with its 640x448 frame; `full` keeps the copy at the render resolution. The picture is the same
  with the afterimage and haze edges a little softer (Galaxy S20+ at `scale:2`, the Shopping District and Yukiko's Castle: against `full`, 1 to 3% of the pixels differ by more than 2 of 255,
  at most 58 at a haze edge), and the whole-target copy and the full-screen blended draws read a fraction of the memory (the copy at 4x is 1/16 of the pixels). `scale:1` is unaffected (the copy is the frame itself). Recorded as a divergence from "scaled modes are the original picture at N times".
- `video.movie_fit` / `P4PC_MOVIE_FIT`: **no effect in Persona 3.** The key is still read (`bars`, `zoom`, `stretch`), but the fit applies only to a draw that goes through
  `p4gl_movie_draw`, the seam of Persona 4's Sofdec task, and Persona 3's movie task (`H_SfdPlay_UpdateTask`) draws with `RwIm2DRenderPrimitive`, which never calls it: the movie
  is always the original picture with its bars (under `16:9`, the widescreen patch's quad). The Config screen has no MOVIE FIT row and the player template no longer lists the key.
- `video.fit` / `P4PC_PRESENT_FIT`: desktop default `stretch`, mobile `4:3`.
  `4:3` adds bars; `integer` fits the largest whole multiple of 640x480 with bars.
- `video.present` / `P4PC_PRESENT`: default `auto`. `blit` renders offscreen and fits to
  the drawable; `direct` draws into the window; `auto` selects the required path.
- `video.vsync` / `P4PC_VSYNC`: `on`, `off`, or default `auto` (on unless the display is
  known to run below 59 Hz). See pacing below.
- `video.framerate` / `P4PC_FRAMERATE`: **EXPERIMENTAL**, default `30` (the game's own update rate, byte-identical to a build without the option). `60` runs the game's update loop at
  60 Hz while the hero is free in the field (walking in the dorm, school, town and a Tartarus floor) and at 30 Hz everywhere else (menus, events, battles, loading, any scene it does not know), for about
  40 ms less input-to-picture latency on the hero's walking and camera (about 56 ms to about 15 ms). It is not interpolation: every update is a real update of the converted tasks. Known limits (hit boxes and prompts,
  NPC/enemy decisions and particle effects stay 30 Hz; footsteps shift by about a tick; a route tuned to one tick's phase can miss a thin trigger box): docs/p3/FRAMERATE.md. Needs a swap that waits for the display (vsync `auto`/`on`) on a 60 Hz or faster display.

A test or harness run with no file/environment override leaves the 640x448 window and
target drawn directly at `scale:1`, the baseline the gates measure. Native/exact resolution,
scale above one, nondefault aspect, a larger window or fullscreen selects offscreen/blit
presentation (a player's default `native:N` therefore draws offscreen and fits).
An incompatible `present=direct` is overridden with a diagnostic. The game retains
640x448 main virtual coordinates. Widescreen presentation preserves camera aspect,
rather than stretching its interface.

## Widescreen layouts

The interface keeps its 640x448 coordinates, so at a wider aspect each 2D draw is placed by a layout (`src/render/p4gl_im2d.c`),
chosen from the ordering-table queue or node callback that issues it: `CENTER` (4:3 scale, centred, clipped to the 4:3 canvas),
`LEFT` / `RIGHT` (edge-anchored, clipped to the 4:3 canvas), `FILL` (stretched over the whole target: fades, noise, fog, frame
copies), `ZOOM` (covers the target uniformly), `OPEN` (the 4:3 scale and centre, but not clipped to the canvas, for decoration
and list animations that run past the original edges) and `TV` (the battle TV frame: `CENTER`, moved left to where Persona 4 Golden puts it at 16:9) and `PARTY` (the battle party portraits: hung from the right edge like `RIGHT`, drawn at Golden's size). A solid rectangle that spans 640 pixels is a fade or a letterbox bar
and always fills.

Some producers draw a full-screen effect and ordinary interface from one callback, so their scope cannot tell them apart.
`p4gl_layout_element()` then looks at the draw itself (raster size, size and position of the quad; it refines the default `CENTER` scope and, for the battle rows, the `LEFT` scope); each row of its table
names the callback and the screen it was found on:

| Callback | Screen | Rule |
|---|---|---|
| `00268230` | TV entry tunnel | everything `FILL` (the sides used to show only the backdrop colour, changing every frame) |
| `002a6650` | memory-card screen | everything `OPEN` (circles and the DATA list ran into the 4:3 clip) |
| `00283490` | weather-forecast window | 126-pixel noise tiles of a 128x128 texture `FILL`; the 256x256 ring sprite at the top-left corner `LEFT` |
| `00263cb0`, `00266690` | date-change calendar and its weekday row | everything `OPEN` (the days slide in from, and run past, the screen edges; the extra width shows the next days instead of a cut at the 4:3 canvas) |
| `00796460` (queue) | conversation bust (Igor, party members, ...) | the 511-pixel-wide bust `RIGHT` (`LEFT` when it is centred left of the middle): the 4:3 game cuts it at the edge of the screen, so it hangs from the edge it is cut by instead of ending in the middle of the picture |
| `002167f0` (queue) | battle party portraits (head, gauge bars, HP/SP digits, the spinning COMMAND lettering) | `PARTY`: hung from the right edge like `RIGHT`, and every vertex is moved 1.3 times as large (Golden's art is 1.3 to 1.5 times the PS2's) and lower, so that the circle the COMMAND lettering spins on (radius 54 around the portrait, 4 canvas units from the right edge, 6 below the top) stays on the screen at every angle; the members are 96.5 canvas units apart (retail 85, Golden 102.7), each draw belonging to the slot its centre lies in, and all four members' circles end above the bottom of the screen. |
| `0020b1a0`..`0020b5b0` | battle command interface (scope `LEFT`) | the TV set (frame polygons and side bar, any draw 400 pixels wide or 300 high, and the 126-pixel static tiles at its corners) is one frame `TV`, as wide as Persona 4 Golden's (629 canvas units, 73.7 % of a 16:9 picture, at every aspect: the straight edges are 54 units longer than the retail frame's and its top 4 units higher, the corner pieces and the side edges' slant keep their size), centred, and at 16:9 moved left to Golden's place (10.5 % to 84.2 % of the picture, outside the party portraits; 21:9 and wider stay centred); the 3D scene shows around it. Screen-wide fills and the help bar (a 4-vertex draw as wide as the screen) `FILL`; the command wheel and its text stay `LEFT`, over the frame's lower-left corner. In the retail frame the portraits sit inside the frame. |
| `0021a7b0`, `00219790` | enemy analysis cut-in | the panel `LEFT`, the diamond with the enemy `RIGHT` (the 4:3 game cuts the diamond at the right edge of the screen; centred it was cut in the middle of the wide picture) |
| `00119e10`, `0021fea0` | Persona stat / level-up screen | a quad 500 pixels or more wide whose right edge runs past the 4:3 screen (the red wedge, the LEVEL UP lettering) `FILL`, so the wedge reaches the edge of the wide screen instead of ending in a vertical line at the canvas; the Persona art, which lies inside the screen, and the text stay centred |
| `00212270`, `0038cd70` | Shuffle Time cut-in bars; shuffle card screen's Decline/Start band | everything `OPEN` (the bars run past the original screen edges; unclipped, their whole shape shows) |

`P4PC_LAYOUT_LOG=<flip>` prints every draw of that presented frame (the raster size is added), and `P4PC_LAYOUT_FORCE=<hex key>=<LAYOUT>[,...]` (diagnostic) gives the draws of a queue/callback a layout to try without rebuilding.
`P4PC_LAYOUT_LOG=1` prints, once per distinct combination, the queue/callback (and its parents), the layout chosen, whether it
is clipped, textured or solid, and the draw's bounding box: `p4gl: layoutlog flip 2195 key 00283490 <00796490 layout LEFT clip 1
textured bbox (-75,-119)-(215,171) x4`. A draw that is `CENTER` with `clip 1` and a box past 0..640 (or a full-width textured
box) is the signature of an effect cut off at the 4:3 edge. Capture it at 16:9 with `P4PC_CAPTURE_WINDOW=1` and add a row.
`tests/widescreen_effect_gate.sh` holds the three screens above: it measures the side margins of the retained window capture
(noise present, ring in the left margin, circles in the margins, no flat margin in the tunnel).

## Rendering resolution

`native` follows actual fitted drawable pixels across resizing, fullscreen and DPI changes.
Explicit `WxH` allocates exactly those physical pixels; `scale:N` scales the original or
aspect-adjusted storage. There is one resolution policy, not a separate scale setting.

`p4gl_readback_configure` consumes physical dimensions. Im2D coordinates, projection and
the GS half-pixel convention remain virtual. Frame feedback/DATE copies use the full
target and normalized UVs. Camera-texture targets, including shadows, scale on both axes
at the main picture's virtual-pixel density without changing guest dimensions.

### Default resolution

A player run (`p4cfg_player_run`: no test, harness, capture or headless switch in the
environment) that names no resolution, in neither the INI nor `P4PC_RESOLUTION`, draws at
`native:3` on a computer (at most 1920x1344) and at `native:2` on a phone (at most
1280x896). `native:N` is `native` with each axis limited to N times the 640x448 original
(853 wide at 16:9); the blit stretches the capped target over the fitted rectangle, so the
picture is laid out as at native. Where the fitted picture is smaller than the cap (a
1280x800 handheld, a 720p phone, a 1080p screen on a computer) the target is exactly native.
Test and harness runs keep `scale:1`, the baseline the gates measure. Any entry wins, an
explicit `scale:1` included. The first-run INI leaves the key out (a comment names the
default); an INI written by an earlier build still holds `resolution = scale:1`, which
stays in force until the line is deleted. The Config **RESOLUTION** row shows what is in
effect (Up to 3x, Original, 2x, 3x, 4x, Match window) and cycles those; another value by hand shows as `scale:5` -> 5x, `1920x1080`.

The caps come from measurements, with the render thread on, carry pacing, and the heavy
areas of the game (North Shopping, class 2-2, castle floor, a battle). Real time is the
30 Hz cap; flat out (virtual clock, no cap) is the headroom, the lowest area shown.

Galaxy S20+ (Snapdragon 865, Adreno 650), 1080x2400 landscape, so the 4:3 picture is fitted
as 1440x1080 and `native` there is 1.56 Mpixel. "Little cores" pins every thread of the app
to cpu0-3 (4 x Cortex-A55), the stand-in for a budget phone's CPU (`P4PC_CPU_MASK=f`):

| resolution | real time, all cores | real time, little cores | flat out, castle / battle / North / class |
|---|---|---|---|
| `scale:1` 640x448 (0.29 Mpx) | 30.0 fps, p99 35 ms | 29.9-30.0 fps, p99 35-37 ms | 455 / 309 / 399 / 341 fps |
| `scale:2` 1280x896 (1.15 Mpx) | 30.0 fps, p99 35 ms | 29.9-30.0 fps, p99 34-37 ms | 75 / 80 / 190 / 200 fps |
| `native` 1440x1080 (1.56 Mpx) | 29.9-30.0 fps, p99 35-36 ms | 29.9 fps, p99 37-38 ms | 56 / 56 / 152 / 148 fps |
| `scale:3` 1920x1344 (2.58 Mpx) | 29.2-29.4 fps, p99 57-60 ms, 4-5% of flips over 40 ms | 29.1-29.3 fps, same | 34 / 34 / 100 / 90 fps |

On the little cores the game thread needs 7-11 ms of CPU per flip (5 ms on all cores) and
flat out North Shopping runs at 116-125 fps at every resolution up to native: the CPU,
not the resolution, bounds it there. A 10-minute castle run at `scale:2` and at `native`
held 30.0 fps in every minute after the first, with the hottest CPU/GPU thermal zone at 45-59
C and the battery at 34-38 C: no throttling. `scale:3` already drops frames in the open
areas, `native` leaves 1.9x of GPU headroom and `scale:2` 2.5x, which is what a phone with a
GPU twice as slow still needs; hence `native:2`.

Radeon Vega (Renoir integrated GPU, Mesa radeonsi, offscreen context so the display's
present is not included), flat out, lowest per area; each real-time run at 1920x1080 and
2560x1440 held 30.0 fps with the same pacing:

| target | battle | castle floor | North | class 2-2 |
|---|---|---|---|---|
| 640x448 (`scale:1`) | 406 | 964 | 646 | 737 |
| 1280x896 (`scale:2`) | 62 | 103 | 245 | 247 |
| 1440x1080 (a 1080p screen, 4:3 fitted) | 54 | 78 | 223 | 236 |
| 1920x1080 | 52 | 86 | 223 | 219 |
| 1920x1344 (`native:3`'s limit) | 35 | 51 | 161 | 156 |
| 1920x1440 (a 1440p screen, 4:3 fitted) | 33 | 49 | 132 | 145 |
| 2560x1440 | 33 | 46 | 140 | 131 |
| 2880x2160 (a 4K screen, 4:3 fitted) | - | 25 | 64 | 60 |

A weak integrated GPU keeps 30 fps up to about 2.6 Mpixel and loses it at 4K, so an
uncapped `native` default would break the weakest class on a 4K screen; `native:3` keeps
every desktop at or above 1.17x of headroom in the heaviest area measured and is exactly
native on a 1080p screen. Anyone with a GPU to spare sets `resolution = native`.

The game's NEAREST/LINEAR sampler is retained on fractional grids. Smoothing nearest
atlas texels can erase glyph stems or alter alpha/depth/DATE results; resolution must not
silently change sampler rules. Axis-aligned 2D coverage follows GS pixel cells: a covered
1x sample fills its physical cell, including frame edges and letterboxes. The active
native sample grid is normally 640x448, or 853x448 at 16:9, while guest coordinates remain
640x448. Retail sprite sampling stays attached to the 1x sample through the UI canvas;
enhanced camera/frame feedback keeps continuous detail and virtual-center interpolation.
3D coverage stays continuous. Do not replace this with a global physical half-pixel offset.
Im3D line widths are virtual; non-native densities expand clipped segments to quads,
not optional GLES wide lines.

Captures retain physical dimensions. Canonical 640x448 references compare by exact area
reduction, not skipped checks; physical-size references compare directly.
`tools/scale_diff.py base.png scaled.png --json` reports per-axis ratios, reduced MAD
and physical-shift search without wrapping edges. Only its full-frame accelerator needs
NumPy; native gates and the fog metric do not.

## Dynamic resolution

Optional and off by default (the gates and every default run keep the fixed size). At `scale:N` the picture costs the GPU about N times N times the 640x448 one, which a phone
or an iGPU may not afford in every scene. With `video.dynamic = on` the render thread brackets each frame with two GPU timestamps (`P4GL_CAP_TIMER_QUERY`: desktop GL 3.3,
ES with `EXT_disjoint_timer_query`; results are read back later without waiting, and a disjoint timer drops the sample). Every 24 frames the controller
(`src/render/p4gl_dynres.h`, tested by `dynamic_resolution`) compares the mean GPU time with the budget: over it, the scale falls at once to what a cost proportional to the
pixels says gives 90% of the budget (at least one step of 1/8); under 65% of it for three windows in a row, the scale rises towards 85%, by at most a quarter. In between the
size does not change, so a scene near the limit does not flip between two sizes. The target is resized at a frame boundary as the window of `native` is, the picture
carried over by a blit; the log prints `p4gl: dynamic resolution WxH (scale s, was t): GPU x ms` for each change. The setting needs the render thread (it is the one that
times the GPU: not with `P4PC_GPU_TRACE` or the other game-thread diagnostics, not on macOS and iOS by default) and a context with timer queries; without them
it logs why and the scale stays at N. The timestamps measure from the start of the frame's first chunk to the swap, so a frame whose commands arrive slowly reads as at
least that long; below the budget this only means the scale stays higher than strictly necessary. Flat out (`P4PC_VIRTUAL_CLOCK=1`) only a few frames in a hundred are
timed because the GPU's results arrive after the CPU has gone on; at the game's own pace almost every frame is. `P4PC_DYNRES_LOG=1` prints each window's mean GPU time and the
timer's counters. Measured on the Radeon Vega iGPU of the <picture-host> (Mesa radeonsi, ES 3.2), North Shopping District at `scale:4` with a 14 ms budget: 27.9 ms at 4.0,
then 2.625, 2.125 and back up to 3.0 where it held at 10.4 ms.

## Present and window

`p4gl_context_present` fits the target into the output rectangle, clearing bars black.
Blits use nearest at 1:1 and linear otherwise. Native resolution reallocates storage at
frame boundaries after drawable-size changes; resizing alone never rebuilds the context.
Explicit/scale policies retain requested storage while fitting changes. Minimization keeps
the last valid target and skips presentation. Context recovery recreates physical storage.

`P4PC_TEST_RESIZE=frame:action,...` accepts `WxH`, `minimize`, `restore`, `fullscreen`
and `windowed`. `P4PC_CAPTURE_WINDOW=1` retains the presented drawable alongside each
capture as `<capture path>.win.png`. Offscreen resize fixtures do not qualify real-display
minimize/fullscreen/refresh-rate behavior.

The default GL API is the OpenGL ES 3.0 subset. `P4PC_GL_API=gl` selects desktop
OpenGL 3.3 core; API selection does not change the presentation contract.
For headless launch policy see [testing](testing.md#headless-execution).

## Widescreen: where the game decides what is visible

The wide picture is a horizontal-plus camera (`p4gl_aspect_camera_begin`/`_end`, `src/render/p4gl_camera.c`): inside a camera update the view
window of the main perspective camera is multiplied by the aspect before RenderWare rebuilds the frustum, and the end of the update restores
the retail window. Between updates (the game's own tasks run there) code that reads the view window gets the 4:3 window, while the frustum
planes and the camera matrix are the ones the last update built, the wide ones. What that means for each kind of visibility decision the game
makes (audited on the decomp; the first two rows were also checked in guest memory at 16:9, where the planes of a camera between updates match
the wide window and `viewWindow` is the retail one):

| What the game does | Where | Result at 16:9 and wider |
|---|---|---|
| Bounding-sphere tests of atomics and world sectors (`mdlDrawAtomicIfVisible`, the clump render callbacks, `RwCameraForAllSectorsInFrustum`) | inside the camera update, from the ordering table | the wide frustum |
| Field NPCs: effects hidden while no atomic of the NPC is in the frustum (`FldNpcControlUpdate`) | game task, between updates | the planes left by the last update: the wide frustum |
| Dungeon cells drawn by a connectivity flood fill from the player's tile (`FldStepUpdateBandRes`) | game task | not a view test (depth in cells), independent of the field of view; a 32:9 dungeon capture shows no gap |
| Enemy and patrol visibility (`FldAI_*`), talk targets | game task | distance and facing only |
| Rain (`FldRainUpdate`): number of columns and span, taken once from `viewWindow` | game task, between updates | sized for the 4:3 window, so the columns ended at the 4:3 edge; the port's override adds columns on both sides for the wide window (the retail columns keep their random draws, so the game's random stream is the 4:3 one; `tests/widescreen_rain_gate.sh`) |
| Quads laid out on the 640x448 canvas from the view window (screen sprites, panels) | game task | stay on the 4:3 canvas, as the 2D layers do (see the layout scopes) |

The rule for new fixes: code that sizes something from the view window outside an update gets the 4:3 window, so a size derived from it is a
4:3 size. `p4gl_camera_wide_scale(camera)` returns the factor the same camera is drawn with (1 for a camera texture or a parallel camera,
which are never widened).

## Pacing

The scheduler tick is 60 Hz, not the display refresh. Retail game updates/presents
normally run at 30 Hz on that tick, as on PS2; a ~33.3 ms flip interval is expected.
`p4pc_vsync_wait` waits for the next tick; deadlines advance by whole periods from the
first tick to avoid accumulated drift. A tick missed by a whole period resynchronizes
to now instead of replaying lost frames. When idle, the scheduler sleeps until 50 us
before the tick and spins the remainder with the CPU's pause hint (`P4PC_SPIN_US` sets the tail; it was 0.3 ms of an empty loop).

### Why a frame a little over one tick costs more than one tick

The game paces itself with two waits per update, not one. The flip (`p4pc_vsync_wait`) waits for the next 60 Hz tick after the
frame's work. The end-of-frame service task (`hMaestroUpdateServicesTask` -> `func_0050cd80` -> `func_004ccc98`) then calls
`ADXM_WaitVsync`, a `SleepThread` that only the CRI server's VBLANK pass wakes (`func_004ccbf0`). The pass runs behind the game's
field gate (`FldShadow_PollIntcBit13`), so on one VBLANK in two. An update therefore spans two ticks as long as its work and the
flip's wait end before the next pass tick; if the pass fires while the thread is still working, the handshake is not armed, the
pass wakes nobody, and the thread sleeps to the pass after it (`P4PC_KT_WHY=1` prints these waits per flip; the 3-4 tick flips are
this). On the host clock the work is counted in real time, so a frame whose CPU work (game thread, plus any wait for the render
thread or the swap) is over 16.7 ms drops from 30 to 15-20 fps while the average load is a third of a core. [INFERENCE: the
console runs the same chain, so a retail frame that runs long steps down the same way; no retail trace of a heavy scene was
taken.]

### `P4PC_PACING`

- `legacy` (`P4PC_PACING=legacy`): the scheduler clock is the host's, as above.
- `carry` (`P4PC_PACING=carry`): the scheduler clock is the virtual clock's: it advances only when every thread waits, by jumping
  to the next timer, so the game sees the tick sequence an infinitely fast CPU would see and every update spans two ticks. The
  host paces it instead: a timer is served at `anchor + (scheduler time - anchor) * 4 / rate` and not before. A frame that needs up
  to two ticks of host time still flips on time, and a slow frame is made up by the idle time of the frames after it. When a tick
  is more than three ticks late (a hitch, a load, the app in the background) the anchor moves to now instead of replaying the lost
  time. The guest's sequence of VBLANK handlers, thread switches and timer callbacks is the one of a `P4PC_VIRTUAL_CLOCK=1` run,
  which the scene gates and lockstep already pin; only the real time between them changes. The audio device and movie clock are
  the real ones in both modes. Practice speed (`p4.pace`) changes the anchor's rate. A device poll (a disc or ADXF status the game
  spins on) advances the scheduler clock 1 us per poll, so on a host slower than that per poll (the Vita) a poll that finds the host
  past the next timer's instant serves that timer: a polled wait never lasts longer than on the host clock.

A virtual-clock or turbo run ignores the switch. Unset, a player run uses `carry` (on macOS too since the render thread went on there; test and harness runs
(`p4cfg_player_run()` false) use `legacy`. `P4PC_PACE_LOG=1` adds a line with the carried time's sleeps, resyncs and lateness.

VSync only holds a finished frame for the display's next blank. `auto` disables that
wait below 59 Hz because a display period would otherwise slow the game. Tearing is
then possible. A 60 Hz display and the scheduler are not phase locked; an occasional
repeat/skip is possible. `P4PC_PACE_LOG=1` reports mean/longest period and the legacy
count over 20 ms every 600 flips; that count is not a 30 Hz hitch metric.
`P4PC_PACE_TRACE` provides individual intervals and host-thread CPU accounting;
classify hitches above approximately 40 ms. Virtual-clock/turbo runs disable swap
waiting; their deterministic scheduler and audio policy is described in
[performance](performance.md).
