/* K_Clump_UpdateObjects with the port's one attach per walk (overrides/001a70a0.c, overrides/001a7170.c) against retail's attach per
 * atomic that is not skinned: random clumps of skinned and unskinned atomics over random frame trees and node tables, some walks with
 * the root already in the dirty list. RwFrameUpdateObjects (func_004cb270) is modelled as RenderWare's: it links the root into the dirty
 * list when the root's dirty bits are clear, then sets the root's and the frame's bits. The node table, the frame bits, the dirty list,
 * each atomic's hierarchy pointer and state, and the order of the skinned-atomic calls must come out the same.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 tools/p3/tests/clump_attach_once_test.c -o clump_attach_once_test && ./clump_attach_once_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef int16_t s16;
typedef int32_t s32;
typedef uint32_t u32;

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "clump_attach_once_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

/* A frame is 16 bytes: its ID at +0 (func_00466720) and its index at +4; children, dirty bits and the dirty list are side tables. */
#define MAX_FRAMES 300
#define MAX_ATOMICS 40
static u8 frames[MAX_FRAMES][16];
static int child_first[MAX_FRAMES], child_next[MAX_FRAMES];
static u8 frame_bits[MAX_FRAMES];
static int dirty_list[MAX_FRAMES * MAX_ATOMICS], n_dirty;

static s32 func_00466720(u8 *frame) { return *(s32 *)frame; }
static void func_004cb270(u8 *frame)
{
    if ((frame_bits[0] & 3) == 0) dirty_list[n_dirty++] = *(s32 *)(frame + 4);
    frame_bits[0] |= 3;
    frame_bits[*(s32 *)(frame + 4)] |= 0xc;
}
static void func_004cb6e0(u8 *frame, u8 *(*cb)(u8 *, u8 *), u8 *data)
{
    for (int c = child_first[*(s32 *)(frame + 4)]; c >= 0; c = child_next[c]) cb(frames[c], data);
}

#include "../../../overrides/00465930.c"
#include "../../../overrides/00466640.c"

typedef struct { int skinned; } RpGeometry;
typedef struct { RpGeometry *geometry; s32 state; void *hierarchy; } RpAtomic;
typedef struct { RpAtomic atomics[MAX_ATOMICS]; int count; } RpClump;
typedef u8 RpHAnimHierarchy;
static RpGeometry skinned_geometry = {1}, rigid_geometry = {0};
static int skin_calls[MAX_ATOMICS], n_skin_calls;

static s32 func_0048a2c0(RpGeometry *geometry) { return geometry->skinned; }
static s32 func_0048a480(RpAtomic *object) { return object->state; }
static void func_0048a3f0(RpAtomic *object, u32 mode) { object->state = (s32)mode; }
static void FUN_0048a2a0(RpAtomic *object, void *data)
{
    object->hierarchy = data;
    skin_calls[n_skin_calls++] = object->state;
}
static void func_004916d0(RpClump *clump, RpAtomic *(*cb)(RpAtomic *, void *), void *data)
{
    for (int i = 0; i < clump->count; i++) cb(&clump->atomics[i], data);
}

#include "../../../overrides/001a70a0.c"
#include "../../../overrides/001a7170.c"

/* decomp/src/Kosaka/k_clump.c: retail's callback and walk */
static RpAtomic *retail_cb(RpAtomic *object, void *data)
{
    if (func_0048a2c0(object->geometry) != 0) {
        s32 state = func_0048a480(object);
        if (state != 0 && state != 3 && state != 1) func_0048a3f0(object, 2);
        FUN_0048a2a0(object, data);
    } else {
        func_00466640(data);
    }
    return object;
}

static void retail_update(RpClump *clump, RpHAnimHierarchy *hierarchy) { func_004916d0(clump, retail_cb, hierarchy); }

static unsigned rng = 4242;
static unsigned next_rand(void) { rng = rng * 1103515245u + 12345u; return rng >> 8; }

static void make_tree(int n, int ids)
{
    for (int f = 0; f < n; f++) {
        *(s32 *)frames[f] = (s32)(next_rand() % (unsigned)ids);
        *(s32 *)(frames[f] + 4) = f;
        child_first[f] = -1;
    }
    for (int f = 1; f < n; f++) {
        int parent = (int)(next_rand() % (unsigned)f);
        child_next[f] = child_first[parent];
        child_first[parent] = f;
    }
}

typedef struct {
    u8 table[MAX_FRAMES * 16];
    u8 bits[MAX_FRAMES];
    int dirty[MAX_FRAMES * MAX_ATOMICS], n_dirty;
    RpClump clump;
    int skin_calls[MAX_ATOMICS], n_skin_calls;
} State;

/* one walk from the same start, retail's or the port's */
static void walk(State *out, const u8 *table, const u8 *bits, const RpClump *clump, int nodes_n, int port)
{
    u8 hier[0x18] = {0};

    memcpy(out->table, table, sizeof out->table);
    memcpy(frame_bits, bits, sizeof frame_bits);
    out->clump = *clump;
    n_dirty = n_skin_calls = 0;
    *(s32 *)(hier + 4) = nodes_n;
    *(u8 **)(hier + 0x10) = out->table;
    *(u8 **)(hier + 0x14) = frames[0];
    if (port) K_Clump_UpdateObjects(&out->clump, hier);
    else retail_update(&out->clump, hier);
    for (int i = 0; i < out->clump.count; i++)
        if (out->clump.atomics[i].hierarchy == hier) out->clump.atomics[i].hierarchy = (void *)1;
    memcpy(out->bits, frame_bits, sizeof out->bits);
    memcpy(out->dirty, dirty_list, sizeof out->dirty);
    out->n_dirty = n_dirty;
    memcpy(out->skin_calls, skin_calls, sizeof out->skin_calls);
    out->n_skin_calls = n_skin_calls;
}

static int run(int frames_n, int nodes_n, int ids, int atomics_n, int rigid_share, int root_dirty)
{
    static u8 table[MAX_FRAMES * 16], bits[MAX_FRAMES];
    static State retail, port;
    RpClump clump;
    int rigid = 0;

    make_tree(frames_n, ids);
    for (int i = 0; i < nodes_n * 16; i++) table[i] = (u8)next_rand();
    for (int i = 0; i < nodes_n; i++) *(s32 *)(table + i * 16) = (s32)(next_rand() % (unsigned)(ids + 4));
    memset(bits, 0, sizeof bits);
    if (root_dirty) bits[0] = 3;
    clump.count = atomics_n;
    for (int i = 0; i < atomics_n; i++) {
        int is_rigid = (int)(next_rand() % 100) < rigid_share;
        rigid += is_rigid;
        clump.atomics[i] = (RpAtomic){is_rigid ? &rigid_geometry : &skinned_geometry, (s32)(next_rand() % 5), NULL};
    }

    walk(&retail, table, bits, &clump, nodes_n, 0);
    walk(&port, table, bits, &clump, nodes_n, 1);
    CHECK(memcmp(retail.table, port.table, sizeof retail.table) == 0);
    CHECK(memcmp(retail.bits, port.bits, sizeof retail.bits) == 0);
    CHECK(retail.n_dirty == port.n_dirty && memcmp(retail.dirty, port.dirty, sizeof(int) * (size_t)retail.n_dirty) == 0);
    CHECK(memcmp(&retail.clump, &port.clump, sizeof retail.clump) == 0);
    CHECK(retail.n_skin_calls == port.n_skin_calls && memcmp(retail.skin_calls, port.skin_calls, sizeof(int) * (size_t)retail.n_skin_calls) == 0);
    return rigid;
}

int main(void)
{
    int attached_twice = 0;

    for (int t = 0; t < 400; t++) {
        int frames_n = 1 + (int)(next_rand() % MAX_FRAMES), nodes_n = (int)(next_rand() % 200), ids = 1 + (int)(next_rand() % 200);
        int atomics_n = (int)(next_rand() % MAX_ATOMICS) + 1;
        attached_twice += run(frames_n, nodes_n, ids, atomics_n, (int)(next_rand() % 101), (int)(next_rand() % 2)) > 1;
    }
    run(30, 40, 10, 30, 100, 0);    /* the battle Persona's shape: every atomic rigid */
    run(30, 40, 10, 30, 0, 0);      /* every atomic skinned: no attach at all */
    run(1, 0, 1, 1, 100, 0);        /* an empty node table */
    CHECK(attached_twice > 100);    /* retail attached more than once in most walks (the comparison is not vacuous) */
    if (fails) return 1;
    printf("clump_attach_once_test: ok\n");
    return 0;
}
