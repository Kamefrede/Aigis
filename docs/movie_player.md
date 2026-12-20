# Movie player contract

The game plays movies through the MWPLY API of CRI Sofdec. The port implements that API itself
(`src/movie/mwply.c`) with its own demuxer/decoder, reading through the VFS.
This page lists the game calls, their results, and the retained retail evidence.

## 1. Entry points and what the callers do with them

Only the movie task calls the player. The task is `sdkSfdPlay`, update `movieNativeTaskUpdate` (0x00468ff0,
`decomp/src/Kosaka/Field/k_fldrc_inferred_00468d10.c`), created by `mwPlayerCreate(parent, movie index, name)`
(0x0046a110) or `mwPlayerCreateReset` (0x0046a1f0). It updates once per two vsyncs, 29.97 Hz.

| Call | Where | What the caller does with it |
|---|---|---|
| `mwPlyInitSfdFx(prm)` 0x0050b3f8 | `sdkSndInit` (sdkSnd.c), `kwlnInitSubsystems` | void; boot only. |
| `mwPlyCalcWorkCprmSfd(prm)` 0x00508310 | task state 2, update 10 | the result plus 0x40 is allocated (0x40000 aligned) and stored as `prm->work`; a zero allocation ends the movie (state 0xB). |
| `func_00509268(prm)` (create) | same update | handle; 0 frees the work and image buffers, but the task still calls `mwPlySetFrmSync(0)` and goes on to start the movie (state 3 with player 0); the port never returns 0 unless all 8 slots are taken. |
| `mwPlySetFrmSync(h, 0)` 0x0050a008 | same | stored; 0 lets the player drop frames to catch up. |
| `H_Cdvd_StartPlayback(h, path, loop)` 0x004561a0 | same | starts the movie; `loop` is 1 when the table's loop-player word (entry +0x14) is set; the path is the table's `sfd/P4CTOP1.sfd` string. |
| `mwPlyGetCurFrm(h, &frame)` 0x0050a1c0 | every update in states 3, 4, 5 | `frame.buffer` (+0x00) != 0 means a new frame: `mwPlayerGetCurrent()` (`iGpffffbaf8`) = `frame.frameNumber` (+0x24); the image (+0xc width, +0x10 height, 4 bytes per pixel) is copied to the task's buffer; `iGpffffbaf4`/`iGpffffbaf0` = macroblock width/height (+0x14/+0x18) for the upload; state 3 counts `fadeInFrames` per received frame up to the table's fade-in length (+0x24) and then enters state 4; state 4 enters state 5 (fade-out) when the table's fade-out word (+0x1c) is set and `frameNumber >= s16 table+0x20`; state 5 counts `fadeOutFrames` per received frame up to the table's length (+0x22) and then enters state 6. A NULL buffer changes nothing (the previous image is drawn again). |
| `mwPlyRelCurFrm(h)` 0x0050aae0 | every update after GetCurFrm | ignored result. |
| `func_0050d4d0(h)` (status) | every update after RelCurFrm | 3 (play end) or 4 (error) ends the task at once (state 6); anything else is stored as `playerStatus` when an image is drawn. Other callers: none. |
| `mwPlyReleaseLp(h)` 0x0050ffc8, `func_005097e8(h)` (destroy) | task states 6, 7..0xB and `mwPlayerTaskDestroy` | cleanup; `mwPlyReleaseLp` only when the table's loop word is set. |
| `mwPlayerGetCurrent()` | `edSrUpdate` (Main/OpEd/ed_sr.c) | **equality test** `== 0xCC6` (frame 3270 of the staff roll movie, index 0x11 = P4CT017): starts the credit scroll. A frame number that is skipped makes the scroll never start. |
| `mwPlayerGetTaskName()` + `kwlnTaskGetTaskByName` | `SeqMovie_IsRunning/End` (sequenceList.c) | "a movie is playing" while the task exists; `SeqMovie_Start` = `mwPlayerCreate(0, index, name)`. |

Consequences for the port: the frame number must advance by exactly one per update once frames flow (no skips
while the game keeps up), it must be the same number retail reports, the first frame must arrive after the same
number of updates (the fade-in and fade-out counters and the end of the task are counted in received frames),
and the status must stay 1 or 2 until the movie ends.

## 2. Movie task tests

`movie_task_opening` and `movie_task_p4ct001` exercise the game's movie task
and compare its transitions with expected behavior. They require the player's
own disc image and executable; without them the tests skip. A test of the task
does not by itself establish audiovisual equivalence on every platform.

In a state-aligned lockstep run with `--disc-online` the port instead answers each poll and status read
of a movie before the initial anchor with the live retail run's own (`docs/lockstep.md`, retail's own waits).

## 3. Audio clock

`src/movie/mwply.h`. The audio subsystem gets the movie's handle from `p4pc_movie_audio_current()`, the format from
`p4pc_movie_audio_format`, PCM from `p4pc_movie_audio_pull` (thread-safe), and reports the sample frames the
device has played with `p4pc_movie_audio_played(h, total)`. After the first report the movie clock is
`played / rate`; the player keeps one second of PCM queued ahead. When the audio ends the clock continues from there.
Without a report the clock is one 1/29.97 s per update (`P4PC_MOVIE_CLOCK=tick`) or the monotonic clock.
Every clock uses the same rule: the next frame while the clock's frame is on the last one shown or one past it, a skip
to the clock's frame when it is further ahead, and no frame when it is behind. So the video follows the audio within a
frame, and a game that keeps up gets +1 on every update, as on the PS2.
The audio clock moves in device bursts: SDL 3.4's Vita output asks for 1024 frames (21.3 ms) a callback, and the mixer
renders them at once. A rule that waited for `floor(played / rate * fps)` to pass the last frame repeated and then skipped
pictures at most start phases, because the first frame sets movie time 0 right on an update boundary.
`P4PC_MOVIE_LOG` lines carry the clock after a ` | `: the call's time, the movie time, its source, the played count and
when that count last changed.

## 4. Licence check

`ctest ffmpeg_license` prints the licences of libavcodec, libavutil and libswscale; configure with
`-DP4_RELEASE=ON` and it fails unless all three are LGPL-only builds (no `--enable-gpl`, `--enable-nonfree`).

## 5. The frame path (what a movie frame costs)

Retail's player decodes into the IPU's RGB32 macroblock columns, the game copies that buffer to its own image buffer
(`memcpy(work->imageBuffer, frame.buffer, w * h * 4)` in `movieNativeTaskUpdate`) and `gsUploadRasterTiles` DMAs it to the GS. Nothing
else reads those bytes. The port used to build the macroblock columns (libswscale, then a tiling copy), and the upload turned them back
into a linear image (a detiling copy) for OpenGL; with decoding that was about 55% of a New Game run on a GPU. Now:

- **Stamped buffers.** `mwPlyGetCurFrm` holds the decoded picture (a reference to libavcodec's frame, no copy, `p4mpeg2_frame_hold`) and
  hands out a buffer whose first 16 bytes are a stamp (magic "P4MV", player, serial; `src/movie/mwply.c`). The game's copy carries the
  stamp; `p4pc_movie_upload` asks `p4mpeg2_resolve_stamp` for the picture the stamp stands for. The status, frame numbers and sizes the
  game sees are unchanged. `P4PC_MOVIE_TILED=1` makes the player fill the buffer with the macroblock columns as before (the reference
  for the tests and for A/B runs); `P4PC_MOVIE_LOG=<file>` writes one line per `mwPlyGetCurFrm` answer to compare two runs.
- **Lazy conversion.** The picture is converted when the upload draws it, so a frame whose draws are dropped (`P4PC_TURBO=2` outside the
  draw windows) costs the decode (every frame is decoded: references, clock and state advance exactly as before) and nothing else.
- **GPU conversion** (`src/render/p4gl_yuv.c`). The Y, Cb and Cr planes (a third of the RGBA bytes) are uploaded as R8 textures and a
  fragment shader writes the raster's texture. Integer products, shifts and clamping reproduce the pinned FFmpeg7.1.1
  limited-range BT.601 converter: x86 truncates each signed-high16 product; native AArch64 SIMD uses signed-high15 products and a rounded
  final shift. Android's dependency build (`ci/android/build_deps.sh`) enables FFmpeg's assembler on arm64-v8a (NEON, the AArch64 model above, as on
  macOS arm64) and x86_64 (the x86 model); only the 32-bit Android ABIs, built without it, use a distinct generic-C model that folds
  [FFmpeg's table construction](https://raw.githubusercontent.com/FFmpeg/FFmpeg/n7.1.1/libswscale/yuv2rgb.c)
  into integer chroma offsets and a rounded luma lookup rather than using the NEON model or an idealized matrix.
  The shared literal is `p4gl_yuv_shader.h`; unqualified native CPU families retain the reference CPU converter.
  **Supported platforms allocate no64MiB colour-lookup texture and perform no table-generation/upload step.** The program/pass is built on
  the first movie and reused; successful GPU uploads do not allocate CPU RGBA fallback scratch.
  An interior quarter-step before UNORM8 conversion preserves each integer channel under both truncating and rounding framebuffer contexts,
  including llvmpipe inheriting the EE float mode.
  `P4PC_MOVIE_GPU=0` keeps CPU conversion available. The pass preserves cached GL state (`p4gl_gl_pass_begin/end`).
- **Checks.** Disc-independent `movie_colour_cpu` compares all 2^24 Y/U/V triples with the unchanged converter at both the synthetic
  4096x128 geometry and the movie's 640x448 geometry. `movie_colour_gles` and `movie_colour_gl` additionally compare actual shader RGBA8
  readback for the full cube; these are correctness tests, not gameplay performance measurements. `mwply_test` retains its per-frame
  direct-conversion/macroblock-column and player-state checks on P4CT019. `movie_smoke` (GL) compares the uploaded raster with the CPU
  conversion byte for byte on 120 frames, and `P4PC_MOVIE_GPU=0` gives the same PNG. `movie_task_smoke` with
  `P4PC_MOVIE_DRAW_ON=<update ranges>` (draws off elsewhere) gives the same trace and screenshots as drawing every update.
  GPU proof runs with the game's EE floating-point mode, including llvmpipe worker rounding.
  Desktop `movie_colour_generic_cpu/gles/gl` additionally force libswscale's CPU flags off and exhaustively check the Android-style C model.
  The Android candidate-qualification fixture uses real shipping CPU flags/libraries and a standalone EGL GLES3 pbuffer, with no Java activity or
  mocked GL calls. Its `--clock` mode brackets CLOCK_BOOTTIME against CLOCK_MONOTONIC and reports `_SC_CLK_TCK` for process-start attribution;
  this does not assume the phone has never suspended. A build or an unavailable-context skip is not phone GPU qualification.
  On an Adreno650 phone (GLES3.2), the standalone oracle using the exact accepted Debug APK's FFmpeg/SDL libraries
  compared all16,777,216 YUV triples and the640x448 reference geometry with zero integer-shader RGBA mismatches.
  The accepted LUT Debug build took104ms to build its table. A paired55-second paced opening-movie capture had
  first600-flip mean/max33.983/203.432ms on the LUT and33.775/188.785ms on the integer candidate; image capture
  was enabled, so this is not an isolated conversion benchmark. Flip500 readback matched byte-for-byte; captures
  at700/900 differed, and their decoded PTS were not logged, so no same-frame equality is claimed for those captures.

GPU conversion avoids CPU colour conversion for drawn frames; its benefit
depends on the graphics driver and workload. Diagnostic capture and profiling
add overhead and should not be treated as uninstrumented player performance.

## 6. PC movie input

The game player and standalone decode tools use the same host-VFS demux path.
There is no parallel SJRBF/ADXSTM/CVFS movie-file ring or disc-speed model.
The demuxer reports complete packets or EOF; decoder calls do not pump a
shadow CRI server, advance scheduler time, or synthesize device completion.

The existing20-call preparation phase is retained as the MWPLY API contract,
along with frame/audio release, loop, status and per-update playback behavior.
It is not measured host time or a selectable loading delay.
`movie_start` links the same generated tables as the game and keeps traps
fatal, so a host decoder/library symbol cannot silently resolve to a game
trap. `sfd_decode`, `mwply` and the movie-task witnesses retain their existing
decode, status, frame/audio and caller-order checks.

## 7. Golden's movies on Android: hardware decode and GPU scaling

Golden's VP9 movies (`docs/golden_mode/movies.md`, "Hardware decode (Android)") go through `p4_golden_movie_next`, which now has two producers behind one interface:
the phone's MediaCodec VP9 decoder and libavcodec. Everything this page lists for the player (frame numbers, first frame after 20 updates, the clock, status, the held
pictures and their stamps) is produced the same way for both, because the hardware path returns the same `AVFrame` with the same display crop and the colour read
from the VP9 header. The upload then scales the held picture to the movie's raster on the GPU (`p4gl_raster_set_yuv420_scaled`) instead of libswscale.

Switches: `movie.hwdecode` / `P4PC_MOVIE_HWDECODE` (`auto`|`off`), `movie.hwverify` / `P4PC_MOVIE_HWVERIFY`, `movie.gpuscale` / `P4PC_MOVIE_GPUSCALE`, `movie.gpu` /
`P4PC_MOVIE_GPU`, `P4PC_MOVIE_HWTRACE=1`.

Checks: `golden_hwvideo` (every picture of the embedded synthetic streams, and of any IVF given with `--ivf`, byte for byte against libavcodec where a hardware decoder
exists; the VP9 colour parser against libavcodec's colour on every platform), `golden_hwvideo_player` (the player against a stand-in decoder with injected faults: refusal,
wrong picture, error, stall, early end, wrong index/size/layout, a decoder that holds more pictures than the player queues, a decoder with a tiny input queue; every case must end
with libavcodec's pictures in order and the pictures already handed out intact), `movie_scale_gles` / `movie_scale_gl` (the GPU scaler's bound against libswscale).
`golden_movie_bench MOVIE.usm [--convert]` plays a USM the way `mwply.c` does without an audio clock and prints dropped pictures, time per `p4_golden_movie_next` and per
conversion, and CPU; `golden_hwvideo_test --bench N --ivf FILE` times the two decoders alone. Both are developer tools.

### Measured on a Galaxy S20+ (SM-G986U1, Snapdragon 865, Android 13, `OMX.qcom.video.decoder.vp9`)

Synthetic libvpx streams (no Golden data left the maintainer's PC): 1920x1088 and 1280x720, 3 and 2 Mbit/s, BT.709 limited (`hd1088`, `hd720`), and the PerfAudioAndroid pair
(1920x1080 at 9 Mbit/s, 1280x720 at 4 Mbit/s: costlier to decode). The decoder outputs NV12 with `stride` = width, `slice-height` = height, no crop, and reports
colour range 0 whatever the stream says.

- **Bit-exact.** All pictures of every stream, byte for byte against libavcodec: the three embedded fixtures (200x120 included), 150 pictures of 1920x1088 and 1280x720,
  and 150 of 1280x720 with alt-ref superframes.
- **Decoding alone** (ms per picture, 1920x1088 / 1280x720): libavcodec with NEON, free cores 4.5 / 2.2, pinned to the 4 A55s (`taskset 0f`) 23.3 / 10.2; without assembler
  (the build before the asm entry) 9.8 / 4.9 free; hardware 2.7-3.1 / 1.9-2.0 wall, 2.6 / 1.8 CPU of this process, of which 1.4-1.5 / 0.8 is the NV12 to I420 copy. On the
  9 Mbit/s 1080p stream PerfAudioAndroid measured libavcodec at 50 ms on an A55 (single thread, as the game decodes).
- **The player on 4 A55s** (`golden_movie_bench --convert`, 29.97 Hz, pictures delivered of 450, game thread busy; the conversion is libswscale to 640x448 RGBA):

  | stream | hardware | libavcodec (asm) | libavcodec (no asm) |
  |---|---|---|---|
  | 1920x1088, 3 Mbit/s | 445 delivered, 5 dropped, 14 late updates, 82% busy | 194, 256 dropped, 99% | 21, 429 dropped |
  | 1920x1080, 9 Mbit/s | 538, 2 dropped, 84% | 34, 506 dropped | 15, 525 dropped |
  | 1280x720, 2 Mbit/s | 448, 2 dropped, 66% | 443, 7 dropped, 79% | 174, 276 dropped |

  Per picture on an A55 with hardware decode: `p4_golden_movie_next` 4.5 ms (the first one 100-300 ms: codec start-up plus the first-picture check), libswscale conversion
  25 ms. The conversion is what is left, hence the GPU scaler. On free cores all three hold 30 fps at 1920x1088 (hardware 57% busy against 53-72%), and the hardware
  decoder's CPU is lower still (the conversion runs at a low clock when the thread sleeps more: 17 ms against 7 ms).
- **Opening** a hardware decoder takes 80 ms (150 ms the first time in a process); closing about 30 ms.
- **GPU scaler**: the bound is in "GPU scaling" (docs/golden_mode/movies.md). It moves the 25 ms conversion off the CPU; the CPU keeps the upload of the three planes.

### What a budget Mali / PowerVR phone may do differently

- Output formats: Exynos and MediaTek decoders commonly give NV12 (`21`) or I420 (`19`) with `stride`/`slice-height`; some give vendor tiled or compressed formats
  (Samsung `0x7FC00002`-style, MediaTek block formats) or only `COLOR_FormatYUV420Flexible` (`0x7F420888`), which the byte-buffer interface cannot describe: those are
  refused at the first picture and libavcodec plays. A new layout is one case in `p4_hwvp9_take`.
- Slice height and stride: often 16- or 32-aligned (`1088` for 1080) with a crop rectangle: handled; an odd crop origin is refused.
- Colour aspects: some codecs report standard/range 0, others BT.601 for a 709 stream (the S20+ says 601 for a stream tagged SMPTE 170M and 709 for 709, range always 0).
  They are logged, not used.
- Decoders that hold several pictures before the first output (the player grows its queue) or have few input buffers (a stall is given up after about 2 s and libavcodec takes over).
- Start-up and `configure` on some decoders take hundreds of ms; the first-picture check adds one software decode of a key frame (larger on a Mali-class little core).
- Only Android's own software VP9 decoder: refused by name (API 28+; before it the name is not known and such a decoder would be accepted, with no gain and no harm).
- Minimum frame sizes (the S20+ accepted 200x120; others refuse below 128x128): a refusal is a fallback.
- `low-latency` and `priority` are set on configuration; older codecs ignore them.
