/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b0df0 (retail 0x004b0df0, 432 bytes): makes the triangulation's polygon (func_004b0b10) from a path. arg0 holds the path's points (24
 * bytes each, x and y at +4 and +8) as {RwSList, -1} or {array, count}; the last point closes the path and is left out. The polygon comes from the
 * polygon free list (0x0095ed98), its vertex array from the engine's malloc (slot 0x00960178), and its ring holds one node per vertex (the node
 * free list, 0x0095ed94: {next, index}), entered at the last. Returns the polygon (0 when the free list has none; with no vertex array when the
 * malloc fails).
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it, without the translation's register file and stack frame. The slots are
 * called with the types their functions have, so p4_fn_g2h_sig hands back the function itself instead of an indirect-call adapter. */

#include "p4pc/ee_game.h"

#define NODE_FREE_LIST 0x0095ed94u
#define POLYGON_FREE_LIST 0x0095ed98u
#define ENGINE_MALLOC 0x00960178u
#define FREE_LIST_ALLOC 0x00960188u
#define ALLOC_HINT 0x30190u

typedef void *(*FreeListAllocFn)(void *freeList, uint32_t hint);
typedef void *(*EngineMallocFn)(uint32_t size, uint32_t hint);

extern int32_t pathPointArray(void *) __asm__("func_004c2090");
extern int32_t pathPointCount(void *) __asm__("func_004c2120");

static uint32_t *polygonAlloc(uint32_t freeList)
{
    return ((FreeListAllocFn)p4_fn_g2h_sig((uint32_t)EE_LWU(FREE_LIST_ALLOC), P4_SIG(2, 1, 1, 0, 0, 0, 0, 0)))(P4_G2H((uint32_t)EE_LWU(freeList)),
                                                                                                              ALLOC_HINT);
}

/* retail 0x004b0df0 (432 bytes) */
int32_t func_004b0df0(void * arg0)
{
    const int32_t *path = arg0;
    uint32_t points = path[1] == -1 ? (uint32_t)pathPointArray(P4_G2H((uint32_t)path[0])) : (uint32_t)path[0];
    int32_t count = (path[1] == -1 ? pathPointCount(P4_G2H((uint32_t)path[0])) : path[1]) - 1;
    uint32_t *polygon = polygonAlloc(POLYGON_FREE_LIST);
    uint32_t *vertices;
    uint32_t tail = 0;
    int32_t i;

    if (polygon == NULL) {
        return 0;
    }
    polygon[0] = 0;
    polygon[1] = 0;
    polygon[4] = 0;
    polygon[3] = 0;
    vertices = ((EngineMallocFn)p4_fn_g2h_sig((uint32_t)EE_LWU(ENGINE_MALLOC), P4_SIG(2, 1, 0, 0, 0, 0, 0, 0)))((uint32_t)count << 3, ALLOC_HINT);
    polygon[4] = (uint32_t)P4_H2G(vertices);
    if (polygon[4] == 0) {
        return (int32_t)P4_H2G(polygon);
    }
    for (i = 0; i < count; i++) {
        uint32_t *node = polygonAlloc(NODE_FREE_LIST);
        const uint32_t *point = P4_G2H(points + (uint32_t)i * 24u);
        uint32_t *vertex = (uint32_t *)P4_G2H(polygon[4]) + 2 * i;

        if (node != NULL) {
            node[0] = 0;
            node[1] = 0xffffffffu;
        }
        node[1] = (uint32_t)i;
        vertex[0] = point[1];
        vertex[1] = point[2];
        if (tail == 0) {
            node[0] = (uint32_t)P4_H2G(node);
        } else {
            uint32_t *last = P4_G2H(tail);

            node[0] = last[0];
            last[0] = (uint32_t)P4_H2G(node);
        }
        tail = (uint32_t)P4_H2G(node);
    }
    polygon[1] = tail;
    polygon[3] = (uint32_t)count;
    return (int32_t)P4_H2G(polygon);
}
