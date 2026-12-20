# Performance and profiling

[Platform index](../platform.md) · [Numeric invariants](numeric_determinism.md)

## Optimized builds

Optimized player builds use `-O2 -g1 -fno-strict-aliasing -fwrapv -fno-omit-frame-pointer`.
`P4_OPT` changes the level (`O0` only for investigating a suspect); `P4_DEBUG_INFO`
selects debug data. Decomp RenderWare `-O4` flags are followed by `-O3`. Line tables
and frame pointers retain profiler/debugger/crash-stack usefulness.

The decomp uses `-mno-implicit-float` on the reference x86 mirror so EE 128-bit byte
copies do not become aligned `movaps` operations on 4-aligned m2c locals. Do not fix
undefined behavior by dropping optimization. Mirrored `RwMatrix` layouts and matrix-bearing
locals keep required 16-byte alignment. Misaligned quadword interpreter cases are invalid
cases, like misaligned word loads, not evidence that native unaligned typed access is safe.

x86 `p4_vu0_madd` (`src/vu0.c`) evaluates two SSE2 lanes together, preserving double
product, float truncation, double accumulator addition and final float truncation.
It is not FMA or the EE scalar adder. DAZ/FTZ, signed zero, NaN/infinity, lane masks,
vf0, broadcasts and aliases retain scalar result bits. Other CPUs keep the scalar path.
`vu0_helpers` compares 262,144 deterministic edge/full-bit-pattern cases across masks
and broadcasts on both host ABI variants.

## Player telemetry

Player runs log frame-time statistics per area, game-thread CPU time and audio underruns without any switch; see
[diagnostics](diagnostics.md). The switches below are for investigations.

## Profiling

- `P4PC_PROFILE=<hz>` samples the game thread (`src/platform/profile.c`): Linux SIGPROF
  CPU time; Windows suspends it from a sampler thread and observes wall time, including waits.
  Unset and `P4PC_PROFILE=0` both leave the sampler off; ordinary players enable
  neither the sampler nor its report writer.
- `P4PC_PROFILE_EVERY=<flips>` selects report interval. `P4PC_PROFILE_HANG=<seconds>`
  emits the last samples if no flip arrives for that interval.
  `P4PC_PROFILE_FROM=<flip>` delays starting the sampler; the Windows sampler
  owns a separate waitable timer and closes it at thread exit. Optional
  `P4PC_PROFILE_TIMESTAMPS=1` precedes each existing sample with `PROF-AT <ns>`
  and records report output as `PROF-REPORT <start_ns> <end_ns> flip <n>`.
  The ring retains the most recent2048 records (160KiB on x64 including timestamps).
  `P4PC_PROFILE_HITCH_MS=<integer milliseconds>` additionally dumps on the game
  thread after a slow flip, rather than printing while it is suspended.
  `PROF-HITCH <start_ns> <end_ns> flip <n> samples <count>` identifies that
  interval; the report's own work cannot retrigger another hitch dump.
  Each timestamp/sample pair holds the stdio lock so concurrent audio span
  records cannot split the existing sample wire format.
  At high sample rates choose a bounded burst and report outside the interval
  being diagnosed: printing samples and enumerating modules itself causes stalls.
  The original `MOD`, `PROF` and `PROF-END` records remain unchanged.
- `tools/profile_report.py boot.log symbols.txt` needs `nm -n` / `llvm-nm -n` output
  from the exact executable. Windows relocation/ASLR resolution also needs
  `--image path/to/p4pc64w.exe`. Full-width `PROF` PCs and `MOD base size name` ranges
  preserve x64 identity. Older low-word logs also need the matching image.
- A relocated Windows log without relocation input is rejected, not misattributed to the
  final symbol. Reports show self/inclusive samples, modules and the first executable caller
  recovered from library stacks (a frame-pointer-dependent heuristic, not ETW/perf attribution).
- `P4PC_PROFILE_SPANS=1` adds native `PROF-SPAN` records for physical VFS reads,
  synchronous reads, asynchronous submit/completion/wait boundaries, public EE
  allocator calls, audio mixing/RPC/ADX decoder calls, and Windows sleep calls.
  Fields are start/end monotonic nanoseconds, thread identity (Windows TID;
  POSIX pthread token), operation, requested count, result, detail and context
  (the rest of the line). Counts/details are operation-specific: heap calloc
  retains count/element-size separately; physical disc detail is byte offset.
  ADXF/ROFS file reads run on the I/O thread (io_worker.h): `io.worker.read` is
  the thread's own read (bytes, disc offset), and the file's `vfs.read.disc` span
  runs from the submit to the delivery at the read's frame alarm.
  `PROF-EXTENT <disc_offset> <size> <canonical_key>` dumps the already-built
  immutable disc index once; raw-sector reads can intersect several extents and
  must not be guessed to belong to one file. Physical read spans exclude the
  existing provenance observer, which still sees the same bytes in the same order.
  Absolute `P4PC_PROFILE_SPANS_FROM_NS`/`P4PC_PROFILE_SPANS_UNTIL_NS` bound logging.
  `P4PC_PROFILE_SPANS_SLOW_US=<microseconds>` suppresses shorter heap, audio/mixer
  and sleep output records (1000 is a useful low-volume diagnostic setting).
  Calls are still timed; physical reads and async submit/completion/wait records
  remain complete, irrespective of this threshold. The default0 retains all
  records. This avoids hundreds of synchronous stderr writes during one effect's
  allocation burst; such full-output diagnostic stalls are not shipping hitches.
  Disabled span hooks read no clock, format no records, and resolve no paths.
  Enabled logging is diagnostic overhead, not an unprofiled speed measurement.
- `P4PC_GLSTATS=1` reports driver calls and swap time every 1000 frames (it runs the driver on the game thread; see
  [render thread](render_thread.md)).
- `P4PC_PACE_TRACE=<csv path>` records paced scheduler-return intervals and main
  host-thread CPU accounting as `flip,timestamp_ns,period_ns,thread_cpu_ns,thread_cpu_delta_ns`,
  using the same observer as `P4PC_PACE_LOG`. CPU-accounting failure is `UINT64_MAX`,
  not zero; Windows accounting resolution is coarser than its nanosecond units.
  It is disabled under virtual time. Buffered output flushes every 60 intervals;
  forced termination can lose the final partial buffer. This measures scheduler
  cadence, not display scanout. The game normally presents at **30 Hz** on the
  60 Hz scheduler: use **>40 ms** for hitches, not the legacy logger's >20 ms count.
- `P4PC_PACING=carry|legacy` chooses how a real-time run paces the game's 60 Hz tick ([video presentation](video_presentation.md#pacing)): `carry`
  (the player default) runs the scheduler on virtual time and paces it from the host clock, so a frame that needs up to two ticks of CPU still
  flips every two ticks; `legacy` counts the host clock itself, and a frame over one tick (16.7 ms) of CPU work drops to 3-4 ticks. `P4PC_PACE_LOG=1` adds
  the carried time's sleeps, resyncs and lateness to its 600-flip line. `P4PC_KT_WHY=1` prints every wait of the game thread over 0.4 ms per flip, with
  the call chain and the waker of a sleep.
  The wait for a tick sleeps to `KT_SPIN_NS` (50 us; 300 us on macOS) before it and spins the rest with the CPU's pause hint (it used to spin 300 us of an empty loop at each of
  the 60 ticks a second); `P4PC_SPIN_US=<0..2000>` sets the tail (0 sleeps all the way) and `P4PC_PACE_LOG=1` adds how late the sleeps woke and how long the spin took.
  The carried clock repays a tick served late out of the next sleep, so the cadence does not depend on the tail.
- `P4PC_CPU_MASK=<hex>` (Android) keeps every thread of the process on the CPUs of the mask, to see how the game runs on fewer or slower cores:
  `f` is cpu0-3, the four little cores of a Snapdragon 865; `33` is two little and two mid cores. A watcher re-applies it every 200 ms; the
  start-up line in `boot.log` says how many threads it set and how many the kernel refused. Without root this is the only way: `adb shell`
  or `run-as` `taskset` on the app is refused by SELinux. It changes the CPUs only, not the GPU or its driver.
- `P4PC_GPU_TRACE=<csv path>` enables native ARB timer-query timestamps on desktop
  GL or EXT disjoint-timer-query timestamps on GLES/ANGLE. Four preallocated banks
  impose at least two frames of result latency. Results are fetched only after
  the bank's final query is available; a busy ring drops a sample rather than
  stalling. Disjoint timers, context loss, unsupported capabilities, marker
  overflow and pending teardown samples have explicit non-`ok` receipts.
  A process-exit handler records pending/incomplete tails without any GL calls,
  so exit ordering cannot introduce a GPU wait or query a destroyed context.
  The deterministic host fixture sets its environment through `p4_os_setenv` so
  Windows DLL and executable CRT environments cannot diverge; Linux large-file
  `fopen64` adapters retain the same exact reviewed tracing callers as `fopen`.
  Frame timestamps surround submitted GPU work and end **before** the display swap;
  scene, framebuffer feedback/post-effects, UI, movie and present segments sum
  to the frame interval. This is GPU timeline elapsed time, not active/busy time.
- `P4PC_GL_HITCH_TRACE=<csv path>` records shader-compile/link, upload, draw,
  buffer allocation/orphaning, clear/copy/blit, readback/flush/error-query,
  timer-query submission/poll/result and display-swap **API wall elapsed** times
  in the SDL performance-counter time base. These are not thread CPU time or
  GPU execution durations; driver work may be deferred.
  Compile/link and texture-upload events retain every call.
  Other potentially blocking API rows are emitted at >=1ms to avoid millions
  of CSV writes for fast timestamp polls/draws. GL statistics retain call counts.
  The existing GL-statistics function-pointer wrappers carry these opt-in hooks;
  ordinary unobserved draws retain their original entry points.
  Shader creation remains lazy and uses the driver's normal cache; there is no
  application program-binary cache or startup prewarm. The cold-NVIDIA study
  found compile stalls only before the first ready field, during startup/title
  and loading, not in the measured town/dungeon/battle/event/Velvet gameplay.

Do not use an intrusive Windows sampled run as the unprofiled speed measurement.
The same profiler works with `p4pc_viewer`.

## Draw-call savings that keep the picture identical

The translation to GL is measured by the records a frame sends to the driver (`P4PC_RENDER_THREAD_STATS=1` prints them per frame) and, on a phone, by the time the render
thread needs for them. Each saving below has an environment switch (`=0` restores the old behaviour, for A/B captures and for diagnosing a driver) and changes no pixel.

- **Alpha-test pass culling** (`P4PC_PASSCULL`). The game's models use the GS alpha test with the failure mode "write the colour, skip the depth write", which the port draws
  as two draws: fragments that pass the test, then fragments that fail it. The fragment alpha is the product of the vertex, material and texture alpha, and each factor is
  interpolated or filtered, so the product stays inside the product of the ranges (the port keeps the smallest and largest alpha of each material's triangles, of each
  skinned mesh per upload, and of each plain texture it uploads). With a margin above the fragment shader's float error, a draw whose fragments cannot all pass skips the
  first pass and one whose fragments cannot fail skips the second (`src/render/p4gl_passcull.h`, tested against the shader's comparison by `alpha_pass_cull`). Textures
  with padding, border addressing, frame and camera textures and authored or movie uploads are treated as unknown, so they keep both passes. In a crowded street (North
  Shopping District, a phone with an Adreno 650) 394 of the 790 model draws per frame were such second passes: 313 of them were dropped, draws per frame fell from 992 to
  679 and the records sent to the driver from 6481 to 5075, with identical captures at three frames.

- **The same pass culling for UI and effect draws** (`P4PC_PASSCULL`). Immediate-mode (Im2D) sprites and Im3D/PTank effects use the same failure mode, and a typical HUD
  sprite uses ATST NEVER: its first draw discards every fragment and its second draws all of them. A NEVER draw now issues only the second draw with the alpha function
  switched off (it cannot discard anything), which also removes the two uniform calls that inverted the test around it. Im2D draws whose vertex and texture alpha bounds decide
  the test get the same treatment as model draws (plain triangles only; AA lines, rectangle-cell transport, frame or camera textures, border addressing and textures with an
  unknown alpha range keep both draws). North Shopping District on the phone (Adreno 650): the ~100 HUD quads of the frame went from 4 records per quad (two draws, two
  uniform calls) to 1 draw.

- **One vertex array per cached mesh** (`P4PC_ATOMIC_VAO`). A model's cached vertex and index buffers and its four attribute pointers are set up once in a vertex array
  object, and a draw binds that one object instead of two buffers and four pointers (six records became one). A freed cache entry hands its vertex array to the next entry
  built; the GL table has no `glDeleteVertexArrays`, and every reuse rebinds both buffers and all four pointers. North Shopping on the phone: 5075 records per frame
  became 3947 (the render thread's measured busy time 12.5 to 11.2 ms), with identical captures.

- **One uniform call per model draw** (packed per-draw values). A model draw used to set about a dozen uniforms (matrices, light directions and colours, fog, the
  alpha test, the material colour and flags), each a recorded call. The atomic shaders now read all of them from one array of 20 `vec4` (`uD`), written by one
  `glUniform4fv` when the values differ from what the program holds. The shader code is unchanged (macros name the array's parts) and every value is the same float, so the
  pixels are the same bytes; integers and flags travel as small exact floats.

- **Merged draw runs** (render thread, `P4PC_RT_MERGE`). Runs of three or more "upload four vertices, draw the strip" pairs (HUD sprites, text) become one upload and one draw
  in the render thread's executor, with the last pair left alone (see `render_thread.md`). The picture is unchanged: the primitives keep their order and the joins between strips
  are zero-area triangles. Per frame on the phone: the castle floor has 5 runs and 258 driver calls saved, North Shopping District 100 saved and the school classroom 106.

- **Program binary cache** (`P4PC_PROGCACHE`). Every program (the model and UI shaders, movie conversion, the present blit) is built through `p4gl_gl_build_program`. When the
  context supports program binaries (OpenGL ES 3.0 and desktop GL 4.1 and later; the probe line shows `program_binary=1`, and the context must report at least one binary
  format), the linked binary is written to `<preferences>/shadercache/<driver>-<key>.bin` and a later run loads it instead of compiling and linking. The key is a 128-bit hash
  of the driver's `GL_VERSION | GL_RENDERER | GL_VENDOR` and every piece of source text of both stages, so a driver update or a changed shader finds no file; a file carries its
  key, format code, length and a hash of the binary and is refused when any of them does not match (a corrupt binary is never given to a driver). A binary the driver
  rejects is deleted and the program built from source. Files of other drivers are removed at start, and a folder with more than 96 files of this driver is emptied. The
  log shows `p4gl: <name> program loaded from the binary cache` for each program that came from the cache.

- **Mid-game hitches** (render thread round trips, `src/render/p4gl_im2d.c`, `p4gl_readback.c`, `p4gl_rt.c`). A call that returns something waits for the render thread, and
  the first of them waits for everything recorded before it. (1) A program's uniform locations are looked up in one round trip (`p4gl_gl_uniform_locations`: 18 for an Im2D
  variant, one wait instead of 18). (2) The Im2D variants a presentation mode can need (clipped canvas for a non-4:3 aspect, rect cells for a target that is not the native
  cells; up to 8 programs with the destination-alpha and line forms) are built together when the first UI draw of the mode runs, at boot, and no longer the first time a draw needs
  one in the middle of play (`P4PC_IM2D_PREWARM=0` leaves them lazy; the programs, and so the pixels, are the same). (3) The dynamic-resolution resize records the new target
  and the copy into it and never waits: the size limits and framebuffer bindings come from the render thread's shadow, the completeness check and GL error flag are asked of the
  render thread in order with the commands and read one frame later (`p4gl_rt_target_check_queue`), and a target that turns out unusable is replaced by the previous size and
  dynamic resolution switched off (`P4PC_DYNRES_SYNC=1` resizes with the waiting calls as before).

- **One fragment program per model draw state** (`P4PC_ATOMIC_VARIANTS`, on by default; `=0` builds the one program with every branch). The model fragment shader branched at run time
  on the date test, the portrait-mask UV, the texture, the border addressing, the alpha test, the viewer light and the fog, all of them the same for every fragment of a draw. The
  shader is now compiled per combination of those seven (defines `A_DATE`..`A_FOG`, 0 or 1; the source text is shared and the pieces go to the compiler separately; a program is built the
  first time a draw needs it and the binary cache keeps it; a frame uses a handful of the 128), and each program holds the values it was sent last. The GPU runs fewer instructions and
  uses fewer registers, so more fragments are in flight. Galaxy S20+ (Adreno 650), the Shopping District and the camp menu flat out at the same GPU clock: `scale:4` 82 to 99 frames
  per second (12.2 to 10.1 ms); the captures at `scale:2` (4:3, 16:9, 20:9, 960x720) are bit-identical to the single program's. The same walk with the fog, the lighting, the alpha test or the
  texture switched off in the shader (a measurement build) is within 4% of the full shader or slower: the model path's cost was the branches' registers, not any one stage's arithmetic.

- **Startup probe cache** (`P4PC_GLPROBE_CACHE=0` turns it off; also off with `P4PC_PROGCACHE=0`). Three probes run when a GL context is made, and again whenever Android replaces the
  context after a pause: the window's sRGB encoding (four `glReadPixels` on the default framebuffer), the colour output's rounding and the quad edge rule (two small draws into a 4x4
  target, one `glReadPixels` each, two shader programs compiled from source). Their answers belong to the driver, so the first start on a driver writes them to
  `<preferences>/shadercache/<driver>-probes.bin` (the program cache's folder and file container; keyed on the driver strings, the context kind and the probes' shader text) and later
  starts read the file and skip the draws and readbacks (the context still gets `GL_FRAMEBUFFER_SRGB` switched off where the window needs it). The probes free the GL objects they make.
  Nothing is stored when a probe was forced by `P4PC_OUTPUT_ROUNDING` / `P4PC_WINDOW_SRGB`, in a CI or gate run (`P4PC_CI_*`, `P4PC_GATE_RENDERER`: a gate measures what it judges),
  on a software renderer (llvmpipe's rounding follows the thread's MXCSR), or when a probe did not complete. The log's `p4gl: startup probes measured|from the cache in N us` line
  gives the time. On Android the app's cached `SLUS_217.82` is likewise kept between starts (`P4PC_ELF_CACHE=0` copies it every time): `SLUS_217.82.id` next to it holds the disc
  image's size and modification time, its primary volume descriptor, the executable's place and a hash of 18 sampled blocks of it; a start that finds the same identity and a cached
  file of the recorded size skips the copy.

- **Where a field frame's GPU time goes at an enhanced resolution** (Galaxy S20+, Adreno 650, the Shopping District, flat out: the GPU is 100% busy at 587 MHz at every scale,
  2.8 / 5.8 / 18.9 ms per frame at `scale:1` / `scale:2` / `scale:4`, about 3.7 ms per megapixel of picture on top of a fixed 1.7 ms). Left out one class of work at a time at `scale:4`
  (a build with probe switches, same walk; 2560x1792, the pixel-bound end): every Im2D draw -9.0 ms (the HUD's ~100 small draws -4.8, the one full-screen draw that blends the last
  presented frame in -3.3), every 3D draw -8.3 ms, depth test off +2.4 ms; blending off, the destination-alpha copies (they are on the 256x256 shadow target), the draw-raster copy and the
  present blit each cost 0.4 ms or less. The camp menu costs 15% more than the field, the Skill screen 21% less: a menu is not the expensive part. One cheap thing was found: the rect-cell
  fragment shader of the scaled UI wrote `gl_FragDepth` and divided integers in every fragment, which keeps a mobile GPU from rejecting by depth early. A rectangle of one depth (all
  of the UI's) now uses a program without the depth write (the vertex shader's depth is the same value, so the pixels are the same), and the cell index is a float division
  corrected by its remainder (`tests/cell_index_test.c` runs it against the integer division for every pixel of every target size): +6% fps in the field at 4x, +14% on the Skill
  screen at 2x. Copying the presented frame into the display raster at every present (a whole-target blit) was measured too: with a double-buffered target instead of the copy the
  field gains 2 to 4% (and the mirrored sampling differs by one level in 3% of the pixels), which does not pay for the change.

- **Rect cells with the coverage in the geometry** (`P4PC_IM2D_EXACT`, on by default; `=0` keeps the cell shader's per-fragment test for A/B captures; `P4PC_IM2D_CELLSTATS=1` logs the rectangles
  of the cell draws by kind and class). At a target that is not the native cell grid (every `scale:2` and higher, `native:N`, a window smaller than the cap) each UI rectangle is drawn
  as one instance whose fragments used to test, one by one, whether the cell of their pixel lies in the rectangle (`discard`, so no early depth rejection). That set of pixels is a
  rectangle for every ratio: pixel `p` is in a cell `>= c` exactly when `p >= e(c)`, `e(c) = ceil((2*c*size - native) / (2*native))` (`tests/cell_index_test.c` runs the theorem for
  every cell edge of every target size, and the shader's float steps against the integer ones with the division perturbed by a few ulp). The exact programs draw the quad on those
  pixel edges (no tie, no tie bias), so no fragment has a coverage test or a cell index to compute to be accepted, and they are cut to what a draw needs: one colour for the
  rectangle (no colour weights), untextured / textured / frame or camera copy (sampled at the pixel, as before), no alpha test when the draw has none (nothing discards, so the GPU
  rejects by depth first), and, for a target that is a whole multiple of the cells, the cell of a pixel as `floor(p / k)`. A rectangle of one depth uses them (all of the UI's); a clipped
  canvas (widescreen) uses them for the rectangles that lie inside the clip and keeps the per-fragment test for the rest; a rectangle of a varying depth keeps the cell shader.
  Pixel-identical to the cell shader on the S20+ at 4:3, 16:9 and 20:9 at `scale:2`, and at 960x720 (a 1.5x fractional ratio): 0 differing pixels in four frames of the field and the camp
  menu each. A hardware-interpolated variant for frame copies was tried and dropped: it differs by one level in 0.1% of the pixels. Galaxy S20+ (Adreno 650), the Shopping District and the
  camp menu flat out, frames per second at the same GPU clock (the clock falls to 305 MHz when the phone is hot, so runs are compared at 587 MHz): `scale:4` 4:3 53 to 80 (the whole
  of the 6.1 ms the cell path cost over the plain path), `scale:2` 4:3 181 to 243, 16:9 149 to 186, 20:9 127 to 173; at `scale:1` the target is the native grid at every aspect (853x448 for
  16:9) and the cell path is not used, and a 16:9 picture costs the same as 4:3 (300 against 306 flips/s). Of the area the cell draws cover in the field and the menus (counted by
  `P4PC_IM2D_CELLSTATS`): 36% one colour untextured, 23% frame copies (the afterimage), 9% nearest-sampled one-colour sprites, 32% other (linear sprites, gradients).

- **Area loads** (`src/render/p4gl_raster.c`, `src/platform/files/`). A raster's pixels are converted to RGBA8 with one loop per format, a 16 or 256 entry lookup table of the
  CLUT made once per texture, and the alpha range the pass culling keeps is taken in the same pass (it was a second scan of the converted image): the bytes and the range
  are identical. `iso_read_at` reads the disc image with a positioned read (`p4_os_pread`: `pread`, `ReadFile` with an offset on Windows) instead of `fseeko` and `fread` on the
  shared stream, whose every seek dropped stdio's read-ahead. A `sceCdRead` of the mounted image is read on a thread of its own (`io_worker.c`) into a staging buffer while the
  game thread goes on, and the bytes are copied into the guest's buffer when the read's frame-boundary alarm fires, the moment the synchronous read's bytes were published
  too, so guest memory never changes asynchronously (a break copies them first, as the synchronous read had already). `P4PC_IO_WORKER=0` reads on the game thread as before.

- **Dynamic resolution** (`video.dynamic`, `P4PC_DYNRES`; optional, off by default, changes nothing unless asked for). At an enhanced resolution the render scale follows the
  GPU's time per frame (render thread timestamps) between 1 and the setting's N; see `video_presentation.md`. Nothing at the default 640x448 scale.

- **Game-thread renderer cleanups** (`src/render/p4gl_atomic.c`, `p4gl_im2d.c`, `p4gl_gl.c`; none changes a pixel or a byte of guest state). The cache of built
  meshes is found through a hash of (vertex array, triangle array, vertex count) instead of a scan of all 512 entries on every draw (the round-robin slot a new mesh is built
  into, and so what is evicted, is unchanged). A skinned upload no longer blends normals for a geometry that has none (the vertex's normal is zero; no shader reads it),
  and keeps each mesh's texture coordinates and colours, which a pose does not change, beside the entry, copied per vertex instead of recomputed, while the prelit and
  texture-coordinate bytes they came from are unchanged (compared on every upload, so a game that rewrites its prelit colours is noticed): `P4PC_SKIN_FAST=0` computes
  everything every frame as before. The Im2D bounding box and colour are computed only for a draw that is logged (`p4gl_drawlog_wanted`), and the recorded fixed-function state
  (blend, depth, cull, masks, enables) is compared with the driver's only after something recorded it.

## Izanagi's performance work in Orpheus (2026-12-05)

Six changes of Izanagi's battle and renderer performance work (`UPSTREAM.md` has the shas), ported by hand into `src/render/` and each proved against the same binary with its switch off
(the tree's own off-switch, `=0`, as in Izanagi; GPU skinning is the opposite: `=1` turns it on). The proof of every step is the same: the captures and the audio of three routes, run once with
the change on and once with it off in **one** binary (a change of the code layout moves x64 pictures by a level or two, so two builds are not comparable there), compared pixel by pixel
(`tools/p3/shots_cmp.py`) and by audio sha256; and the speed of the five benchmark scenes (`tools/p3/routes/bench/`: the dorm lounge, the camp menu, the Tartarus entrance, a Thebel corridor and a
fight at the command wheel; an earlier batch's scenes, 3000 flips between `BENCH_START` and `BENCH_END`) with the changes switched on one after the other in the same win32 binary, interleaved.

| change (switch) | Izanagi | default | pictures and audio |
|---|---|---|---|
| DATE snapshot rectangle (`P4PC_DATE_RECT`) | `74bed07a62` | on | identical |
| Im2D quad batcher, cell VAO ping-pong fix, ActiveTexture cache, instanced cell-rect merge of the render thread (`P4PC_IM2D_BATCH`, `P4PC_RT_MERGE_INST`) | `ac6fa1a53b`, `5330b43914`, `5b383f70e6` | on | identical |
| SIMD skinning (`P4PC_SKIN_SIMD`) | `1c24b0fd2e` | on | identical (bit-identical to the scalar blend, as claimed) |
| near-plane clipping, atomics and Im3D/PTank (`P4PC_NEARPLANE`) | `3a63ed4ccb`, `a338b1d0c4`, `53aae31ad0` | on | **changes pixels, as meant** (below) |
| GPU skinning (`P4PC_GPU_SKIN`; `=0` restores the CPU blend) | `dfc8a5635e`, `50b9a0f63c`, `2660e34294`, `f407736b76` | **on since an earlier batch (12/8)** (it was off here: Izanagi's default) | differs by a level or two in a few pixels (below); as close to retail frames as the CPU blend (below) |
| near-plane vertex reuse cache (`P4PC_NEAR_CACHE`, an Orpheus-only switch) and its follow-up fix 001307 | `a338b1d0c4` (taken with the clipping in an earlier batch), `947b030dc8` | on | identical (below) |
| exact Im2D ADD/SUB without a frame buffer read (`P4PC_GS_BLEND_IM2D_ZF`; 001309) | `871eafa7bd`, `27613fb0cb` | **on** | **changes pixels, closer to retail** (below) |
| native stencil for the projected model shadows (`P4PC_DATE_STENCIL`, an Orpheus-only switch; `docs/p3/GL-TRACE.md`) | (none) | **on on Windows and Linux since v0.3.3, off on Android** (not measured on a device; `=1` turns it on there) | identical (68 routes x 4 desktop targets on and off, every state line, flip and audio hash, 28 A/B captures exact) |

### Pictures and audio (one binary, the change on against off)

Routes: **ng** the New Game route (`ap_a1.txt`, 79,000 flips, 49 captures every 2,000 flips to 74,000 and every 200 from 47,800 to 50,400, audio flips 0-79,000, 126,779,452 frames), **a1b** its
continuation through the first battle (81 captures every 500 flips from 72,000 to 112,000, audio flips 70,000-112,000), **tart** Tartarus from the 4/18 save (`ap_t10.txt`, 33 captures every 2,000
flips from 3,500, audio over the run). `P4PC_TURBO=1`, hidden window, dummy audio; win32 and x64 through `lrun.sh`, Linux i386 through `rrun.sh` (<picture-host>, radeonsi). "Identical" is every
capture and the audio dump (sha256 or, where a run was cut by its time limit at another flip, `audio_cmp.py` over the common length: 0 differing samples).

| change | what the switch off was compared with | result |
|---|---|---|
| `P4PC_DATE_RECT` | win32 ng 49/49, tart 33/33, a1b 81/81; x64 ng 49/49; Linux ng 49/49, tart 33/33 | **identical**, audio identical (the unit test of Izanagi's header, 60,000 random cameras and boxes: 0 failures, was re-run here) |
| `P4PC_IM2D_BATCH` (and `P4PC_RT_MERGE_INST` with `P4PC_RENDER_THREAD=1`) | win32 ng 49/49, tart 33/33, a1b 81/81; x64 ng 49/49; Linux ng 49/49, tart 33/33, a1b 81/81; Linux ng at `P4PC_RESOLUTION=scale:2` (1280x896, the cell path) 49/49; Linux ng with the render thread on and the instanced merge on and off 49/49 | **identical**, audio identical |
| `P4PC_SKIN_SIMD` | win32 ng 49/49, tart 33/33, a1b 81/81; x64 ng 49/49; Linux tart 33/33 | **identical**, audio identical |
| `P4PC_NEARPLANE` | ng 2/49 captures differ (flip 24,000: 713 px, flip 32,000: 1 px, at most 1 level; the same on win32 and x64); tart 5/33 (flip 3,500 1-7 px; 17,500 about 11,500 px at most 9 levels, a floor light band along the bottom edge of the classroom; 23,500 about 4,600 px at most 3; 39,500 and 43,500 1-3 px at most 1; win32 and Linux alike); a1b 53/81 (flips 86,000 to 112,000, the dorm lounge: 7,500-11,600 px of the lower right, at most 2 levels; win32 and Linux alike) | **changes pictures, as meant** (a polygon across the near plane is cut, as retail's pipe cuts it, instead of being drawn from a vertex behind the camera); audio identical; accepted by the maintainer's lane |
| `P4PC_GPU_SKIN=1` | ng 29/49 captures differ by 1-94 px of 286,720 (win32 and x64 alike), tart 32/33 by 2-214 px, a1b 73/81 by 1-26 px; 90% of the differing pixels differ by 1 level, the rest by 2-7, and a few single edge pixels by up to 125 | **differs** (the vertex shader's blend is the GPU's round-to-nearest, possibly fused arithmetic, not the EE's truncating one: positions move by an ulp and a pixel on a triangle edge changes sides); audio identical; **off by default here** |

**Audio references moved on 2026-12-06 (`docs/p3/bug-classes.md` class 21):** the mixer's `pow` / `powf` / `log` / `tanhf` and the movie decoder's coefficient rounding mode are deterministic now, so every audio sha256 quoted below (and in ``BASELINES.txt` of the audio runs) is of a tree before that change and moves where a decay time, a near-full-scale sample or a Windows movie is in the window; New Game -> 4/18 is now `890935c5...` on Linux, win32 and win64 alike.

The audio sha256 of the runs equal the documented references of the trees they ran on (win32 ng `b0e93827`, x64 ng `7450e493`, Linux ng `7e2a7861`, Linux tart `50ab79f7`, win32 a1b `e6c2515c` before
an earlier batch's moves, Linux a1b `72873c71` after them: ``BASELINES.txt` of the audio runs). The a1b and Linux runs of the last two rows ran on the tree rebased onto main `ddd2891` (an earlier batch's push), the others on the
tree before it: a switch compared with itself off in one binary does not depend on it.

**The final tree, the three exact switches off together (checked 2026-12-06).** The Linux i386 build of the final tree (`p3pc-c1226015cf0c`, <picture-host>) ran the New Game route twice in one binary:
`remote-s5-remote-ng-def` (defaults) and `remote-s5-remote-ng-off3` (`P4PC_DATE_RECT=0 P4PC_IM2D_BATCH=0 P4PC_SKIN_SIMD=0`; near-plane clipping on in both, GPU skinning off in both), `P4PC_TURBO=1`, 79,000 flips,
49 captures, audio flips 0-79,000. `tools/p3/shots_cmp.py`: **49 pairs, 49 identical, 0 different**; the audio dumps are **byte-identical** (`cmp`; sha256 `b5c08648d9e7ff60b2a4e0a84fa081265d4fd69dd5ae52a3da39e16c0e879c21`,
507,117,852 bytes in both). So the three switches that are meant to be exact are exact together in the final binary, not only one at a time; the near-plane switch (which does change pictures) was on in both runs, so nothing is left
to explain. Outputs (the dumps and captures were deleted after the comparison): `<evidence>/batch-final-ng-def-vs-off3.shots.txt`, `remote-s5-remote-ng-{def,off3}.{out,env,audio.sha256}`.

### Speed (win32, a recent Intel laptop CPU, a recent NVIDIA laptop GPU, OpenGL ES through the NVIDIA driver; the PC was shared: 65-70% machine CPU in every cell)

The method of `<work>/bench/BENCH-REPORT.md`: `P4PC_TURBO=1`, `P4PC_FRAME_CPU_LOG=1`, the benchmark routes, 3000 game frames between `BENCH_START` and `BENCH_END` (the game's own flip counter),
**CPU milliseconds of the whole process per game frame** and game frames per second, **median of 3**, the configurations **interleaved** (repetition by repetition, scene by scene, one run of each
configuration in turn) in **one** binary (main `ddd2891` + these changes, `p3pc-c2eb890e3251`, `-O2`, the render thread off as in every test run). The configurations switch the changes on one after the other:
c0 everything off (Orpheus as it was; the cell VAO fix and the ActiveTexture cache have no switch and are in every column), c1 + DATE rect, c2 + Im2D batcher, c3 + SIMD skinning, c4 + GPU skinning,
c5 + near-plane clipping. A single cell moves by +-30% with the load (an earlier batch: the same); the ratio to c0 of the same repetition is the steadier number. These 90 runs were taken
(13:06-14:02) before the maintainer paused local runs; **the final default configuration (c3 + near-plane clipping, GPU skinning off) was not measured as a column of its own** (a second matrix, c0 against
c3 and against that configuration, started at 14:27 into a machine another job was starving (3-5x lower frame rates in every cell) and was stopped at 14:40, its runs deleted): read it off
c3 and c5 (c5 is c3 with the GPU skin switched on and the near plane on). **Not measured: the win32 timing with the render thread on beyond two repetitions of three scenes, the x64 timing and any
timing on the final tree's own binary (paused).**

| scene | c0 off | c1 +DATE | c2 +batch | c3 +SIMD | c4 +GPU skin | c5 +near plane |
|---|---|---|---|---|---|---|
| lounge | 530 fps, 1.60 ms | 667 fps, 1.23 ms | 674 fps, 1.18 ms | 762 fps, 1.12 ms | 476 fps, 1.70 ms | 423 fps, 2.01 ms |
| Tartarus entrance | 339 fps, 2.52 ms | 340 fps, 2.61 ms | 386 fps, 2.32 ms | 398 fps, 2.22 ms | 388 fps, 2.23 ms | 398 fps, 2.22 ms |
| camp menu | 497 fps, 1.72 ms | 501 fps, 1.74 ms | 510 fps, 1.67 ms | 459 fps, 1.83 ms | 486 fps, 1.77 ms | 440 fps, 1.99 ms |
| Thebel corridor | 332 fps, 2.68 ms | 355 fps, 2.39 ms | 414 fps, 2.12 ms | 419 fps, 2.09 ms | 358 fps, 2.51 ms | 352 fps, 2.51 ms |
| fight, command wheel | 208 fps, 3.70 ms | 186 fps, 4.61 ms | 233 fps, 3.88 ms | 256 fps, 3.48 ms | 255 fps, 3.59 ms | 232 fps, 3.95 ms |

CPU per frame relative to c0 of the same repetition (median of the 3 ratios; below 1 is faster):

| scene | c1 | c2 | c3 | c4 | c5 |
|---|---|---|---|---|---|
| lounge | 0.86 | 0.85 | 0.72 | 1.05 | 1.25 |
| Tartarus entrance | 1.05 | 0.92 | 0.90 | 0.90 | 0.91 |
| camp menu | 1.01 | 0.97 | 1.06 | 1.02 | 1.15 |
| Thebel corridor | 0.93 | 0.85 | 0.80 | 0.94 | 0.99 |
| fight, command wheel | 1.10 | 0.90 | 0.87 | 0.84 | 0.92 |
| all 15 runs | 0.98 | 0.92 | 0.89 | 1.00 | 1.00 |

Reading it (the honest version; the machine was shared, 65-70% busy, and one cell moves by +-30%):

* **c0 to c3, the three changes that leave every pixel alone (DATE rect, Im2D batcher, SIMD skinning): about 11% less CPU per frame** (median ratio 0.89 over the 15 scene-and-repetition pairs; 0.72 in the lounge,
  0.80 in the Thebel corridor, 0.87 in the fight, 0.90 at the Tartarus entrance, and nothing in the camp menu, 1.06 within the noise), i.e. 20-37% more game frames per second in those four scenes. Not a doubling: the local machine's
  GL driver and GPU are fast (the GPU's 3D engine takes 0.3-0.8 ms of a frame, PDH 1 Hz samples) and Izanagi measured them on a phone, where the same calls are dearer.
* **The batcher** is the step with a steady gain (c1 to c2: 0.96 of the CPU per frame, fps +10% in the corridor and the entrance); with the render thread on it cuts the records sent to the driver by 6-7% per frame
  (`P4PC_RENDER_THREAD_STATS=1`: fight 1951 to 1831, camp menu 1702 to 1577), the thread's own merging of strip runs having done most of the work before (106 driver calls a frame saved in the camp menu before, 0 after:
  the batches replace the runs).
* **The DATE rectangle** does nothing on this GPU: the whole-target copy it replaces is 1.1 MB at 640x448, free for a recent NVIDIA GPU (GPU 3D ms in the fight 0.77 to 0.74), and the bounds of a skinned mesh cost a pass over its
  vertices in the game thread (the fight is 1.10 of c0 in this step, noise included). It is a phone's change (Izanagi: 11.8 to 5.6 ms a flip on an Adreno 650 at 2x) and is kept because it is exact and costs nothing there.
* **SIMD skinning** 0.97 of c2 overall, 0.87 in the lounge, 0.90 in the fight.
* **GPU skinning (c4) is not a gain here**: 1.03 of c3 (1.20 in the lounge and the corridor, 1.03 in the fight): the CPU still makes the bone matrices, compares the guest's source arrays every draw and uploads a palette,
  while the CPU blend it replaces is already SIMD. Together with its divergence that is why it is off by default; a phone, where the blend was 8-11% of the game thread, is where it was written for.
* **Near-plane clipping costs CPU** (c4 to c5: 1.08 overall, 1.20 in the lounge, 1.13 in the camp menu, 1.10 in the fight; with the render thread on, two repetitions: lounge 1.40 to 2.24 ms, camp menu 2.01 to 2.61,
  fight unchanged). A draw whose bounds reach the camera plane is confirmed vertex by vertex every frame and, when a vertex is behind the plane, its triangles are gathered, cut and uploaded again (`a338b1d0c4` keeps the vertex
  copy: that **is** Izanagi's queue entry 001294, the vertex reuse cache, and c5 already had it: corrected in an earlier batch, below, where it is switched off and measured). Still 2.0 ms a frame at worst in these scenes, against the 33 ms of the game's own 30 frames a second.


Not taken: the EE division and square root through the host's FPU on AArch64 (`be69c2d047`, 001303: for a future Android build, bit-identical there by Izanagi's tests, nothing to do on x86).
(The near-plane vertex reuse cache listed here by an earlier batch was in the tree already: see an earlier batch below.)

### (2026-12-06): the near-plane vertex cache, 001307, the exact Im2D ADD/SUB (001309)

Izanagi main moved from `14a6ea3990` to `2a786bcb2e`. The three entries of its lead that touch the renderer, measured here the same way as above (one binary, the change on against off; Linux i386 on <picture-host>
`rrun.sh`, radeonsi, `P4PC_TURBO=1`; Windows under Wine on <shared-host>/<build-host>; the timing on the local machine, win32, `P4PC_TURBO=1`, interleaved, `omon.py` + `P4PC_FRAME_CPU_LOG=1`).

**The near-plane vertex reuse cache was already in Orpheus.** Izanagi's queue entry 001294 is `a338b1d0c4` ("Draws across the camera plane copy the mesh's vertices instead of filling them again": `cpuVerts` in
`clip_near_prepare`), which an earlier batch took together with the clipping (`5c73301`); `UPSTREAM.md` said "not taken" because it was waiting for 001307's fix, and the cache is the only change of Izanagi's atomic renderer since
`14a6ea3990` other than that fix. So **an earlier batch's near-plane timing (the +0.6-0.8 ms of the lounge, the camp menu and the fight, c4 to c5 above) already included the cache**; what is new here is the cache switched off.
What was taken now: **001307** (`947b030dc8`: the start values of the position bounds in `fill_vertices` written out as six stores instead of a loop) and an Orpheus-only switch, **`P4PC_NEAR_CACHE=0`** (Izanagi has none: the
vertices of every draw across the camera plane are filled again, as before `a338b1d0c4`; `P4PC_NEARPLANE=0` turns the whole clipping off).

*001307 is not a bug fix for any build of ours.* Apple clang turned the loop of constant stores into a call of `memset_pattern16`, which Izanagi's CRT guard rejects in game code (both macOS jobs of its public build failed
on it); the values were right. LLVM's loop-idiom pass emits that call only for Darwin targets. Checked on the three compilers this tree builds with: `fill_vertices` as it was (`1341ba1`) compiled at `-O2` with
i686-w64-mingw32 clang (llvm-mingw 20261006), x86_64-w64-mingw32 clang and the Linux i386 clang 19.1.7 of the <build-host> container: `llvm-nm` shows no `memset_pattern16` (only the `memcpy`/`memset` calls of the
normal/UV copies), before or after the change. No Orpheus build ever read unwritten bounds, no picture was ever wrong because of it, so there is no `bug-classes.md` entry. (In `clip_near_prepare` the local bounds are not
written when the cache hits; nothing reads them: the entry's own bounds, made at its build, are what the camera-plane test uses.)

| switch | Linux i386 (<picture-host>, radeonsi), same binary `p3pc-6d69a1fe9777`, on against off | audio sha256 | Windows under Wine (`newgame-4-18-exit.route`, 53,529 flips, state log, `--draw`) |
|---|---|---|---|
| `P4PC_NEAR_CACHE` | ng **49/49** identical, a1b **81/81**, tart **33/33** | ng `b5c08648d9e7ff60...`, a1b `72873c71b692ba85...`, tart `2d6fa37c6653e72c...`: identical in each pair; ng and a1b equal the Linux references of `bug-classes.md` / this page (the tart window here, audio flips 0-77,000, is not the one of the reference) | win32 (`p3pc-338732e8e636`): 74 steps, largest flip difference 0, **1740 of 1740 state-log lines identical**, audio `b5ccf270aaab...` in all three runs (the an earlier batch `w32a` reference) and the 5 route captures byte-identical; **win64** (`p3pc-x64.exe` of the same commit): the same 74 steps and 1740 lines, audio `25435ad8e8db...` (the an earlier batch `w64a` reference), 5 captures byte-identical |
| `P4PC_GS_BLEND_IM2D_ZF` (below) | ng 34/49 captures differ, a1b 78/81, tart 32/33; at most 4 levels | identical | win32 and win64: state lines and audio identical, the 5 captures differ (llvmpipe, 9-64% of the pixels, at most 3 levels) |

The cache is a cache: pixel-identical and audio-identical on all three routes, the Windows state identical. The x64 guards of the build of this tree (`f7385c6`, <build-host>; `<evidence>/rbuild-x64-guards.txt`) are green:
`seam_calls` 172 sources 0 findings, `check_translation_arity` 0 short, `check_abi` 4 findings 4 accepted 0 new, `check_alias_rows` 1348 aliases 0, census equal to `config/port64w_census.txt` (403 units), no-FMA 0 fused in 675
files, UB guard "no function falls off its end in 403 files", **CRT guard ok** (it was "the known `asinf` row only" in an earlier batch's list).

*The final tree (`57a1b32`: ZF on by default, rebuilt on <build-host> and for win32).* Linux i386 ng, <picture-host>: defaults against `P4PC_GS_BLEND_IM2D_ZF=0` **34/49** captures differ (first at flip 8,000, 777 px: the same flips and counts as the
ZF=1 run of the first binary), defaults against `P4PC_NEAR_CACHE=0` **49/49 identical**, audio `b5c08648d9e7ff60...` in all three; win32, the lounge of 4/21: defaults = `ZF=1` and `ZF=0` = the first binary's `ZF=0` in all 14 captures (so the default is the on switch);
win32 under Wine (`p3pc-3bbe53c69619`, the state route): the three runs were cut by the 1,500 s limit on a loaded <build-host> at different points, the **1,485 state-log lines they share are identical** (defaults, `ZF=0`, `NEAR_CACHE=0`; the `ZF=0` run
went on to the end: 74 steps, 1,740 lines, audio `b5ccf270aaab...`). The x64 guards of the final commit are green again (`seam_calls` 172 sources 0 findings, `check_translation_arity` 0 short, `check_abi` 4 accepted 0 new, census, no-FMA fused 0, UB, CRT).

**Speed of the cache and of the clipping** (win32 `p3pc-338732e8e636`, the local machine shared, 6 repetitions of 3 scenes x 3 configurations, 3000 game frames each, CPU ms per game frame, median of the 6 ratios to the default
configuration of the same repetition; `<evidence>/pratio.py`, runs `t1`, `t2`, data in `<evidence>/timing/`): c0 = cache off, c1 = defaults, c2 = near-plane clipping off.

| scene | c1 defaults (cache on) | c0 cache off | c2 clipping off |
|---|---|---|---|
| lounge | 1.38 ms | 1.48 ms, **x1.03** | 0.96 ms, x0.78 |
| camp menu | 1.45 ms | 1.48 ms, x1.03 | 1.35 ms, x0.96 |
| fight, command wheel | 3.06 ms | 3.12 ms, x1.02 | 2.85 ms, x0.93 |
| all 18 pairs | | **x1.02** | x0.91 |

**The cache saves 2-3% of the CPU of these scenes (about 0.04 ms), which is within what one cell moves by; the clipping itself costs 0.42 ms in the lounge, 0.21 ms in the fight, 0.10 ms in the camp menu with the
cache on.** The cost is not the vertex fill the cache removes but the gather, cut and upload of the clipped triangles on every frame a draw crosses the plane (a cache of the clipped copy, keyed on the draw's matrix, would be the next step: not
done). Still far below the 33 ms of a game frame.

**The exact Im2D ADD/SUB (001309; Izanagi `871eafa7bd`, `27613fb0cb`; `P4GL_GSBLEND_ZF_STMT` in `src/render/p4gl_gsblend.h`).** The GS blends ALPHA_1 0x48 / 0x68 (ADD, source alpha / FIX) as `Cd + ((Cs * A) >> 7)` and
0x42 / 0x62 (SUB) as `Cd - ((Cs * A + 127) >> 7)`, in whole 8-bit steps with the shift flooring; the GL blend (`GL_SRC_ALPHA, GL_ONE`) weighs in float and rounds, so every glow, flash, fade and HUD gradient is about
half a level too bright. Izanagi computes the product in the fragment shader (`t = min(255, (Cs * A) >> 7)`, written as `(t + 0.25) / 255`) and adds it with the fixed-function `GL_ONE, GL_ONE`
(`GL_FUNC_REVERSE_SUBTRACT` for SUB): no frame buffer read, no copy, no extra pass. Its exhaustive test over all 16,777,216 `(Cs, A, Cd)` triples gives 0 mismatches for ADD and SUB on a round-to-nearest target and ADD exact,
SUB not, on a truncating one (llvmpipe). What was ported is that slice only (the rest of Izanagi's `p4gl_gsblend.h` and `exact_blend_on()` belong to the TV world's blend `8cc0b3dc57`, not taken): the shader statement
(`p4gl_gsblend.h`), the program variants (`sZfProgs`: the plain, clipped-canvas and rect-cell programs rewritten by `zf_fragment_source`, the destination-alpha-test programs carry the statement themselves), the two uniforms, the
selection in `im2d_gs_blend` (ADD/SUB only; FIX 0 and 128 stay on the GL blend as in Izanagi; AA lines excluded) and the blend override in `im2d_draw` (batched quads draw through the same path). Added here: the programs are built
at init and prewarm, and a driver that refuses one falls back to the GL blend for good. **Default on, `P4PC_GS_BLEND_IM2D_ZF=0` restores the GL blend.**

*It is closer to retail on P3* (the maintainer's rule is to match retail; `<evidence>/zf-vs-retail-p3.txt`, `zf-hud-crop-lounge421.png`). Retail frames: the PS2 game under Izanagi's `p4hook` with PCSX2's **software GS** (the
GS's own arithmetic; an earlier batch's setup `<work>/batch/`: savestates `lounge421.p2s`, `b2-lounge511.p2s`, or a LOAD GAME of the Orpheus fixture card by blind presses, `--gs-at`), the Orpheus fixtures loaded in the same
scenes (`routes/load_slot1.route`, win32 exe on a recent NVIDIA GPU, hidden, one run at a time, flips 1200-1800 after the load), the same binary with `P4PC_GS_BLEND_IM2D_ZF=0` / `1`. The retail screenshot is the display's 640x480
(the 448 lines stretched); it is resized to 640x448 (bilinear), which costs exactness at edges but not the mean of a smooth gradient, so the measure is taken on **the pixels ZF changes** (CHG: 26,000-27,000 px, 9% of the
frame, the calendar widget's gradient and the dark vignette of the top half) and on their smooth part (SMOOTH: 5x5 spread of at most 6 levels, 8,500 px). bias = mean(Orpheus - retail) over the three channels:

| scene (retail frame / Orpheus flip) | region | GL blend (ZF off): bias, MAD, within 1 level | ZF on: bias, MAD, within 1 level |
|---|---|---|---|
| lounge 4/21 evening | CHG 26,048 px | +1.31, 1.87, 35.6% | **+0.35, 1.26, 67.3%** |
| | SMOOTH 8,476 px | +1.18, 1.22, 43.3% (1.0% exact) | **+0.26, 0.40, 93.7%** (31.6% exact) |
| | whole frame | MAD 1.81 | MAD 1.76 |
| lounge 5/11 evening | CHG 26,108 px / SMOOTH 8,476 px | +1.32, 1.91 / +1.18, 1.22 | +0.36, 1.30 / +0.26, 0.40 (93.7% within 1) |
| lounge 6/6 evening | CHG 27,348 px | +0.96, 2.09, 34.5% | +0.02, 1.53, 64.6% |
| | SMOOTH 8,555 px | +1.17, 1.23, 43.3% | +0.24, 0.41, 93.6% |
| Tartarus entrance 4/22 (Dark Hour; animated scene, only partly aligned: whole-frame MAD 8-9) | CHG 71,009 px | -0.16, 10.54, 5.1% | -0.92, 10.33, 8.4% |
| | calendar gradient (smooth part, 1,176 px) | +1.60, 2.22, 28.9% | +0.76, 1.80, 46.9% |
| camp menu 4/21 | CHG 1,947 px (the scrolling "MAIN" strip) | not comparable (animation phase) | not comparable |

In the three lounge scenes, where retail and port show the same picture, the GL blend is 1.2-1.3 levels brighter than retail's frame in the layer ZF changes and ZF brings it to +0.0..+0.4; in the smooth part 94% of the pixels
are within one level of retail (43% with the GL blend) and a third are exact. What is left is +-1 (retail's dither and the resize are the candidates; not examined). The Tartarus entrance and the camp menu do not
align well enough to say more than that the smooth gradient of the calendar widget is also closer there (MAD 2.22 to 1.80 at flip 1200, 3.42 to 3.07 at flip 1800) and that the bias of the whole changed set there is dominated
by scene content that differs. Izanagi's own numbers for the same change on P4 (against retail frames: rain 2.35 to 1.93 MAD, field 0.68 to 0.46, 17 of its 26 NVIDIA pins moved) point the same way.

*What moves.* With the default on, Linux i386 / radeonsi, the three routes: ng 34 of 49 captures differ from ZF off (777 to 180,516 of 286,720 px), a1b 78 of 81, tart 32 of 33, **at most 4 levels, the mean of the changed
pixels 0.5 to 1.0 level darker** (the New Game name entry's text glow at flip 8,000, the movie's fade at 12,000, the lounge's HUD gradient and vignette from 16,000 on, the Dark Hour at 49,200: every ADD/SUB layer), audio and
state identical (`<evidence>/lx-*-def-vs-zf.shots.txt`; crops `<evidence>/lx-zf-ng-*.png`, reference | ZF | difference x16; the frames of the retail comparison in `<evidence>/frames/`). Pictures of earlier builds are therefore not comparable with the
default pixel for pixel: **the references for later A/Bs are the default's captures, the old ones are `P4PC_GS_BLEND_IM2D_ZF=0`'s** (no capture hashes are kept in the repository; the audio references of `bug-classes.md` do not move).
On Linux llvmpipe (Wine) the same switch moves 9-64% of a route capture by at most 3 levels, as Izanagi says SUB is not exact on a truncating target.
The other program variants were run too (win32, the lounge of 4/21 at flip 1500, the final binary, ZF on against off): the rect-cell programs at `P4PC_RESOLUTION=scale:2` (1280x896: 104,212 px move, 4 x the 26,048 of scale 1, at most 3 levels, mean -0.95) and the
clipped-canvas programs at `P4PC_ASPECT=16:9` (853x448: 25,977 px; 1706x896 with scale:2: 103,940 px): the same layers by the same amounts, no black or broken frame.

*Speed* (win32 `p3pc-3bbe53c69619`, 4 repetitions x 3 scenes, run `t3`; plus 3 repetitions of the first binary, `t1`): CPU per game frame, ZF on against ZF off, median of the per-repetition ratios: the first binary, ZF on / off 1.05 in
the lounge, 1.06 in the fight, 1.01 in the camp menu; the final binary, off / on 0.92 in the lounge (so on / off 1.09), 1.00 in the fight, 1.01 in the menu. **ZF costs at most about 0.1 ms of CPU a frame in the lounge (+5 to +9%
of 1.3 ms: two more blend-state calls and a uniform per ADD/SUB draw), about nothing in the fight and the menu**; Izanagi measured +0.7 to +2.7% of the GPU frame on a phone.

**Not taken from this stretch of Izanagi's history.** 001310 (the 60 frames a second default of the delta-time mode, `5437f39b19` reverted by `f5c4f515a2`, `2a786bcb2e`): **not taken (60 fps is a proposed enhancement
awaiting a decision)**; the output of Orpheus is the game's own and retail runs at 30. 001308 (`0d87761b2f`, `P4PC_GATE_LIMITS` on every hardware-gated test): irrelevant, it is the CMake environment of Izanagi's
`tests/` (Orpheus builds no such tests; `parked/p4/tests` are the Persona 4 ones). 001082 (`4b6a0c1787`, `9ce05cbf7e`, `c40060d84e`, `92c38e5e23`: the Linux AArch64 lane and its census baseline retired): irrelevant, Orpheus has
no AArch64 Linux lane and only `config/port64w_census.txt` (an Android build would be a new lane anyway).


### (2026-12-08): GPU skinning against retail frames, and the streaming ring (OVERHEAD-PLAN.md section 6 rows 3 and 5)

**GPU skinning is on by default now** (`P4PC_GPU_SKIN=0` restores the CPU blend of `skin_upload`) **and every per-draw upload of the skinned, clipped and Im2D draws goes through a persistent mapped ring**
(`src/render/p4gl_ring.c`; `P4PC_STREAM_RING=0` restores `glBufferData`). The first is decided by retail frames, the way the exact Im2D blend was (above); the second is pixel-identical by construction and measured on its tails.

#### GPU skinning against retail P3 frames (row 3)

*Method.* The retail frame is the PCSX2 **software GS** under Izanagi's `p4hook` (an earlier batch / an earlier batch's setup: `<work>/batch`, hidden, one run at a time), taken at its **native 640x448** (`--timeline DIR --interval 2`: one PNG
of the GS frame buffer every second vsync, no resize: the 640x480 screenshot of `--gs-at` is a stretched copy and blurs exactly the edge pixels this question is about). The scenes are the **battle command wheel**, where the
party stands close to the camera (the protagonist is 200 px tall): an earlier batch's retail savestates at nine command wheels (six of the 4/22 fixture's fights 0-5, three of the 4/30 fixture's fights 0 and 2; `tools/p3/oracle/btlroute.py` routes with the retail RNG injected, so
the same foes, the same units' state), the port frames of the same wheel from the same route (win32 exe of `f1b3a77`, `P4PC_TURBO=1`, hidden, **`P4PC_GPU_SKIN=0` and `=1` in the same binary**, 64 consecutive flips each, a `shot`
and a `sleep 1` per flip), and the lounge of 4/21 (a hero standing, `lounge421.p2s` and the fixture). Each retail frame is paired with its port flip: the offset of the lowest whole-frame mean difference, one per wheel, checked on ten retail frames of the wheel (the same offset in 10 of 10 of them for five wheels, in 8 and 7 of 10 for two more, and in 5 and 3 of 10 for the two 4/30 fight-0 wheels, where the units barely move and every offset fits: the ratio of the next-best to the best offset's difference is 1.00-1.01 there). Not used, because no port flip matches any retail frame of them (the unit poses never agree, whole-frame differences of 16-51 levels): the first wheel of the 4/22 fight 0 (`f2_900`), and the 4/30 fight 1 and the 4/30 wheels that the port's route never reached (it stops after the first wheel when a roll differs). `D` = the pixels where the CPU- and GPU-skinned port frames
differ (any channel); the question is which of the two is nearer to the retail pixel there. Tools and outputs: `<evidence>/retail-skin/` (`skin3.py`, `match.py`, `lounge_skin.py`, `skin3_final.txt`, the routes).

| scene (retail state / port wheel) | pairs | D pixels | CPU closer | GPU closer | MAE on D: CPU / GPU |
|---|---|---|---|---|---|
| 4/22 fight 1, wheel 1 (`fm1b_765`) | 57 | 539 | 131 | 150 | 3.23 / 3.76 |
| fight 2, wheel 1 (`fm2b_2131`) | 57 | 542 | 129 | 159 | 3.46 / 3.51 |
| fight 3, wheel 1 (`fm3b_737`) | 57 | 371 | 107 | 97 | 7.29 / 7.69 |
| fight 4, wheel 1 (`fm4b_1283`) | 57 | 248 | 79 | 55 | 17.26 / 17.30 |
| fight 5, wheel 1 (`fm5b_725`) | 57 | 351 | 98 | 92 | 3.26 / 3.37 |
| fight 0, wheel 2 (`fr0_1533`) | 64 | 432 | 72 | 151 | 9.52 / 8.93 |
| 4/30 fight 0, wheel 2 (`f430e0_1075`) | 61 | 409 | 111 | 102 | 26.82 / 26.78 |
| 4/30 fight 0, wheel 3 (`f430e0_1389`) | 64 | 309 | 77 | 72 | 23.86 / 25.22 |
| 4/30 fight 2, wheel 2 (`f430e2_1769`) | 64 | 503 | 90 | 163 | 5.84 / 5.96 |
| **all nine** | 538 | **3,704** | **894** | **1,041** | **10.02 / 10.22** |
| lounge 4/21 (70 retail frames, 19 distinct port frames, the hero standing) | 70 | 178 | 24 | 70 | 5.84 / 5.21 |

(MAE = mean over the three channels of |port - retail| on the D pixels; "closer" counts the pixels where one path's largest channel error is strictly smaller; the other 1,769 D pixels are ties.) **Whole frame: the mean
absolute difference from retail is 5.8606 levels with the CPU blend and 5.8607 with the GPU blend** over 154 million pixels: the paths differ in 0.002% of them. **Reading it:** by pixel count the GPU blend is nearer to retail in 54% of the
non-tie D pixels (block bootstrap over 72 blocks of 8 consecutive frames: 0.538, 95% interval 0.510-0.568; the plain sign test says p = 0.001, which is too small because neighbouring frames share their edge pixels); by mean error on D
the CPU blend is nearer by 0.20 level (interval -0.04 to +0.43: includes zero), and the pixels where the two paths differ by two levels or more (162 of them) show the same split (GPU nearer in 82, CPU in 69, mean error 22.8 against 17.8). Those
are the single edge pixels that change sides with a position that moves by an ulp; retail snaps its vertices to 1/16 pixel, so neither path has a reason to be nearer and neither is. **Neither is measurably farther from retail than the other, so
GPU skinning is the default**, as the maintainer's rule for the exact Im2D blend decided it (the closer one wins; a tie goes to the one that costs less). The picture moves by 1-2 levels in a few pixels against the old default (the numbers of the
table above, `P4PC_GPU_SKIN=1` row: ng 29 of 49 captures, tart 32/33, a1b 73/81): **the references of later pixel A/Bs are the default's captures, the old ones are `P4PC_GPU_SKIN=0`'s**. State and audio are identical (the
skinned vertices only change the pixels).

#### The streaming ring (row 5)

*What it replaces.* Every skinned draw (`skin_upload`: 12-58 KB, `GL_DYNAMIC_DRAW`), every draw across the near plane (`clip_near_prepare`: vertices and indices, `GL_STREAM_DRAW`), every GPU-skin bone palette (`skin_palette_bind`: up to 16 KB, `GL_STREAM_DRAW`)
and every ordinary Im2D draw (the vertices, and the 16-bit indices of a list) called `glBufferData` on a buffer the previous frame's draw still reads: the driver gives the name a new allocation each time (orphaning), which is the call that
took 0.4-1.7 s on Mesa/radeonsi when the iGPU was busy (OVERHEAD-PLAN.md 0.3, cause 2). **What it does** (`src/render/p4gl_ring.c`): one 16 MB buffer made once with `GL_EXT_buffer_storage` (ES) / `ARB_buffer_storage` (GL 4.4)
(`GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT`) and kept mapped; an upload is a `memcpy` into the next free bytes of it, the vertex attributes (five or four `glVertexAttribPointer`s) and the index offset of `glDrawElements` / a
`glBindBufferRange` for a palette point at the copy; each frame ends with a fence, and a write that would reach bytes of a frame the GPU has not finished waits for that frame's fence (`P4PC_STREAM_RING_MB`, default 16;
the most one frame has put is 0.9 MB, so the wait never happened in any run below). The allocation is the game thread's (a virtual position that only grows, so the same offsets whether or not there is a render thread); the copy is made by the thread that owns the
context, with the render thread on as a record in order with the draws (`OP_RINGPUT`, `RPC_RINGINIT`, the fence at the chunk that ends the frame: `p4gl_rt.c`). An upload that does not fit (larger than a fourth of the ring, or a frame that
has used it all) and a context without buffer storage fall back to `glBufferData` as before, per call. Not converted: the rect-cell and line paths of Im2D, Im3D and PTank (`P4PC_GLSTATS` counts them: a few draws a frame in the bench scenes), the one-time builds
of static geometry. **`P4PC_STREAM_RING=0` turns it off.**

*Pixel-identical, checked* (the bytes the GPU reads are the bytes `glBufferData` got; the draws differ only in where they read them): same binary, `P4PC_STREAM_RING=0` against `=1`, the first battle wheel of the 4/22 fight 3 (60 consecutive frames) and the lounge of 4/21
(3 frames), win32 / NVIDIA, with the CPU blend and with the GPU blend: **0 differing pixels in all 126 pairs**; the same wheel under Wine on llvmpipe (desktop GL 3.3 core, <shared-host>, the exe of the final code): 60 of 60 identical with each skin mode; the lounge on Linux / Mesa radeonsi (<picture-host>): 2 of 2 identical; across a replaced GL context (`P4PC_TEST_CONTEXT_LOSS=1600`, the ring made again, buffer 3 -> 4), Linux llvmpipe, render thread on and off: 3 of 3 captures identical to the run with no loss; **the guard routes** (ring off against on in one binary, the new default's GPU skinning in both, `tools/p3/shots_cmp.py`): **ng 49 of 49 captures identical** (Linux / Mesa radeonsi, <picture-host>, `P4PC_TURBO=1`, the audio hash equal; the run is cut by its limit at the same point), **a1b 81 of 81** (win32), tart not run for the ring (the local slot queue ran out the lane's time box; the ring's other guards are above); the matrix's smoke set (the New Game route and the Tartarus visit, Linux / win32 / win64) is identical to the control's: `PREPUSH PASS` (`<evidence>/prepush-20261208-153655-b868f53/`).

*Cost and tails, Linux / Mesa radeonsi* (<picture-host>, the Radeon Renoir iGPU, shared with Izanagi's games; the Thebel corridor of `bench/c-corridor.route`, real time, the render thread on (the player default), 3,000-flip windows, two games at once on the same iGPU
so that both see the same load; `tools/p3/perf/flipstats.py` numbers, `<evidence>/lx/`). Three repetitions of the four configurations of one binary (`P4PC_GPU_SKIN` 0/1 x `P4PC_STREAM_RING` 0/1), game-thread CPU per frame (mean, ms):

| configuration | rep 1 | rep 2 | rep 3 | mean |
|---|---|---|---|---|
| CPU skin, `glBufferData` (the old default) | 2.94 | 3.54 | 2.74 | 3.07 |
| CPU skin, ring | 2.54 | 3.04 | 2.49 | 2.69 (-12%) |
| GPU skin, `glBufferData` | 2.72 | 2.45 | 2.50 | 2.56 (-17%) |
| **GPU skin, ring (the new default)** | 2.67 | 2.35 | 2.37 | **2.46 (-20%)** |

The 12 runs had **no frame over 100 ms** (max 66.6 ms) and none of the 0.4-1.7 s calls of an earlier batch's runs: those stalls did not come back in these 40 minutes (they were 1 run of 2 in an earlier batch's corridor runs and are load-driven: not reproduced is not gone).
The one episode, a pair at repetition 2 (GPU skin, ring off and on at the same time: 174 and 160 frames over 34 ms, p99 35.5 and 36.3 ms, max 52 and 67 ms), hit both games alike: the host, not the call. So **the tails of a quiet iGPU do not tell the configurations apart; the contended runs below do.**

*Under contention: every `glBufferData` timed.* A second game flat out (`P4PC_TURBO=1`) on the same iGPU, the measured run in real time with **the render thread off and `P4PC_GL_HITCH_TRACE`** (every GL call of 1 ms or more, on the thread that makes it), the corridor again,
two repetitions of the four configurations (`glsum.py`; calls of 1 ms or more in a whole run, 190 s):

| configuration | repetition 1: `glBufferData` calls >= 1 ms (total, largest) | frames over 50 ms / max wall | repetition 2 |
|---|---|---|---|
| CPU skin, `glBufferData` | 120 (210 ms, 4.3 ms) | 0 / 35.7 ms | 2 (3.7 ms, 1.9 ms), 0 / 33.4 ms |
| CPU skin, ring | **0** | 1 / 50.6 ms | **0**, 0 / 34.0 ms |
| GPU skin, `glBufferData` (the palettes) | 355 (824 ms, **34.0 ms**) | 8 / 76.8 ms | 2 (3.3 ms, 2.2 ms), 0 / 33.5 ms |
| GPU skin, ring | **0** | 0 / 36.9 ms | **0**, 0 / 33.6 ms |

An earlier run of the first row (the files were overwritten by the repeat) had 1,167 such calls, 2,292 ms in all, the largest 29.7 ms (wall p99 35.9, p99.9 57, max 70 ms). **Every `glBufferData` of a millisecond or more in these runs was an upload this change moves into the ring, and with the ring on there is none**
(8 of 8 ring runs: 0). The calls that remain at 1 ms or more are texture uploads (`glTexImage2D` 590 and `glTexSubImage2D` 616 in each run: the loads at the start of the areas) and the swap. What the table cannot say is what a 1.7 s stall costs a player: none came, and the two
repetitions differ more (a quiet second one) than the configurations do; the mechanism (the orphaning call, 1-34 ms here, which the ring does not make) is shown, the rate on the maintainer's PC is not.

*Windows / NVIDIA* (win32 exe, `P4PC_TURBO=1`, `P4PC_GLFINISH=0`, the flip trace's `QueryThreadCycleTime` column, two repetitions, one cell moves by +-30%): game-thread cycles per frame relative to the old default, lounge / corridor: ring alone 0.85 / 0.93,
GPU skin alone 0.97 / 1.04 (an earlier batch's result: no gain on the local machine), **both (the new default) 0.84 / 0.92**. The driver here does not orphan expensively; the ring still removes the call and the vertex copy it implied.

*Instructions per frame* (perf on <shared-host>, Linux i386, flat out with draws, game thread, the 3,000-frame windows of the bench scenes; an earlier batch's method): 

| scene | configuration | runs | skinning / transforms | rendering (p4gl) | game-owned | libc / libm | GL driver (llvmpipe) | whole thread | cycles (whole thread) |
|---|---|---|---|---|---|---|---|---|---|
| lounge | CPU skin, glBufferData (the old default) | 1 | 0.395 | 0.861 | **2.086** | 1.770 | 7.66 | 11.56 | 12.12 |
| lounge | GPU skin, glBufferData | 1 | 0.203 | 0.822 | **1.853** | 1.780 | 7.68 | 11.34 | 11.69 |
| lounge | CPU skin, ring | 1 | 0.409 | 0.836 | **2.142** | 1.858 | 7.29 | 11.32 | 11.64 |
| lounge | GPU skin, ring (the new default) | 1 | 0.166 | 0.814 | **1.862** | 1.836 | 7.75 | 11.47 | 11.96 |
| Thebel corridor | CPU skin, glBufferData (the old default) | 1 | 1.160 | 0.406 | **3.360** | 3.158 | 13.83 | 20.40 | 21.03 |
| Thebel corridor | GPU skin, glBufferData | 1 | 0.418 | 0.479 | **2.832** | 3.465 | 16.46 | 22.83 | 24.58 |
| Thebel corridor | CPU skin, ring | 1 | 1.187 | 0.395 | **3.337** | 3.153 | 13.94 | 20.49 | 21.52 |
| Thebel corridor | GPU skin, ring (the new default) | 1 | 0.400 | 0.482 | **2.720** | 3.295 | 15.85 | 21.93 | 23.20 |
| fight (wheel) | CPU skin, glBufferData (the old default) | 1 | 2.203 | 0.830 | **5.446** | 5.789 | 23.39 | 34.75 | 31.11 |
| fight (wheel) | GPU skin, glBufferData | 1 | 0.621 | 0.860 | **4.003** | 5.852 | 26.06 | 36.06 | 35.61 |
| fight (wheel) | CPU skin, ring | 1 | 2.239 | 0.835 | **5.532** | 5.693 | 24.09 | 35.45 | 33.39 |
| fight (wheel) | GPU skin, ring (the new default) | 1 | 0.566 | 0.773 | **3.775** | 5.363 | 23.25 | 32.49 | 30.16 |

(M instructions per frame of the game thread by category; one run per cell, perf period 250,000; "game-owned" is everything outside the GL driver (llvmpipe here) and the system libraries; the ring's `memcpy` is in the libc row, the driver's own copy and allocation in the driver row. `<evidence>/perf/`.) **The new default against the old: game-owned 2.086 -> 1.862 M in the lounge (-11%), 3.360 -> 2.720 in the corridor (-19%), 5.446 -> 3.775 in the fight (-31%)**, nearly all of it the skinning category (0.395 -> 0.166, 1.160 -> 0.400, 2.203 -> 0.566); the ring alone moves the game-owned count by +-0.1 M (the copy is a libc `memcpy` instead of the driver's `glBufferData`: the driver row falls where llvmpipe orphaned, rises with its other noise; the saving of the ring is in the driver and in the time it blocks, not in the instruction count).


Not measured: the maintainer's visible-window session (the swap stalls of cause 1 stay: they are the driver's, not an upload), Android / Adreno, x64 (the build is the same code; the matrix runs it).

### (2026-12-08): the EE add inline on every target, a short divide

The EE float rules (docs/porting.md "EE float mode") were the second-largest cost of the game thread after CPU skinning (20-36% of the game-owned instructions of the bench scenes, docs/p3/OVERHEAD-PLAN.md section 2): on i386 and win32 every `fadd` / `fsub` of the mirror, and on every target every one of the P4 library and the clean layer, was a call of about 65 instructions. `tools/ee_float_cc.py` mode `addhw` now writes the host adder inline at every site on i386, win32, x86-64, win64 and AArch64 (32-bit ARM with VFP prepared): a sign test, the plain add for equal signs, the masked add for opposite signs, one test of the sum for the exponent-255 case and one cold block. The result is bit for bit the integer guard-bit adder's: 365,597,384 operand pairs per target (2.48 billion at `--scale 8`), the libm hash test, every add of nine whole routes (`addhwchk` build), 0 mismatches in 1.17 billion counted adds, the proof matrix and guest-RAM dumps equal to the control's (OVERHEAD-PLAN.md "Status of rows 1 and 2" has the table and the evidence names). `p4pc_ee_div` has an x87 short path for operands and results with a normal exponent.

Instructions per frame on the bench scenes (perf on <shared-host>, Linux i386, `P4PC_TURBO=1` with draws, game thread, control and new side by side at the same time; control = `origin/main` `f1b3a77`): the EE float wrapper category 0.174 -> 0.057 M (lounge), 0.742 -> 0.267 (Tartarus entrance), 0.711 -> 0.171 (Thebel corridor), 1.097 -> 0.416 (fight); the categories that carry the EE rule (everything but the driver, libc, `p4gl`, SDL, sound, kernel) **-24% / -28% / -32% / -22%**; game-owned instructions -13% / -18% / -17% / -14%. **Cycles are not reduced in proportion**: -7% to +2% in the EE-affected categories, inside the spread of one build's runs on the loaded host (the removed work was cheap work: the call and the stack traffic); the Linux binary's `.text` grows from 6.74 to 7.79 MB (+15.5%, 16.9 thousand add sites). The instruction savings are what a core without a large out-of-order window gets (docs/p3/OVERHEAD-PLAN.md section 5); the sign test of the plan is not in the x86 sequence because the masked-only one measured better (OVERHEAD-PLAN.md "Status of rows 1 and 2").

## GL state and draw windows

`src/render/p4gl_gl.c` filters redundant program/uniform/texture/sampler/buffer/VAO/viewport
state and defers fixed-function blend/depth/cull/mask/enables until a draw, clear or copy.
`P4PC_GLCACHE=0` disables this host optimization for diagnosis.
`P4PC_OFFSCREEN=1` renders to an FBO without swapping a window; it is not guaranteed
pixel-identical to a window's framebuffer and must not silently replace a gate's policy.
Virtual-clock/turbo runs set swap interval zero and limit window pumping to once per 2 ms.

`P4PC_TURBO=1` enables virtual time without draw suppression. `P4PC_TURBO=2` also drops
clear/draw calls outside capture windows. Uploads, blits and state updates still execute;
repeated display-raster feedback copies are skipped while drawing is off.
`P4PC_TURBO_WINDOW` controls pre-capture flips; menu `shot:` requests use
`P4PC_DRAW_WINDOW`. Preserve each gate's registered window: feedback-heavy scenes may
need every frame, and changing a window can alter captured pixels even with identical logic.

Undrawn flips bypass port-only Atomic/Im2D/Im3D preparation: CPU skinning, transient
vertex/index uploads, material uniforms and destination-alpha copies. Guest animation,
callbacks, texture upload and render-target lifetimes continue, as do kernel/audio clocks.
The next drawn flip builds geometry from live state; no guest work is cached/skipped.
Explicit `P4PC_DRAW_LOG`, `P4PC_DRAW_UPTO`, `P4PC_DRAW_SKIP`, `P4PC_GS_LOG`,
`P4PC_GS_SKIP` or `P4PC_GLSTATS` retains full submission even on undrawn flips, preserving
diagnostic numbering/statistics. `render_smoke` covers input preservation and deferred
transient uploads followed by correct drawn output.

## Audio and virtual time

On virtual time (`P4PC_VIRTUAL_CLOCK` or turbo), `p4snd_open` uses offline mixing with no
audio device or pacing thread. The kernel calls `p4snd_virtual_tick` (installed by
`p4pc_platform_init` as `p4pc_vblank_period_hook`) once per VBLANK period that passes, each for its
fractional share of `48000 * 1001 / 60000` samples, not once per flip: a 30 fps update spans two
periods and hears both, as the SPU2 does.
Inaudible reverb is skipped. Guest sequencers,
stream consumers and movie audio pumps therefore advance independently of host throughput.
A real-time dummy consumer is not equivalent: the game observes audio time.
Interactive play retains the real-time device. See [audio](../audio.md) and
[movie scheduling](movies.md) for the shared clock contract.

### The stream refill and a stalled game thread (2026-12-08)

The streams' cushion against a stall of the game thread is what the game has handed the mixer: the IOP window's 8,192 frames (186 ms at 44.1 kHz; a BGM at a lower rate survived 1.5 s stalls). A lookahead of what the decoder had
finished did not add to it (the transfer already hands over everything up to the window), so it was not kept; the measurements, the injector (`P4PC_STALL_TEST`) and the design of a shadow decoder that would are in
[OVERHEAD-PLAN.md section 8.2](../p3/OVERHEAD-PLAN.md).

## Android scheduling

The game thread, the display and the thermal state on a phone (`src/platform/android/android_main.c`, driven from each flip by `p4pc_flip_observer`; every piece is looked up at run time and has a switch):
  the game thread runs at nice -4 (`P4PC_GAME_NICE=<nice>|normal`); the window gets a 30 Hz frame-rate hint, seamless changes only (`P4PC_FRAME_RATE_HINT=0|<Hz>`); with `P4PC_ADPF=1` the game and
  render threads join a performance hint session (ADPF, API 33; off by default: the S20+ reports `HAL Support: false` and refuses sessions) that is told each flip's work (`P4PC_ADPF_TARGET_MS`, default 25); the thermal status (API 30) is
  logged when it changes and, with `P4PC_THERMAL_DYNRES=1` and `video.dynamic` on, lowers the dynamic resolution's GPU budget (`p4gl_dynres_thermal`). None of it touches game state.

### Clock hold (a phone that is slow until it is touched)

A flip passes one 60 Hz tick when the game thread's work for it is longer than 16.7 ms, and the game then takes three ticks for the frame, not two. A phone's frequency governor picks the CPU clock from
how busy the core looked in the last few milliseconds, and the game thread sleeps for the part of each frame it does not need: a core that was busy 45 % of the time is given the clock for 45 %, the work
takes longer, and the flip lands nearer the tick. Touching the screen makes the system raise the clock for a moment (touch boost), so a player saw full speed only while turning the on-screen pad
(public issue #14). `include/p4pc/clock_hold.h` watches the work of each flip (`p4pc_flip_observer`): when a tenth of the last two seconds' flips took more than 10 ms, `p4pc_clock_hold` is set and the
frame waits in `src/platform/kernel_thread.c` (only those of up to 40 ms) are spun instead of slept, so the core is busy all the time and gets the clock the work needs. It is released after ten seconds in which
that stopped being so; a phone whose flips take 4 to 8 ms never starts it. `P4PC_CLOCK_HOLD=0` turns it off, `=1` holds always. The log says `clock hold on/off` when it changes and, every ten seconds,
`cores flip N: game cpuX at M MHz mean (lowest, max); render ...`, which shows whether the game and render threads sat on a slow core at a low clock.

## Block counts in Vita3K (F5, 2026-12-14)

Vita3K's JIT can count every guest instruction, newlib, SDL and the RenderWare library included, with no change to the game's build.
`tools/p3vita/vita3k-block-counts.patch` (Vita3K and its dynarmic, on top of the series in `tools/p3vita/vita3k-patches/`) gives each JIT
block a counter that its entry increments. Build a Vita3K with it in your own work folder, never in the shared one. Then run a normal
`--vita` scenario on it:

    VITA3K_APPRUN=<the patched Vita3K> VITA3K_BLOCK_COUNTS=$PWD/battle.bin \
    VITA3K_BLOCK_COUNTS_FLIP_ADDR=0x$(arm-vita-eabi-nm build-vita/p3pc | awk '$3=="kt_flips"{print $1}') \
    tools/p3vita/scenario.sh battle --vita

A thread of the patched Vita3K reads the game's flip counter (`kt_flips`). Each time the counter passes a multiple of
`VITA3K_BLOCK_COUNTS_EVERY` (default 64), it writes every block's count to the file. `tools/p3vita/blockprof.py COUNTS ELF FIRST LAST`
prints the instructions per flip of the thread that flips, between two flips. It gives each function's exclusive and gprof-style
inclusive counts, its calls and its callers. `--lines FUNCTION` splits one function by source line, and `--json` keeps the table.
`python3 tools/p3vita/blockprof_test.py` checks the reader and the call graph on a small object.

The counts are guest instructions as Vita3K runs them, and Vita3K's own versions of system modules (HLE) are not counted.
`memcpy` is `sceClibMemcpy`, so its bytes are missing. The game thread's totals still land on p3pmu's hardware range of 16.4-18.4 M a
flip: battle 16.37 M, boss 17.84 M. `~/.cache/p3vita/evidence/f5-battle-owners/` has the runs, the tables and the owners of the battles'
game thread.
