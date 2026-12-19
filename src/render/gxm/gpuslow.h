/* The live path's slow-frame summary (P3VITA_DIAG=gpuslow, gxm.c): a run's main-scene GPU times binned by the 30 fps budget, as pure
 * functions so a host test reaches them (tools/p3/tests/gxm_gpuslow_test.c). The bins are display ticks at 60 Hz: one tick, the budget's
 * two, then 40, 50 and three ticks, where the scoreboard's over-budget p95s fall (docs/scoreboard.md). */
#ifndef P3_GXM_GPUSLOW_H
#define P3_GXM_GPUSLOW_H

#include <stdio.h>

#define GXM_GPU_SLOW_MS 33.3
#define GXM_GPU_BINS 6

static const double gxm_gpu_bin_upper[GXM_GPU_BINS - 1] = {16.7, GXM_GPU_SLOW_MS, 40.0, 50.0, 66.7};
static const char *const gxm_gpu_bin_name[GXM_GPU_BINS] = {"<16.7", "16.7-33.3", "33.3-40", "40-50", "50-66.7", ">=66.7"};

typedef struct {
    unsigned frames, slow;
    unsigned bin[GXM_GPU_BINS];
    double maxMs;
} GxmGpuHist;

static inline unsigned gxm_gpu_bin(double ms)
{
    unsigned b = 0;
    while (b < GXM_GPU_BINS - 1 && ms >= gxm_gpu_bin_upper[b]) b++;
    return b;
}

/* 1 when the frame is slow: at the budget or over it, and so logged. */
static inline int gxm_gpu_hist_add(GxmGpuHist *h, double ms)
{
    h->frames++;
    h->bin[gxm_gpu_bin(ms)]++;
    if (ms > h->maxMs) h->maxMs = ms;
    const int slow = ms >= GXM_GPU_SLOW_MS;
    h->slow += (unsigned)slow;
    return slow;
}

/* The run's summary line, without its newline: "p3gxm: gpuslow summary frames=N slow=K (>=33.3ms) max=X.XXms <16.7:a 16.7-33.3:b ...". */
static inline void gxm_gpu_hist_line(const GxmGpuHist *h, char *line, size_t size)
{
    int at = snprintf(line, size, "p3gxm: gpuslow summary frames=%u slow=%u (>=%.1fms) max=%.2fms", h->frames, h->slow, GXM_GPU_SLOW_MS, h->maxMs);
    for (unsigned b = 0; b < GXM_GPU_BINS && at > 0 && (size_t)at < size; b++)
        at += snprintf(line + at, size - (size_t)at, " %s:%u", gxm_gpu_bin_name[b], h->bin[b]);
}

#endif
