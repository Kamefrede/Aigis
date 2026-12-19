/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004b0430 (retail 0x004b0430, 304 bytes): where vertex p lies against the edge from vertex a to vertex b of a polygon, for the
 * triangulation's search for a convex corner (func_004b0b10). arg0 is the polygon (+16: its vertex array, {x, y} floats); the other arguments
 * are list nodes whose word +4 is a vertex index: arg1 p, arg2 a, arg3 b. The edge's normal {b.y - a.y, a.x - b.x} is normalized in place
 * (func_004c6b20) and the result is 1 when (a.y - p.y) * ny + (a.x - p.x) * nx is positive (or NaN), 2 when negative, 4 when 0.
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it (the retail order of every float operation, in host floats as the
 * translation does them), without the translation's register file and stack frame, and with the vertex array read through one host
 * pointer. */

#include "p4pc/ee_game.h"

extern float rwV2dNormalize(float *, float *) __asm__("func_004c6b20");

/* retail 0x004b0430 (304 bytes) */
int32_t func_004b0430(void * arg0, int32_t arg1, void * arg2, void * arg3)
{
    const uint8_t *vertices = P4_G2H(((const uint32_t *)arg0)[4]);
    const float *p = (const float *)(vertices + ((uint32_t)EE_LW(EE_ADDR((uint32_t)arg1, 4)) << 3));
    const float *a = (const float *)(vertices + ((uint32_t)((const int32_t *)arg2)[1] << 3));
    const float *b = (const float *)(vertices + ((uint32_t)((const int32_t *)arg3)[1] << 3));
    float normal[2];
    float side;

    normal[0] = b[1] - a[1];
    normal[1] = a[0] - b[0];
    rwV2dNormalize(normal, normal);
    side = (a[1] - p[1]) * normal[1];
    side = side + (a[0] - p[0]) * normal[0];
    if (!(side <= 0.0f)) {
        return 1;
    }
    return side < 0.0f ? 2 : 4;
}
