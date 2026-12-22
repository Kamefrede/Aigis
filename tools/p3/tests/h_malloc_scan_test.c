/* H_Malloc with the overlap search of config/mirror_fixes.txt (src/Kernel/h_malloc.c) against the decomp's, whose every overlap starts the scan
 * of the table again. Random allocation tables, packed and scattered, with frees in between: every allocation must return the same address and
 * leave the same table. Built by fix_rows_test.py, which writes retail.inc and port.inc from the decompilation and the rows.
 * Exit 0 = passes, 1 = a check failed. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t u32;
typedef int32_t s32;

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "h_malloc_scan_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

typedef struct { void *memory; u32 size; } HHeapAlloc;
#define SLOTS 500u
#define TABLE_BASE 0x00100000u
#define HEAP_END ((u32)(uintptr_t)table + 0x00f00000u) /* the blocks lie after the table and are never touched */

static HHeapAlloc *gHeapAllocs;
static HHeapAlloc table[SLOTS];
static u32 gHeapAllocSlotCount = SLOTS, gHeapEnd;
static jmp_buf refused;

static s32 func_0050d3a0(void) { return 1; }
static void func_0050d3f0(void) { }
static void kwlnTaskPrintTrees(void) { }
static void K_Assert(const char *file, s32 line) { (void)file; (void)line; longjmp(refused, 1); }
static const char sClaimError[] = "", sClaimFile[] = "h_malloc.c";
#define printf(...) ((void)0)
#include "retail.inc"
#include "port.inc"
#undef printf

/* The address, 0 when the heap or the table is full: the game asserts. */
static u32 h_malloc(void *(*allocate)(size_t), u32 size)
{
    return setjmp(refused) ? 0 : (u32)(uintptr_t)allocate(size) - (u32)(uintptr_t)table + TABLE_BASE;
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
    unsigned allocations = 0, full = 0;

    gHeapAllocs = table;
    gHeapEnd = HEAP_END;
    for (int round = 0; round < 200; round++) {
        memset(gHeapAllocs, 0, sizeof table);
        const u32 maxSize = round % 3 == 0 ? 0x40u : round % 3 == 1 ? 0x4000u : 0x40000u;
        for (int step = 0; step < 2000; step++) {
            if (next_rand() % 4 == 0) {
                u32 slot = next_rand() % SLOTS;
                gHeapAllocs[slot].memory = NULL;
                gHeapAllocs[slot].size = 0;
                continue;
            }
            const u32 size = next_rand() % maxSize;
            memcpy(copy, gHeapAllocs, sizeof copy);
            const u32 want = h_malloc(retail_H_Malloc, size);
            HHeapAlloc wantTable[SLOTS];
            memcpy(wantTable, gHeapAllocs, sizeof wantTable);
            memcpy(gHeapAllocs, copy, sizeof copy);
            const u32 got = h_malloc(port_H_Malloc, size);
            CHECK(got == want);
            CHECK(memcmp(gHeapAllocs, wantTable, sizeof wantTable) == 0);
            if (got != want) {
                fprintf(stderr, "  round %d step %d size %u: retail %08x, fixed %08x\n", round, step, size, want, got);
                return 1;
            }
            allocations++;
            full += got == 0;
        }
    }
    printf("h_malloc_scan_test: %u allocations, %u refused, %s\n", allocations, full, fails ? "FAIL" : "ok");
    return fails != 0;
}
