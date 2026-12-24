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

/* Blocks of LARGE_BLOCK bytes and up get a memblock of their own, as glibc gives them an mmap on Linux. In the heap, the stream buffers
 * that grow by realloc as bigger flips come (p4pkt_front.c's 1, 2 then 4 MiB, each of live.c's two slots in steps from 0.3 to 2.4 MB)
 * left a hole at each move that small blocks then split: on rooftop the heap's top passed 17 MiB with 11-13 MiB in use, and the next
 * 2.8 MB grow failed. Everything the port and its libraries allocate goes through these wrappers (the link wraps malloc, calloc, realloc
 * and free); newlib's own internal calls stay in the heap, and so does memalign. */
#define LARGE_BLOCK (1024u * 1024u)
#define PAGE 4096u

typedef struct {
    SceUID block;
    size_t size;     /* the bytes asked for */
    size_t capacity; /* the bytes after the header the block holds */
    uint32_t pad;    /* 16 bytes, so a block keeps malloc's alignment */
} LargeHeader;

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *pointer, size_t size);
void __real_free(void *pointer);
void __wrap_free(void *pointer);
static unsigned free_user(void);

static atomic_uintptr_t sHeapBase, sHeapEnd;
static atomic_uint sLargeBytes, sLargePeak;

/* newlib's heap is one memblock, taken before main. */
static int in_heap(const void *pointer)
{
    if (atomic_load(&sHeapEnd) == 0) {
        SceKernelMemBlockInfo info = {.size = sizeof info};
        void *probe = __real_malloc(1);
        sceKernelGetMemBlockInfoByAddr(probe, &info);
        __real_free(probe);
        atomic_store(&sHeapBase, (uintptr_t)info.mappedBase);
        atomic_store(&sHeapEnd, (uintptr_t)info.mappedBase + info.mappedSize);
    }
    return (uintptr_t)pointer >= atomic_load(&sHeapBase) && (uintptr_t)pointer < atomic_load(&sHeapEnd);
}

static LargeHeader *header_of(void *pointer) { return (LargeHeader *)pointer - 1; }

/* A failed block is a sizing bug, as a failed heap grow is (__wrap__sbrk_r): the game stops with the line. */
static void *large_alloc(size_t size)
{
    const size_t blockSize = (sizeof(LargeHeader) + size + PAGE - 1u) & ~(size_t)(PAGE - 1u);
    const SceUID block = sceKernelAllocMemBlock("p3vita large", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, blockSize, NULL);
    void *base = NULL;
    if (block < 0 || sceKernelGetMemBlockBase(block, &base) < 0) {
        char line[160];
        snprintf(line, sizeof line, "p3vita: no memblock for a %u-byte block (0x%08x), free user RW %u KiB: stopping\n", (unsigned)size, (unsigned)block,
                 free_user() / 1024u);
        fputs(line, stderr);
        abort();
    }
    LargeHeader *header = base;
    *header = (LargeHeader){block, size, blockSize - sizeof *header, 0};
    const unsigned bytes = atomic_fetch_add(&sLargeBytes, (unsigned)blockSize) + (unsigned)blockSize;
    unsigned peak = atomic_load(&sLargePeak);
    while (bytes > peak && !atomic_compare_exchange_weak(&sLargePeak, &peak, bytes)) {
    }
    return header + 1;
}

static void large_free(void *pointer)
{
    const LargeHeader *header = header_of(pointer);
    atomic_fetch_sub(&sLargeBytes, (unsigned)(header->capacity + sizeof *header));
    sceKernelFreeMemBlock(header->block);
}

void *__wrap_malloc(size_t size)
{
    return size >= LARGE_BLOCK ? large_alloc(size) : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    size_t bytes;
    if (__builtin_mul_overflow(count, size, &bytes)) return NULL;
    if (bytes < LARGE_BLOCK) return __real_calloc(count, size);
    void *pointer = large_alloc(bytes);
    memset(pointer, 0, bytes);
    return pointer;
}

void *__wrap_realloc(void *pointer, size_t size)
{
    if (pointer == NULL) return __wrap_malloc(size);
    const int heap = in_heap(pointer);
    if (heap && size < LARGE_BLOCK) return __real_realloc(pointer, size);
    if (!heap && size >= LARGE_BLOCK && size <= header_of(pointer)->capacity) {
        header_of(pointer)->size = size;
        return pointer;
    }
    const size_t old = heap ? malloc_usable_size(pointer) : header_of(pointer)->size;
    void *moved = size >= LARGE_BLOCK ? large_alloc(size) : __real_malloc(size);
    if (moved == NULL) return NULL;
    memcpy(moved, pointer, old < size ? old : size);
    __wrap_free(pointer);
    return moved;
}

void __wrap_free(void *pointer)
{
    if (pointer == NULL || in_heap(pointer)) {
        __real_free(pointer);
        return;
    }
    large_free(pointer);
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
        n += snprintf(line + n, sizeof line - (size_t)n, " | large blocks %u/%u | guest stack arena %u of %u, port storage %u of %u |", atomic_load(&sLargeBytes) / 1024u,
                      atomic_load(&sLargePeak) / 1024u, p4_guest_stack_arena_peak() / 1024u,
                      P4_GUEST_STACKS_SIZE / 1024u, p4_gport_used() / 1024u, (P4_GUEST_SIZE - P4_GUEST_STACKS - P4_GUEST_STACKS_SIZE) / 1024u);
    }
    if (n < (int)sizeof line) {
        const P3GxmMemory gxm = p3gxm_memory();
        n += snprintf(line + n, sizeof line - (size_t)n, " gxm geometry copies %u/%u in blocks %u, textures in blocks %u, gpu blocks %u/%u, released %u rasters %u geometries, replaced %u |",
                      (unsigned)(gxm.geometryCopies / 1024u), (unsigned)(gxm.geometryCopiesPeak / 1024u), (unsigned)(gxm.geometryBlocks / 1024u), (unsigned)(gxm.texelBlocks / 1024u),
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
