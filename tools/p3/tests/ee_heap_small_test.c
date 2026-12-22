/* The small-block front of the game's malloc (heap_malloc_small in src/platform/ee_heap.c) against the translated retail allocator behind it: from the
 * same heap, the front (with the allocator behind it where the front returns 0) and the allocator alone must return the same block and leave the same
 * bytes, break, lock and interrupt state, over random allocations and frees.
 *
 * Build and run (from the repository root):
 *   clang -m32 -msse2 -DP4_GUEST_FIXED_BASE=0x98000000 -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/ee_heap_small_test.c src/platform/guest.c \
 *     src/platform/os/os_posix.c -o ee_heap_small_test && ./ee_heap_small_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#ifndef HEAP_FILE
#define HEAP_FILE "../../../src/platform/ee_heap.c"
#endif
#include HEAP_FILE
#include "p4pc/guest.h"

enum { ARENA_BYTES = 1256, HEAP_START = 0x00A00000, HEAP_BYTES = 0x14000, BLOCKS = 300, ROUNDS = 60000, PHASE_ROUNDS = 700 };
enum { TRIM_THRESHOLD = HEAP_ARENA + 1160, SBRK_BASE = HEAP_ARENA + 1176, REENT = 0x00700000 };

typedef struct {
    uint8_t arena[ARENA_BYTES], heap[HEAP_BYTES];
    uint32_t heap_break, result;
    int32_t interrupts;
} State;

static uint32_t heap_break = HEAP_START;
static int32_t interrupts = 1;
static uint32_t in_handler;
static State before, small, retail;

uint32_t QueryIntrContext(void) { return in_handler; }
int32_t func_0050d3a0(void) { const int32_t was = interrupts; interrupts = 0; return was; }
int32_t func_0050d3f0(void) { const int32_t was = interrupts; interrupts = 1; return was; }
uint64_t p4pc_ee_heap_sbrk(int32_t increment)
{
    const uint32_t old = heap_break;
    if (old + (uint32_t)increment > HEAP_START + HEAP_BYTES) return UINT64_MAX;
    heap_break = old + (uint32_t)increment;
    return old;
}

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

static void save(State *state, uint32_t result)
{
    memcpy(state->arena, P4_G2H(HEAP_ARENA), ARENA_BYTES);
    memcpy(state->heap, P4_G2H(HEAP_START), HEAP_BYTES);
    state->heap_break = heap_break;
    state->interrupts = interrupts;
    state->result = result;
}

static void restore(const State *state)
{
    memcpy(P4_G2H(HEAP_ARENA), state->arena, ARENA_BYTES);
    memcpy(P4_G2H(HEAP_START), state->heap, HEAP_BYTES);
    heap_break = state->heap_break;
    interrupts = state->interrupts;
}

int main(void)
{
    static uint32_t blocks[BLOCKS];
    uint32_t from_bin = 0, from_remainder = 0, from_larger_bin = 0, from_top = 0, wrote_then_declined = 0, grew = 0, usable = 0;

    if (p4_guest_init() != 0) return 1;
    for (uint32_t bin = HEAP_BINS; bin < HEAP_BINS + 1024u; bin += 8u) {
        heap_store32(bin + CHUNK_FORWARD, bin);
        heap_store32(bin + CHUNK_BACK, bin);
    }
    heap_store32(TRIM_THRESHOLD, 0x2000u);
    heap_store32(SBRK_BASE, UINT32_MAX);

    for (uint32_t round = 0; round < ROUNDS; round++) {
        const uint32_t at = rnd(BLOCKS), kind = rnd(100);
        const uint32_t size = kind < 80 ? rnd(200) : kind < 97 ? rnd(700) : kind < 99 ? rnd(6000) : 0xFFFFFFE0u + rnd(32);

        const uint32_t draining = round / PHASE_ROUNDS & 1; /* an empty heap fills up from the top chunk, then drains */

        for (uint32_t i = 0; round % (2 * PHASE_ROUNDS) == 0 && i < BLOCKS; i++) {
            if (blocks[i] != 0) p4pc_ee_heap_free(REENT, blocks[i]);
            blocks[i] = 0;
        }
        in_handler = rnd(8) == 0;
        interrupts = rnd(4) != 0;
        if (blocks[at] == 0 && draining && rnd(4) != 0) continue;
        if (blocks[at] != 0) {
            if (!draining && rnd(4) != 0) continue;
            p4pc_ee_heap_free(REENT, blocks[at]);
            blocks[at] = 0;
            continue;
        }
        heap_store32(HEAP_LOCK_COUNT, rnd(8) == 0);
        heap_store32(HEAP_LOCK_STATE, rnd(2));
        save(&before, 0);
        const uint32_t remainder = heap_load32(HEAP_LAST_REMAINDER + CHUNK_FORWARD), top = heap_load32(HEAP_TOP);
        const uint32_t wanted = size < 12 ? 16 : (size + 19) & ~15u, exact = wanted < SMALL_CHUNKS_END ? heap_load32(HEAP_BINS + wanted + CHUNK_BACK) : 0;
        const uint32_t fast = heap_malloc_small(size, &usable);
        if (fast == 0) {
            save(&small, 0);
            wrote_then_declined += memcmp(&small, &before, sizeof small) != 0;
        }
        save(&small, fast != 0 ? fast : (uint32_t)heap_0043ef80(REENT, size, 0, 0));
        restore(&before);
        save(&retail, (uint32_t)heap_0043ef80(REENT, size, 0, 0));
        if ((fast != 0 && usable != heap_usable(fast)) || memcmp(&small, &retail, sizeof small) != 0) {
            fprintf(stderr, "ee_heap_small_test: FAIL round %u size %u: block %08x, not %08x, or other bytes\n", (unsigned)round, (unsigned)size, (unsigned)small.result, (unsigned)retail.result);
            return 1;
        }
        if (fast != 0) (fast == exact + CHUNK_USER ? &from_bin : fast == remainder + CHUNK_USER ? &from_remainder : fast == top + CHUNK_USER ? &from_top : &from_larger_bin)[0]++;
        else if (size < 480 && retail.result != 0) grew++;
        heap_store32(HEAP_LOCK_COUNT, 0);
        blocks[at] = retail.result;
    }
    printf("ee_heap_small_test: %u from the bin, %u from the remainder, %u from a larger bin, %u from the top, %u after the heap grew, %u declined after a write\n",
           (unsigned)from_bin, (unsigned)from_remainder, (unsigned)from_larger_bin, (unsigned)from_top, (unsigned)grew, (unsigned)wrote_then_declined);
    if (from_bin < 1000 || from_remainder < 1000 || from_larger_bin < 1000 || from_top < 1000 || grew < 10 || wrote_then_declined < 10) {
        fputs("ee_heap_small_test: FAIL too few of one kind to prove anything\n", stderr);
        return 1;
    }
    puts("ee_heap_small_test: all checks passed");
    return 0;
}
