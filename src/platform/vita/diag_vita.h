/* The Vita's development diagnostics for hardware runs: P3VITA_DIAG in env.txt names the ones to run, comma separated (docs/platform/diagnostics.md).
 * A player never has the line, so none of them runs.
 *   gpu        the p3gxm: perf lines, GPU and render-thread times every 150 live frames (src/render/gxm/gxm.c)
 *   gpuslow    the gpu timing, a p3gxm: gpuslow line per frame whose GPU time is 33.3 ms or more, and a summary at exit (gxm.c)
 *   heartbeat  heartbeat.log beside orpheus.log, one synced line a second (heartbeat_vita.h)
 *   memory     the memory high-water marks in orpheus.log (memory_vita.h)
 *   pmu        the Cortex-A9 counters per thread, through the p3pmu.skprx plugin (pmu_diag_vita.h)
 *   powertick  sceKernelPowerTick once a second (power_vita.h)
 *   tty        the game's own debug prints (printf, scePrintf, vprintf) in orpheus.log (src/platform/ee_printf.c) */
#ifndef P4PC_VITA_DIAG_VITA_H
#define P4PC_VITA_DIAG_VITA_H

/* 1 when P3VITA_DIAG names `name`. */
int p3vita_diag(const char *name);

#endif
