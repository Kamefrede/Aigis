/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b0560 (retail 0x004b0560, 864 bytes): where vertex p lies against the triangle a, b, c of a polygon, for the ear test of the polygon
 * triangulation (func_004b0b10). arg0 is the polygon (+16: its vertex array, {x, y} floats); the other arguments are list nodes whose word +4 is a
 * vertex index: arg1 p, arg2 a, arg3 b, arg4 c. For each edge (a b, b c, c a) the edge's normal {y1 - y0, x0 - x1} is normalized in place
 * (func_004c6b20) and p's side is the sign of (y0 - yp) * ny + (x0 - xp) * nx: 1 when positive (or NaN), 2 when negative, 4 when 0. The result is
 * 8 when p is on the positive side of all three edges, else 4 when it is on an edge, else 16.
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it (the retail order of every float operation, in host floats as the
 * translation does them), without the translation's register file and stack frame, and with the vertex array read through one host pointer:
 * the town's and the dorm's world loads call it 23,137 times each. */

#include "p4pc/ee_game.h"

extern float rwV2dNormalize(float *, float *) __asm__("func_004c6b20");

static const float *earVertex(const uint8_t *vertices, int32_t index)
{
    return (const float *)(vertices + ((uint32_t)index << 3));
}

/* The side of p against the edge from vertex 0 to vertex 1. */
static int32_t edgeSide(const float *p, const float *from, const float *to)
{
    float normal[2];
    float side;

    normal[0] = to[1] - from[1];
    normal[1] = from[0] - to[0];
    rwV2dNormalize(normal, normal);
    side = (from[1] - p[1]) * normal[1];
    side = side + (from[0] - p[0]) * normal[0];
    if (!(side <= 0.0f)) {
        return 1;
    }
    return side < 0.0f ? 2 : 4;
}

/* retail 0x004b0560 (864 bytes) */
int32_t func_004b0560(void * arg0, int32_t arg1, void * arg2, void * arg3, int32_t arg4)
{
    const uint8_t *vertices = P4_G2H(((const uint32_t *)arg0)[4]);
    const float *p = earVertex(vertices, (int32_t)EE_LW(EE_ADDR((uint32_t)arg1, 4)));
    const float *a = earVertex(vertices, ((const int32_t *)arg2)[1]);
    const float *b = earVertex(vertices, ((const int32_t *)arg3)[1]);
    const float *c = earVertex(vertices, (int32_t)EE_LW(EE_ADDR((uint32_t)arg4, 4)));
    int32_t sideAB = edgeSide(p, a, b);
    int32_t sideBC = edgeSide(p, b, c);
    int32_t sideCA = edgeSide(p, c, a);

    if ((sideAB & sideBC & sideCA) == 1) {
        return 8;
    }
    return ((sideAB | sideBC | sideCA) & 4) != 0 ? 4 : 16;
}
