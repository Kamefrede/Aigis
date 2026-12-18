/* The hierarchy attach (overrides/00466640.c with the frame callback of overrides/00465930.c) against the retail scan it replaces: random frame trees
 * and node tables, with frame IDs shared by several frames and by several nodes, IDs no node has, nodes no frame has, an empty table and a table larger
 * than the index (scanned). Each node's frame (+0xC), the frames' update order (func_004cb270) and every other byte of the table must come out the same.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 tools/p3/tests/hanim_attach_test.c -o hanim_attach_test && ./hanim_attach_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef int16_t s16;
typedef int32_t s32;
typedef uint32_t u32;

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "hanim_attach_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

/* A frame is 16 bytes: its ID at +0 (func_00466720) and its index at +4; children come from a side table. */
#define MAX_FRAMES 1200
static u8 frames[MAX_FRAMES][16];
static int child_first[MAX_FRAMES], child_next[MAX_FRAMES];
static int updates[MAX_FRAMES * 2], n_updates;

static s32 func_00466720(u8 *frame) { return *(s32 *)frame; }
static void func_004cb270(u8 *frame) { updates[n_updates++] = *(s32 *)(frame + 4); }
static void func_004cb6e0(u8 *frame, u8 *(*cb)(u8 *, u8 *), u8 *data)
{
    for (int c = child_first[*(s32 *)(frame + 4)]; c >= 0; c = child_next[c]) cb(frames[c], data);
}

#include "../../../overrides/00465930.c"
#include "../../../overrides/00466640.c"

/* overrides/00465930.c and 00466640.c before the index: the retail scan */
static u8 *retail_frame(u8 *arg0, u8 *arg1)
{
    for (s32 i = 0, off = 0; i < *(s32 *)(arg1 + 4); i++, off += 0x10) {
        u8 *node = *(u8 **)(arg1 + 0x10) + off;
        if (*(s32 *)node == func_00466720(arg0)) *(u8 **)(node + 0xC) = arg0;
    }
    func_004cb270(arg0);
    func_004cb6e0(arg0, retail_frame, arg1);
    return arg0;
}

static u8 *retail_attach(u8 *arg0)
{
    u8 *root = *(u8 **)(arg0 + 0x14);
    for (s32 i = 0, off = 0; i < *(s32 *)(arg0 + 4); i++, off += 0x10) {
        u8 *node = *(u8 **)(arg0 + 0x10) + off;
        if (*(s32 *)node == func_00466720(root)) *(u8 **)(node + 0xC) = root;
    }
    func_004cb270(root);
    func_004cb6e0(root, retail_frame, arg0);
    return arg0;
}

static unsigned rng = 12345;
static unsigned next_rand(void) { rng = rng * 1103515245u + 12345u; return rng >> 8; }

/* a random tree of n frames under frame 0, IDs drawn from `ids` values (so some repeat), children in random order */
static void make_tree(int n, int ids)
{
    for (int f = 0; f < n; f++) {
        *(s32 *)frames[f] = (s32)(next_rand() % (unsigned)ids) - ids / 2;
        *(s32 *)(frames[f] + 4) = f;
        child_first[f] = -1;
    }
    for (int f = 1; f < n; f++) {
        int parent = (int)(next_rand() % (unsigned)f);
        child_next[f] = child_first[parent];
        child_first[parent] = f;
    }
}

static int run(int frames_n, int nodes_n, int ids)
{
    static u8 table_a[MAX_FRAMES * 16], table_b[MAX_FRAMES * 16];
    u8 hier_a[0x18] = {0}, hier_b[0x18] = {0};
    int updates_a[MAX_FRAMES * 2], n_a;

    make_tree(frames_n, ids);
    for (int i = 0; i < nodes_n * 16; i++) table_a[i] = (u8)next_rand();
    for (int i = 0; i < nodes_n; i++) *(s32 *)(table_a + i * 16) = (s32)(next_rand() % (unsigned)(ids + 4)) - ids / 2;   /* some IDs no frame has */
    memcpy(table_b, table_a, sizeof table_a);
    *(s32 *)(hier_a + 4) = *(s32 *)(hier_b + 4) = nodes_n;
    *(u8 **)(hier_a + 0x10) = table_a;
    *(u8 **)(hier_b + 0x10) = table_b;
    *(u8 **)(hier_a + 0x14) = *(u8 **)(hier_b + 0x14) = frames[0];

    n_updates = 0;
    retail_attach(hier_a);
    memcpy(updates_a, updates, sizeof updates);
    n_a = n_updates;
    n_updates = 0;
    CHECK(func_00466640(hier_b) == hier_b);
    CHECK(n_updates == n_a && memcmp(updates, updates_a, sizeof(int) * (size_t)n_a) == 0);
    CHECK(memcmp(table_a, table_b, sizeof table_a) == 0);
    CHECK(p3_attach_hier == NULL);
    return memcmp(table_a, table_b, sizeof table_a) == 0;
}

int main(void)
{
    int set = 0;

    for (int t = 0; t < 300; t++) {
        int frames_n = 1 + (int)(next_rand() % 200), nodes_n = (int)(next_rand() % 200), ids = 1 + (int)(next_rand() % 300);
        run(frames_n, nodes_n, ids);
    }
    run(1, 0, 4);                                       /* an empty table */
    run(150, 150, 1);                                   /* every frame and node shares one ID: the last frame of the walk wins */
    run(MAX_FRAMES, P3_ATTACH_NODES, 2 * MAX_FRAMES);   /* the largest table the index holds */
    run(MAX_FRAMES, P3_ATTACH_NODES + 1, 2 * MAX_FRAMES);   /* one node more: the retail scan */

    /* the walk sets something at all (the check above is not vacuous) */
    make_tree(4, 1);
    {
        u8 table[16] = {0}, hier[0x18] = {0};
        *(s32 *)(hier + 4) = 1;
        *(u8 **)(hier + 0x10) = table;
        *(u8 **)(hier + 0x14) = frames[0];
        *(s32 *)table = *(s32 *)frames[0];
        func_00466640(hier);
        set = *(u8 **)(table + 0xC) != NULL;
    }
    CHECK(set);
    if (fails) return 1;
    printf("hanim_attach_test: ok\n");
    return 0;
}
