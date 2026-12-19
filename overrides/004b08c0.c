/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b08c0 (retail 0x004b08c0, 592 bytes): splits a polygon of the triangulation (func_004b0b10) along the diagonal between two of its nodes.
 * arg0 is the polygon's guest address (+4 its ring of list nodes {next, vertex index}, +8 the output index list, +12 its vertex count, +16 its
 * vertex array), arg1 and arg2 the nodes `from` and `to`. A new polygon comes from the polygon free list (0x0095ed98). The nodes from `from` up to
 * `to` stay with arg0, closed by a new node holding `to`'s vertex; the nodes from `to` up to `from` go to the new polygon, closed by a new node
 * holding `from`'s vertex (nodes from the node free list, 0x0095ed94). Each ring keeps its nodes' order and is entered at its new node; the new
 * polygon shares the vertex array and the output list. Returns the new polygon, or 0 when the free list has none.
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it, without the translation's register file and stack frame. The free-list
 * slot (0x00960188) is called with the types RenderWare gives it, so p4_fn_g2h_sig hands back the function itself instead of an indirect-call
 * adapter. */

#include "p4pc/ee_game.h"

#define NODE_FREE_LIST 0x0095ed94u
#define POLYGON_FREE_LIST 0x0095ed98u
#define FREE_LIST_ALLOC 0x00960188u
#define ALLOC_HINT 0x30190u

typedef void *(*FreeListAllocFn)(void *freeList, uint32_t hint);

static uint32_t *splitAlloc(uint32_t freeList)
{
    return ((FreeListAllocFn)p4_fn_g2h_sig((uint32_t)EE_LWU(FREE_LIST_ALLOC), P4_SIG(2, 1, 1, 0, 0, 0, 0, 0)))(P4_G2H((uint32_t)EE_LWU(freeList)), ALLOC_HINT);
}

/* Appends node after the ring's tail (the node itself when the ring is empty) and returns it as the new tail. */
static uint32_t ringAppend(uint32_t tail, uint32_t node)
{
    uint32_t *entry = P4_G2H(node);

    if (tail == 0) {
        entry[0] = node;
    } else {
        uint32_t *last = P4_G2H(tail);

        entry[0] = last[0];
        last[0] = node;
    }
    return node;
}

static uint32_t newNode(uint32_t tail, uint32_t vertexNode)
{
    uint32_t *entry = splitAlloc(NODE_FREE_LIST);

    if (entry != NULL) {
        entry[0] = 0;
        entry[1] = 0xffffffffu;
    }
    entry[1] = ((const uint32_t *)P4_G2H(vertexNode))[1];
    return ringAppend(tail, (uint32_t)P4_H2G(entry));
}

/* retail 0x004b08c0 (592 bytes) */
int32_t func_004b08c0(int32_t arg0, int32_t arg1, int32_t arg2)
{
    uint32_t *polygon = P4_G2H((uint32_t)arg0);
    uint32_t from = (uint32_t)arg1;
    uint32_t to = (uint32_t)arg2;
    uint32_t *split = splitAlloc(POLYGON_FREE_LIST);
    uint32_t kept = 0;
    uint32_t moved = 0;
    int32_t keptCount = 0;
    int32_t movedCount = 0;
    uint32_t node;
    uint32_t keptEntry;
    uint32_t movedEntry;

    if (split == NULL) {
        return 0;
    }
    split[0] = 0;
    split[1] = 0;
    split[4] = 0;
    split[3] = 0;
    for (node = polygon[1]; node != from; node = (uint32_t)EE_LWU(node)) {
    }
    while (node != to) {
        uint32_t next = (uint32_t)EE_LWU(node);

        kept = ringAppend(kept, node);
        keptCount++;
        node = next;
    }
    keptEntry = newNode(kept, to);
    while (node != from) {
        uint32_t next = (uint32_t)EE_LWU(node);

        moved = ringAppend(moved, node);
        movedCount++;
        node = next;
    }
    movedEntry = newNode(moved, from);
    polygon[1] = keptEntry;
    split[1] = movedEntry;
    polygon[3] = (uint32_t)(keptCount + 1);
    split[3] = (uint32_t)(movedCount + 1);
    split[4] = polygon[4];
    split[2] = polygon[2];
    return (int32_t)P4_H2G(split);
}
