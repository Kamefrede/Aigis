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
 * translation does them), without the translation's register file and stack frame: a town world load calls it 3,689 times. */

#include "p4pc/ee_game.h"

extern int32_t func_004b0360(int32_t);
extern int32_t func_004b0430(void *, int32_t, void *, void *);
extern int32_t func_004b0560(void *, int32_t, void *, void *, int32_t);
extern int32_t func_004b08c0(int32_t, int32_t, int32_t);
extern float rwV2dNormalize(float *, float *) __asm__("func_004c6b20");

static void emitVertex(uint32_t output, uint32_t node)
{
    uint32_t *list = P4_G2H(output);
    uint32_t *indices = P4_G2H(list[1]);

    indices[list[0]] = ((const uint32_t *)P4_G2H(node))[1];
    list[0] = list[0] + 1u;
}

/* How far vertex p lies on the positive side of the line from c to a. */
static float insideDepth(const uint8_t *vertices, uint32_t p, uint32_t a, uint32_t c)
{
    const float *pv = (const float *)(vertices + ((uint32_t)EE_LWU(p + 4u) << 3));
    const float *av = (const float *)(vertices + ((uint32_t)EE_LWU(a + 4u) << 3));
    const float *cv = (const float *)(vertices + ((uint32_t)EE_LWU(c + 4u) << 3));
    float normal[2];
    float depth;

    normal[0] = av[1] - cv[1];
    normal[1] = cv[0] - av[0];
    rwV2dNormalize(normal, normal);
    depth = (cv[1] - pv[1]) * normal[1];
    return depth + (cv[0] - pv[0]) * normal[0];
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
    for (p = (uint32_t)EE_LWU(c); p != a; p = (uint32_t)EE_LWU(p)) {
        if (func_004b0560(polygon, (int32_t)p, P4_G2H(a), P4_G2H(b), (int32_t)c) == 8) {
            float depth = insideDepth(P4_G2H(polygon[4]), p, a, c);

            if (!(depth <= deepestDepth)) {
                deepestDepth = depth;
                deepest = p;
            }
        }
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
