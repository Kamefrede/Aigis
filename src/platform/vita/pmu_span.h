/* Per-thread counts from per-core counters (#79). A thread reads a point at each end of a span: the PMU of the core it is on (p3pmu.h) and its own CPU
 * time from the kernel. The PMU counts everything its core runs, so a span counts for the thread only when it is clean:
 *
 *   - both ends on one core, and the kernel's count of the thread's moves between cores unchanged (moved);
 *   - that core's PMU not armed again in between, which resets the counters (reset);
 *   - the ARM clock unchanged (clock), and under 4 s of wall time, so no 32-bit counter can wrap at 444 MHz (long);
 *   - the core's cycles within 0.9 to 1.05 times the thread's own CPU time at the clock, give or take 2 us for the kernel's microsecond clock (shared).
 *     More cycles than that means another thread ran on the core in between; fewer means the clock is not what scePowerGetArmClockFrequency said.
 *     A span where the thread waited counts when nothing else ran meanwhile: an idle core waits in WFI, where its clock and the counters stop.
 *
 * What a clean span still holds that is not the thread's: interrupt handlers and the kernel's switch code on that core (at most the 5% margin, and
 * `ratio` shows how much). What the totals miss: the dropped spans; `cover` is the share of the thread's CPU time the clean spans hold.
 * Plain C with no Vita headers, so the host test (tools/p3vita/pmu-test) builds it. */
#ifndef P4PC_VITA_PMU_SPAN_H
#define P4PC_VITA_PMU_SPAN_H

#include <stddef.h>
#include <stdint.h>

#include "p3pmu/p3pmu.h"

typedef struct P3PmuPoint {
    P3PmuSample pmu;
    uint64_t runUs;
    uint32_t moves;
    uint32_t mhz;
    uint64_t wallUs;
} P3PmuPoint;

typedef enum P3PmuSpan { P3PMU_CLEAN, P3PMU_MOVED, P3PMU_RESET, P3PMU_CLOCK, P3PMU_LONG, P3PMU_SHARED, P3PMU_SPAN_KINDS } P3PmuSpan;

typedef struct P3PmuTotals {
    uint32_t spans[P3PMU_SPAN_KINDS];
    uint64_t runUs;
    uint64_t cleanRunUs;
    /* The thread's own cycles over the clean spans (CPU time times the clock), next to what the core counted in them. */
    uint64_t ownCycles;
    uint64_t cycles;
    uint64_t events[P3PMU_EVENTS];
} P3PmuTotals;

/* Classifies the span from `a` to `b` and adds it to `t`; the counts only when it is clean. */
P3PmuSpan p3pmu_span_add(P3PmuTotals *t, const P3PmuPoint *a, const P3PmuPoint *b);

/* "spans=… clean=… moved=… reset=… clock=… long=… shared=… cover=…% cpu_ms=… ratio=… cycles=… ev68=… ev03=…": one key per counter, named by the event it
 * counted. Returns what snprintf returns. */
int p3pmu_format(char *out, size_t capacity, const P3PmuTotals *t, const uint32_t events[P3PMU_EVENTS]);

#endif
