/* The kept fade animations (src/platform/maestro_kept.c) against a model of RenderWare's allocator: random reads of fade files hand out
 * blocks (some freed again before the read ends, some free-list blocks of entries), the playing scribbles over the kept blocks, and every
 * take must put back exactly the bytes the read left, at the same addresses. Also: a file in use is not taken twice, a file outside
 * camp/fade/ is not kept, a block of the read that the animation does not reach (the tessellation's scratch buffers) is not kept and may
 * be freed, a kept block that something frees stops its file from being taken, an animation whose task ends before its bytes are copied
 * is destroyed as before, the engine's free-list slots point at the recorder only during a read, and the read-ahead is due once after each
 * movie, not at boot. The reader: files queued are read on a coroutine in slices that end at the flip's time budget, with the game's
 * coroutine, interrupt flag, recording and free-list slots in force between slices, keep the same blocks as a read in one go, finish at
 * once before another Maestro read, and the Rt2d device words a slice's settings changed are the game's again after it. The Dark Hour card's
 * files: kept only when the reader reads them, taken as the read left them, and forgotten when their task ends, the other kept files intact.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Iinclude tools/p3/tests/maestro_kept_test.c src/platform/maestro_kept.c -o maestro_kept_test && ./maestro_kept_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>

#include "p4pc/os.h"

_Static_assert(sizeof(void *) == 4, "build with -m32: guest addresses are host pointers");

extern void p3_maestro_note_alloc(void *block, uint32_t size);
extern void p3_maestro_note_free(void *block);
extern void *p3_maestro_kept_take(const char *path);
extern int p3_maestro_keep_begin(const char *path);
extern void p3_maestro_keep_end(const char *path, void *maestro, int inUse);
extern void p3_maestro_keep_snapshot(void *maestro);
extern int p3_maestro_kept_release(void *maestro);
extern int p3_maestro_read_ahead_due(void);
extern void p3_maestro_read_ahead_request(void);
extern void *p3_maestro_kept_forget(void);
extern void p3_maestro_read_queue(const char *path);
extern int p3_maestro_read_pending(void);
extern void p3_maestro_read_run(int all);
extern void p3_maestro_device_save(void *camera);
extern void p3_maestro_device_set(void);
extern void p3_maestro_device_restore(void);

static int failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        failures++;
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

/* A bump arena stands for the heap: blocks are never reused, so a block's address names it. */
static uint8_t arena[8u << 20];
static uint32_t arenaUsed;

static uint8_t *take(uint32_t size)
{
    uint8_t *p = arena + arenaUsed;

    arenaUsed += (size + 15u) & ~15u;
    if (arenaUsed > sizeof(arena)) {
        fprintf(stderr, "arena full\n");
        exit(1);
    }
    return p;
}

/* The engine's free-list slots live at guest 0x00960188 and 0x0096018C: the test maps that page and puts a model free list there,
 * whose new blocks of entries come from RwMalloc (and must not be recorded as blocks of the animation). */
#define POOL_ALLOC_SLOT 0x00960188u
#define POOL_FREE_SLOT 0x0096018Cu
typedef void *(*PoolAllocFn)(void *list, uint32_t hint);
typedef void *(*PoolFreeFn)(void *list, void *entry);

static uint8_t *take(uint32_t size);
static uint8_t *poolBlock;
static uint32_t poolUsed;
static uint32_t enginePoolAllocs;

static void *enginePoolAlloc(void *list, uint32_t hint)
{
    uint32_t size = *(const uint32_t *)list;

    (void)hint;
    enginePoolAllocs++;
    if (poolBlock == NULL || poolUsed + size > 4096u) {
        poolBlock = take(4096);
        p3_maestro_note_alloc(poolBlock, 4096);
        poolUsed = 0;
    }
    poolUsed += size;
    return poolBlock + poolUsed - size;
}

static void *enginePoolFree(void *list, void *entry)
{
    (void)entry;
    return list;
}

static uint32_t poolList[8] = { 48 };

static uint8_t *poolEntry(void)
{
    return ((PoolAllocFn)(uintptr_t)*(volatile uint32_t *)(uintptr_t)POOL_ALLOC_SLOT)(poolList, 0);
}

static void poolGiveBack(void *entry)
{
    void *result = ((PoolFreeFn)(uintptr_t)*(volatile uint32_t *)(uintptr_t)POOL_FREE_SLOT)(poolList, entry);

    check(result == poolList, "the free-list free slot returns the engine's result");
}

int32_t func_00503050(void)
{
    return 1;
}

/* The kernel's side of the reader: one thread, whose coroutine the reader swaps; a clock that moves 1 us per reading. */
struct p4_coro {
    ucontext_t uc;
};

static p4_coro threadCo;
static p4_coro *runningCo = &threadCo;
static uint64_t clockNs, flipStartNs;
static uint32_t flips;
static int32_t intrEnabled = 1;

p4_coro *p4_coro_create(void *stack, size_t stack_size, void (*entry)(void))
{
    p4_coro *c = calloc(1, sizeof *c);

    getcontext(&c->uc);
    c->uc.uc_stack.ss_sp = stack;
    c->uc.uc_stack.ss_size = stack_size;
    makecontext(&c->uc, entry, 0);
    return c;
}

void p4_coro_switch(p4_coro *from, p4_coro *to)
{
    swapcontext(&from->uc, &to->uc);
}

p4_coro *p4pc_kt_swap_running_coro(p4_coro *co)
{
    p4_coro *was = runningCo;

    runningCo = co;
    return was;
}

uint32_t p4pc_kt_switch_count(void)
{
    return 0;
}

uint64_t p4pc_flip_started_ns(void)
{
    return flipStartNs;
}

uint32_t p4pc_flip_count(void)
{
    return flips;
}

uint64_t p4_os_now_ns(void)
{
    return clockNs += 1000u;
}

void *p4_guest_stack_alloc(size_t size)
{
    return malloc(size);
}

int32_t func_0050d3a0(void)
{
    int32_t was = intrEnabled;

    intrEnabled = 0;
    return was;
}

int32_t func_0050d3f0(void)
{
    int32_t was = intrEnabled;

    intrEnabled = 1;
    return was;
}

void H_Maestro_ReadAheadRun(int all)
{
    p3_maestro_read_run(all);
}

static uint32_t rng = 12345;

static uint32_t next(void)
{
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

typedef struct {
    uint8_t *at;
    uint32_t size;
} Live;

static uint8_t *scratch[64];
static uint32_t scratchCount;

/* A read: `count` blocks reported as RwMalloc or free-list entries, filled with bytes; temporaries freed again, a scratch block left that
 * nothing of the animation points to; the kept blocks are chained from the root through their first word. Returns the root. */
static uint8_t *readFile(Live *live, uint32_t *liveCount, uint32_t count)
{
    uint32_t i;
    uint8_t *spare = take(32);

    p3_maestro_note_alloc(spare, 32);
    memset(spare, 0, 32);
    scratch[scratchCount++] = spare;
    *liveCount = 0;
    for (i = 0; i < count; i++) {
        int fromPool = next() % 3u == 0;
        uint32_t size = fromPool ? poolList[0] : 8u + next() % 300u;
        uint8_t *block;
        uint32_t j;

        if (fromPool) {
            block = poolEntry();
        } else {
            block = take(size);
            p3_maestro_note_alloc(block, size);
        }
        for (j = 0; j < size; j++) {
            block[j] = (uint8_t)next();
        }
        if (next() % 3u == 0) {
            if (fromPool) {
                poolGiveBack(block);
            } else {
                p3_maestro_note_free(block);
            }
        } else {
            live[*liveCount].at = block;
            live[*liveCount].size = size;
            (*liveCount)++;
        }
    }
    for (i = 0; i < *liveCount; i++) {
        uint32_t to = i + 1u < *liveCount ? (uint32_t)(uintptr_t)live[i + 1u].at : 0u;
        uint32_t back = (uint32_t)(uintptr_t)live[next() % (i + 1u)].at + 4u;

        memcpy(live[i].at, &to, 4);
        memcpy(live[i].at + 4, &back, 4);
    }
    return *liveCount ? live[0].at : NULL;
}

static void scribble(const Live *live, uint32_t count)
{
    uint32_t i;

    for (i = 0; i < count; i++) {
        if (next() % 2u) {
            live[i].at[next() % live[i].size] ^= 0x5Au;
        }
    }
}

#define FILES 7
#define BLOCKS 3000
#define READER_FILES 3

static Live readerLive[READER_FILES][BLOCKS];
static uint32_t readerLiveCount[READER_FILES];
static uint8_t *readerRoot[READER_FILES];
static uint32_t readerFilesRead;

/* The reader's read of a queued file (src/uttmx.c): the model read, its allocations interleaved with the reader's slices. */
void H_Maestro_ReadFile(const char *path)
{
    uint32_t f = readerFilesRead++;

    check(runningCo != &threadCo, "the thread's coroutine is the reader's while it reads");
    readerRoot[f] = readFile(readerLive[f], &readerLiveCount[f], 2500u);
    p3_maestro_keep_end(path, readerRoot[f], 0);
}

static void testReader(void)
{
    static const char *const paths[READER_FILES] = { "camp/fade/if_r_0a.anm", "camp/fade/if_r_0b.anm", "camp/fade/if_r_1a.anm" };
    uint8_t *gameBlocks[64];
    uint32_t slices = 0, games = 0, f, i;

    while (p3_maestro_kept_forget() != NULL) {
    }
    setenv("P3_MAESTRO_FLIP_BUDGET_US", "60", 1);
    for (f = 0; f < READER_FILES; f++) {
        p3_maestro_read_queue(paths[f]);
    }
    while (p3_maestro_read_pending() && slices < 64) {
        flips++;
        flipStartNs = clockNs;
        func_0050d3a0();
        p3_maestro_read_run(0);
        slices++;
        check(runningCo == &threadCo, "the thread's coroutine is the game's between slices");
        check(intrEnabled == 0, "the game's interrupt flag is the game's between slices");
        check(*(volatile uint32_t *)(uintptr_t)POOL_ALLOC_SLOT == (uint32_t)(uintptr_t)enginePoolAlloc,
              "the free-list slots are the engine's between slices");
        func_0050d3f0();
        /* the game allocates between slices: none of it is the read's */
        gameBlocks[games] = take(64);
        p3_maestro_note_alloc(gameBlocks[games], 64);
        games++;
    }
    check(slices > 3, "the reads run in several slices");
    check(!p3_maestro_read_pending(), "the reads end");
    check(readerFilesRead == READER_FILES, "every queued file is read");
    for (i = 0; i < games; i++) {
        p3_maestro_note_free(gameBlocks[i]);
    }
    for (f = 0; f < READER_FILES; f++) {
        static uint8_t *copies[BLOCKS];

        p3_maestro_keep_snapshot(readerRoot[f]);
        for (i = 0; i < readerLiveCount[f]; i++) {
            copies[i] = malloc(readerLive[f][i].size);
            memcpy(copies[i], readerLive[f][i].at, readerLive[f][i].size);
        }
        scribble(readerLive[f], readerLiveCount[f]);
        check(p3_maestro_kept_take(paths[f]) == readerRoot[f], "a file read in slices is kept, and the game's blocks are not its");
        for (i = 0; i < readerLiveCount[f]; i++) {
            if (memcmp(readerLive[f][i].at, copies[i], readerLive[f][i].size) != 0) {
                check(0, "a file read in slices puts back the bytes its read left");
                break;
            }
            free(copies[i]);
        }
    }

    /* a Maestro task's take finishes the reads queued in its flip */
    while (p3_maestro_kept_forget() != NULL) {
    }
    readerFilesRead = 0;
    p3_maestro_read_queue(paths[0]);
    p3_maestro_read_queue(paths[1]);
    flips++;
    flipStartNs = clockNs;
    p3_maestro_read_run(0);
    check(p3_maestro_read_pending(), "a slice leaves the rest queued");
    check(p3_maestro_kept_take("camp/fade/if_lr_0a.anm") == NULL, "another file's take reads nothing kept");
    check(!p3_maestro_read_pending() && readerFilesRead == 2, "and has finished the reads queued first");
}

/* The time change to the Dark Hour queues the card's two files; a movie's end can queue fade files behind them. */
static void testDarkHour(void)
{
    static const char *const paths[READER_FILES] = { "camp/if_t25_5a.anm", "camp/if_t25_5b.anm", "camp/fade/if_r_0a.anm" };
    static uint8_t *left[BLOCKS];
    uint32_t slices = 0, f, i;

    while (p3_maestro_kept_forget() != NULL) {
    }
    readerFilesRead = 0;
    check(p3_maestro_keep_begin(paths[0]) == 0, "the game's own read of a Dark Hour file is not kept");
    for (f = 0; f < READER_FILES; f++) {
        p3_maestro_read_queue(paths[f]);
    }
    while (p3_maestro_read_pending() && slices < 64) {
        flips++;
        flipStartNs = clockNs;
        p3_maestro_read_run(0);
        slices++;
    }
    check(slices > 1 && readerFilesRead == READER_FILES, "the Dark Hour files are read ahead in slices");

    p3_maestro_keep_snapshot(readerRoot[0]);
    scribble(readerLive[0], readerLiveCount[0]);
    for (i = 0; i < readerLiveCount[0]; i++) {
        left[i] = malloc(readerLive[0][i].size);
        memcpy(left[i], readerLive[0][i].at, readerLive[0][i].size);
    }
    check(p3_maestro_kept_take(paths[0]) == readerRoot[0], "the card's task takes the Dark Hour file read ahead");
    for (i = 0; i < readerLiveCount[0]; i++) {
        if (memcmp(readerLive[0][i].at, left[i], readerLive[0][i].size) != 0) {
            check(0, "a Dark Hour file is taken as it is, nothing put back");
            break;
        }
        free(left[i]);
    }
    check(p3_maestro_kept_take(paths[0]) == NULL, "a Dark Hour file in use is not taken twice");
    check(p3_maestro_kept_release(readerRoot[0]) == 0, "the card's task destroys its animation when it ends");
    check(p3_maestro_kept_take(paths[0]) == NULL, "and the file is no longer kept");
    p3_maestro_note_free(readerLive[1][readerLiveCount[1] / 2].at);
    check(p3_maestro_kept_take(paths[1]) == readerRoot[1], "a Dark Hour file's blocks are not watched: it is taken all the same");
    check(p3_maestro_kept_release(readerRoot[1]) == 0, "and destroyed when its task ends");

    p3_maestro_note_free(readerLive[2][readerLiveCount[2] / 2].at);
    check(p3_maestro_kept_take(paths[2]) == NULL, "a freed block still stops the fade file that moved into the forgotten one's place");
}

/* Rt2d's globals around 0x0095ED00 and a camera: what the read's settings changed is the game's again; what the read changed stays. */
static void testDevice(void)
{
    static uint32_t camera[16];
    volatile uint32_t *word = (volatile uint32_t *)(uintptr_t)0x0095EF5Cu;
    volatile uint32_t *readOwn = (volatile uint32_t *)(uintptr_t)0x0095EE00u;

    *word = 1;
    *readOwn = 7;
    camera[7] = 0x1111;
    p3_maestro_device_save(camera);
    *word = 2;
    camera[7] = 0x2222;
    p3_maestro_device_set();
    *readOwn = 8;
    p3_maestro_device_restore();
    check(*word == 1 && camera[7] == 0x1111, "the device settings are the game's after a slice");
    check(*readOwn == 8, "a word the read changed stays");
}

int main(void)
{
    static Live live[FILES][BLOCKS];
    static uint8_t *copies[FILES][BLOCKS];
    uint32_t liveCount[FILES];
    uint8_t *root[FILES];
    char path[FILES][64];
    uint32_t f, i, round;

    if (mmap((void *)(uintptr_t)0x0095E000u, 0x3000u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    *(volatile uint32_t *)(uintptr_t)POOL_ALLOC_SLOT = (uint32_t)(uintptr_t)enginePoolAlloc;
    *(volatile uint32_t *)(uintptr_t)POOL_FREE_SLOT = (uint32_t)(uintptr_t)enginePoolFree;

    check(p3_maestro_read_ahead_due() == 0, "nothing is read ahead before the opening movie");
    p3_maestro_read_ahead_request();
    check(p3_maestro_read_ahead_due() == 1, "Rt2d opened after a movie makes the read-ahead due");
    check(p3_maestro_read_ahead_due() == 0, "once");

    for (f = 0; f < FILES; f++) {
        snprintf(path[f], sizeof(path[f]), "camp/fade/if_test_%ua.anm", (unsigned)f);
        check(p3_maestro_kept_take(path[f]) == NULL, "a file never read is not kept");
        check(p3_maestro_keep_begin(path[f]) == 1, "a fade file is recorded on its first read");
        root[f] = readFile(live[f], &liveCount[f], 200u + 300u * f);
        p3_maestro_keep_end(path[f], root[f], 1);
        check(p3_maestro_kept_take(path[f]) == NULL, "a kept file is not taken before its bytes are copied");
        p3_maestro_keep_snapshot(root[f]);
        for (i = 0; i < liveCount[f]; i++) {
            copies[f][i] = malloc(live[f][i].size);
            memcpy(copies[f][i], live[f][i].at, live[f][i].size);
        }
        check(p3_maestro_kept_take(path[f]) == NULL, "a kept file in use is not taken");
        check(p3_maestro_keep_begin(path[f]) == 0, "a kept file is not recorded again");
    }

    for (round = 0; round < 20; round++) {
        for (f = 0; f < FILES; f++) {
            /* other allocations come and go between fades */
            uint8_t *other = take(64);

            p3_maestro_note_alloc(other, 64);
            p3_maestro_note_free(other);
            scribble(live[f], liveCount[f]);
            check(p3_maestro_kept_release(root[f]) == 1, "a kept animation is released, not destroyed");
            check(p3_maestro_kept_take(path[f]) == root[f], "the kept animation is taken back");
            for (i = 0; i < liveCount[f]; i++) {
                if (memcmp(live[f][i].at, copies[f][i], live[f][i].size) != 0) {
                    check(0, "a taken block has the bytes its read left");
                    break;
                }
            }
        }
    }

    {
        /* the eighth file: its task is destroyed before INITSCENE, so nothing was copied and it is destroyed as before */
        static Live cutLive[BLOCKS];
        uint32_t cutCount;
        uint8_t *cutRoot;

        check(p3_maestro_keep_begin("camp/fade/if_cut_short.anm") == 1, "the eighth file is recorded");
        cutRoot = readFile(cutLive, &cutCount, 300);
        p3_maestro_keep_end("camp/fade/if_cut_short.anm", cutRoot, 1);
        check(p3_maestro_kept_release(cutRoot) == 0, "an animation released before its bytes are copied is destroyed");
        check(p3_maestro_kept_take("camp/fade/if_cut_short.anm") == NULL, "and is not taken");
        static Live extraLive[2][BLOCKS];
        uint32_t extraCount;

        for (i = 0; i < 2; i++) {
            check(p3_maestro_keep_begin(i == 0 ? "camp/fade/if_ninth.anm" : "camp/fade/if_tenth.anm") == 1, "ten files are kept");
            p3_maestro_keep_end(i == 0 ? "camp/fade/if_ninth.anm" : "camp/fade/if_tenth.anm", readFile(extraLive[i], &extraCount, 20), 1);
        }
        check(p3_maestro_keep_begin("camp/fade/if_eleventh.anm") == 0, "no file is kept past the tenth");
    }
    check(p3_maestro_keep_begin("camp/if_t25_5a.anm") == 0, "a file outside camp/fade/ is not kept");
    {
        uint8_t stranger;
        check(p3_maestro_kept_release(&stranger) == 0, "an animation that is not kept is destroyed");
    }

    for (i = 0; i < scratchCount; i++) {
        p3_maestro_note_free(scratch[i]);
    }
    p3_maestro_kept_release(root[2]);
    check(p3_maestro_kept_take(path[2]) == root[2], "freeing the scratch blocks of the reads breaks nothing");

    p3_maestro_kept_release(root[3]);
    p3_maestro_note_free(live[3][liveCount[3] / 2].at);
    check(p3_maestro_kept_take(path[3]) == NULL, "a file with a freed block is not taken");
    p3_maestro_kept_release(root[4]);
    check(p3_maestro_kept_take(path[4]) == root[4], "the other files still are");

    check(enginePoolAllocs > 0, "the free-list slot reaches the engine's allocate while a read is recorded");
    check(*(volatile uint32_t *)(uintptr_t)POOL_ALLOC_SLOT == (uint32_t)(uintptr_t)enginePoolAlloc
              && *(volatile uint32_t *)(uintptr_t)POOL_FREE_SLOT == (uint32_t)(uintptr_t)enginePoolFree,
          "the free-list slots hold the engine's functions again after a read");

    testReader();
    testDarkHour();
    testDevice();

    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    printf("maestro_kept_test: ok\n");
    return 0;
}
