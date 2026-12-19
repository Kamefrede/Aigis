/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b0360 (retail 0x004b0360, 208 bytes): destroys a polygon of the triangulation (func_004b0b10). arg0 is the polygon's guest address (0:
 * nothing to do): +4 its ring of list nodes ({next, vertex index}, 8 bytes, from the node free list at 0x0095ed94), +12 its vertex count, +16 its
 * vertex array or 0. Each node is cleared to {0, -1} and freed, the vertex array is freed with the engine's free (slot 0x0096017c), and the polygon
 * is freed to its free list (0x0095ed98) with its ring, count and array cleared. Returns 1.
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it, without the translation's register file and stack frame. The free-list
 * slots (0x00960188 allocate, 0x0096018c free) are called with the types RenderWare gives them, so p4_fn_g2h_sig hands back the function itself
 * instead of an indirect-call adapter. */

#include "p4pc/ee_game.h"

#define NODE_FREE_LIST 0x0095ed94u
#define POLYGON_FREE_LIST 0x0095ed98u
#define ENGINE_FREE 0x0096017cu
#define FREE_LIST_FREE 0x0096018cu

typedef void (*EngineFreeFn)(void *memory);
typedef void *(*FreeListFreeFn)(void *freeList, void *block);

/* retail 0x004b0360 (208 bytes) */
int32_t func_004b0360(int32_t arg0)
{
    uint32_t *polygon;
    uint32_t first;
    uint32_t node;

    if (arg0 == 0) {
        return 1;
    }
    polygon = P4_G2H((uint32_t)arg0);
    polygon[0] = 0;
    first = polygon[1];
    if (first != 0) {
        node = first;
        do {
            uint32_t *entry = P4_G2H(node);
            uint32_t next = entry[0];

            entry[0] = 0;
            entry[1] = 0xffffffffu;
            ((FreeListFreeFn)p4_fn_g2h_sig((uint32_t)EE_LWU(FREE_LIST_FREE), P4_SIG(2, 1, 1, 1, 0, 0, 0, 0)))(P4_G2H((uint32_t)EE_LWU(NODE_FREE_LIST)), entry);
            node = next;
        } while (node != first);
    }
    if (polygon[4] != 0) {
        ((EngineFreeFn)p4_fn_g2h_sig((uint32_t)EE_LWU(ENGINE_FREE), P4_SIG(1, 0, 1, 0, 0, 0, 0, 0)))(P4_G2H(polygon[4]));
    }
    polygon[1] = 0;
    polygon[4] = 0;
    polygon[3] = 0;
    ((FreeListFreeFn)p4_fn_g2h_sig((uint32_t)EE_LWU(FREE_LIST_FREE), P4_SIG(2, 1, 1, 1, 0, 0, 0, 0)))(P4_G2H((uint32_t)EE_LWU(POLYGON_FREE_LIST)), polygon);
    return 1;
}
