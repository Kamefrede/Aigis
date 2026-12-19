/* H_Malloc's overlap search as config/mirror_fixes.txt rewrites it (src/Kernel/h_malloc.c hHeapFindOverlap: the scan goes on round the table
 * from the slot after each overlap) against the decomp's (each overlap starts the scan again from slot 0). Random allocation tables, packed and
 * scattered, with frees in between: every allocation must return the same address and claim the same slot.
 *
 * Build and run (from the repository root):
 *   clang -O1 tools/p3/tests/h_malloc_scan_test.c -o h_malloc_scan_test && ./h_malloc_scan_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t u32;

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "h_malloc_scan_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

typedef struct { u32 memory, size; } HHeapAlloc;
#define SLOTS 500u
#define TABLE_BASE 0x00100000u
#define HEAP_END 0x01000000u

static HHeapAlloc gHeapAllocs[SLOTS];
static const u32 gHeapAllocSlotCount = SLOTS;

/* The decomp's hHeapFindOverlap. */
static u32 retail_find(u32 candidate, u32 size)
{
    u32 end = candidate + size;
    for (u32 i = 0; i < gHeapAllocSlotCount; i++) {
        u32 length = gHeapAllocs[i].size;
        if (length != 0) {
            u32 memory = gHeapAllocs[i].memory, finish = memory + length;
            if (candidate == memory) return finish;
            else if (memory < candidate) {
                if (candidate < finish) return finish;
            } else if (finish < end) return finish;
            else if (memory < end) return finish;
        }
    }
    return candidate;
}

/* The mirror fix's hHeapFindOverlap. */
static u32 fixed_find(u32 candidate, u32 size)
{
    u32 end = candidate + size, i = 0, clean, memory, length, finish;
    u32 count = gHeapAllocSlotCount;
    for (clean = 0; clean < count; clean++) {
        length = gHeapAllocs[i].size;
        if (length != 0) {
            memory = gHeapAllocs[i].memory;
            finish = memory + length;
            if (candidate == memory || (memory < candidate ? candidate < finish : (finish < end || memory < end))) {
                candidate = finish;
                end = candidate + size;
                clean = 0;
            }
        }
        if (++i == count) i = 0;
    }
    return candidate;
}

/* H_Malloc's loop and slot claim, with the given search; returns the address (0 when the heap or the table is full: retail asserts). */
static u32 h_malloc(u32 (*find)(u32, u32), u32 size)
{
    u32 aligned = (size + 0xf) & ~0xfu, candidate = TABLE_BASE + SLOTS * sizeof(HHeapAlloc);
    for (;;) {
        u32 finish = find(candidate, aligned);
        if (finish == candidate) {
            for (u32 i = 0; i < SLOTS; i++) {
                if (gHeapAllocs[i].size == 0) {
                    gHeapAllocs[i].memory = finish;
                    gHeapAllocs[i].size = aligned;
                    return finish + aligned >= HEAP_END ? 0 : finish;
                }
            }
            return 0;
        }
        candidate = finish;
        if (candidate + aligned >= HEAP_END) return 0;
    }
}

static u32 rng = 12345;
static u32 next_rand(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}

int main(void)
{
    static HHeapAlloc copy[SLOTS];
    unsigned allocations = 0;
    for (int round = 0; round < 200; round++) {
        memset(gHeapAllocs, 0, sizeof gHeapAllocs);
        const u32 maxSize = round % 3 == 0 ? 0x40u : round % 3 == 1 ? 0x4000u : 0x40000u;
        for (int step = 0; step < 2000; step++) {
            if (next_rand() % 4 == 0) {
                u32 slot = next_rand() % SLOTS;
                gHeapAllocs[slot].memory = 0;
                gHeapAllocs[slot].size = 0;
                continue;
            }
            const u32 size = next_rand() % maxSize;
            memcpy(copy, gHeapAllocs, sizeof copy);
            const u32 want = h_malloc(retail_find, size);
            HHeapAlloc wantTable[SLOTS];
            memcpy(wantTable, gHeapAllocs, sizeof wantTable);
            memcpy(gHeapAllocs, copy, sizeof copy);
            const u32 got = h_malloc(fixed_find, size);
            CHECK(got == want);
            CHECK(memcmp(gHeapAllocs, wantTable, sizeof wantTable) == 0);
            if (got != want) {
                fprintf(stderr, "  round %d step %d size %u: retail %08x, fixed %08x\n", round, step, size, want, got);
                return 1;
            }
            allocations++;
        }
    }
    printf("h_malloc_scan_test: %u allocations, %s\n", allocations, fails ? "FAIL" : "ok");
    return fails != 0;
}
