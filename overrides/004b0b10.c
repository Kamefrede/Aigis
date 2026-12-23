/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b0b10 (retail 0x004b0b10, 736 bytes): triangulates a simple polygon, writing its triangles' vertex indices to the output list. arg0 is
 * the polygon: +4 its ring of list nodes ({next, vertex index}), +8 the output list ({count, index array}), +12 its vertex count, +16 its vertex
 * array ({x, y} floats). A triangle is written as it is. Otherwise the ring is walked from its entry for a corner a b c whose c lies on the
 * positive side of the edge a b; none: nothing is written. When no other vertex lies inside the triangle a b c, the polygon is split along the
 * diagonal a c, which cuts off the triangle; otherwise along the diagonal from b to the inside vertex farthest from the line c a. The part split
 * off is triangulated first, then the part kept. Returns arg0.
 *
 * Retail recurses, and splits with nodes and polygons of the engine's free lists (retail 0x004b08c0), walking the whole ring for each ear. Here
 * the ring is copied to a scratch block and split there: cutting an ear unlinks b, and the parts kept wait on a stack, so the triangles come out
 * in retail's order. The polygon's own ring is left whole for func_004b0360. A Maestro file's read triangulates every shape in it.
 *
 * Every float operation is retail's (func_004b0430's side test, func_004b0560's ear test), on the same inputs. A vertex is tested against the
 * edge c a first, which most of the polygon fails. The tests have no side effects, so their order does not show. An edge of length 0 is reported
 * by its normalize (RwErrorSet keeps the first error, and every report is the same code), once here and once per vertex in retail. */

#include "p4pc/ee_game.h"

#define ENGINE_MALLOC 0x00960178u
#define ENGINE_FREE 0x0096017cu
#define ALLOC_HINT 0x30190u

typedef void *(*EngineMallocFn)(uint32_t size, uint32_t hint);
typedef void (*EngineFreeFn)(void *memory);

extern float rwV2dNormalize(float *, float *) __asm__("func_004c6b20");

typedef struct {
    float at[2];
    uint32_t next;
    uint32_t index;
} RingNode;

/* A part of the polygon still to triangulate: its ring's entry and its vertex count. */
typedef struct {
    uint32_t entry;
    uint32_t count;
} Part;

/* An edge of the ear's triangle, with its normal {to.y - from.y, from.x - to.x} normalized (func_004c6b20), as the ear test makes it. */
typedef struct {
    float from[2];
    float normal[2];
} EarEdge;

static EarEdge earEdge(const RingNode *from, const RingNode *to)
{
    EarEdge edge;

    edge.from[0] = from->at[0];
    edge.from[1] = from->at[1];
    edge.normal[0] = to->at[1] - from->at[1];
    edge.normal[1] = from->at[0] - to->at[0];
    rwV2dNormalize(edge.normal, edge.normal);
    return edge;
}

/* How far p lies on the edge's positive side: the ear test's (y0 - yp) * ny + (x0 - xp) * nx. */
static float earEdgeSide(const EarEdge *edge, const float *p)
{
    float side = (edge->from[1] - p[1]) * edge->normal[1];

    return side + (edge->from[0] - p[0]) * edge->normal[0];
}

static void emitTriangle(uint32_t *output, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t *indices = (uint32_t *)P4_G2H(output[1]) + output[0];

    indices[0] = a;
    indices[1] = b;
    indices[2] = c;
    output[0] += 3u;
}

/* The parts wait on `parts`, the last one next. A split adds one part and at most two nodes, and there are at most count - 3 splits. */
static void triangulate(RingNode *nodes, Part *parts, uint32_t count, uint32_t *output)
{
    uint32_t nodeCount = count;
    uint32_t partCount = 1;

    parts[0].entry = 0;
    parts[0].count = count;
    while (partCount > 0) {
        Part part = parts[--partCount];

        for (;;) {
            uint32_t a = part.entry;
            uint32_t b = nodes[a].next;
            uint32_t c = nodes[b].next;
            uint32_t before;
            uint32_t p;
            uint32_t passed;
            uint32_t beforeDeepest = 0;
            uint32_t deepestPassed = 0;
            float deepestDepth = 0.0f;
            int corner;
            EarEdge edgeAB;
            EarEdge edgeBC;
            EarEdge edgeCA;

            if (part.count == 3u) {
                emitTriangle(output, nodes[a].index, nodes[b].index, nodes[c].index);
                break;
            }
            for (;;) {
                edgeAB = earEdge(&nodes[a], &nodes[b]);
                corner = !(earEdgeSide(&edgeAB, nodes[c].at) <= 0.0f);
                if (corner) {
                    break;
                }
                a = b;
                b = c;
                c = nodes[c].next;
                if (a == part.entry) {
                    break;
                }
            }
            if (!corner) {
                break;
            }
            edgeBC = earEdge(&nodes[b], &nodes[c]);
            edgeCA = earEdge(&nodes[c], &nodes[a]);
            before = c;
            passed = 2;
            for (p = nodes[c].next; p != a; p = nodes[p].next) {
                const float *at = nodes[p].at;
                float depth = earEdgeSide(&edgeCA, at);

                /* The ear test's 8: p on the positive side (or NaN) of all three edges. */
                if (!(depth <= 0.0f) && !(depth <= deepestDepth) && !(earEdgeSide(&edgeAB, at) <= 0.0f) && !(earEdgeSide(&edgeBC, at) <= 0.0f)) {
                    deepestDepth = depth;
                    beforeDeepest = before;
                    deepestPassed = passed;
                }
                before = p;
                passed++;
            }
            if (deepestPassed == 0) {
                /* The part kept is the triangle c a b, on a ring of its own. */
                uint32_t cornerA = nodeCount++;
                uint32_t cornerC = nodeCount++;

                nodes[cornerA] = nodes[a];
                nodes[cornerC] = nodes[c];
                nodes[a].next = c;
                nodes[cornerC].next = cornerA;
                nodes[cornerA].next = b;
                nodes[b].next = cornerC;
                parts[partCount].entry = cornerC;
                parts[partCount++].count = 3u;
                part.entry = a;
                part.count -= 1u;
            } else {
                /* The part kept runs from b to the deepest vertex, the part split off from there to b; both rings end in a copy. */
                uint32_t deepest = nodes[beforeDeepest].next;
                uint32_t endDeepest = nodeCount++;
                uint32_t endB = nodeCount++;

                nodes[endDeepest] = nodes[deepest];
                nodes[endB] = nodes[b];
                nodes[beforeDeepest].next = endDeepest;
                nodes[endDeepest].next = b;
                nodes[a].next = endB;
                nodes[endB].next = deepest;
                parts[partCount].entry = endDeepest;
                parts[partCount++].count = deepestPassed + 1u;
                part.entry = endB;
                part.count = part.count - deepestPassed + 1u;
            }
        }
    }
}

/* retail 0x004b0b10 (736 bytes) */
int32_t func_004b0b10(void * arg0)
{
    const uint32_t *polygon = arg0;
    int32_t self = (int32_t)P4_H2G(polygon);
    uint32_t count = polygon[3];
    const float *vertices;
    RingNode *nodes;
    uint32_t node;
    uint32_t i;

    if (count < 3u) {
        return self;
    }
    nodes = ((EngineMallocFn)p4_fn_g2h_sig((uint32_t)EE_LWU(ENGINE_MALLOC), P4_SIG(2, 1, 0, 0, 0, 0, 0, 0)))(
        count * (3u * sizeof(RingNode) + sizeof(Part)), ALLOC_HINT);
    if (nodes == NULL) {
        return self;
    }
    vertices = P4_G2H(polygon[4]);
    node = polygon[1];
    for (i = 0; i < count; i++) {
        const uint32_t *entry = P4_G2H(node);

        nodes[i].at[0] = vertices[2u * entry[1]];
        nodes[i].at[1] = vertices[2u * entry[1] + 1u];
        nodes[i].index = entry[1];
        nodes[i].next = i + 1u;
        node = entry[0];
    }
    nodes[count - 1u].next = 0;
    triangulate(nodes, (Part *)(nodes + 3u * count), count, P4_G2H(polygon[2]));
    ((EngineFreeFn)p4_fn_g2h_sig((uint32_t)EE_LWU(ENGINE_FREE), P4_SIG(1, 0, 1, 0, 0, 0, 0, 0)))(nodes);
    return self;
}
