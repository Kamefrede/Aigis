/* The stripifier's triangle table with the edge table (src/platform/p4rw_tristrip_edges.c, as config/p4rw_fixes.txt makes func_003c67b0 call
 * it) against the table func_003c67b0 builds through func_003c65b0's walk of the edge list (Izanagi overrides/003c65b0.c and 003c67b0.c, as the
 * mirrored P4 library has them after config/p4rw_fixes.txt's earlier rows), both copied below: random meshes of 1 to 400 triangles over few
 * vertices, so edges are shared by two, three or more triangles, run both ways and also without a table (the fallback to the walk). Every pool
 * allocation (which pool, which block, in order), every edge each triangle gets and every byte of the edge and triangle records must come out
 * the same.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 tools/p3/tests/tristrip_edges_test.c src/platform/p4rw_tristrip_edges.c -o tristrip_edges_test && ./tristrip_edges_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef int32_t s32;
typedef uint32_t u32;

_Static_assert(sizeof(void *) == 4, "build with -m32: guest addresses are host pointers");

extern void *p4_strip_edges_new(u32 triangles);
extern u8 *p4_strip_edges_take(void *table, u32 a, u32 b);
extern void p4_strip_edges_add(void *table, u32 a, u32 b, u8 *edge);
extern void p4_strip_edges_free(void *table);

/* Two pools of records (triangles 0x24 bytes, edges 0x10) handing out blocks in order; each allocation is logged. */
#define MAX_TRIANGLES 400
#define BLOCKS (3 * MAX_TRIANGLES)
typedef struct Pool {
    u8 blocks[BLOCKS][0x24];
    int next;
} Pool;
typedef struct World {
    Pool pools[2];
    u32 *table[MAX_TRIANGLES];
    u32 edgeList;
    u32 allocations[MAX_TRIANGLES + BLOCKS];
    int allocationCount;
} World;
static World *world;

static void *poolAlloc(u8 *pool, u32 tag)
{
    int which = pool == (u8 *)&world->pools[1];
    Pool *p = &world->pools[which];

    if (p->next >= BLOCKS || tag != 0x30502u) {
        fprintf(stderr, "tristrip_edges_test: pool exhausted or wrong tag\n");
        return 0;
    }
    world->allocations[world->allocationCount++] = (u32)which << 16 | (u32)p->next;
    memset(p->blocks[p->next], 0xAB, sizeof p->blocks[0]);
    return p->blocks[p->next++];
}

/* ---- func_003c65b0 (Izanagi overrides/003c65b0.c) ---- */
static u8 *walk_003c65b0(u8 *arg0, u32 **arg1, u32 arg2, u32 arg3, s32 arg4, u32 *arg5)
{
    u8 *e;

    e = (u8 *)*arg1;
    while (e != (u8 *)0) {
        if ((arg2 & 0xFFFF) == *(u16 *)(e + 2) && (arg3 & 0xFFFF) == *(u16 *)(e + 0)
            && *(u32 *)(e + 8) == 0) {
            u8 *obj = *(u8 **)(e + 4);

            *(u8 *)(obj + 0x20) = *(u8 *)(obj + 0x20) + 1;
            obj = (u8 *)arg5[arg4];
            *(u8 *)(obj + 0x20) = *(u8 *)(obj + 0x20) + 1;
            *(u32 *)(e + 8) = arg5[arg4];
            return e;
        }
        e = *(u8 **)(e + 0xC);
    }
    e = (u8 *)poolAlloc(arg0, 0x30502);
    *(u16 *)(e + 0) = (u16)arg2;
    *(u16 *)(e + 2) = (u16)arg3;
    *(u32 *)(e + 4) = arg5[arg4];
    *(u32 *)(e + 8) = 0;
    *(u32 *)(e + 0xC) = (u32)*arg1;
    *arg1 = (u32 *)e;
    return e;
}

static u32 p4c_003c65b0_003c67b0(u32 pool, u32 key, u32 a, u32 b, u32 i, u32 t)
{
    return (u32)walk_003c65b0((u8 *)pool, (u32 **)key, a, b, (s32)i, (u32 *)t);
}

/* ---- the edge function of config/p4rw_fixes.txt's func_003c67b0 rows ---- */
static u32 edge_003c67b0(void *edges, u32 pool, u32 head, u32 a, u32 b, u32 i, u32 table)
{
    u32 **arg1 = (u32 **)head;
    u32 *arg5 = (u32 *)table;
    u8 *e;

    if (edges == 0) {
        return p4c_003c65b0_003c67b0(pool, head, a, b, i, table);
    }
    e = p4_strip_edges_take(edges, a, b);
    if (e != 0) {
        u8 *obj = *(u8 **)(e + 4);

        *(u8 *)(obj + 0x20) = *(u8 *)(obj + 0x20) + 1;
        obj = (u8 *)arg5[i];
        *(u8 *)(obj + 0x20) = *(u8 *)(obj + 0x20) + 1;
        *(u32 *)(e + 8) = arg5[i];
        return (u32)e;
    }
    e = (u8 *)poolAlloc((u8 *)pool, 0x30502);
    *(u16 *)(e + 0) = (u16)a;
    *(u16 *)(e + 2) = (u16)b;
    *(u32 *)(e + 4) = arg5[i];
    *(u32 *)(e + 8) = 0;
    *(u32 *)(e + 0xC) = (u32)*arg1;
    *arg1 = (u32 *)e;
    p4_strip_edges_add(edges, a, b, e);
    return (u32)e;
}

/* The loop of func_003c67b0: way 0 the walk, 1 the edge table, 2 the edge function without a table. */
static void buildTable(u32 count, const u16 *triangles, int way)
{
    void *edges = way == 1 ? p4_strip_edges_new(count) : 0;
    u32 pool = (u32)&world->pools[1];
    u32 head = (u32)&world->edgeList;
    u32 table = (u32)world->table;
    const u16 *t = triangles;
    u32 i;

    for (i = 0; i < count; i++, t += 10) {
        u32 *o = (u32 *)poolAlloc((u8 *)&world->pools[0], 0x30502);

        world->table[i] = o;
        *(u8 *)((u8 *)o + 0x20) = 0;
        o[0] = i;
        o[5] = 0;
        o[4] = 0;
        o[6] = 0;
        if (way == 0) {
            o[1] = p4c_003c65b0_003c67b0(pool, head, t[0], t[1], i, table);
            o[2] = p4c_003c65b0_003c67b0(pool, head, t[1], t[2], i, table);
            o[3] = p4c_003c65b0_003c67b0(pool, head, t[2], t[0], i, table);
        } else {
            o[1] = edge_003c67b0(edges, pool, head, t[0], t[1], i, table);
            o[2] = edge_003c67b0(edges, pool, head, t[1], t[2], i, table);
            o[3] = edge_003c67b0(edges, pool, head, t[2], t[0], i, table);
        }
    }
    if (way == 1) {
        p4_strip_edges_free(edges);
    }
}

static u32 seed = 12345u;
static u32 next(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* A world's pointers as offsets from its start, so two worlds at different addresses compare byte for byte. */
static void relocate(World *w)
{
    u32 base = (u32)w;
    u32 end = base + (u32)sizeof *w;
    u32 *word = (u32 *)w;
    u32 i;

    for (i = 0; i < sizeof *w / 4; i++) {
        if (word[i] >= base && word[i] < end) {
            word[i] -= base;
        }
    }
}

int main(void)
{
    static World worlds[3];
    static u16 triangles[MAX_TRIANGLES * 10];
    int cases = 0, failed = 0;
    long edgesMade = 0, edgesShared = 0;

    for (int round = 0; round < 20000; round++) {
        u32 count = 1 + next() % MAX_TRIANGLES;
        u32 vertices = 2 + next() % (round % 4 == 0 ? 8u : 3 * count);

        for (u32 i = 0; i < count * 10; i++) {
            triangles[i] = (u16)(i % 10 < 3 ? (round % 7 == 0 ? 0xFFF0u + next() % 16 : next() % vertices) : next());
        }
        for (int way = 0; way < 3; way++) {
            world = &worlds[way];
            memset(world, 0, sizeof *world);
            buildTable(count, triangles, way);
            relocate(world);
        }
        cases++;
        if (memcmp(&worlds[0], &worlds[1], sizeof worlds[0]) != 0 || memcmp(&worlds[0], &worlds[2], sizeof worlds[0]) != 0) {
            if (failed++ < 10)
                fprintf(stderr, "tristrip_edges_test: FAIL round %d (%u triangles over %u vertices): %d / %d / %d allocations\n", round, count,
                        vertices, worlds[0].allocationCount, worlds[1].allocationCount, worlds[2].allocationCount);
        }
        edgesMade += worlds[0].pools[1].next;
        edgesShared += 3 * (long)count - worlds[0].pools[1].next;
    }
    printf("tristrip_edges_test: %d meshes, %ld edges made, %ld edges found on the list, %d failed\n", cases, edgesMade, edgesShared, failed);
    return failed != 0;
}
