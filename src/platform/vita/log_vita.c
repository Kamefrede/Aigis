/* orpheus.log through a ring and a writer thread (log_vita.h).
 *
 * The writer and the exit flush call only the kernel: newlib's _exit tears newlib down (_free_vita_newlib) before it calls sceKernelExitProcess, so
 * newlib's locks and file table are gone by the time the wrapper runs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "diag_vita.h"
#include "log_vita.h"

#define WAKE 1u
#define READY 2u
/* Below the game's threads (the default user priority): the card waits, a frame does not. */
#define WRITER_PRIORITY (0x10000100 + 16)
#define WRITER_STACK (sizeof(P3VitaLogRing) + 16u * 1024u)

static P3VitaLogRing *sRing;
static SceKernelLwMutexWork sLock; /* the ring's counters and sWriterIdle */
static SceKernelLwMutexWork sIo;   /* held by whoever is writing ring bytes to the file */
static SceUID sEvents = -1;
static SceUID sFd = -1;
static char sPath[256];
static int sWriterIdle;

static void write_all(const char *bytes, uint32_t length)
{
    while (length > 0) {
        int wrote = sceIoWrite(sFd, bytes, length);

        if (wrote < 0) { /* a wake of the console invalidates the descriptor (kept_file_vita.h) */
            sceIoClose(sFd);
            sFd = sceIoOpen(sPath, SCE_O_WRONLY | SCE_O_APPEND, 0666);
            wrote = sceIoWrite(sFd, bytes, length);
        }
        if (wrote <= 0) {
            return; /* the card refused: the bytes are dropped, as the unbuffered stream dropped them */
        }
        bytes += wrote;
        length -= (uint32_t)wrote;
    }
}

/* Writes the ring until it is empty. The bytes between `written` and `appended` stay put while they are written: a printing thread only fills the free part. */
static void drain(void)
{
    sceKernelLockLwMutex(&sIo, 1, NULL);
    for (;;) {
        uint32_t pending, start, chunk;

        sceKernelLockLwMutex(&sLock, 1, NULL);
        pending = sRing->appended - sRing->written;
        if (pending == 0) {
            sWriterIdle = 1;
            sceKernelUnlockLwMutex(&sLock, 1);
            break;
        }
        sceKernelUnlockLwMutex(&sLock, 1);
        start = sRing->written % P3VITA_LOG_RING_SIZE;
        chunk = pending < P3VITA_LOG_RING_SIZE - start ? pending : P3VITA_LOG_RING_SIZE - start;
        write_all(sRing->data + start, chunk);
        sceKernelLockLwMutex(&sLock, 1, NULL);
        sRing->written += chunk;
        sceKernelUnlockLwMutex(&sLock, 1);
    }
    sceKernelUnlockLwMutex(&sIo, 1);
}

/* The ring is a local of this thread: a crash dump captures every thread's stack whole, so the ring is in every dump. The thread never returns. */
static int writer(SceSize args, void *argp)
{
    P3VitaLogRing ring;

    (void)args;
    (void)argp;
    memcpy(ring.magic, P3VITA_LOG_RING_MAGIC, sizeof ring.magic);
    ring.size = P3VITA_LOG_RING_SIZE;
    ring.appended = 0;
    ring.written = 0;
    ring.fullWaits = 0;
    sRing = &ring;
    sceKernelSetEventFlag(sEvents, READY);
    for (;;) {
        drain();
        sceKernelWaitEventFlag(sEvents, WAKE, SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR, NULL, NULL);
    }
    return 0;
}

/* newlib's write hook of stdout and stderr: called once per flushed buffer, under the stream's lock. */
static _READ_WRITE_RETURN_TYPE append(struct _reent *reent, void *cookie, const char *bytes, _READ_WRITE_BUFSIZE_TYPE length)
{
    _READ_WRITE_BUFSIZE_TYPE left = length;

    (void)reent;
    (void)cookie;
    while (left > 0) {
        uint32_t room, at, first, count;
        int wake;

        sceKernelLockLwMutex(&sLock, 1, NULL);
        room = P3VITA_LOG_RING_SIZE - (sRing->appended - sRing->written);
        if (room == 0) {
            sRing->fullWaits++;
            sceKernelUnlockLwMutex(&sLock, 1);
            sceKernelDelayThread(1000);
            continue;
        }
        count = (uint32_t)left < room ? (uint32_t)left : room;
        at = sRing->appended % P3VITA_LOG_RING_SIZE;
        first = count < P3VITA_LOG_RING_SIZE - at ? count : P3VITA_LOG_RING_SIZE - at;
        memcpy(sRing->data + at, bytes, first);
        memcpy(sRing->data, bytes + first, count - first);
        sRing->appended += count;
        wake = sWriterIdle;
        sWriterIdle = 0;
        sceKernelUnlockLwMutex(&sLock, 1);
        if (wake) {
            sceKernelSetEventFlag(sEvents, WAKE);
        }
        bytes += count;
        left -= (_READ_WRITE_BUFSIZE_TYPE)count;
    }
    return length;
}

void p3vita_log_start(const char *path)
{
    SceUID thread;

    snprintf(sPath, sizeof sPath, "%s", path);
    sFd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_APPEND, 0666);
    if (sFd < 0) {
        fprintf(stderr, "p3vita: log: cannot open %s for its writer (0x%08x): every line is written as it is printed\n", path, (unsigned)sFd);
        return;
    }
    sEvents = sceKernelCreateEventFlag("p3vita log", SCE_EVENT_WAITMULTIPLE, 0, NULL);
    if (sEvents < 0 || sceKernelCreateLwMutex(&sLock, "p3vita log ring", 0, 0, NULL) < 0 || sceKernelCreateLwMutex(&sIo, "p3vita log io", 0, 0, NULL) < 0) {
        fprintf(stderr, "p3vita: log: cannot make the writer's locks: every line is written as it is printed\n");
        return;
    }
    thread = sceKernelCreateThread("p3vita log", writer, WRITER_PRIORITY, WRITER_STACK, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);
    if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
        fprintf(stderr, "p3vita: log: cannot start the writer (0x%08x): every line is written as it is printed\n", (unsigned)thread);
        return;
    }
    sceKernelWaitEventFlag(sEvents, READY, SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR, NULL, NULL);
    fflush(stdout);
    fflush(stderr);
    stdout->_write = append;
    stderr->_write = append;
}

int __real_sceKernelExitProcess(int res);

/* Every way out of the process ends here (log_vita.h), after newlib's teardown and the streams' last flush. */
int __wrap_sceKernelExitProcess(int res)
{
    if (sRing != NULL) {
        drain();
        if (sRing->fullWaits != 0) {
            char line[128];
            const int length = snprintf(line, sizeof line, "p3vita: log: the ring was full %u times; the printing thread waited for the card\n",
                                        (unsigned)sRing->fullWaits);

            write_all(line, (uint32_t)length);
        }
    }
    return __real_sceKernelExitProcess(res);
}

static uint64_t thread_cpu_us(void)
{
    SceKernelThreadInfo info = {.size = sizeof info};

    return sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0 ? 0 : info.runClocks;
}

#define BENCH_LINES 200
#define BENCH_PATH "ux0:data/Orpheus/Persona3FES/logbench.log"

void p3vita_log_bench(void)
{
    FILE *old;
    uint64_t wall[4], cpu[4];

    if (!p3vita_diag("logbench")) {
        return;
    }
    if (sRing == NULL) {
        fprintf(stderr, "p3vita: logbench: the ring is not running; nothing to compare\n");
        return;
    }
    /* the old path: an unbuffered stream appending to a file, as stderr was on orpheus.log */
    old = fopen(BENCH_PATH, "w");
    if (old == NULL || freopen(BENCH_PATH, "a", old) == NULL) {
        fprintf(stderr, "p3vita: logbench: cannot open %s\n", BENCH_PATH);
        return;
    }
    setvbuf(old, NULL, _IONBF, 0);
    wall[0] = sceKernelGetProcessTimeWide();
    cpu[0] = thread_cpu_us();
    for (int i = 0; i < BENCH_LINES; i++) {
        fprintf(old, "p3vita: logbench: old path, line %d of %d\n", i + 1, BENCH_LINES);
    }
    wall[1] = sceKernelGetProcessTimeWide();
    cpu[1] = thread_cpu_us();
    fclose(old);
    remove(BENCH_PATH);
    wall[2] = sceKernelGetProcessTimeWide();
    cpu[2] = thread_cpu_us();
    for (int i = 0; i < BENCH_LINES; i++) {
        fprintf(stderr, "p3vita: logbench: new path, line %d of %d\n", i + 1, BENCH_LINES);
    }
    wall[3] = sceKernelGetProcessTimeWide();
    cpu[3] = thread_cpu_us();
    while (__atomic_load_n(&sRing->written, __ATOMIC_ACQUIRE) != __atomic_load_n(&sRing->appended, __ATOMIC_ACQUIRE)) {
        sceKernelDelayThread(100);
    }
    fprintf(stderr,
            "p3vita: logbench: %d lines each; old path (unbuffered append) %llu us wall, %.1f us a line, %llu us CPU; new path (the ring) %llu us wall, %.1f us a "
            "line, %llu us CPU; the writer had them in the file %llu us after the first\n",
            BENCH_LINES, (unsigned long long)(wall[1] - wall[0]), (double)(wall[1] - wall[0]) / BENCH_LINES, (unsigned long long)(cpu[1] - cpu[0]),
            (unsigned long long)(wall[3] - wall[2]), (double)(wall[3] - wall[2]) / BENCH_LINES, (unsigned long long)(cpu[3] - cpu[2]),
            (unsigned long long)(sceKernelGetProcessTimeWide() - wall[2]));
}
