/* The fade animations kept in memory (config/mirror_fixes.txt: src/uttmx.c's H_Maestro_UpdateTask and H_Maestro_DestroyTask, src/h_fade.c's
 * H_Fade_KeepAnimations, src/h_sfdply.c's Rt2d close and open around a movie, src/h_chkmem.c's RwMalloc and RwFree).
 *
 * Every fade (src/h_fade.c) plays two Maestro files of camp/fade/: one for the fade-out, one for the fade-in. H_Maestro_UpdateTask read
 * each one with func_004b45b0 (Rt2dMaestroStreamRead) every time, and H_Maestro_DestroyTask destroyed it after: the read tessellates and
 * stripifies every shape of the file, 20.6 M guest instructions in one flip on the Vita for town's fade-out (flip 899; 2.1 M without it).
 *
 * Here a fade file's read is recorded: every block RenderWare hands out to the reading thread while func_004b45b0 runs (RwMalloc, and the
 * entries of its free lists), less those freed before it returns and those the maestro does not reach through words that point into
 * them (the tessellation keeps scratch buffers from one read to the next). The bytes of those blocks are copied aside once the frames
 * the read made are synced. The animation is never destroyed: a task for the file takes it with every block's bytes put back, at the same
 * addresses, so the pointers between the blocks hold: the object graph a new read builds, only elsewhere in the heap. What the playing
 * changed (each animation's time and keyframe, the objects' matrices, colours and depth, the order of the scene) is undone with it.
 *
 * Rt2d's close before a movie destroys its free lists, and with them the kept entries: the kept animations are destroyed and forgotten
 * there, and read again when Rt2d opens after it. A file whose kept animation is in use (two tasks for one file) is read and destroyed as
 * before. A kept block freed through RwFree (nothing does; the read's own blocks only go back through Rt2dMaestroDestroy) would make the
 * copy wrong, so that file is then read as before. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/gmem.h"
#include "p4pc/os.h"

#define KEPT_MAX 10      /* the eight fade files and the two of the Dark Hour card */
#define PATH_MAX_BYTES 256
#define OWNER_RECORDING 0xFFu

typedef struct {
    uint32_t guest;
    uint32_t size;
} Block;

typedef struct {
    char path[PATH_MAX_BYTES];
    void *maestro;
    Block *blocks;
    uint32_t count;
    uint32_t total;
    uint8_t *bytes;     /* NULL until p3_maestro_keep_snapshot */
    uint8_t inUse;
    uint8_t broken;
    uint8_t once;       /* a Dark Hour file: kept from its read ahead until its task ends, its blocks not recorded */
} Kept;

typedef struct {
    uint32_t guest;
    uint32_t index;
    uint8_t owner;
} Slot;

static Kept kept[KEPT_MAX];
static uint32_t keptCount;

/* The blocks of the read being recorded; a freed one keeps its place with size 0. */
static Block *recorded;
static uint32_t recordedCount, recordedCap;
static int recording;
/* The game thread that reads: a read that waits for the disc lets the other threads run, and what they allocate is not the read's. */
static int32_t recordingThread;
extern int32_t func_00503050(void);     /* GetThreadId */

/* Every recorded or kept block by its guest address (linear probing, deletion by backward shift). */
static Slot *slots;
static uint32_t slotMask, slotUsed;

static uint32_t slotHome(uint32_t guest)
{
    return (guest * 0x9E3779B1u) & slotMask;
}

static Slot *slotFind(uint32_t guest)
{
    uint32_t at;

    if (slots == NULL) {
        return NULL;
    }
    for (at = slotHome(guest); slots[at].guest != 0; at = (at + 1u) & slotMask) {
        if (slots[at].guest == guest) {
            return &slots[at];
        }
    }
    return NULL;
}

static void slotPut(uint32_t guest, uint8_t owner, uint32_t index);

static int slotGrow(void)
{
    Slot *old = slots;
    uint32_t oldSize = slots == NULL ? 0 : slotMask + 1u;
    uint32_t size = oldSize == 0 ? 1024u : oldSize * 2u;
    uint32_t i;

    slots = calloc(size, sizeof(Slot));
    if (slots == NULL) {
        slots = old;
        return -1;
    }
    slotMask = size - 1u;
    slotUsed = 0;
    for (i = 0; i < oldSize; i++) {
        if (old[i].guest != 0) {
            slotPut(old[i].guest, old[i].owner, old[i].index);
        }
    }
    free(old);
    return 0;
}

static void slotPut(uint32_t guest, uint8_t owner, uint32_t index)
{
    uint32_t at;

    if ((slots == NULL || (slotUsed + 1u) * 2u > slotMask + 1u) && slotGrow() != 0) {
        fprintf(stderr, "p3 maestro_kept: out of host memory\n");
        abort();
    }
    for (at = slotHome(guest); slots[at].guest != 0; at = (at + 1u) & slotMask) {
    }
    slots[at].guest = guest;
    slots[at].owner = owner;
    slots[at].index = index;
    slotUsed++;
}

static void slotRemove(Slot *slot)
{
    uint32_t hole = (uint32_t)(slot - slots);
    uint32_t at = hole;

    for (;;) {
        uint32_t home;

        at = (at + 1u) & slotMask;
        if (slots[at].guest == 0) {
            break;
        }
        home = slotHome(slots[at].guest);
        /* The entry at `at` may fill the hole when its home is not in (hole, at], cyclically. */
        if (((at - home) & slotMask) >= ((at - hole) & slotMask)) {
            slots[hole] = slots[at];
            hole = at;
        }
    }
    slots[hole].guest = 0;
    slotUsed--;
}

static Kept *keptFor(const char *path)
{
    uint32_t i;

    for (i = 0; i < keptCount; i++) {
        if (strcmp(kept[i].path, path) == 0) {
            return &kept[i];
        }
    }
    return NULL;
}

static int isFadeFile(const char *path)
{
    return strncmp(path, "camp/fade/", 10) == 0 && strlen(path) < PATH_MAX_BYTES;
}

/* The Dark Hour card's two files (h_Time25ChgDraw, decomp/src/datCalendar.c): read 41 M guest instructions in one flip (rooftop 12556). The
 * time change to the Dark Hour queues them once camp/time_chg.pak, which holds them, is loaded (22 flips before the card reads them), and
 * the card's tasks take what the reader read. One Dark Hour comes a night, so each is kept only from its read until its task ends: its bytes
 * are never put back, so its read is sliced but its blocks are not recorded. */
static int isDarkHourFile(const char *path)
{
    return strcmp(path, "camp/if_t25_5a.anm") == 0 || strcmp(path, "camp/if_t25_5b.anm") == 0;
}

/* Forgets kept[i]: its blocks are no longer watched, and the last kept animation takes its place. */
static void keptDrop(uint32_t i)
{
    Kept *k = &kept[i];
    uint32_t b;

    for (b = 0; b < k->count; b++) {
        Slot *slot = slotFind(k->blocks[b].guest);

        if (slot != NULL) {
            slotRemove(slot);
        }
    }
    free(k->blocks);
    free(k->bytes);
    keptCount--;
    if (i != keptCount) {
        *k = kept[keptCount];
        for (b = 0; b < k->count; b++) {
            Slot *slot = slotFind(k->blocks[b].guest);

            if (slot != NULL) {
                slot->owner = (uint8_t)i;
            }
        }
    }
    memset(&kept[keptCount], 0, sizeof(Kept));
}

/* Depth of calls of the engine's free-list allocate: the RwMalloc of a list's new block of entries is the list's, not the animation's
 * (its entries are recorded one by one). */
static int inPool;

static void sliceCount(void);

static void noteAlloc(void *block, uint32_t size)
{
    uint32_t guest;

    if (!recording || inPool != 0 || block == NULL || func_00503050() != recordingThread) {
        return;
    }
    guest = P4_H2G(block);
    if (recordedCount == recordedCap) {
        uint32_t cap = recordedCap == 0 ? 1024u : recordedCap * 2u;
        Block *grown = realloc(recorded, cap * sizeof(Block));

        if (grown == NULL) {
            fprintf(stderr, "p3 maestro_kept: out of host memory\n");
            abort();
        }
        recorded = grown;
        recordedCap = cap;
    }
    recorded[recordedCount].guest = guest;
    recorded[recordedCount].size = size;
    slotPut(guest, OWNER_RECORDING, recordedCount);
    recordedCount++;
}

/* RwMalloc (H_ChkMem_RwMalloc) and the free-list allocate slot report each block they hand out; on the reader (below) a block can end
 * its slice. A slice ends only here, after an allocation has returned, outside the free list's own allocate: RenderWare's free lists are
 * consistent there. */
void p3_maestro_note_alloc(void *block, uint32_t size)
{
    noteAlloc(block, size);
    if (inPool == 0 && block != NULL) {
        sliceCount();
    }
}

/* RwFree (H_ChkMem_RwFree) reports each block given back, and the free-list free slot each entry while a read is recorded. */
void p3_maestro_note_free(void *block)
{
    Slot *slot;

    if (slotUsed == 0 || block == NULL) {
        return;
    }
    slot = slotFind(P4_H2G(block));
    if (slot == NULL) {
        return;
    }
    if (slot->owner == OWNER_RECORDING) {
        recorded[slot->index].size = 0;
    } else if (!kept[slot->owner].broken) {
        kept[slot->owner].broken = 1;
        fprintf(stderr, "p3 maestro_kept: a block of %s was freed while kept (guest %08x): it is no longer put back\n",
                kept[slot->owner].path, (unsigned)slot->guest);
    }
    slotRemove(slot);
}

/* The engine's free-list slots (RwEngineInstance's allocate and free entries, 0x00960188 and 0x0096018C): every Rt2d free list
 * allocates through them. While a read is recorded they point at the two functions below, which call the engine's own and report each
 * entry. Both have the types of the engine's own (_rwFreeListAllocReal "ppi", _rwFreeListFreeReal "ppp"), so a call that would reach
 * the engine's directly reaches them directly too: a call through a slot whose declared types differ from its function's goes through
 * an indirect-call adapter (src/platform/guest.c), about 160 guest instructions on the Vita, and the eight reads free 20,400 entries. */
#define POOL_ALLOC_SLOT 0x00960188u
#define POOL_FREE_SLOT 0x0096018Cu

typedef void *(*PoolAllocFn)(void *list, uint32_t hint);
typedef void *(*PoolFreeFn)(void *list, void *entry);

static uint32_t poolAllocEngine, poolFreeEngine;
static PoolAllocFn poolAllocCall;
static PoolFreeFn poolFreeCall;

static void *poolAlloc(void *list, uint32_t hint)
{
    void *entry;

    inPool++;
    entry = poolAllocCall(list, hint);
    inPool--;
    if (entry != NULL) {
        p3_maestro_note_alloc(entry, *(const uint32_t *)list);      /* RwFreeList's first word is its entry size */
    }
    return entry;
}

static void *poolFree(void *list, void *entry)
{
    p3_maestro_note_free(entry);
    return poolFreeCall(list, entry);
}

/* The slots point at the functions above only while a kept file is read, so the game's other free lists pay nothing: the allocate slot
 * for the slices to end at, the free slot when the read is recorded. */
static int poolsHooked;

static void hookPools(int on)
{
    poolsHooked = on;
    if (on) {
        poolAllocEngine = P4_G32(POOL_ALLOC_SLOT);
        poolFreeEngine = P4_G32(POOL_FREE_SLOT);
        poolAllocCall = (PoolAllocFn)p4_fn_g2h_sig(poolAllocEngine, P4_SIG(2, 1, 1, 0, 0, 0, 0, 0));
        poolFreeCall = (PoolFreeFn)p4_fn_g2h_sig(poolFreeEngine, P4_SIG(2, 1, 1, 1, 0, 0, 0, 0));
        P4_G32(POOL_ALLOC_SLOT) = p4_fn_h2g_sig((const void *)poolAlloc, "ppi");
        if (recording) {
            P4_G32(POOL_FREE_SLOT) = p4_fn_h2g_sig((const void *)poolFree, "ppp");
        }
    } else {
        P4_G32(POOL_ALLOC_SLOT) = poolAllocEngine;
        P4_G32(POOL_FREE_SLOT) = poolFreeEngine;
    }
}

static void copyBytes(Kept *k)
{
    uint8_t *to;
    uint32_t b;

    k->bytes = malloc(k->total);
    if (k->bytes == NULL) {
        fprintf(stderr, "p3 maestro_kept: out of host memory\n");
        abort();
    }
    to = k->bytes;
    for (b = 0; b < k->count; b++) {
        memcpy(to, P4_G2H(k->blocks[b].guest), k->blocks[b].size);
        to += k->blocks[b].size;
    }
}

static void putBack(const Kept *k)
{
    const uint8_t *from = k->bytes;
    uint32_t i;

    for (i = 0; i < k->count; i++) {
        memcpy(P4_G2H(k->blocks[i].guest), from, k->blocks[i].size);
        from += k->blocks[i].size;
    }
}

/* Reads ahead, in slices. A file queued (p3_maestro_read_queue) is read by func_004b45b0 on a coroutine of its own (p4_coro) inside the
 * game thread. H_Fade_Main (src/h_fade.c) runs one slice a flip through H_Maestro_ReadAheadRun (src/uttmx.c), which sets the camera and
 * the Rt2d device as H_Maestro_UpdateTask sets them for its read, and puts the game's back after (p3_maestro_device_*). A slice ends at
 * the first allocation past its deadline: the flip's work so far (p4pc_flip_started_ns, the host clock: the Vita's real one) plus the
 * slice's must stay inside FLIP_BUDGET_US, which leaves the rest of the 33.3 ms flip to the work after H_Fade_Main. Where a read is cut
 * does not change what it builds, so the kept animations are the same on every host. Eight fade files read in one flip were 33 M guest
 * instructions on the Vita (rooftop flips 351, 7705, 9244, 24491).
 *
 * Between slices the game runs with nothing of the read in force: the thread's coroutine is the game's again (a thread switch inside the
 * read saves the read's context, p4pc_kt_swap_running_coro), the interrupt flag the game's (a slice can end inside the engine's DI/EI
 * bracket around an allocation), the recording off and the free-list slots the engine's. Rt2d's tessellation keeps scratch buffers from
 * one read to the next: every other Maestro read waits for the reads queued to end first (p3_maestro_read_finish, "forced finish"). */
#define FLIP_BUDGET_US 20000u
#define SLICE_CHECK_ALLOCS 32u
#define QUEUE_MAX 8u
#define READER_STACK (256u * 1024u)

int p3_maestro_keep_begin(const char *path);
extern void H_Maestro_ReadFile(const char *path);
extern void H_Maestro_ReadAheadRun(int all);
extern p4_coro *p4pc_kt_swap_running_coro(p4_coro *co);
extern uint32_t p4pc_kt_switch_count(void);
extern uint64_t p4pc_flip_started_ns(void);
extern uint32_t p4pc_flip_count(void);
extern int32_t func_0050d3a0(void);     /* DI */
extern int32_t func_0050d3f0(void);     /* EI */

static char queue[QUEUE_MAX][PATH_MAX_BYTES];
static uint32_t queueHead, queueCount;
static p4_coro *readerCo, *gameCo;
static int onReader;
static int sliceAll;
static uint64_t sliceDeadline;
static uint32_t sliceAllocs;
/* The interrupt-enable flag of the game and of the reader. */
static int32_t gameIntr, readerIntr;
static uint64_t flipBudgetNs;
static uint32_t readFirstFlip, readSlices, readAllocs;

static void setIntr(int32_t enabled)
{
    if (enabled) {
        func_0050d3f0();
    } else {
        func_0050d3a0();
    }
}

static void readerYield(void)
{
    int wasRecording = recording;
    int wasHooked = poolsHooked;

    if (wasHooked) {
        recording = 0;
        hookPools(0);
    }
    readerIntr = gameIntr ? func_0050d3f0() : func_0050d3a0();
    onReader = 0;
    p4pc_kt_swap_running_coro(gameCo);
    p4_coro_switch(readerCo, gameCo);
    setIntr(readerIntr);
    if (wasHooked) {
        recordingThread = func_00503050();
        recording = wasRecording;
        hookPools(1);
    }
}

static int sliceOver(void)
{
    return onReader && !sliceAll && p4_os_now_ns() >= sliceDeadline;
}

static void sliceCount(void)
{
    if (!onReader) {
        return;
    }
    readAllocs++;
    if (++sliceAllocs % SLICE_CHECK_ALLOCS == 0 && sliceOver()) {
        readerYield();
    }
}

static void readerMain(void)
{
    for (;;) {
        while (queueCount > 0) {
            const char *path = queue[queueHead];

            if (p3_maestro_keep_begin(path)) {
                H_Maestro_ReadFile(path);
            }
            queueHead = (queueHead + 1u) % QUEUE_MAX;
            queueCount--;
        }
        readerYield();
    }
}

/* Queues `path` to be read ahead and kept (p3_maestro_keep_begin decides which files are). */
void p3_maestro_read_queue(const char *path)
{
    if (queueCount == QUEUE_MAX || strlen(path) >= PATH_MAX_BYTES) {
        fprintf(stderr, "p3 maestro_read: %s not queued (queue full)\n", path);
        return;
    }
    strcpy(queue[(queueHead + queueCount) % QUEUE_MAX], path);
    queueCount++;
}

int p3_maestro_read_pending(void)
{
    return queueCount > 0;
}

/* H_Maestro_ReadAheadRun, with the camera and the Rt2d device set: one slice of the reads queued, or (`all`) the rest of them. */
void p3_maestro_read_run(int all)
{
    uint64_t start;
    uint32_t switches, allocs, flip;

    if (queueCount == 0 || onReader) {
        return;
    }
    if (readerCo == NULL) {
        void *stack = p4_guest_stack_alloc(READER_STACK);
        const char *budget = getenv("P3_MAESTRO_FLIP_BUDGET_US");

        readerCo = stack == NULL ? NULL : p4_coro_create(stack, READER_STACK, readerMain);
        if (readerCo == NULL) {
            fprintf(stderr, "p3 maestro_read: no coroutine for the reader\n");
            abort();
        }
        flipBudgetNs = 1000ull * (budget != NULL ? strtoull(budget, NULL, 10) : FLIP_BUDGET_US);
    }
    flip = p4pc_flip_count();
    if (readSlices == 0) {
        readFirstFlip = flip;
        readAllocs = 0;
    }
    start = p4_os_now_ns();
    switches = p4pc_kt_switch_count();
    allocs = readAllocs;
    sliceAll = all;
    sliceAllocs = 0;
    sliceDeadline = p4pc_flip_started_ns() + flipBudgetNs;
    gameIntr = func_0050d3a0();
    setIntr(gameIntr);
    gameCo = p4pc_kt_swap_running_coro(readerCo);
    onReader = 1;
    p4_coro_switch(gameCo, readerCo);
    readSlices++;
    fprintf(stderr, "p3 maestro_read: slice %u at flip %u: %llu us, %u blocks, %u files left, %u thread switches\n", (unsigned)readSlices,
            (unsigned)flip, (unsigned long long)((p4_os_now_ns() - start) / 1000u), (unsigned)(readAllocs - allocs), (unsigned)queueCount,
            (unsigned)(p4pc_kt_switch_count() - switches));
    if (queueCount == 0) {
        fprintf(stderr, "p3 maestro_read: done, flips %u-%u, %u slices, %u blocks\n", (unsigned)readFirstFlip, (unsigned)flip,
                (unsigned)readSlices, (unsigned)readAllocs);
        readSlices = 0;
    }
}

/* Before a Maestro read of the game's (`who`), or Rt2d's close: the reads queued end now, in this flip. */
void p3_maestro_read_finish(const char *who)
{
    if (queueCount == 0 || onReader) {
        return;
    }
    fprintf(stderr, "p3 maestro_read: forced finish at flip %u (%s): %u files left, %u blocks read of them so far\n",
            (unsigned)p4pc_flip_count(), who, (unsigned)queueCount, (unsigned)readAllocs);
    H_Maestro_ReadAheadRun(1);
}

/* The Rt2d device's settings (func_004aa390, func_004aa3d0, func_004a9f20 and func_004aa410 write them: the words of Rt2d's globals in
 * [0x0095ED00, 0x0095F000), and the camera's end-update callback at +0x18 and +0x1C) as the game had them before a slice set the read's:
 * after the slice every word still as the read's settings left it is the game's again. A word the read itself changed stays. */
#define DEVICE_LOW 0x0095ED00u
#define DEVICE_WORDS 0xC0u
#define CAMERA_WORDS 2u
#define CAMERA_FIRST 0x18u

static uint32_t deviceGame[DEVICE_WORDS + CAMERA_WORDS], deviceRead[DEVICE_WORDS + CAMERA_WORDS];
static uint32_t deviceCamera;

static void deviceWords(uint32_t *to)
{
    uint32_t i;

    for (i = 0; i < DEVICE_WORDS; i++) {
        to[i] = P4_G32(DEVICE_LOW + 4u * i);
    }
    for (i = 0; i < CAMERA_WORDS; i++) {
        to[DEVICE_WORDS + i] = P4_G32(deviceCamera + CAMERA_FIRST + 4u * i);
    }
}

void p3_maestro_device_save(void *camera)
{
    deviceCamera = P4_H2G(camera);
    deviceWords(deviceGame);
}

void p3_maestro_device_set(void)
{
    deviceWords(deviceRead);
}

void p3_maestro_device_restore(void)
{
    uint32_t now[DEVICE_WORDS + CAMERA_WORDS];
    uint32_t i;

    deviceWords(now);
    for (i = 0; i < DEVICE_WORDS + CAMERA_WORDS; i++) {
        uint32_t guest = i < DEVICE_WORDS ? DEVICE_LOW + 4u * i : deviceCamera + CAMERA_FIRST + 4u * (i - DEVICE_WORDS);

        if (now[i] == deviceRead[i]) {
            P4_G32(guest) = deviceGame[i];
        }
    }
}

/* The kept animation of `path` as its read left it, now in use, or NULL: the caller reads the file. */
void *p3_maestro_kept_take(const char *path)
{
    Kept *k;

    p3_maestro_read_finish(path);
    k = keptFor(path);

    if (k == NULL || k->inUse || k->broken) {
        return NULL;
    }
    if (k->once) {
        fprintf(stderr, "p3 maestro_kept: %s taken as read ahead at flip %u\n", path, (unsigned)p4pc_flip_count());
        k->inUse = 1;
        return k->maestro;
    }
    if (k->bytes == NULL) {
        /* read ahead (H_Fade_KeepAnimations) and never played: as the read left it, its frames synced since */
        copyBytes(k);
        k->inUse = 1;
        return k->maestro;
    }
    putBack(k);
    k->inUse = 1;
    return k->maestro;
}

/* Before func_004b45b0 reads `path`: nonzero when the read is to be kept (a fade file not kept yet, whose blocks are recorded, or a Dark
 * Hour file on the reader). */
int p3_maestro_keep_begin(const char *path)
{
    if (!(isFadeFile(path) || (onReader && isDarkHourFile(path))) || keptFor(path) != NULL || keptCount == KEPT_MAX) {
        return 0;
    }
    recordingThread = func_00503050();
    recording = isFadeFile(path);
    recordedCount = 0;
    hookPools(1);
    return 1;
}

static const Block *sortBase;

static int byGuest(const void *a, const void *b)
{
    uint32_t x = sortBase[*(const uint32_t *)a].guest, y = sortBase[*(const uint32_t *)b].guest;

    return x < y ? -1 : x > y;
}

/* The block of blocks[0..count) (sorted by address through `order`) that holds guest address `word`, or -1. */
static int32_t blockHolding(const Block *blocks, const uint32_t *order, uint32_t count, uint32_t word)
{
    uint32_t lo = 0, hi = count;

    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2u;

        if (blocks[order[mid]].guest <= word) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    if (lo == 0 || word - blocks[order[lo - 1u]].guest >= blocks[order[lo - 1u]].size) {
        return -1;
    }
    return (int32_t)order[lo - 1u];
}

/* Marks in reached[] the blocks the root block reaches through words that point into a block. A read also leaves blocks that are not
 * the animation's: the shape tessellation keeps its scratch buffers from one read to the next, and the read after frees them. */
static void markReached(const Block *blocks, uint32_t count, uint32_t root, uint8_t *reached)
{
    uint32_t *order = malloc(count * sizeof(uint32_t));
    uint32_t *stack = malloc(count * sizeof(uint32_t));
    uint32_t depth = 0, i, low, span;

    if (order == NULL || stack == NULL) {
        fprintf(stderr, "p3 maestro_kept: out of host memory\n");
        abort();
    }
    for (i = 0; i < count; i++) {
        order[i] = i;
    }
    sortBase = blocks;
    qsort(order, count, sizeof(uint32_t), byGuest);
    low = blocks[order[0]].guest;
    span = blocks[order[count - 1u]].guest + blocks[order[count - 1u]].size - low;
    reached[root] = 1;
    stack[depth++] = root;
    while (depth > 0) {
        const Block *b = &blocks[stack[--depth]];
        const uint8_t *bytes = P4_G2H(b->guest);
        uint32_t o;

        for (o = 0; o + 4u <= b->size; o += 4u) {
            uint32_t word;
            int32_t to;

            memcpy(&word, bytes + o, 4);
            if (word - low >= span) {
                continue;
            }
            to = blockHolding(blocks, order, count, word);
            if (to >= 0 && !reached[to]) {
                reached[to] = 1;
                stack[depth++] = (uint32_t)to;
            }
        }
    }
    free(order);
    free(stack);
}

static Kept *keptAdd(const char *path, void *maestro)
{
    Kept *k = &kept[keptCount++];

    memset(k, 0, sizeof(*k));
    strcpy(k->path, path);
    k->maestro = maestro;
    return k;
}

/* After the read: keeps `maestro` and, when the read was recorded, the blocks it reaches; `inUse` when the task that read it plays it now.
 * Finding those blocks reads every word of them and allocates nothing, so a slice that is over ends before it. */
void p3_maestro_keep_end(const char *path, void *maestro, int inUse)
{
    Kept *k;
    uint8_t *reached;
    uint32_t total = 0;
    uint32_t live = 0;
    uint32_t kept_ = 0;
    int32_t root = -1;
    uint32_t i;

    recording = 0;
    hookPools(0);
    if (isDarkHourFile(path)) {
        if (maestro != NULL) {
            keptAdd(path, maestro)->once = 1;
            fprintf(stderr, "p3 maestro_kept: %s kept until its task ends\n", path);
        }
        return;
    }
    if (sliceOver()) {
        readerYield();
    }
    for (i = 0; i < recordedCount; i++) {
        if (recorded[i].size != 0) {
            recorded[live++] = recorded[i];
        }
    }
    reached = calloc(live + 1u, 1);
    if (reached == NULL) {
        fprintf(stderr, "p3 maestro_kept: out of host memory\n");
        abort();
    }
    for (i = 0; maestro != NULL && i < live; i++) {
        if (recorded[i].guest == P4_H2G(maestro)) {
            root = (int32_t)i;
        }
    }
    if (root >= 0) {
        markReached(recorded, live, (uint32_t)root, reached);
    }
    for (i = 0; i < live; i++) {
        Slot *slot = slotFind(recorded[i].guest);

        if (!reached[i]) {
            slotRemove(slot);
            continue;
        }
        recorded[kept_] = recorded[i];
        slot->owner = (uint8_t)keptCount;
        slot->index = kept_;
        total += recorded[i].size;
        kept_++;
    }
    free(reached);
    if (root < 0) {
        return;
    }
    k = keptAdd(path, maestro);
    k->blocks = malloc(kept_ * sizeof(Block));
    if (k->blocks == NULL) {
        fprintf(stderr, "p3 maestro_kept: out of host memory\n");
        abort();
    }
    memcpy(k->blocks, recorded, kept_ * sizeof(Block));
    k->count = kept_;
    k->total = total;
    k->inUse = (uint8_t)(inUse != 0);
    fprintf(stderr, "p3 maestro_kept: %s kept, %u blocks, %u bytes (%u blocks of the read not reached)\n", path, (unsigned)kept_,
            (unsigned)total, (unsigned)(live - kept_));
}

/* H_Maestro_UpdateTask's INITSCENE, a flip after the read: copies the bytes of a newly kept animation's blocks. Not at the read's end: the
 * read creates RwFrames (one per shape, for its atomic) and puts them on the engine's list of dirty frames, and the camera's next begin
 * update (RwCameraBeginUpdate, at the start of this update) syncs them and takes them off the list. Bytes copied before that would put
 * back frames that say they are on the list, linked to neighbours that are long gone. */
void p3_maestro_keep_snapshot(void *maestro)
{
    uint32_t i;

    for (i = 0; i < keptCount; i++) {
        Kept *k = &kept[i];

        if (k->maestro == maestro && k->bytes == NULL && !k->broken && !k->once) {
            copyBytes(k);
        }
    }
}

/* Whether the fade files are to be read ahead (H_Fade_Main, src/h_fade.c): after Rt2d is opened after a movie. Not at boot: the opening
 * movie that follows closes Rt2d, which destroyed what was read before it (every scenario's boot). */
static int readAheadDue;

int p3_maestro_read_ahead_due(void)
{
    int due = readAheadDue;

    readAheadDue = 0;
    return due;
}

/* After the movie player opens Rt2d again (func_004b6350, H_SfdPlay_UpdateTask and H_SfdPlay_DestroyTask). */
void p3_maestro_read_ahead_request(void)
{
    readAheadDue = 1;
}

/* Before the movie player closes Rt2d (func_004b6500, H_SfdPlay_UpdateTask), which destroys its free lists and with them every kept
 * animation's entries: forgets one kept animation and returns it for the caller to destroy (one not in use: the task playing an
 * animation in use destroys it as before), or NULL when none is left. */
void *p3_maestro_kept_forget(void)
{
    p3_maestro_read_finish("Rt2d close");
    while (keptCount > 0) {
        Kept *k = &kept[keptCount - 1u];
        void *maestro = k->inUse || k->broken ? NULL : k->maestro;
        uint32_t i;

        for (i = 0; i < k->count; i++) {
            Slot *slot = slotFind(k->blocks[i].guest);

            if (slot != NULL) {
                slotRemove(slot);
            }
        }
        free(k->blocks);
        free(k->bytes);
        memset(k, 0, sizeof(*k));
        keptCount--;
        if (maestro != NULL) {
            return maestro;
        }
    }
    return NULL;
}

/* H_Maestro_DestroyTask: nonzero when `maestro` is a kept animation (it is not destroyed; the next task for its file takes it). */
int p3_maestro_kept_release(void *maestro)
{
    uint32_t i;

    for (i = 0; i < keptCount; i++) {
        if (kept[i].maestro != maestro) {
            continue;
        }
        if (kept[i].once) {
            keptDrop(i);
            return 0;
        }
        kept[i].inUse = 0;
        if (kept[i].bytes == NULL) {
            /* destroyed before its first INITSCENE (a fade cut short): no copy to put back, so it is destroyed as before */
            kept[i].broken = 1;
            return 0;
        }
        return 1;
    }
    return 0;
}
