# Movies

[Platform index](../platform.md) · [Detailed player contract](../movie_player.md) · [Audio](../audio.md)

## Decode and game seam

`src/movie/` replaces the MWPLY API the game calls, not its surrounding movie task.
`mwply.c` uses the PC VFS, SFD demuxer, libavcodec MPEG decoder and ADX decoder; it does
not route movie bytes through CRI audio stream rings. The normal path does not run Sofdec's
SFD ring/MPS/MPV/server stack. Native `sfmpvp.c` retains independently tested Sofdec IPU
put/search/decode behavior for callers of that lower-level seam.

The disc's 23 `DATA/SFD/*.SFD` files contain MPEG program streams: video stream `0xe0`,
640x448 (P3CTOP 640x368), progressive 29.97 fps I/P/B pictures, generally MPEG-1 video
with P3CTOP MPEG-2 extensions. Except P4SR, stream `0xc0` contains 48 kHz stereo ADX.
`p4pc_sfdview --list` or `p4pc_sfdview DATA/SFD/P4CT019.SFD out/ 8 1` inspects/decodes
using the user's `P4PC_ISO`; it writes private PNGs and stream/header counts.

Entry points cover initialization, work sizing, creation (`00509268`), frame sync,
`H_Cdvd_StartPlayback`, get/release current frame, status (`0050d4d0`), loop release and
destroy (`005097e8`). The frame object keeps the game's `0x90`-byte layout: dimensions
at `+0xc/+0x10`, macroblock dimensions `+0x14/+0x18`, rate*1000 at `+0x20`, frame at
`+0x24`. Status is 0 stopped, 1 preparing, 2 playing, 3 ended, 4 error.

The first frame is prepared after 20 GetCurFrm updates. The 29.97 Hz update schedule
returns consecutive pictures while keeping up, no picture when ahead, and catches up to
the newest due frame when late, unless frame sync forbids dropping. The clock prefers
`P4PC_MOVIE_CLOCK=tick` for deterministic tests, then played audio samples, then the tick under
a virtual scheduler clock (`P4PC_TURBO`), then monotonic time. Tick mode advances one
1/29.97-second step per GetCurFrm, not per host second. An explicit tick outranks the audio
clock because the audio device plays at wall-clock speed, so pictures per flip would follow
the host's speed.
The demuxer's file is read four 256 KiB chunks ahead on the disc thread (`io_worker.h`); a file that thread cannot read (a mod's) is read
on the game thread.
Audio is decoded/queued as demux reaches it. After audio ends, fallback time continues
from its endpoint. Loops restart until `mwPlyReleaseLp`.

## Decode thread

`movie.thread` / `P4PC_MOVIE_THREAD=1` (the default on the Vita only) moves the picture decode in `mpeg2_dec.c` to a thread of its own.
`p4mpeg2_feed` queues the demuxed bytes and returns; the thread decodes them in order, at most 8 pictures ahead. `p4mpeg2_receive` and
`p4mpeg2_pending` wait for it until it has a picture or nothing left to decode, so the player sees the same pictures in the same order as
without it, and the frame schedule above is unchanged. The decoder gets ahead because the audio clock's one second of queued PCM makes the
player demux about a second ahead. The thread logs `p4mpeg2: decode thread: ...` lines with the decode time per picture.
`movie.skip` / `P4PC_MOVIE_SKIP=1` makes the decoder fail to open, which ends every movie at once.

The Vita links its own FFmpeg build (`tools/p3vita/build-ffmpeg.sh`): the 8.0.1 decoders with FFmpeg's NEON assembly, and libswscale on its C
paths. `tools/p3vita/ffmpeg-vita.patch` makes the NEON IDCT decode the same pixels as FFmpeg's ARMv6 IDCT, so the NEON build's pictures are the
ARMv6 build's.

## Upload and invariants

The player normally supplies a 16-byte stamped buffer identifying its held decoded
picture through the game's copy. `movie_upload.c` resolves it and converts only a drawn
frame directly to the raster. This avoids building tiled pictures for undrawn turbo flips.
`P4PC_MOVIE_TILED=1` selects actual tiled buffers for diagnostics. The decoder also provides
Sofdec IPU RGB32/RAW8 layouts: 16x16 macroblocks, column-major tiles, RGB32 alpha `0x80`.
The upload override (`00143ba0`) de-tiles when needed and uploads alpha `0xff` to the
non-CPU-shadow movie raster (`rwRASTERDONTALLOCATE`, `0x584`).

Texture allocation follows GS power-of-two padding: a 640x448 movie uses quad UVs
641/1024 by 449/512. Im2D vertex color is 0..255 and shaders normalize it.
`sceDmaGetChan` / `sceDmaSync` treat host-side DMA channels as idle.

The game's own `movieNativeTaskUpdate` still controls skip/fade/end. Opening movie IDs
`0x15/0x16` accept pad edge mask `0x9ff` (Start, faces, shoulders), not D-pad; others use
Start `0x800`. A task ends in state 6 after skip, table fade-out or player end/error.
An allocation returning no task is not a successfully played movie.

Golden's VP9 movies on Android decode on the hardware decoder and are scaled on the GPU, with libavcodec and libswscale as the fallback and the desktop path:
[hardware decode](https://github.com/Raikaru/Izanagi/blob/main/docs/golden_mode/movies.md#hardware-decode-android), [measurements](../movie_player.md#7-goldens-movies-on-android-hardware-decode-and-gpu-scaling).

## The Vita's picture

The Vita's packet build sends the decoded picture to the GXM back half as YUV, with no CPU conversion. `movie_upload.c` takes its GPU path
(`p4gl_raster_set_yuv420`), and `context_packet.c` hands the three planes to `p3gxm_movie_picture` (`src/render/gxm/gxm.c`). The game thread
copies them into the next of three `YUV420P3_CSC0` textures, padded to the GS's power-of-two size that the guest UVs address. GXM's sampler
converts YUV to RGB (BT.601, video range), so the movie quad shares the Im fragment program. `p3gxm_submit` binds the latest picture to its
flip, and the render thread samples it wherever a draw names the movie raster. The game's own Im2D quad places the picture, as on Linux.
Each flip presents the picture decoded for it. A shot is the flip it was asked on, as on Linux: the render thread, still on an earlier
flip when the game asks, waits for that flip's stream. `P4PC_MOVIE_LOG` stamps each line with its flip and, on the Vita, adds a
`p3gxm: movie flip N samples the picture copied on flip M` line per presented flip to `orpheus.log`.

## Picture fitting

A movie is drawn as the original 4:3 picture with the shorter movie's authored letterboxing (under `video.aspect = 16:9`, as the widescreen patch's quad:
[WIDESCREEN.md](../p3/WIDESCREEN.md)), without modifying decoded pixels, guest vertices, camera framing or movie clocks. Black pixels encoded in an SFD remain
part of its picture; the renderer does not guess a content rectangle. `video.movie_fit` (`P4PC_MOVIE_FIT`: `bars`, `zoom`, `stretch`, Persona 4's fit) is read but has
**no effect in Persona 3**: the fit applies in `p4gl_movie_draw`, and Persona 3's movie task draws with `RwIm2DRenderPrimitive` instead. There is no Config row for it.


## Coverage

`sfd_decode`, `sfdview_disc`, `sfmpvp` and `mwply` cover demux, display order, frame count,
IPU/RAW8 layout, statuses, loop/release and deterministic scheduling. `movie_smoke` sends
a frame through the actual upload/Im2D/readback path; `movie_task` runs the real task to
completion. Disc tests skip with 77 without `P4PC_ISO`; game/GL tests also require ELF
and a context. `P4PC_MOVIE_INDEX`, `P4PC_MOVIE_SHOTS` and `P4PC_MOVIE_PNG` select the
movie/task capture fixture. See the detailed movie page for audio clocks and acceptance
oracles; historical frame counts are not a substitute for exercising the current player.
