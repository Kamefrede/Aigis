/* heartbeat.log (heartbeat_vita.h). One line a second:
 *
 *   rtc uptime_ms phase (ms in it) | user RW free KiB, newlib heap in use KiB | battery | each known thread: "name",
 *   ms of CPU since the last line, % of the time since the last line it ran, status | flip number | audio callbacks begun on cores
 *   0/1/2/3 since the last line (audio_vita.h)
 *
 * The known threads are the main thread (the game's) and every thread made since the start (memory_vita.c's create wrapper reports them: the render, movie
 * decode and audio threads among them); a deleted one leaves the line. The kernel's current-CPU field is not printed: for a thread that waits it reads -1 or
 * 32767, not where it ran.
 *
 * Each write is synced with sceIoSyncByFd: a power-off loses at most the line being written. */
#include <malloc.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>

#include "audio_vita.h"
#include "diag_vita.h"
#include "heartbeat_vita.h"

#define PATH "ux0:data/Orpheus/Persona3FES/heartbeat.log"
#define MAX_THREADS 24

extern uint32_t p4pc_flip_count(void);

typedef struct Known {
    SceUID id;
    SceUInt64 lastClocks;
} Known;

static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static SceUID sFd = -1;
static char sPhase[160] = "start";
static SceUInt64 sPhaseSince;
static Known sThreads[MAX_THREADS];
static int sThreadCount;

static void write_synced(const char *line, int length)
{
    if (sceIoWrite(sFd, line, (SceSize)length) < 0) { /* a wake of the console invalidates the descriptor (kept_file_vita.h) */
        const SceUID fresh = sceIoOpen(PATH, SCE_O_WRONLY | SCE_O_APPEND, 0666);

        if (fresh < 0) {
            return; /* the card is not back yet: the next line tries again */
        }
        sceIoClose(sFd);
        sFd = fresh;
        sceIoWrite(sFd, line, (SceSize)length);
    }
    sceIoSyncByFd(sFd, 0);
}

static int stamp(char *out, size_t size)
{
    SceDateTime now;

    sceRtcGetCurrentClockLocalTime(&now);
    return snprintf(out, size, "%02u:%02u:%02u.%03u %llu", now.hour, now.minute, now.second, now.microsecond / 1000u,
                    (unsigned long long)(sceKernelGetProcessTimeWide() / 1000u));
}

static void know_thread(SceUID id)
{
    for (int i = 0; i < sThreadCount; i++) {
        if (sThreads[i].id == id) {
            return;
        }
    }
    if (sThreadCount < MAX_THREADS) {
        sThreads[sThreadCount++] = (Known){id, 0};
    }
}

void p3vita_heartbeat_thread(SceUID id)
{
    if (sFd < 0) {
        return;
    }
    pthread_mutex_lock(&sLock);
    know_thread(id);
    pthread_mutex_unlock(&sLock);
}

static void set_phase(const char *format, va_list args)
{
    vsnprintf(sPhase, sizeof sPhase, format, args);
    sPhaseSince = sceKernelGetProcessTimeWide();
    know_thread(sceKernelGetThreadId());
}

void p3vita_heartbeat_phase(const char *format, ...)
{
    va_list args;

    if (sFd < 0) {
        return;
    }
    pthread_mutex_lock(&sLock);
    va_start(args, format);
    set_phase(format, args);
    va_end(args);
    pthread_mutex_unlock(&sLock);
}

void p3vita_heartbeat_event(const char *format, ...)
{
    char line[256];
    int n;
    va_list args;

    if (sFd < 0) {
        return;
    }
    pthread_mutex_lock(&sLock);
    va_start(args, format);
    set_phase(format, args);
    va_end(args);
    n = stamp(line, sizeof line);
    n += snprintf(line + n, sizeof line - (size_t)n, " event %s\n", sPhase);
    write_synced(line, n < (int)sizeof line ? n : (int)sizeof line - 1);
    pthread_mutex_unlock(&sLock);
}

static int beat(void)
{
    static char line[2048];
    static SceUInt64 lastBeat;
    const SceUInt64 now = sceKernelGetProcessTimeWide();
    const SceUInt64 window = lastBeat != 0 && now > lastBeat ? now - lastBeat : 1;
    SceKernelFreeMemorySizeInfo memory = {.size = sizeof memory};
    const struct mallinfo heap = mallinfo();
    int n;

    sceKernelGetFreeMemorySize(&memory);
    n = stamp(line, sizeof line);
    n += snprintf(line + n, sizeof line - (size_t)n,
                  " phase %s (%llu ms) | userRW %u heap %u KiB | battery %d%% %dmV temp %d charging %d ac %d |",
                  sPhase, (unsigned long long)((now - sPhaseSince) / 1000u), (unsigned)(memory.size_user / 1024u), (unsigned)(heap.uordblks / 1024u),
                  scePowerGetBatteryLifePercent(),
                  scePowerGetBatteryVolt(), scePowerGetBatteryTemp(), scePowerIsBatteryCharging(), scePowerIsPowerOnline());
    for (int i = 0; i < sThreadCount && n < (int)sizeof line; i++) {
        SceKernelThreadInfo info = {.size = sizeof info};
        SceUInt64 ran;

        if (sceKernelGetThreadInfo(sThreads[i].id, &info) < 0) {
            sThreads[i--] = sThreads[--sThreadCount];
            continue;
        }
        ran = sThreads[i].lastClocks != 0 ? info.runClocks - sThreads[i].lastClocks : 0;
        n += snprintf(line + n, sizeof line - (size_t)n, " \"%s\" %llums %llu%% st%x", info.name, (unsigned long long)(ran / 1000u),
                      (unsigned long long)(ran * 100u / window), (unsigned)info.status);
        sThreads[i].lastClocks = info.runClocks;
    }
    if (n < (int)sizeof line) {
        unsigned cores[4];

        p3vita_audio_cores(cores);
        n += snprintf(line + n, sizeof line - (size_t)n, " | flip %u | audio cores %u/%u/%u/%u", (unsigned)p4pc_flip_count(), cores[0], cores[1], cores[2],
                      cores[3]);
    }
    lastBeat = now;
    if (n >= (int)sizeof line - 1) {
        n = (int)sizeof line - 2;
    }
    line[n++] = '\n';
    write_synced(line, n);
    return 0;
}

static volatile int sQuit;
static SceUID sThread = -1;

static int heartbeat_thread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    while (!__atomic_load_n(&sQuit, __ATOMIC_ACQUIRE)) {
        pthread_mutex_lock(&sLock);
        beat();
        pthread_mutex_unlock(&sLock);
        sceKernelDelayThread(1000000);
    }
    return 0;
}

/* The exit's teardown destroys sLock under a running heartbeat, which then took the dead lock (a data abort on
 * hardware): the thread stops before the teardown, within one beat. */
static void stop_at_exit(void)
{
    SceUInt timeout = 2 * 1000 * 1000;

    __atomic_store_n(&sQuit, 1, __ATOMIC_RELEASE);
    if (sceKernelWaitThreadEnd(sThread, NULL, &timeout) < 0) fprintf(stderr, "p3vita: heartbeat: its thread did not stop at exit\n");
}

void p3vita_heartbeat_start(void)
{
    SceUID thread;

    if (!p3vita_diag("heartbeat")) {
        return;
    }
    sFd = sceIoOpen(PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (sFd < 0) {
        fprintf(stderr, "p3vita: heartbeat: cannot open %s: 0x%08x\n", PATH, (unsigned)sFd);
        return;
    }
    sPhaseSince = sceKernelGetProcessTimeWide();
    know_thread(sceKernelGetThreadId());
    /* Above the game's threads, so a thread that never yields does not stop the heartbeat. */
    thread = sceKernelCreateThread("p3vita heartbeat", heartbeat_thread, 0x10000100 - 32, 16 * 1024, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);
    if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
        fprintf(stderr, "p3vita: heartbeat: cannot start its thread: 0x%08x\n", (unsigned)thread);
        sceIoClose(sFd);
        sFd = -1;
        return;
    }
    sThread = thread;
    atexit(stop_at_exit);
    fprintf(stderr, "p3vita: heartbeat in %s\n", PATH);
}
