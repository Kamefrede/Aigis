/* K_Misc_FindNextFreeResId as config/mirror_fixes.txt rewrites it (src/Kosaka/k_misc.c: one walk marks every id in a 1024-bit set, then the
 * lowest unmarked id) against the decomp's (the walk starts again from the list head each time it meets the id it is trying). Random resource
 * lists, short and long, sparse and packed, with duplicate ids, type bits above the id and every id held: the same id every time.
 *
 * Build and run (from the repository root):
 *   clang -O1 tools/p3/tests/find_next_free_res_id_test.c -o find_next_free_res_id_test && ./find_next_free_res_id_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint16_t u16;
typedef uint32_t u32;

#define RESRC_ID_MASK 0x3ff
#define RESRC_GET_ID(resTypeId) ((resTypeId) & RESRC_ID_MASK)

typedef struct Resrc {
    struct Resrc* next;
    u32 resTypeId;
} Resrc;

static Resrc* sHead;

static Resrc* MT_Scene_GetResListHead(u16 resType)
{
    (void)resType;
    return sHead;
}

/* The decomp's K_Misc_FindNextFreeResId. */
static u16 retailFind(u16 resType)
{
    u32 currId;
    Resrc* res;

    currId = 0;
    res = MT_Scene_GetResListHead(resType);
    while (res != NULL)
    {
        if (RESRC_GET_ID(res->resTypeId) == currId)
        {
            currId++;
            res = MT_Scene_GetResListHead(resType);
        }
        else
        {
            res = res->next;
        }
    }

    return currId;
}

/* The mirror's K_Misc_FindNextFreeResId (config/mirror_fixes.txt). */
static u16 mirrorFind(u16 resType)
{
    u32 currId;
    Resrc* res;
    u32 used[(RESRC_ID_MASK + 1) / 32] = {0};

    for (res = MT_Scene_GetResListHead(resType); res != NULL; res = res->next)
    {
        currId = RESRC_GET_ID(res->resTypeId);
        used[currId / 32] |= 1u << (currId % 32);
    }
    currId = 0;
    while (currId <= RESRC_ID_MASK && (used[currId / 32] & (1u << (currId % 32))) != 0)
    {
        currId++;
    }

    return currId;
}

static u32 seed = 2024u;
static u32 nextRandom(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static Resrc nodes[1100];
static int fails, cases;

static void check(int count)
{
    sHead = count > 0 ? &nodes[0] : NULL;
    for (int i = 0; i < count; i++) {
        nodes[i].next = i + 1 < count ? &nodes[i + 1] : NULL;
    }
    u16 want = retailFind(7);
    u16 got = mirrorFind(7);
    cases++;
    if (want != got && fails++ < 10) {
        fprintf(stderr, "find_next_free_res_id_test: FAIL %d resources: retail %u, mirror %u\n", count, want, got);
    }
}

int main(void)
{
    for (int round = 0; round < 3000; round++) {
        int count = (int)(nextRandom() % 300u);
        u32 range = 1u + nextRandom() % (round % 3 == 0 ? 64u : round % 3 == 1 ? 400u : 2048u);
        for (int i = 0; i < count; i++) {
            nodes[i].resTypeId = (nextRandom() % range) | (nextRandom() % 4u) << 10;
        }
        check(count);
        for (int i = 0; i < count; i++) {   /* ids 0..count-1 in a shuffled order, then one taken out */
            nodes[i].resTypeId = (u32)i;
        }
        for (int i = count - 1; i > 0; i--) {
            int j = (int)(nextRandom() % (u32)(i + 1));
            u32 t = nodes[i].resTypeId;
            nodes[i].resTypeId = nodes[j].resTypeId;
            nodes[j].resTypeId = t;
        }
        check(count);
        if (count > 0) {
            nodes[nextRandom() % (u32)count].resTypeId = 5000u;
            check(count);
        }
    }
    for (int i = 0; i < 1024; i++) {   /* every id held, in reverse, and with a duplicate */
        nodes[i].resTypeId = (u32)(1023 - i);
    }
    check(1024);
    nodes[1024].resTypeId = 3u;
    check(1025);
    check(0);
    printf("find_next_free_res_id_test: %d cases, %d failed\n", cases, fails);
    return fails != 0;
}
