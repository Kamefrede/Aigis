/* The game's CPU counts on hardware (#79): with P3VITA_DIAG=pmu in env.txt (diag_vita.h) and P4PC_DIAG=1 for the perf windows, every perf window line of
 * src/platform/diag/p4diag.c is followed by one line a thread, the game thread's and the render thread's, keyed like it:
 *
 *   p3vita: pmu t=12s area="..." thread=game spans=… clean=… … cover=…% cpu_ms=… ratio=… cycles=… ev68=… ev03=… ev01=… ev61=… ev60=… ev10=…
 *
 * from the clean spans (pmu_span.h) between the thread's points: the game thread reads one after every flip's wait and around every host sleep, the render
 * thread around every buffer swap. At start one line says the counters are off and why, or the self-test lines show them against known code (pmu_vita.h).
 * Off, or without the plugin, nothing else changes. */
#ifndef P4PC_VITA_PMU_DIAG_VITA_H
#define P4PC_VITA_PMU_DIAG_VITA_H

void p3vita_pmu_start(void);

/* A point for the calling thread when it is already counted: around the host sleeps (os_vita.c). */
void p3vita_pmu_mark(void);

/* A point for the calling thread, counted from now on as the render thread unless it is the game thread. The live render thread (src/render/gxm/live.c) marks around each frame. */
void p3vita_pmu_mark_render(void);

#endif
