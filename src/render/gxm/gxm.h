/* The GXM back half's entry points (gxm.c): the replay app and, from slice 8, the game's packet sink call these. */
#ifndef P3_GXM_H
#define P3_GXM_H

#include <stddef.h>
#include <stdint.h>

#include "../packet/p4pkt.h"

/* One sceIoWrite per line to the kernel's stdout. */
void p3gxm_say(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* Every later line also goes to the file at path (created or emptied). */
void p3gxm_log_to(const char *path);
/* Compiles one named mesh shader variant on its own and prints the result (the compiler bisect). */
void p3gxm_compile_variant(const char *name);
/* Replays one flip's packet stream (format 4) through GXM: the timed frames, the per-kind split and the PNGs under ux0:data/p3replay.
 * source names the stream in the log. 1 when the stream held nothing to replay. */
int p3gxm_replay(const uint8_t *data, size_t size, const char *source);
/* The GPU cost bench: replays one flip's stream 30 times per variant (each switches one mechanism off or swaps it) and prints one
 * "bench NAME:" line per variant: GPU, CPU issue and wall times, draws, scenes and covered pixels. Then the sweep: per stop (ascending
 * draw indices), the frame as shipped up to that draw, a "bench upto-N:" line (N the stop as the frame can be cut there; tools/p3vita/
 * gpu-sweep.py). asks: the groups of further variants, "bench queued-NAME:" lines, that a P3GXM_BENCH build (the replay app's) adds. 1 when
 * the stream held nothing. */
enum {
    P3GXM_BENCH_FLOATS = 1,   /* every program in floats, against the shipped halves */
    P3GXM_BENCH_MAPS = 2,     /* the shadow maps in a scene each, and none of them */
    P3GXM_BENCH_HAZE = 4,     /* the haze without the solids' depth, and at full size */
    P3GXM_BENCH_PROGRAMS = 8, /* one fragment program for every draw, against as many changes of it as recorded, and one at every draw */
};
int p3gxm_bench(const uint8_t *data, size_t size, const char *source, const unsigned *stops, unsigned stopCount, unsigned asks);
/* The fusion probe (the replay app's fusion.txt): draws one flip's stream with each stamp and layer pair as two draws and fused in each
 * P3GXM_FUSE mode, and compares the surfaces word for word; one "fusion SOURCE:" line. Call once per stream, in one process. Returns the
 * modes whose surface equals the unfused one (bit 1 << mode: 1 raw, 2 round, 3 floor), -1 when the stream held nothing or the unfused
 * frame drawn twice differed. */
int p3gxm_fusion_probe(const uint8_t *data, size_t size, const char *source);

/* The live back half (slice 8): open GXM and the shaders; walk one flip's stream and queue its surface for display; write the presented
 * surface as a PNG (0 on success); wait for the GPU and the display queue to go idle (before the process exits). Called from the render thread only (live.c). gpuTiming: P3VITA_DIAG=gpu, a `p3gxm: perf` line every 150
 * frames (GPU and render-thread times). gpuSlow: P3VITA_DIAG=gpuslow, the timing and a `p3gxm: gpuslow` line per slow frame naming its
 * `flip` (the game's flip number), and a summary at close. */
/* Called when a shader is not in the cache and there is no compiler to make it; NULL (the replay tools): the caller fails with a log line. */
extern void (*p3gxm_no_compiler)(void);
/* Called before the first shader is compiled: some twenty seconds for all of them, on a first start. */
extern void (*p3gxm_compiling)(void);
/* Called before a failure the renderer cannot go on from ends the process. */
extern void (*p3gxm_failed)(const char *what, int code);
/* Where the compiled shaders are kept: made when it is missing, its parent is not. */
extern const char *p3gxm_shader_dir;
int p3gxm_live_open(int gpuTiming, int gpuSlow, int waits);
void p3gxm_live_frame(const uint8_t *data, size_t size, uint32_t flip);
/* The refresh of the game's own clock the next p3gxm_live_frame belongs to, for the screen to follow (pace.h); -1 shows it as soon as it is ready. */
extern int64_t p3gxm_live_step;
int p3gxm_live_shot(const char *path);
void p3gxm_live_close(void);
/* The replay app's churn loop only: the next stream's assets take the numbers, and so the slots, of the last stream's. */
void p3gxm_live_rewind_assets(void);

/* The game's side (live.c): the free render slot to record a flip's stream into (waiting for one, the first call of a flip); hand the
 * recorded stream to the render thread; ask for and poll a shot of the next presented frame. */
P4PktBuffer *p3gxm_stream_slot(void);
void p3gxm_submit(size_t size);

/* The movie picture (gxm.c). The game thread hands each drawn picture's planes for the movie raster at rasterGuest (0 on success), and
 * waits while every picture may still be drawn; p3gxm_submit binds the latest one to the flip (p3gxm_movie_latest counts the binding);
 * the render thread selects a flip's picture before it walks the flip's stream (p3gxm_movie_use releases the binding). */
int p3gxm_movie_picture(uint32_t rasterGuest, int32_t rasterW, int32_t rasterH, const uint8_t *const plane[3], const int32_t stride[3], int32_t w, int32_t h);
int p3gxm_movie_latest(void);
void p3gxm_movie_released(uint32_t rasterGuest);
void p3gxm_movie_use(int picture, uint32_t flip);
void p3gxm_shot_request(const char *path);
int p3gxm_shot_written(void);

/* P3VITA_DIAG=memory: the back half's holdings in bytes. Geometry copies sit in geometry blocks (geometryBlocks bytes, part of gpuBlocks)
 * and textures in texel blocks (texelBlocks, likewise), GPU blocks in their own memblocks; none of it is in the newlib heap. */
typedef struct {
    size_t geometryCopies, geometryCopiesPeak, geometryBlocks, texelBlocks, gpuBlocks, gpuBlocksPeak;
    uint32_t rastersReleased, geometriesReleased, assetsReplaced;
} P3GxmMemory;
P3GxmMemory p3gxm_memory(void);

#endif
