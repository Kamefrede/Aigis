/* The kept fade animations (src/platform/maestro_kept.c) against a model of RenderWare's allocator: random reads of fade files hand out
 * blocks (some freed again before the read ends, some free-list blocks of entries), the playing scribbles over the kept blocks, and every
 * take must put back exactly the bytes the read left, at the same addresses. Also: a file in use is not taken twice, a file outside
 * camp/fade/ is not kept, a block of the read that the animation does not reach (the tessellation's scratch buffers) is not kept and may
 * be freed, a kept block that something frees stops its file from being taken, an animation whose task ends before its bytes are copied
 * is destroyed as before, the engine's free-list slots point at the recorder only during a read, and the read-ahead is due once after each
 * movie, not at boot.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -Iinclude tools/p3/tests/maestro_kept_test.c src/platform/maestro_kept.c -o maestro_kept_test && ./maestro_kept_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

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

int main(void)
{
    static Live live[FILES][BLOCKS];
    static uint8_t *copies[FILES][BLOCKS];
    uint32_t liveCount[FILES];
    uint8_t *root[FILES];
    char path[FILES][64];
    uint32_t f, i, round;

    void *slotPage = (void *)(uintptr_t)(POOL_ALLOC_SLOT & ~0xFFFu);

    if (mmap(slotPage, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) {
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
        check(p3_maestro_keep_begin("camp/fade/if_ninth.anm") == 0, "no file is kept past the eighth");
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

    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    printf("maestro_kept_test: ok\n");
    return 0;
}
