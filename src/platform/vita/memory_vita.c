/* Memory high-water marks (memory_vita.h). One line:
 *
 *   p3vita: memory (why) t=s | free userRW now/min KiB | heap size, in use now/peak, sbrk peak KiB
 *   | guest stack arena and port storage peak KiB | each thread: stack used/size KiB
 *
 * The peaks are the highest of the samples, with two exceptions. The exit line is followed by newlib's malloc_stats, whose "max system bytes" is the exact
 * high-water mark of the heap's sbrk: the heap must be at least that big. A thread stack's peak counts the bytes below its top that no longer hold the fill the
 * kernel gave the stack (Vita3K fills with 0xcc; the bottom word is read as the fill). */
#include <malloc.h>
#include <reent.h>
#include <stddef.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include "diag_vita.h"
#include "heartbeat_vita.h"
#include "memory_vita.h"
#include "p4pc/gmem.h"
#include "../../render/gxm/gxm.h"

#define SAMPLE_US 100000
#define REPORT_EVERY_US 60000000ull
#define REPORT_GROWTH (1024u * 1024u)
#define MAX_THREADS 24

typedef struct Thread {
    SceUID id;
    char name[32];
    unsigned stack_size;
    unsigned stack_used;
    int gone;
} Thread;

/* Every thread made through sceKernelCreateThread (SDL's, pthreads', ours): the link wraps the create and delete calls (--wrap) so a stack is
 * never read after its thread is deleted. */
static pthread_mutex_t sThreadLock = PTHREAD_MUTEX_INITIALIZER;
static Thread sThreads[MAX_THREADS];
static int sThreadCount;

static pthread_mutex_t sReportLock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int sOn;
static unsigned sFreeMin = ~0u;
static unsigned sHeapPeak, sSbrkPeak;
static unsigned sReportedHeap, sReportedSbrk;
static SceUInt64 sLastReport;

/* Bytes of the stack [base, base + size) that have been written: the stack grows down, so its untouched part is the run of the fill word from the bottom. */
static unsigned stack_used(const void *base, unsigned size)
{
    const unsigned *word = base;
    const unsigned words = size / sizeof *word;
    unsigned untouched = 0;

    while (untouched < words && word[untouched] == word[0]) {
        untouched++;
    }
    return size - untouched * (unsigned)sizeof *word;
}

static void measure_thread(Thread *thread)
{
    SceKernelThreadInfo info = {.size = sizeof info};

    if (sceKernelGetThreadInfo(thread->id, &info) < 0 || info.stack == NULL) {
        return;
    }
    snprintf(thread->name, sizeof thread->name, "%s", info.name);
    thread->stack_size = (unsigned)info.stackSize;
    thread->stack_used = stack_used(info.stack, (unsigned)info.stackSize);
}

static void know_thread(SceUID id)
{
    pthread_mutex_lock(&sThreadLock);
    if (sThreadCount < MAX_THREADS) {
        sThreads[sThreadCount++] = (Thread){.id = id};
    }
    pthread_mutex_unlock(&sThreadLock);
}

/* The thread's last measurement before its stack goes away. */
static void forget_thread(SceUID id)
{
    pthread_mutex_lock(&sThreadLock);
    for (int i = 0; i < sThreadCount; i++) {
        if (sThreads[i].id == id && !sThreads[i].gone) {
            if (atomic_load(&sOn)) {
                measure_thread(&sThreads[i]);
            }
            sThreads[i].gone = 1;
        }
    }
    pthread_mutex_unlock(&sThreadLock);
}

SceUID __real_sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, SceSize stack, SceUInt attr, int affinity,
                                    const SceKernelThreadOptParam *option);
int __real_sceKernelDeleteThread(SceUID id);
int __real_sceKernelExitDeleteThread(int status);

SceUID __wrap_sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, SceSize stack, SceUInt attr, int affinity,
                                    const SceKernelThreadOptParam *option)
{
    const SceUID id = __real_sceKernelCreateThread(name, entry, priority, stack, attr, affinity, option);

    if (id >= 0) {
        know_thread(id);
        p3vita_heartbeat_thread(id);
    }
    return id;
}

int __wrap_sceKernelDeleteThread(SceUID id)
{
    forget_thread(id);
    return __real_sceKernelDeleteThread(id);
}

int __wrap_sceKernelExitDeleteThread(int status)
{
    forget_thread(sceKernelGetThreadId());
    return __real_sceKernelExitDeleteThread(status);
}

/* newlib's malloc grows its heap only through _sbrk_r (the link wraps it), and returns NULL when that fails. The heap is sized for the
 * game's state from a measurement (os_vita.c), and movie pictures live in their own pool (src/movie/mpeg2_dec.c), so a failed grow is a
 * sizing bug: the game stops here with the line, instead of going on with a NULL that a caller may not check. Inside malloc's lock: no
 * allocation here. */
void *__real__sbrk_r(struct _reent *reent, ptrdiff_t increment);
extern int _newlib_heap_size_user;

void *__wrap__sbrk_r(struct _reent *reent, ptrdiff_t increment)
{
    void *const old = __real__sbrk_r(reent, increment);
    if (old == (void *)-1) {
        char line[160];
        snprintf(line, sizeof line, "p3vita: newlib heap exhausted: sbrk(%d) failed, heap %u KiB (_newlib_heap_size_user, os_vita.c): stopping\n",
                 (int)increment, (unsigned)_newlib_heap_size_user / 1024u);
        fputs(line, stderr);
        abort();
    }
    return old;
}

static unsigned free_user(void)
{
    SceKernelFreeMemorySizeInfo info = {.size = sizeof info};

    return sceKernelGetFreeMemorySize(&info) < 0 ? 0u : (unsigned)info.size_user;
}

static unsigned heap_size(void)
{
    SceKernelMemBlockInfo info = {.size = sizeof info};
    void *probe = malloc(1);

    sceKernelGetMemBlockInfoByAddr(probe, &info);
    free(probe);
    return (unsigned)info.mappedSize;
}

static void sample(void)
{
    const struct mallinfo heap = mallinfo();
    const unsigned free_now = free_user();

    if (free_now < sFreeMin) {
        sFreeMin = free_now;
    }
    if ((unsigned)heap.uordblks > sHeapPeak) {
        sHeapPeak = (unsigned)heap.uordblks;
    }
    if ((unsigned)heap.arena > sSbrkPeak) {
        sSbrkPeak = (unsigned)heap.arena;
    }
}

static void report(const char *why)
{
    static char line[2048];
    const struct mallinfo heap = mallinfo();
    int n;

    pthread_mutex_lock(&sReportLock);
    n = snprintf(line, sizeof line, "p3vita: memory (%s) t=%llu | free userRW %u/%u | heap %u: in use %u/%u, sbrk peak %u", why,
                 (unsigned long long)(sceKernelGetProcessTimeWide() / 1000000u), free_user() / 1024u, sFreeMin / 1024u, heap_size() / 1024u,
                 (unsigned)heap.uordblks / 1024u, sHeapPeak / 1024u, sSbrkPeak / 1024u);
    if (n < (int)sizeof line) {
        n += snprintf(line + n, sizeof line - (size_t)n, " | guest stack arena %u of %u, port storage %u of %u |", p4_guest_stack_arena_peak() / 1024u,
                      P4_GUEST_STACKS_SIZE / 1024u, p4_gport_used() / 1024u, (P4_GUEST_SIZE - P4_GUEST_STACKS - P4_GUEST_STACKS_SIZE) / 1024u);
    }
    if (n < (int)sizeof line) {
        const P3GxmMemory gxm = p3gxm_memory();
        n += snprintf(line + n, sizeof line - (size_t)n, " gxm geometry copies %u/%u in blocks %u, gpu blocks %u/%u, released %u rasters %u geometries, replaced %u |",
                      (unsigned)(gxm.geometryCopies / 1024u), (unsigned)(gxm.geometryCopiesPeak / 1024u), (unsigned)(gxm.geometryBlocks / 1024u),
                      (unsigned)(gxm.gpuBlocks / 1024u),
                      (unsigned)(gxm.gpuBlocksPeak / 1024u), (unsigned)gxm.rastersReleased, (unsigned)gxm.geometriesReleased, (unsigned)gxm.assetsReplaced);
    }
    pthread_mutex_lock(&sThreadLock);
    for (int i = 0; i < sThreadCount && n < (int)sizeof line; i++) {
        if (!sThreads[i].gone) {
            measure_thread(&sThreads[i]);
        }
        n += snprintf(line + n, sizeof line - (size_t)n, " %s%s %u/%u", sThreads[i].name, sThreads[i].gone ? "(gone)" : "", sThreads[i].stack_used / 1024u,
                      sThreads[i].stack_size / 1024u);
    }
    pthread_mutex_unlock(&sThreadLock);
    fprintf(stderr, "%s KiB\n", line);
    sReportedHeap = sHeapPeak;
    sReportedSbrk = sSbrkPeak;
    sLastReport = sceKernelGetProcessTimeWide();
    pthread_mutex_unlock(&sReportLock);
}

static int memory_thread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    for (;;) {
        sample();
        if (sSbrkPeak >= sReportedSbrk + REPORT_GROWTH || sHeapPeak >= sReportedHeap + REPORT_GROWTH) {
            report("peak");
        } else if (sceKernelGetProcessTimeWide() - sLastReport >= REPORT_EVERY_US) {
            report("minute");
        }
        sceKernelDelayThread(SAMPLE_US);
    }
    return 0;
}

static void report_at_exit(void)
{
    sample();
    report("exit");
    malloc_stats();
}

void p3vita_memory_mark(const char *why)
{
    if (atomic_load(&sOn)) {
        report(why);
    }
}

void p3vita_memory_start(void)
{
    SceUID thread;

    if (!p3vita_diag("memory")) {
        return;
    }
    atomic_store(&sOn, 1);
    know_thread(sceKernelGetThreadId());
    /* Above the game's threads, as the heartbeat's: a thread that never yields does not stop the samples. */
    thread = sceKernelCreateThread("p3vita memory", memory_thread, 0x10000100 - 32, 16 * 1024, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);
    if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
        fprintf(stderr, "p3vita: memory: cannot start its thread: 0x%08x\n", (unsigned)thread);
        return;
    }
    atexit(report_at_exit);
    report("start");
}
