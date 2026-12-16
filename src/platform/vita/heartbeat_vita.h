/* A development diagnostic for hardware runs that end without a log or a crash dump (#43): with P3VITA_DIAG=heartbeat in env.txt (diag_vita.h) a thread writes
 * heartbeat.log beside orpheus.log once a second and syncs it to the card, so the last line survives the console powering off. */
#ifndef P4PC_VITA_HEARTBEAT_VITA_H
#define P4PC_VITA_HEARTBEAT_VITA_H

#include <psp2/types.h>

void p3vita_heartbeat_start(void);

/* A thread was made: from now on each line reports its CPU time (memory_vita.c's wrapper of sceKernelCreateThread calls it). */
void p3vita_heartbeat_thread(SceUID id);

/* What the calling thread is doing now; the next heartbeat line shows it. The calling thread is added to the threads each line reports. */
void p3vita_heartbeat_phase(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* A phase that also gets its own line at once, synced: for steps that may be the last thing the console does. */
void p3vita_heartbeat_event(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif
