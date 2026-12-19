/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b0b10 (retail 0x004b0b10, 736 bytes): triangulates a simple polygon, writing its triangles' vertex indices to the output list. arg0 is
 * the polygon: +4 its ring of list nodes ({next, vertex index}), +8 the output list ({count, index array}), +12 its vertex count, +16 its vertex
 * array ({x, y} floats). A triangle is written as it is. Otherwise the ring is walked from its entry for a corner a b c whose c lies on the
 * positive side of the edge a b (func_004b0430 returns 1); none: nothing is written. When no other vertex lies inside the triangle a b c
 * (func_004b0560 returns 8), the polygon is split along the diagonal a c (func_004b08c0), which cuts off the triangle; otherwise along the diagonal
 * from b to the inside vertex farthest from the line c a. Both parts are triangulated in turn and the part split off is destroyed
 * (func_004b0360) after its vertex array pointer is cleared (the parts share it). Returns arg0.
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it (the retail order of every float operation, in host floats as the
 * translation does them), without the translation's register file and stack frame: a town world load calls it 3,689 times.
 *
 * Retail calls the ear test (func_004b0560) for every other vertex of the polygon, and the ear test normalizes the edge normals of a b, b c and
 * c a each time, then an inside vertex's depth normalizes c a's again: on town flip 899, 23,137 ear tests made 69,411 of its 75,096 normalizes.
 * Here each of the three normals is normalized once, before the first vertex is tested (not at all when there is none), and the tests and the
 * depth use it: the same float operations on the same inputs, so the same bits. The normalize has one side effect, an error report for an edge
 * of length 0 (RwErrorSet, which keeps the first error until it is read; every report is the same code), so reporting it once instead of once
 * per vertex leaves the same error behind. */

#include "p4pc/ee_game.h"

extern int32_t func_004b0360(int32_t);
extern int32_t func_004b0430(void *, int32_t, void *, void *);
extern int32_t func_004b08c0(int32_t, int32_t, int32_t);
extern float rwV2dNormalize(float *, float *) __asm__("func_004c6b20");

static void emitVertex(uint32_t output, uint32_t node)
{
    uint32_t *list = P4_G2H(output);
    uint32_t *indices = P4_G2H(list[1]);

    indices[list[0]] = ((const uint32_t *)P4_G2H(node))[1];
    list[0] = list[0] + 1u;
}

/* An edge of the ear's triangle, with its normal {to.y - from.y, from.x - to.x} normalized (func_004c6b20), as the ear test makes it. */
typedef struct {
    const float *from;
    float normal[2];
} EarEdge;

static const float *nodeVertex(const uint8_t *vertices, uint32_t node)
{
    return (const float *)(vertices + ((uint32_t)EE_LWU(node + 4u) << 3));
}

static void earEdgeInit(EarEdge *edge, const float *from, const float *to)
{
    edge->from = from;
    edge->normal[0] = to[1] - from[1];
    edge->normal[1] = from[0] - to[0];
    rwV2dNormalize(edge->normal, edge->normal);
}

/* How far p lies on the edge's positive side: the ear test's (y0 - yp) * ny + (x0 - xp) * nx. */
static float earEdgeSide(const EarEdge *edge, const float *p)
{
    float side = (edge->from[1] - p[1]) * edge->normal[1];

    return side + (edge->from[0] - p[0]) * edge->normal[0];
}

/* retail 0x004b0b10 (736 bytes) */
int32_t func_004b0b10(void * arg0)
{
    uint32_t *polygon = arg0;
    int32_t self = (int32_t)P4_H2G(polygon);
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t corner = 0;
    uint32_t deepest = 0;
    float deepestDepth = 0.0f;
    uint32_t p;
    int32_t split;
    const uint8_t *vertices;
    EarEdge edgeAB;
    EarEdge edgeBC;
    EarEdge edgeCA;

    if (polygon[3] == 3u) {
        a = polygon[1];
        emitVertex(polygon[2], a);
        b = (uint32_t)EE_LWU(a);
        emitVertex(polygon[2], b);
        emitVertex(polygon[2], (uint32_t)EE_LWU(b));
        return self;
    }
    a = polygon[1];
    b = (uint32_t)EE_LWU(a);
    c = (uint32_t)EE_LWU(b);
    for (;;) {
        if (func_004b0430(polygon, (int32_t)c, P4_G2H(a), P4_G2H(b)) == 1) {
            polygon[1] = a;
            corner = b;
            break;
        }
        a = b;
        b = c;
        c = (uint32_t)EE_LWU(c);
        if (a == polygon[1]) {
            break;
        }
    }
    if (corner == 0) {
        return self;
    }
    a = polygon[1];
    b = (uint32_t)EE_LWU(a);
    c = (uint32_t)EE_LWU(b);
    vertices = P4_G2H(polygon[4]);
    p = (uint32_t)EE_LWU(c);
    if (p != a) {
        earEdgeInit(&edgeAB, nodeVertex(vertices, a), nodeVertex(vertices, b));
        earEdgeInit(&edgeBC, nodeVertex(vertices, b), nodeVertex(vertices, c));
        earEdgeInit(&edgeCA, nodeVertex(vertices, c), nodeVertex(vertices, a));
    }
    while (p != a) {
        const uint32_t *node = P4_G2H(p);
        const float *pv = (const float *)(vertices + (node[1] << 3));

        /* The ear test's 8: p on the positive side (or NaN) of all three edges. Its depth is its side of c a. */
        if (!(earEdgeSide(&edgeAB, pv) <= 0.0f) && !(earEdgeSide(&edgeBC, pv) <= 0.0f)) {
            float sideCA = earEdgeSide(&edgeCA, pv);

            if (!(sideCA <= 0.0f) && !(sideCA <= deepestDepth)) {
                deepestDepth = sideCA;
                deepest = p;
            }
        }
        p = node[0];
    }
    if (deepest != 0) {
        split = func_004b08c0(self, (int32_t)corner, (int32_t)deepest);
    } else {
        split = func_004b08c0(self, (int32_t)polygon[1], (int32_t)(uint32_t)EE_LWU((uint32_t)EE_LWU(polygon[1])));
    }
    func_004b0b10(P4_G2H((uint32_t)split));
    func_004b0b10(polygon);
    ((uint32_t *)P4_G2H((uint32_t)split))[4] = 0;
    func_004b0360(split);
    return self;
}
