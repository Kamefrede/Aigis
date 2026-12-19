/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* func_004ab910 (retail 0x004ab910, 272 bytes): splits a cubic Bezier segment in half (de Casteljau at t = 1/2). Each argument is four points
 * {x, y}: arg0 the segment, arg1 receives its first half, arg2 its second. The result is the y of the split point. Its one caller is the
 * curve flattener func_004aba20, which hands it host arrays.
 *
 * Written from the literal translation tools/p3/mips2c_ee.py made of it (the retail order of every float operation, in host floats as the
 * translation does them), without the translation's register file. */

#include "p4pc/ee_game.h"

/* retail 0x004ab910 (272 bytes) */
float func_004ab910(void * arg0, void * arg1, void * arg2)
{
    const float *in = arg0;
    float *first = arg1;
    float *second = arg2;
    const float half = 0.5f;
    float midX = (in[2] + in[4]) * half;
    float midY = (in[3] + in[5]) * half;

    first[2] = half * (in[0] + in[2]);
    first[3] = half * (in[1] + in[3]);
    second[4] = half * (in[6] + in[4]);
    second[5] = half * (in[7] + in[5]);
    first[4] = half * (first[2] + midX);
    first[5] = half * (first[3] + midY);
    second[2] = half * (second[4] + midX);
    second[3] = half * (second[5] + midY);
    first[6] = half * (first[4] + second[2]);
    first[7] = half * (first[5] + second[3]);
    first[0] = in[0];
    first[1] = in[1];
    second[0] = first[6];
    second[1] = first[7];
    second[6] = in[6];
    second[7] = in[7];
    return first[7];
}
