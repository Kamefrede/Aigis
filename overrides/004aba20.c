/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004aba20 (retail 0x004aba20, 816 bytes): flattens a cubic Bezier segment into a 2D path's point list. arg0 is the path (+0: its point
 * list), arg1 the guest address of the segment's four points {x, y}, arg2 how many more halvings are allowed. When no halving is left, or both
 * control points lie within the tolerance (the float at 0x0095ef60 that func_004abd50 sets) of the chord, the segment's end point is appended;
 * otherwise each half (func_004ab910) is flattened in turn. A point is 24 bytes: 1, x, y, the unit normal of the edge that ends at it, and the
 * path length so far. The previous point's normal becomes the mean of its two edges' normals (its own when it is the second point).
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it (the retail order of every float operation, in host floats as the
 * translation does them), without the translation's register file and stack frame: the boss cut-in's curves call it about 3,200 times on one
 * frame. The result is the last float the retail code leaves in $f0 (func_004abd50 does not read it). */

#include "p4pc/ee_game.h"

extern float p3c_004ab910(void *, void *, void *) __asm__("func_004ab910");
/* The point list's RwSList calls, declared as they are defined (the generated overrides in this unit declare them from the retail registers). */
extern void *pointListAppend(void *, uint32_t) __asm__("func_004c1e70");
extern int32_t pointListCount(void *) __asm__("func_004c2120");

#define TOLERANCE 0x0095ef60u
#define POINT_LIST_GROW 0x30190u

/* Whether control point (x, y) is within the tolerance of the chord from (x0, y0), whose squared length is chordLength2. */
static int nearChord(float x, float y, float x0, float y0, float chordX, float chordY, float chordLength2, float tolerance)
{
    float dy = y - y0;
    float dx = x - x0;
    float along = dy * chordY + dx * chordX;
    float length2 = dy * dy + dx * dx;

    return chordLength2 * (length2 - tolerance) < along * along;
}

static float appendEnd(uint32_t path, const float *points)
{
    int32_t count = pointListCount(P4_G2H(EE_LW(path)));
    float *point = pointListAppend(P4_G2H(EE_LW(path)), POINT_LIST_GROW);
    const float *previous = point - 6;
    float x = points[6];
    float y = points[7];
    float edgeY;
    float edgeX;
    float length;
    float scale;

    *(int32_t *)point = 1;
    point[1] = x;
    point[2] = y;
    edgeY = y - previous[2];
    edgeX = previous[1] - x;
    length = __builtin_sqrtf(edgeX * edgeX + edgeY * edgeY);
    scale = length <= 0.0f ? length : 1.0f / length;
    point[3] = edgeY * scale;
    point[4] = edgeX * scale;
    point[5] = previous[5] + length;
    if (count < 2) {
        point[-3] = point[3];
        point[-2] = point[4];
        return point[4];
    }
    {
        float sumX = point[-3] + point[3];
        float sumY = point[-2] + point[4];
        float inverse = 1.0f / (point[-2] * sumY + point[-3] * sumX);

        point[-3] = sumX * inverse;
        point[-2] = sumY * inverse;
        return sumY * inverse;
    }
}

static float flatten(uint32_t path, float *points, int32_t halvings)
{
    int32_t halvingsLeft = (int32_t)((uint32_t)halvings - 1u);
    float first[8];
    float second[8];

    if (halvingsLeft >= 0) {
        float tolerance = EE_LF(TOLERANCE);
        float x0 = points[0];
        float y0 = points[1];
        float chordY = points[7] - y0;
        float chordX = points[6] - x0;
        float chordLength2 = chordY * chordY + chordX * chordX;

        if (!nearChord(points[2], points[3], x0, y0, chordX, chordY, chordLength2, tolerance)
            || !nearChord(points[4], points[5], x0, y0, chordX, chordY, chordLength2, tolerance)) {
            p3c_004ab910(points, first, second);
            flatten(path, first, halvingsLeft);
            return flatten(path, second, halvingsLeft);
        }
    }
    return appendEnd(path, points);
}

/* retail 0x004aba20 (816 bytes) */
float func_004aba20(int32_t arg0, int32_t arg1, int32_t arg2)
{
    return flatten((uint32_t)arg0, P4_G2H(arg1), arg2);
}
