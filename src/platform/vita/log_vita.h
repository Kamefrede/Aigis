/* orpheus.log without the card on the printing thread. Every line used to be an lseek and a sceIoWrite on the thread that printed it, ~6 ms of wall time a
 * line on hardware (~/.cache/p3vita/evidence/rooftop-school/handoff.md: a debug line printed 47 times a flip made flips take 300 ms). Now stdout and stderr
 * copy their bytes into a 128 KiB ring and a low-priority writer thread appends the ring to the file in large chunks. The file's bytes are the same, in the
 * same order; only when they reach the card changes.
 *
 * Nothing is lost on the way out:
 *   - every way out of the process (exit, abort, _Exit, a return from main) ends in sceKernelExitProcess, which the link wraps (cmake/vita-link.cmake): the
 *     wrapper writes what the ring still holds first;
 *   - a crash dump captures every thread's whole stack, and the ring lives on the writer's: tools/p3vita/log-ring.py prints the bytes a dump's ring had not
 *     written yet, which are the log's last lines;
 *   - a full ring makes the printing thread wait for the card, as it always did, and counts the wait (log-ring.py shows the count; a line at exit too).
 * A console that powers off, or an app killed from outside, loses what the writer had not written: the writer starts on the first byte, so that is the
 * last chunk the card was taking. heartbeat.log (heartbeat_vita.h) is the diagnostic for those runs.
 *
 * P3VITA_DIAG=logbench (diag_vita.h) times lines through the old path and this one at the start, on the hardware. */
#ifndef P4PC_VITA_LOG_VITA_H
#define P4PC_VITA_LOG_VITA_H

#include <stdint.h>

/* The ring as a dump holds it; tools/p3vita/log-ring.py reads this layout. `appended` and `written` count bytes since the start, so a byte at count c is at
 * data[c % size]; [written, appended) is what the file does not have yet. */
#define P3VITA_LOG_RING_MAGIC "p3vita log ring"
#define P3VITA_LOG_RING_SIZE (128u * 1024u)
typedef struct P3VitaLogRing {
    char magic[16];
    uint32_t size;
    uint32_t appended;
    uint32_t written;
    uint32_t fullWaits; /* the times a printing thread found the ring full and waited for the writer */
    char data[P3VITA_LOG_RING_SIZE];
} P3VitaLogRing;

/* stdout and stderr are already open on `path` (p4iso_player_log): from now on their bytes go through the ring. When the writer cannot start they stay as
 * they were. */
void p3vita_log_start(const char *path);

/* P3VITA_DIAG=logbench: the old path and the ring, timed, in orpheus.log lines starting "p3vita: logbench:". */
void p3vita_log_bench(void);

#endif
