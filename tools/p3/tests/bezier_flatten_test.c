/* The cut-in curve flattener (overrides/004aba20.c, with the halving of overrides/004ab910.c) against the literal translations tools/p3/mips2c_ee.py
 * made of them (retail 0x004aba20 and 0x004ab910, copied below as they were): random cubic segments, straight, looped and degenerate (coincident
 * points, so zero-length edges), every halving depth from -1 to 10 and tolerances from negative to NaN, appended to point lists of 0, 1 and more
 * points. Every byte of the point list, the count and the result must come out the same.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -ffp-contract=off -Iinclude tools/p3/tests/bezier_flatten_test.c -o bezier_flatten_test -lm && ./bezier_flatten_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "p4pc/ee_game.h"

/* The point list (an RwSList): the array, the count, the capacity and the entry size. Its storage sits past a 24-byte pad, the "point" before the
 * first that both versions read and write. */
#define MAX_POINTS 8192
typedef struct List {
    uint8_t *array;
    int32_t count;
    int32_t capacity;
    int32_t size;
} List;

static uint8_t *listGrow(List *list)
{
    if (list->count >= list->capacity) {
        fprintf(stderr, "bezier_flatten_test: point list full\n");
        exit(2);
    }
    return list->array + 24 * list->count++;
}

int32_t list_count(void *list) __asm__("func_004c2120");
int32_t list_count(void *list) { return ((List *)list)->count; }
void *list_grow(void *list, uint32_t flags) __asm__("func_004c1e70");
void *list_grow(void *list, uint32_t flags) { (void)flags; return listGrow(list); }
static int32_t retail_004c2120(int32_t list) { return ((List *)P4_G2H(list))->count; }
static int32_t retail_004c1e70(int32_t list, int32_t flags) { (void)flags; return (int32_t)P4_H2G(listGrow(P4_G2H(list))); }

#include "../../../overrides/004ab910.c"
#include "../../../overrides/004aba20.c"

/* The literal translations the overrides replaced. */
static float retail_004ab910(void * arg0, void * arg1, void * arg2)
{
    uint64_t R[32] = { 0 };
    float F[32] = { 0 };
    float ACC = 0.0f;
    int FCC = 0;
    uint64_t HI = 0, LO = 0, HI1 = 0, LO1 = 0;
    (void)ACC; (void)FCC; (void)HI; (void)LO; (void)HI1; (void)LO1;
    R[28] = EE_GP;
    R[4] = (uint32_t)P4_H2G(arg0);
    R[5] = (uint32_t)P4_H2G(arg1);
    R[6] = (uint32_t)P4_H2G(arg2);
    F[7] = EE_LF(EE_ADDR(R[4], 8));
    R[3] = EE_S32(0x3f00u << 16);
    F[9] = EE_LF(EE_ADDR(R[4], 16));
    F[2] = EE_LF(EE_ADDR(R[4], 0));
    F[0] = ee_float((uint32_t)R[3]);
    F[4] = EE_LF(EE_ADDR(R[4], 12));
    F[3] = EE_LF(EE_ADDR(R[4], 4));
    F[5] = EE_LF(EE_ADDR(R[4], 20));
    F[6] = F[7] + F[9];
    F[8] = F[6] * F[0];
    F[2] = F[2] + F[7];
    F[6] = EE_LF(EE_ADDR(R[4], 24));
    F[1] = EE_LF(EE_ADDR(R[4], 28));
    F[3] = F[3] + F[4];
    F[2] = F[0] * F[2];
    F[6] = F[6] + F[9];
    F[4] = F[4] + F[5];
    F[1] = F[1] + F[5];
    EE_SF(EE_ADDR(R[5], 8), F[2]);
    F[2] = F[0] * F[3];
    F[5] = F[0] * F[1];
    EE_SF(EE_ADDR(R[5], 12), F[2]);
    F[6] = F[0] * F[6];
    EE_SF(EE_ADDR(R[6], 16), F[6]);
    EE_SF(EE_ADDR(R[6], 20), F[5]);
    F[5] = EE_LF(EE_ADDR(R[5], 8));
    F[7] = F[4] * F[0];
    F[6] = EE_LF(EE_ADDR(R[5], 12));
    F[5] = F[5] + F[8];
    F[5] = F[0] * F[5];
    F[6] = F[6] + F[7];
    EE_SF(EE_ADDR(R[5], 16), F[5]);
    F[5] = F[0] * F[6];
    EE_SF(EE_ADDR(R[5], 20), F[5]);
    F[5] = EE_LF(EE_ADDR(R[6], 16));
    F[6] = EE_LF(EE_ADDR(R[6], 20));
    F[4] = EE_LF(EE_ADDR(R[4], 0));
    F[3] = EE_LF(EE_ADDR(R[4], 4));
    F[2] = EE_LF(EE_ADDR(R[4], 24));
    F[1] = EE_LF(EE_ADDR(R[4], 28));
    F[5] = F[5] + F[8];
    F[5] = F[0] * F[5];
    F[6] = F[6] + F[7];
    EE_SF(EE_ADDR(R[6], 8), F[5]);
    F[5] = F[0] * F[6];
    EE_SF(EE_ADDR(R[6], 12), F[5]);
    F[6] = EE_LF(EE_ADDR(R[5], 16));
    F[5] = EE_LF(EE_ADDR(R[6], 8));
    F[8] = EE_LF(EE_ADDR(R[5], 20));
    F[7] = EE_LF(EE_ADDR(R[6], 12));
    F[5] = F[6] + F[5];
    F[5] = F[0] * F[5];
    F[7] = F[8] + F[7];
    F[0] = F[0] * F[7];
    EE_SF(EE_ADDR(R[5], 24), F[5]);
    EE_SF(EE_ADDR(R[5], 28), F[0]);
    EE_SF(EE_ADDR(R[5], 0), F[4]);
    EE_SF(EE_ADDR(R[5], 4), F[3]);
    F[3] = EE_LF(EE_ADDR(R[5], 24));
    F[0] = EE_LF(EE_ADDR(R[5], 28));
    EE_SF(EE_ADDR(R[6], 0), F[3]);
    EE_SF(EE_ADDR(R[6], 4), F[0]);
    EE_SF(EE_ADDR(R[6], 24), F[2]);
    EE_SF(EE_ADDR(R[6], 28), F[1]);
    return F[0];
}

static float retail_004aba20(int32_t arg0, int32_t arg1, int32_t arg2)
{
    uint64_t R[32] = { 0 };
    uint64_t RH[32] = { 0 };
    float F[32] = { 0 };
    float ACC = 0.0f;
    int FCC = 0;
    uint64_t HI = 0, LO = 0, HI1 = 0, LO1 = 0;
    uint8_t frame[192] __attribute__((aligned(16))) = { 0 };
    (void)ACC; (void)FCC; (void)HI; (void)LO; (void)HI1; (void)LO1;
    (void)RH;
    R[28] = EE_GP;
    R[29] = P4_H2G(frame) + 160;
    R[4] = EE_S32(arg0);
    R[5] = EE_S32(arg1);
    R[6] = EE_S32(arg2);
    R[29] = EE_S32((uint32_t)R[29] + -128);
    EE_SD(EE_ADDR(R[29], 48), R[31]);
    { uint32_t a_ = EE_ADDR(R[29], 32); EE_SD(a_, R[18]); EE_SD(a_ + 8, RH[18]); }
    { uint32_t a_ = EE_ADDR(R[29], 16); EE_SD(a_, R[17]); EE_SD(a_ + 8, RH[17]); }
    R[18] = R[4] + 0;
    R[17] = R[6] + 0;
    { uint32_t a_ = EE_ADDR(R[29], 0); EE_SD(a_, R[16]); EE_SD(a_ + 8, RH[16]); }
    R[17] = EE_S32((uint32_t)R[17] + -1);
    R[2] = (int64_t)R[17] < (int64_t)0;
    R[16] = R[5] + 0;
    if (R[2] != 0) goto L_4abc04;
    F[5] = EE_LF(EE_ADDR(R[16], 4));
    R[2] = EE_S32(0x96u << 16);
    F[2] = EE_LF(EE_ADDR(R[16], 28));
    F[4] = EE_LF(EE_ADDR(R[2], -4256));
    F[6] = EE_LF(EE_ADDR(R[16], 0));
    F[1] = EE_LF(EE_ADDR(R[16], 8));
    F[3] = EE_LF(EE_ADDR(R[16], 24));
    F[0] = EE_LF(EE_ADDR(R[16], 12));
    F[7] = F[2] - F[5];
    F[2] = F[1] - F[6];
    F[3] = F[3] - F[6];
    ACC = F[7] * F[7];
    F[1] = F[0] - F[5];
    F[8] = ACC + F[3] * F[3];
    ACC = F[1] * F[7];
    F[0] = ACC + F[2] * F[3];
    ACC = F[1] * F[1];
    F[1] = ACC + F[2] * F[2];
    F[1] = F[1] - F[4];
    F[0] = F[0] * F[0];
    F[1] = F[8] * F[1];
    FCC = F[1] < F[0];
    R[2] = EE_S32((uint32_t)0 + 1);
    if (FCC) goto L_4abab0;
    R[2] = 0 + 0;
L_4abab0:;
    if (R[2] == 0) goto L_4abaf4;
    F[0] = EE_LF(EE_ADDR(R[16], 20));
    F[1] = EE_LF(EE_ADDR(R[16], 16));
    F[0] = F[0] - F[5];
    F[1] = F[1] - F[6];
    ACC = F[0] * F[7];
    F[2] = ACC + F[1] * F[3];
    ACC = F[0] * F[0];
    F[0] = ACC + F[1] * F[1];
    F[0] = F[0] - F[4];
    F[1] = F[8] * F[0];
    F[0] = F[2] * F[2];
    FCC = F[1] < F[0];
    R[2] = EE_S32((uint32_t)0 + 1);
    if (FCC) goto L_4abaf4;
    R[2] = 0 + 0;
L_4abaf4:;
    if (R[2] == 0) goto L_4abd08;
    R[4] = EE_LW(EE_ADDR(R[18], 0));
    R[2] = EE_S32(retail_004c2120((int32_t)R[4]));
    R[4] = EE_LW(EE_ADDR(R[18], 0));
    R[17] = R[2] + 0;
    R[2] = EE_S32(0x3u << 16);
    R[5] = R[2] | 0x190u;
    R[2] = EE_S32(retail_004c1e70((int32_t)R[4], (int32_t)R[5]));
    F[4] = EE_LF(EE_ADDR(R[16], 24));
    R[3] = EE_S32((uint32_t)0 + 1);
    F[3] = EE_LF(EE_ADDR(R[16], 28));
    EE_SW(EE_ADDR(R[2], 0), R[3]);
    F[0] = ee_float((uint32_t)0);
    EE_SF(EE_ADDR(R[2], 4), F[4]);
    EE_SF(EE_ADDR(R[2], 8), F[3]);
    F[2] = EE_LF(EE_ADDR(R[2], -16));
    F[1] = EE_LF(EE_ADDR(R[2], -20));
    F[2] = F[3] - F[2];
    F[3] = F[1] - F[4];
    ACC = F[3] * F[3];
    F[1] = ACC + F[2] * F[2];
    F[4] = __builtin_sqrtf(F[1]);
    FCC = F[4] <= F[0];
    if (FCC) goto L_4abb84;
    R[3] = EE_S32(0x3f80u << 16);
    F[0] = ee_float((uint32_t)R[3]);
    F[0] = F[0] / F[4];
    goto L_4abb88;
L_4abb84:;
    F[0] = F[4];
L_4abb88:;
    F[1] = F[2] * F[0];
    R[1] = (int64_t)R[17] < 2;
    F[0] = F[3] * F[0];
    EE_SF(EE_ADDR(R[2], 12), F[1]);
    EE_SF(EE_ADDR(R[2], 16), F[0]);
    F[0] = EE_LF(EE_ADDR(R[2], -4));
    F[0] = F[0] + F[4];
    EE_SF(EE_ADDR(R[2], 20), F[0]);
    if (R[1] != 0) goto L_4abbec;
    F[5] = EE_LF(EE_ADDR(R[2], -12));
    R[3] = EE_S32(0x3f80u << 16);
    F[2] = EE_LF(EE_ADDR(R[2], 12));
    F[3] = EE_LF(EE_ADDR(R[2], -8));
    F[1] = EE_LF(EE_ADDR(R[2], 16));
    F[0] = ee_float((uint32_t)R[3]);
    F[4] = F[5] + F[2];
    F[2] = F[3] + F[1];
    ACC = F[3] * F[2];
    F[1] = ACC + F[5] * F[4];
    F[0] = F[0] / F[1];
    F[1] = F[4] * F[0];
    F[0] = F[2] * F[0];
    EE_SF(EE_ADDR(R[2], -12), F[1]);
    EE_SF(EE_ADDR(R[2], -8), F[0]);
    goto L_4abbfc;
L_4abbec:;
    F[1] = EE_LF(EE_ADDR(R[2], 12));
    F[0] = EE_LF(EE_ADDR(R[2], 16));
    EE_SF(EE_ADDR(R[2], -12), F[1]);
    EE_SF(EE_ADDR(R[2], -8), F[0]);
L_4abbfc:;
    R[31] = EE_LD(EE_ADDR(R[29], 48));
    goto L_4abd3c;
L_4abc04:;
    R[4] = EE_LW(EE_ADDR(R[18], 0));
    R[2] = EE_S32(retail_004c2120((int32_t)R[4]));
    R[4] = EE_LW(EE_ADDR(R[18], 0));
    R[17] = R[2] + 0;
    R[2] = EE_S32(0x3u << 16);
    R[5] = R[2] | 0x190u;
    R[2] = EE_S32(retail_004c1e70((int32_t)R[4], (int32_t)R[5]));
    F[4] = EE_LF(EE_ADDR(R[16], 24));
    R[3] = EE_S32((uint32_t)0 + 1);
    F[3] = EE_LF(EE_ADDR(R[16], 28));
    EE_SW(EE_ADDR(R[2], 0), R[3]);
    F[0] = ee_float((uint32_t)0);
    EE_SF(EE_ADDR(R[2], 4), F[4]);
    EE_SF(EE_ADDR(R[2], 8), F[3]);
    F[2] = EE_LF(EE_ADDR(R[2], -16));
    F[1] = EE_LF(EE_ADDR(R[2], -20));
    F[2] = F[3] - F[2];
    F[3] = F[1] - F[4];
    ACC = F[3] * F[3];
    F[1] = ACC + F[2] * F[2];
    F[4] = __builtin_sqrtf(F[1]);
    FCC = F[4] <= F[0];
    if (FCC) goto L_4abc8c;
    R[3] = EE_S32(0x3f80u << 16);
    F[0] = ee_float((uint32_t)R[3]);
    F[0] = F[0] / F[4];
    goto L_4abc90;
L_4abc8c:;
    F[0] = F[4];
L_4abc90:;
    F[1] = F[2] * F[0];
    R[1] = (int64_t)R[17] < 2;
    F[0] = F[3] * F[0];
    EE_SF(EE_ADDR(R[2], 12), F[1]);
    EE_SF(EE_ADDR(R[2], 16), F[0]);
    F[0] = EE_LF(EE_ADDR(R[2], -4));
    F[0] = F[0] + F[4];
    EE_SF(EE_ADDR(R[2], 20), F[0]);
    if (R[1] != 0) goto L_4abcf4;
    F[5] = EE_LF(EE_ADDR(R[2], -12));
    R[3] = EE_S32(0x3f80u << 16);
    F[2] = EE_LF(EE_ADDR(R[2], 12));
    F[3] = EE_LF(EE_ADDR(R[2], -8));
    F[1] = EE_LF(EE_ADDR(R[2], 16));
    F[0] = ee_float((uint32_t)R[3]);
    F[4] = F[5] + F[2];
    F[2] = F[3] + F[1];
    ACC = F[3] * F[2];
    F[1] = ACC + F[5] * F[4];
    F[0] = F[0] / F[1];
    F[1] = F[4] * F[0];
    F[0] = F[2] * F[0];
    EE_SF(EE_ADDR(R[2], -12), F[1]);
    EE_SF(EE_ADDR(R[2], -8), F[0]);
    goto L_4abbfc;
L_4abcf4:;
    F[1] = EE_LF(EE_ADDR(R[2], 12));
    F[0] = EE_LF(EE_ADDR(R[2], 16));
    EE_SF(EE_ADDR(R[2], -12), F[1]);
    EE_SF(EE_ADDR(R[2], -8), F[0]);
    goto L_4abbfc;
L_4abd08:;
    R[4] = R[16] + 0;
    R[5] = EE_S32((uint32_t)R[29] + 96);
    R[6] = EE_S32((uint32_t)R[29] + 64);
    F[0] = retail_004ab910(P4_G2H(R[4]), P4_G2H(R[5]), P4_G2H(R[6]));
    R[4] = R[18] + 0;
    R[6] = R[17] + 0;
    F[0] = retail_004aba20((int32_t)R[4], (int32_t)R[5], (int32_t)R[6]);
    R[4] = R[18] + 0;
    R[6] = R[17] + 0;
    R[5] = EE_S32((uint32_t)R[29] + 64);
    F[0] = retail_004aba20((int32_t)R[4], (int32_t)R[5], (int32_t)R[6]);
    goto L_4abbfc;
L_4abd3c:;
    { uint32_t a_ = EE_ADDR(R[29], 32); R[18] = EE_LD(a_); RH[18] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 16); R[17] = EE_LD(a_); RH[17] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 0); R[16] = EE_LD(a_); RH[16] = EE_LD(a_ + 8); }
    R[29] = EE_S32((uint32_t)R[29] + 128);
    return F[0];
}

static int fails, cases;
static uint32_t seed = 12345;

static uint32_t next(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static float randomCoordinate(void)
{
    switch (next() % 6) {
    case 0: return 0.0f;
    case 1: return (float)(next() % 9) - 4.0f;
    case 2: return ((float)next() / 16777216.0f - 0.5f) * 2.0f;
    case 3: return ((float)next() / 16777216.0f - 0.5f) * 1000.0f;
    case 4: return ((float)next() / 16777216.0f - 0.5f) * 1e-3f;
    default: return ((float)next() / 16777216.0f) * 640.0f;
    }
}

static float randomTolerance(void)
{
    switch (next() % 7) {
    case 0: return 0.0f;
    case 1: return -1.0f;
    case 2: return __builtin_nanf("");
    case 3: return 1e-6f;
    case 4: return 100.0f;
    default: return (float)next() / 16777216.0f;
    }
}

static void randomSegment(float *points)
{
    int shape = (int)(next() % 5);
    for (int i = 0; i < 8; i++) points[i] = randomCoordinate();
    if (shape == 1) {                          /* straight: the control points on the chord */
        for (int i = 2; i < 6; i += 2) {
            float t = (float)(i / 2) / 3.0f;
            points[i] = points[0] + (points[6] - points[0]) * t;
            points[i + 1] = points[1] + (points[7] - points[1]) * t;
        }
    } else if (shape == 2) {                   /* end on the start: a loop with a zero-length chord */
        points[6] = points[0];
        points[7] = points[1];
    } else if (shape == 3) {                   /* every point the same */
        for (int i = 2; i < 8; i++) points[i] = points[i & 1];
    }
}

static int run(int depth, float tolerance, int start, const float *segment, const uint8_t *seedPoints)
{
    static uint8_t storeNew[24 * (MAX_POINTS + 1)], storeRetail[24 * (MAX_POINTS + 1)];
    static List listNew, listRetail;
    static uint32_t pathNew, pathRetail;
    float *points = (float *)P4_G2H(0x00200000u);
    float got, want;

    memcpy(storeNew, seedPoints, 24 * (MAX_POINTS + 1));
    memcpy(storeRetail, seedPoints, 24 * (MAX_POINTS + 1));
    listNew = (List){ storeNew + 24, start, MAX_POINTS, 24 };
    listRetail = (List){ storeRetail + 24, start, MAX_POINTS, 24 };
    pathNew = (uint32_t)P4_H2G(&listNew);
    pathRetail = (uint32_t)P4_H2G(&listRetail);
    EE_SF(0x0095ef60u, tolerance);
    memcpy(points, segment, 32);
    got = func_004aba20((int32_t)P4_H2G(&pathNew), (int32_t)P4_H2G(points), depth);
    want = retail_004aba20((int32_t)P4_H2G(&pathRetail), (int32_t)P4_H2G(points), depth);
    cases++;
    if (listNew.count != listRetail.count || memcmp(storeNew, storeRetail, sizeof storeNew) != 0 || memcmp(&got, &want, 4) != 0
        || memcmp(points, segment, 32) != 0) {
        if (fails++ < 10)
            fprintf(stderr, "bezier_flatten_test: FAIL depth %d tolerance %g start %d: count %d / %d, result %g / %g\n", depth, tolerance, start,
                    listNew.count, listRetail.count, got, want);
        return 0;
    }
    return listNew.count - start;
}

int main(void)
{
    static uint8_t seedPoints[24 * (MAX_POINTS + 1)];
    long appended = 0;

    /* the tolerance at its retail address and the segment in guest memory (i386: the host address is the guest address) */
    if (mmap((void *)0x0095e000, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED
        || mmap((void *)0x00200000, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) {
        fprintf(stderr, "bezier_flatten_test: cannot map the retail addresses\n");
        return 2;
    }
    for (int i = 0; i < 6 * (MAX_POINTS + 1); i++) {
        float f = randomCoordinate();
        memcpy(seedPoints + 4 * i, &f, 4);
    }
    for (int round = 0; round < 20000; round++) {
        float segment[8];
        int depth = (int)(next() % 12) - 1;
        int start = (int)(next() % 4);
        float tolerance = randomTolerance();

        randomSegment(segment);
        if (start == 3) start = 2 + (int)(next() % 30);
        appended += run(depth, tolerance, start, segment, seedPoints);
    }
    printf("bezier_flatten_test: %d cases, %ld points appended, %d failed\n", cases, appended, fails);
    return fails != 0;
}
