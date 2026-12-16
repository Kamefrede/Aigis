/* The user side of p3pmu.skprx (p3pmu.h, #79): finds the plugin, reads points for the calling thread (pmu_span.h) and checks the counters against code of
 * known cost. Small on purpose, so another program can link it beside the game's diagnostic (pmu_diag_vita.c).
 *
 * The plugin counts, besides cycles, six Cortex-A9 events (TRM r2p2, table 11-6): 0x68 instructions out of the rename stage (the A9 has no 0x08, instructions
 * architecturally executed: 0x68 counts a few the core then flushes), 0x03 L1 data refills, 0x01 L1 instruction refills, 0x61 and 0x60 the cycles the core
 * stalled on the data and the instruction side, and 0x10 mispredicted branches. Together they split a span's cycles into issue, memory and fetch. */
#ifndef P4PC_VITA_PMU_VITA_H
#define P4PC_VITA_PMU_VITA_H

#include <stddef.h>
#include <stdint.h>

#include "pmu_span.h"

/* Finds the plugin: the resident one (ux0:tai/config.txt, or left by an earlier run), else a load of ux0:app/<title id>/p3pmu.skprx, which only an unsafe
 * self may do. 1 when the counters answer; 0 with one line in `why` saying what failed and what to do. Call it once, before any point. */
int p3vita_pmu_open(char *why, size_t capacity);

/* The events the counters count, in P3PmuSample.events order. */
const uint32_t *p3vita_pmu_events(void);

/* The calling thread's CPU time and core moves, then the PMU of the core it is on, the ARM clock and the wall clock. 0, or < 0 when a read failed. */
int p3vita_pmu_point(P3PmuPoint *out);

/* Runs code of known cost on the calling thread and writes one line per check to `say`: a loop of 10 million instructions (0x68 should count about that;
 * the line also gives the cycles per instruction) and four walks over 1 MiB at the 32-byte line (0x03 about 131072 refills).
 * A check reruns until its span is clean, up to five times. */
void p3vita_pmu_self_test(void (*say)(const char *line));

#endif
