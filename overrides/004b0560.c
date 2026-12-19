/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b0560 (retail 0x004b0560, 864 bytes): where vertex p lies against the triangle a, b, c of a polygon, for the ear test of the polygon
 * triangulation (func_004b0b10). arg0 is the polygon (+16: its vertex array, {x, y} floats); the other arguments are list nodes whose word +4 is a
 * vertex index: arg1 p, arg2 a, arg3 b, arg4 c. For each edge (a b, b c, c a) the edge's normal {y1 - y0, x0 - x1} is normalized in place
 * (func_004c6b20) and p's side is the sign of (y0 - yp) * ny + (x0 - xp) * nx: 1 when positive (or NaN), 2 when negative, 4 when 0. The result is
 * 8 when p is on the positive side of all three edges, else 4 when it is on an edge, else 16.
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it (the retail order of every float operation, in host floats as the
 * translation does them), without the translation's register file and stack frame: the town's and the dorm's world loads call it 23,137 times
 * each, about 780 guest instructions a call. */

#include "p4pc/ee_game.h"

extern float p3c_004c6b20(void *, int32_t, void *, void *, int32_t) __asm__("func_004c6b20");

static uint32_t vertexIndexOffset(uint32_t node)
{
    return (uint32_t)EE_S32((uint32_t)EE_LW(EE_ADDR(node, 4)) << 3);
}

/* The side of p against the edge from vertex 0 to vertex 1 (byte offsets into the vertex array). */
static int32_t edgeSide(uint32_t vertices, uint32_t p, uint32_t from, uint32_t to)
{
    float normal[2];
    float side;

    normal[0] = EE_LF(vertices + 4u + to) - EE_LF(vertices + 4u + from);
    normal[1] = EE_LF(vertices + from) - EE_LF(vertices + to);
    p3c_004c6b20(normal, (int32_t)P4_H2G(normal), NULL, NULL, 0);
    side = (EE_LF(vertices + 4u + from) - EE_LF(vertices + 4u + p)) * normal[1];
    side = side + (EE_LF(vertices + from) - EE_LF(vertices + p)) * normal[0];
    if (!(side <= 0.0f)) {
        return 1;
    }
    return side < 0.0f ? 2 : 4;
}

/* retail 0x004b0560 (864 bytes) */
int32_t func_004b0560(void * arg0, int32_t arg1, void * arg2, void * arg3, int32_t arg4)
{
    uint32_t vertices = (uint32_t)EE_LW(EE_ADDR((uint32_t)P4_H2G(arg0), 16));
    uint32_t p = vertexIndexOffset((uint32_t)arg1);
    uint32_t a = vertexIndexOffset((uint32_t)P4_H2G(arg2));
    uint32_t b = vertexIndexOffset((uint32_t)P4_H2G(arg3));
    uint32_t c = vertexIndexOffset((uint32_t)arg4);
    int32_t sideAB = edgeSide(vertices, p, a, b);
    int32_t sideBC = edgeSide(vertices, p, b, c);
    int32_t sideCA = edgeSide(vertices, p, c, a);

    if ((sideAB & sideBC & sideCA) == 1) {
        return 8;
    }
    return ((sideAB | sideBC | sideCA) & 4) != 0 ? 4 : 16;
}
