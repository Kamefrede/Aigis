/* p3pmu.skprx's syscalls (p3pmu.c), shared by the plugin and the user-side reader (pmu_vita.h). The plugin reads the Cortex-A9 performance monitor of the core
 * that calls it, with interrupts off, so user code never executes a PMU instruction. */
#ifndef P4PC_VITA_P3PMU_H
#define P4PC_VITA_P3PMU_H

#include <stdint.h>

#define P3PMU_MAGIC 0x50334d55u /* "P3MU" */
#define P3PMU_CORES 4
/* The Cortex-A9 has six event counters besides the cycle counter (TRM r2p2, 11.1: PMCR.N = 6). */
#define P3PMU_EVENTS 6
/* What every syscall returns where there is no Cortex-A9 PMU to read: Vita3K, which loads the plugin but has no PMU (p3pmu.c). */
#define P3PMU_ERROR_NO_PMU ((int)0x80c30001)

typedef struct P3PmuSample {
    uint32_t cpu;
    /* How often the plugin has armed this core's PMU: a span whose two ends differ crossed a reset of the counters. */
    uint32_t epoch;
    uint32_t cycles;
    uint32_t events[P3PMU_EVENTS];
} P3PmuSample;

/* What a core's PMU held when the plugin first armed it, and how often it found its setup gone since: PMCR.E set, counters or overflow interrupts
 * enabled, or any re-arms mean some other code (the kernel, another plugin) uses the PMU too. */
typedef struct P3PmuCore {
    uint32_t armed;
    uint32_t rearms;
    uint32_t pmcr;
    uint32_t cntenset;
    uint32_t userenr;
    uint32_t intenset;
} P3PmuCore;

typedef struct P3PmuInfo {
    uint32_t magic;
    uint32_t midr;
    uint32_t pmcr;
    uint32_t events[P3PMU_EVENTS];
    P3PmuCore cores[P3PMU_CORES];
} P3PmuInfo;

int p3pmuInfo(P3PmuInfo *out);
/* Selects the six events (ARM event numbers) every core counts from its next read on. */
int p3pmuConfigure(const uint32_t *events);
int p3pmuRead(P3PmuSample *out);

#endif
