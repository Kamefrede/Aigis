/* The polygon triangulation (overrides/004b0df0.c, 004b0b10.c, 004b0360.c, 004b0430.c, 004b0560.c and 004b08c0.c) against the literal translations
 * tools/p3/mips2c_ee.py made of five of them (retail 0x004b0df0, 0x004b0b10, 0x004b0360, 0x004b0430, 0x004b08c0) and the ear test 0x004b0560 as a94acb8 wrote it
 * (checked against its translation then), copied below as they were:
 * random paths (as an RwSList and as an array) of polygons, convex, star-shaped, self-intersecting, with repeated and collinear vertices, of 3 to 48
 * vertices, each made into a polygon, triangulated and destroyed. The triangles written and their order, and whether a zero-length edge was reported
 * by the normalize, must come out the same, every free-list and engine block must be given back, nothing may be written past the scratch block of
 * func_004b0b10, and the side and ear tests must agree (func_004b0430,
 * func_004b0560) on random vertex triples of the polygon.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -ffp-contract=off -Iinclude tools/p3/tests/triangulate_test.c -o triangulate_test -lm && ./triangulate_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "p4pc/ee_game.h"

/* The 2D normalize (func_004c6b20) as the RenderWare library does it: both versions call this one. Its one side effect is an error report
 * for a length that is not positive (RwErrorSet keeps the first error, and every report is the same code), so a run must report one exactly
 * when the old code does: errorReported. */
static int normalizes, errorReported;

float func_004c6b20(float *out, float *in)
{
    float x = in[0];
    float length = __builtin_sqrtf(in[1] * in[1] + x * x);
    float recip = length > 0.0f ? 1.0f / length : length;

    normalizes++;
    if (length <= 0.0f) errorReported = 1;

    out[0] = x * recip;
    out[1] = in[1] * recip;
    return length;
}

/* The two free lists (nodes 8 bytes, polygons 20). A freed block goes back on its
 * list and is the next one allocated, as RenderWare's free lists do. */
#define BLOCKS 4096
typedef struct Pool {
    uint8_t blocks[BLOCKS][24];
    int freeStack[BLOCKS];
    int freeTop;
    int next;
} Pool;
static Pool *pools[2];
static void *poolAlloc(void *freeList, uint32_t hint)
{
    Pool *pool = freeList;
    int block = pool->freeTop > 0 ? pool->freeStack[--pool->freeTop] : pool->next++;

    if (block >= BLOCKS || hint != 0x30190u) {
        fprintf(stderr, "triangulate_test: pool exhausted or wrong hint\n");
        exit(2);
    }
    memset(pool->blocks[block], 0xAB, 24);
    return pool->blocks[block];
}

static void *poolFree(void *freeList, void *entry)
{
    Pool *pool = freeList;
    int block = (int)(((uint8_t *)entry - pool->blocks[0]) / 24);

    pool->freeStack[pool->freeTop++] = block;
    return freeList;
}

/* The engine's blocks: the vertex array, and func_004b0b10's scratch block. Each has the size asked for in front and a guard word behind. */
#define GUARD 0x5AFE5AFEu
static int engineBlocks;

static void *engineMalloc(uint32_t size, uint32_t hint)
{
    uint32_t words = (size + 3u) / 4u;
    uint32_t *block = malloc((words + 2u) * 4u);

    if (block == NULL || hint != 0x30190u) {
        fprintf(stderr, "triangulate_test: out of memory or wrong hint\n");
        exit(2);
    }
    memset(block, 0xCD, (words + 2u) * 4u);
    block[0] = words;
    block[words + 1u] = GUARD;
    engineBlocks++;
    return block + 1;
}

static void engineFree(void *memory)
{
    uint32_t *block = (uint32_t *)memory - 1;

    if (block[block[0] + 1u] != GUARD) {
        fprintf(stderr, "triangulate_test: a write past an engine block\n");
        exit(1);
    }
    engineBlocks--;
    free(block);
}

/* The path's RwSList: its array and its count. */
int32_t slistArray(void *slist) __asm__("func_004c2090");
int32_t slistArray(void *slist) { return ((int32_t *)slist)[1] == 0 ? 0 : ((int32_t *)slist)[0]; }
int32_t slistCount(void *slist) __asm__("func_004c2120");
int32_t slistCount(void *slist) { return ((int32_t *)slist)[1]; }

#include "../../../overrides/004b0df0.c"
#include "../../../overrides/004b0360.c"
#include "../../../overrides/004b0430.c"
#include "../../../overrides/004b0560.c"
#include "../../../overrides/004b08c0.c"
#include "../../../overrides/004b0b10.c"

/* The literal translations the overrides replaced: their calls to each other go to these copies. */
static int32_t old_004b0360(int32_t arg0);
static int32_t old_004b0430(void * arg0, int32_t arg1, void * arg2, void * arg3);
static int32_t old_004b0560(void * arg0, int32_t arg1, void * arg2, void * arg3, int32_t arg4);
static int32_t old_004b08c0(int32_t arg0, int32_t arg1, int32_t arg2);
static int32_t old_004b0b10(void * arg0);
static int32_t old_004b0df0(void * arg0);
extern int32_t p3c_004c2090(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, float) __asm__("func_004c2090");
extern int32_t p3c_004c2120(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, float, float, float, float, float, float) __asm__("func_004c2120");
extern float p3c_004c6b20(void *, int32_t, void *, void *, int32_t) __asm__("func_004c6b20");
#define p3c_004b0360(a) old_004b0360(a)
#define p3c_004b0430(a, b, c, d) old_004b0430(P4_G2H(a), b, P4_G2H(c), P4_G2H(d))
#define p3c_004b0560(a, b, c, d, e) old_004b0560(P4_G2H(a), b, P4_G2H(c), P4_G2H(d), e)
#define p3c_004b08c0(a, b, c) old_004b08c0(a, b, c)
#define p3c_004b0b10(a) old_004b0b10(P4_G2H(a))

static int32_t old_004b0360(int32_t arg0)
{
    uint64_t R[32] = { 0 };
    uint64_t RH[32] = { 0 };
    float F[32] = { 0 };
    float ACC = 0.0f;
    int FCC = 0;
    uint64_t HI = 0, LO = 0, HI1 = 0, LO1 = 0;
    uint8_t frame[144] __attribute__((aligned(16))) = { 0 };
    (void)ACC; (void)FCC; (void)HI; (void)LO; (void)HI1; (void)LO1;
    (void)RH;
    R[28] = EE_GP;
    R[29] = P4_H2G(frame) + 112;
    R[4] = EE_S32(arg0);
    R[29] = EE_S32((uint32_t)R[29] + -80);
    EE_SD(EE_ADDR(R[29], 64), R[31]);
    { uint32_t a_ = EE_ADDR(R[29], 48); EE_SD(a_, R[19]); EE_SD(a_ + 8, RH[19]); }
    { uint32_t a_ = EE_ADDR(R[29], 32); EE_SD(a_, R[18]); EE_SD(a_ + 8, RH[18]); }
    R[19] = R[4] + 0;
    { uint32_t a_ = EE_ADDR(R[29], 16); EE_SD(a_, R[17]); EE_SD(a_ + 8, RH[17]); }
    { uint32_t a_ = EE_ADDR(R[29], 0); EE_SD(a_, R[16]); EE_SD(a_ + 8, RH[16]); }
    if (R[19] == 0) goto L_4b0410;
    EE_SW(EE_ADDR(R[19], 0), 0);
    R[17] = EE_LW(EE_ADDR(R[19], 4));
    if (R[17] == 0) goto L_4b03d0;
    R[16] = EE_S32(0x96u << 16);
    R[5] = R[17] + 0;
    R[16] = EE_S32((uint32_t)R[16] + 396);
L_4b039c:;
    R[18] = EE_LW(EE_ADDR(R[5], 0));
    if (R[5] == 0) goto L_4b03c8;
    EE_SW(EE_ADDR(R[5], 0), 0);
    R[2] = EE_S32((uint32_t)0 + -1);
    EE_SW(EE_ADDR(R[5], 4), R[2]);
    R[2] = EE_S32(0x96u << 16);
    R[4] = EE_LW(EE_ADDR(R[2], -4716));
    R[2] = EE_LW(EE_ADDR(R[16], 0));
    { uint32_t t_ = (uint32_t)R[2];
      ((void (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5]); }
L_4b03c8:;
    R[5] = R[18] + 0;
    if (R[18] != R[17]) goto L_4b039c;
L_4b03d0:;
    R[4] = EE_LW(EE_ADDR(R[19], 16));
    if (R[4] == 0) goto L_4b03ec;
    R[2] = EE_S32(0x96u << 16);
    R[2] = EE_LW(EE_ADDR(R[2], 380));
    { uint32_t t_ = (uint32_t)R[2];
      ((void (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5]); }
L_4b03ec:;
    EE_SW(EE_ADDR(R[19], 4), 0);
    R[3] = EE_S32(0x96u << 16);
    EE_SW(EE_ADDR(R[19], 16), 0);
    R[2] = EE_S32(0x96u << 16);
    EE_SW(EE_ADDR(R[19], 12), 0);
    R[4] = EE_LW(EE_ADDR(R[3], -4712));
    R[2] = EE_LW(EE_ADDR(R[2], 396));
    { uint32_t t_ = (uint32_t)R[2];
      R[5] = R[19] + 0;
      R[2] = EE_S32(((int32_t (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5])); }
L_4b0410:;
    R[31] = EE_LD(EE_ADDR(R[29], 64));
    R[2] = EE_S32((uint32_t)0 + 1);
    { uint32_t a_ = EE_ADDR(R[29], 48); R[19] = EE_LD(a_); RH[19] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 32); R[18] = EE_LD(a_); RH[18] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 16); R[17] = EE_LD(a_); RH[17] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 0); R[16] = EE_LD(a_); RH[16] = EE_LD(a_ + 8); }
    R[29] = EE_S32((uint32_t)R[29] + 80);
    return (int32_t)R[2];
}

static int32_t old_004b0430(void * arg0, int32_t arg1, void * arg2, void * arg3)
{
    uint64_t R[32] = { 0 };
    uint64_t RH[32] = { 0 };
    float F[32] = { 0 };
    float ACC = 0.0f;
    int FCC = 0;
    uint64_t HI = 0, LO = 0, HI1 = 0, LO1 = 0;
    uint8_t frame[160] __attribute__((aligned(16))) = { 0 };
    (void)ACC; (void)FCC; (void)HI; (void)LO; (void)HI1; (void)LO1;
    (void)RH;
    R[28] = EE_GP;
    R[29] = P4_H2G(frame) + 128;
    R[4] = (uint32_t)P4_H2G(arg0);
    R[5] = EE_S32(arg1);
    R[6] = (uint32_t)P4_H2G(arg2);
    R[7] = (uint32_t)P4_H2G(arg3);
    R[29] = EE_S32((uint32_t)R[29] + -96);
    EE_SD(EE_ADDR(R[29], 64), R[31]);
    { uint32_t a_ = EE_ADDR(R[29], 48); EE_SD(a_, R[19]); EE_SD(a_ + 8, RH[19]); }
    { uint32_t a_ = EE_ADDR(R[29], 32); EE_SD(a_, R[18]); EE_SD(a_ + 8, RH[18]); }
    R[19] = R[4] + 0;
    { uint32_t a_ = EE_ADDR(R[29], 16); EE_SD(a_, R[17]); EE_SD(a_ + 8, RH[17]); }
    R[18] = R[5] + 0;
    { uint32_t a_ = EE_ADDR(R[29], 0); EE_SD(a_, R[16]); EE_SD(a_ + 8, RH[16]); }
    R[17] = R[6] + 0;
    R[5] = EE_LW(EE_ADDR(R[4], 16));
    R[16] = EE_S32((uint32_t)R[29] + 92);
    R[3] = EE_LW(EE_ADDR(R[7], 4));
    R[2] = EE_LW(EE_ADDR(R[6], 4));
    R[5] = EE_S32((uint32_t)R[5] + 4);
    R[3] = EE_S32((uint32_t)R[3] << 3);
    R[2] = EE_S32((uint32_t)R[2] << 3);
    R[3] = EE_S32((uint32_t)R[5] + (uint32_t)R[3]);
    R[2] = EE_S32((uint32_t)R[5] + (uint32_t)R[2]);
    F[1] = EE_LF(EE_ADDR(R[3], 0));
    F[0] = EE_LF(EE_ADDR(R[2], 0));
    F[0] = F[1] - F[0];
    EE_SF(EE_ADDR(R[29], 88), F[0]);
    R[3] = EE_LW(EE_ADDR(R[6], 4));
    R[2] = EE_LW(EE_ADDR(R[7], 4));
    R[4] = EE_LW(EE_ADDR(R[4], 16));
    R[3] = EE_S32((uint32_t)R[3] << 3);
    R[2] = EE_S32((uint32_t)R[2] << 3);
    R[3] = EE_S32((uint32_t)R[4] + (uint32_t)R[3]);
    R[2] = EE_S32((uint32_t)R[4] + (uint32_t)R[2]);
    F[1] = EE_LF(EE_ADDR(R[3], 0));
    R[4] = EE_S32((uint32_t)R[29] + 88);
    F[0] = EE_LF(EE_ADDR(R[2], 0));
    R[5] = R[4] + 0;
    F[0] = F[1] - F[0];
    EE_SF(EE_ADDR(R[16], 0), F[0]);
    F[0] = p3c_004c6b20(P4_G2H(R[4]), (int32_t)R[5], P4_G2H(R[6]), P4_G2H(R[7]), (int32_t)R[8]);
    R[3] = EE_LW(EE_ADDR(R[18], 4));
    F[1] = EE_LF(EE_ADDR(R[16], 0));
    R[5] = EE_LW(EE_ADDR(R[19], 16));
    F[4] = EE_LF(EE_ADDR(R[29], 88));
    R[2] = EE_LW(EE_ADDR(R[17], 4));
    F[0] = ee_float((uint32_t)0);
    R[7] = EE_S32((uint32_t)R[3] << 3);
    R[4] = EE_S32((uint32_t)R[5] + (uint32_t)R[7]);
    R[6] = EE_S32((uint32_t)R[5] + 4);
    R[3] = EE_S32((uint32_t)R[2] << 3);
    R[5] = EE_S32((uint32_t)R[5] + (uint32_t)R[3]);
    R[2] = EE_S32((uint32_t)R[6] + (uint32_t)R[7]);
    R[3] = EE_S32((uint32_t)R[6] + (uint32_t)R[3]);
    F[3] = EE_LF(EE_ADDR(R[3], 0));
    F[2] = EE_LF(EE_ADDR(R[2], 0));
    F[6] = EE_LF(EE_ADDR(R[5], 0));
    F[5] = EE_LF(EE_ADDR(R[4], 0));
    F[2] = F[3] - F[2];
    F[5] = F[6] - F[5];
    ACC = F[2] * F[1];
    F[1] = ACC + F[5] * F[4];
    FCC = F[1] <= F[0];
    if (!FCC) goto L_4b0540;
    FCC = F[1] < F[0];
    if (!FCC) goto L_4b0534;
    R[2] = EE_S32((uint32_t)0 + 2);
    goto L_4b0538;
L_4b0534:;
    R[2] = EE_S32((uint32_t)0 + 4);
L_4b0538:;
    R[31] = EE_LD(EE_ADDR(R[29], 64));
    goto L_4b0548;
L_4b0540:;
    R[2] = EE_S32((uint32_t)0 + 1);
    goto L_4b0538;
L_4b0548:;
    { uint32_t a_ = EE_ADDR(R[29], 48); R[19] = EE_LD(a_); RH[19] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 32); R[18] = EE_LD(a_); RH[18] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 16); R[17] = EE_LD(a_); RH[17] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 0); R[16] = EE_LD(a_); RH[16] = EE_LD(a_ + 8); }
    R[29] = EE_S32((uint32_t)R[29] + 96);
    return (int32_t)R[2];
}

static uint32_t vertexIndexOffset(uint32_t node)
{
    return (uint32_t)EE_S32((uint32_t)EE_LW(EE_ADDR(node, 4)) << 3);
}

/* The side of p against the edge from vertex 0 to vertex 1 (byte offsets into the vertex array). */
static int32_t oldEdgeSide(uint32_t vertices, uint32_t p, uint32_t from, uint32_t to)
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

static int32_t old_004b0560(void * arg0, int32_t arg1, void * arg2, void * arg3, int32_t arg4)
{
    uint32_t vertices = (uint32_t)EE_LW(EE_ADDR((uint32_t)P4_H2G(arg0), 16));
    uint32_t p = vertexIndexOffset((uint32_t)arg1);
    uint32_t a = vertexIndexOffset((uint32_t)P4_H2G(arg2));
    uint32_t b = vertexIndexOffset((uint32_t)P4_H2G(arg3));
    uint32_t c = vertexIndexOffset((uint32_t)arg4);
    int32_t sideAB = oldEdgeSide(vertices, p, a, b);
    int32_t sideBC = oldEdgeSide(vertices, p, b, c);
    int32_t sideCA = oldEdgeSide(vertices, p, c, a);

    if ((sideAB & sideBC & sideCA) == 1) {
        return 8;
    }
    return ((sideAB | sideBC | sideCA) & 4) != 0 ? 4 : 16;
}

static int32_t old_004b08c0(int32_t arg0, int32_t arg1, int32_t arg2)
{
    uint64_t R[32] = { 0 };
    uint64_t RH[32] = { 0 };
    float F[32] = { 0 };
    float ACC = 0.0f;
    int FCC = 0;
    uint64_t HI = 0, LO = 0, HI1 = 0, LO1 = 0;
    uint8_t frame[240] __attribute__((aligned(16))) = { 0 };
    (void)ACC; (void)FCC; (void)HI; (void)LO; (void)HI1; (void)LO1;
    (void)RH;
    R[28] = EE_GP;
    R[29] = P4_H2G(frame) + 208;
    R[4] = EE_S32(arg0);
    R[5] = EE_S32(arg1);
    R[6] = EE_S32(arg2);
    R[29] = EE_S32((uint32_t)R[29] + -176);
    R[2] = EE_S32(0x96u << 16);
    EE_SD(EE_ADDR(R[29], 144), R[31]);
    { uint32_t a_ = EE_ADDR(R[29], 128); EE_SD(a_, R[30]); EE_SD(a_ + 8, RH[30]); }
    { uint32_t a_ = EE_ADDR(R[29], 112); EE_SD(a_, R[23]); EE_SD(a_ + 8, RH[23]); }
    R[30] = 0 + 0;
    { uint32_t a_ = EE_ADDR(R[29], 96); EE_SD(a_, R[22]); EE_SD(a_ + 8, RH[22]); }
    R[23] = 0 + 0;
    { uint32_t a_ = EE_ADDR(R[29], 80); EE_SD(a_, R[21]); EE_SD(a_ + 8, RH[21]); }
    R[22] = EE_S32(0x96u << 16);
    { uint32_t a_ = EE_ADDR(R[29], 64); EE_SD(a_, R[20]); EE_SD(a_ + 8, RH[20]); }
    R[21] = R[5] + 0;
    { uint32_t a_ = EE_ADDR(R[29], 48); EE_SD(a_, R[19]); EE_SD(a_ + 8, RH[19]); }
    R[22] = EE_S32((uint32_t)R[22] + 392);
    { uint32_t a_ = EE_ADDR(R[29], 32); EE_SD(a_, R[18]); EE_SD(a_ + 8, RH[18]); }
    { uint32_t a_ = EE_ADDR(R[29], 16); EE_SD(a_, R[17]); EE_SD(a_ + 8, RH[17]); }
    { uint32_t a_ = EE_ADDR(R[29], 0); EE_SD(a_, R[16]); EE_SD(a_ + 8, RH[16]); }
    EE_SW(EE_ADDR(R[29], 172), R[4]);
    R[4] = EE_LW(EE_ADDR(R[2], -4712));
    R[2] = EE_S32(0x3u << 16);
    R[5] = R[2] | 0x190u;
    R[2] = EE_LW(EE_ADDR(R[22], 0));
    { uint32_t t_ = (uint32_t)R[2];
      R[20] = R[6] + 0;
      R[2] = EE_S32(((int32_t (*)(int32_t, int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5], (int32_t)R[6])); }
    EE_SW(EE_ADDR(R[29], 168), R[2]);
    if (R[2] == 0) goto L_4b0938;
    EE_SW(EE_ADDR(R[2], 0), 0);
    EE_SW(EE_ADDR(R[2], 4), 0);
    EE_SW(EE_ADDR(R[2], 16), 0);
    EE_SW(EE_ADDR(R[2], 12), 0);
L_4b0938:;
    R[2] = EE_LW(EE_ADDR(R[29], 168));
    if (R[2] == 0) goto L_4b0aac;
    R[2] = EE_LW(EE_ADDR(R[29], 172));
    R[19] = 0 + 0;
    R[17] = EE_LW(EE_ADDR(R[2], 4));
    R[18] = 0 + 0;
    if (R[17] == R[21]) goto L_4b0978;
L_4b0958:;
    R[17] = EE_LW(EE_ADDR(R[17], 0));
    if (R[17] != R[21]) goto L_4b0958;
L_4b0978:;
    if (R[17] == R[20]) goto L_4b09a8;
L_4b0980:;
    R[3] = EE_LW(EE_ADDR(R[17], 0));
    if (R[19] == 0) goto L_4b0ab4;
    R[2] = EE_LW(EE_ADDR(R[19], 0));
    EE_SW(EE_ADDR(R[17], 0), R[2]);
    EE_SW(EE_ADDR(R[19], 0), R[17]);
L_4b0998:;
    R[19] = R[17] + 0;
    R[17] = R[3] + 0;
    R[23] = EE_S32((uint32_t)R[23] + 1);
    if (R[3] != R[20]) goto L_4b0980;
L_4b09a8:;
    R[2] = EE_S32(0x96u << 16);
    R[4] = EE_LW(EE_ADDR(R[2], -4716));
    R[2] = EE_S32(0x3u << 16);
    R[5] = R[2] | 0x190u;
    R[2] = EE_LW(EE_ADDR(R[22], 0));
    { uint32_t t_ = (uint32_t)R[2];
      R[2] = EE_S32(((int32_t (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5])); }
    R[16] = R[2] + 0;
    if (R[16] == 0) goto L_4b09dc;
    EE_SW(EE_ADDR(R[16], 0), 0);
    R[2] = EE_S32((uint32_t)0 + -1);
    EE_SW(EE_ADDR(R[16], 4), R[2]);
L_4b09dc:;
    R[2] = EE_LW(EE_ADDR(R[20], 4));
    EE_SW(EE_ADDR(R[16], 4), R[2]);
    if (R[19] == 0) goto L_4b0ac0;
    R[2] = EE_LW(EE_ADDR(R[19], 0));
    EE_SW(EE_ADDR(R[16], 0), R[2]);
    EE_SW(EE_ADDR(R[19], 0), R[16]);
L_4b09f4:;
    if (R[17] == R[21]) goto L_4b0a20;
L_4b09fc:;
    R[3] = EE_LW(EE_ADDR(R[17], 0));
    if (R[18] == 0) goto L_4b0ac8;
    R[2] = EE_LW(EE_ADDR(R[18], 0));
    EE_SW(EE_ADDR(R[17], 0), R[2]);
    EE_SW(EE_ADDR(R[18], 0), R[17]);
L_4b0a10:;
    R[18] = R[17] + 0;
    R[17] = R[3] + 0;
    R[30] = EE_S32((uint32_t)R[30] + 1);
    if (R[3] != R[21]) goto L_4b09fc;
L_4b0a20:;
    R[2] = EE_S32(0x96u << 16);
    R[3] = EE_LW(EE_ADDR(R[22], 0));
    R[5] = EE_S32(0x3u << 16);
    R[4] = EE_LW(EE_ADDR(R[2], -4716));
    { uint32_t t_ = (uint32_t)R[3];
      R[5] = R[5] | 0x190u;
      R[2] = EE_S32(((int32_t (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5])); }
    if (R[2] == 0) goto L_4b0a4c;
    EE_SW(EE_ADDR(R[2], 0), 0);
    R[3] = EE_S32((uint32_t)0 + -1);
    EE_SW(EE_ADDR(R[2], 4), R[3]);
L_4b0a4c:;
    R[3] = EE_LW(EE_ADDR(R[21], 4));
    EE_SW(EE_ADDR(R[2], 4), R[3]);
    if (R[18] == 0) goto L_4b0ad0;
    R[3] = EE_LW(EE_ADDR(R[18], 0));
    EE_SW(EE_ADDR(R[2], 0), R[3]);
    EE_SW(EE_ADDR(R[18], 0), R[2]);
L_4b0a64:;
    R[3] = EE_LW(EE_ADDR(R[29], 172));
    R[4] = EE_S32((uint32_t)R[23] + 1);
    EE_SW(EE_ADDR(R[3], 4), R[16]);
    R[3] = EE_LW(EE_ADDR(R[29], 168));
    EE_SW(EE_ADDR(R[3], 4), R[2]);
    R[2] = EE_LW(EE_ADDR(R[29], 172));
    R[3] = EE_S32((uint32_t)R[30] + 1);
    EE_SW(EE_ADDR(R[2], 12), R[4]);
    R[2] = EE_LW(EE_ADDR(R[29], 168));
    EE_SW(EE_ADDR(R[2], 12), R[3]);
    R[2] = EE_LW(EE_ADDR(R[29], 172));
    R[3] = EE_LW(EE_ADDR(R[2], 16));
    R[2] = EE_LW(EE_ADDR(R[29], 168));
    EE_SW(EE_ADDR(R[2], 16), R[3]);
    R[2] = EE_LW(EE_ADDR(R[29], 172));
    R[3] = EE_LW(EE_ADDR(R[2], 8));
    R[2] = EE_LW(EE_ADDR(R[29], 168));
    EE_SW(EE_ADDR(R[2], 8), R[3]);
L_4b0aac:;
    R[2] = EE_LW(EE_ADDR(R[29], 168));
    goto L_4b0ad8;
L_4b0ab4:;
    EE_SW(EE_ADDR(R[17], 0), R[17]);
    goto L_4b0998;
L_4b0ac0:;
    EE_SW(EE_ADDR(R[16], 0), R[16]);
    goto L_4b09f4;
L_4b0ac8:;
    EE_SW(EE_ADDR(R[17], 0), R[17]);
    goto L_4b0a10;
L_4b0ad0:;
    EE_SW(EE_ADDR(R[2], 0), R[2]);
    goto L_4b0a64;
L_4b0ad8:;
    R[31] = EE_LD(EE_ADDR(R[29], 144));
    { uint32_t a_ = EE_ADDR(R[29], 128); R[30] = EE_LD(a_); RH[30] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 112); R[23] = EE_LD(a_); RH[23] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 96); R[22] = EE_LD(a_); RH[22] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 80); R[21] = EE_LD(a_); RH[21] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 64); R[20] = EE_LD(a_); RH[20] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 48); R[19] = EE_LD(a_); RH[19] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 32); R[18] = EE_LD(a_); RH[18] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 16); R[17] = EE_LD(a_); RH[17] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 0); R[16] = EE_LD(a_); RH[16] = EE_LD(a_ + 8); }
    R[29] = EE_S32((uint32_t)R[29] + 176);
    return (int32_t)R[2];
}

static int32_t old_004b0b10(void * arg0)
{
    uint64_t R[32] = { 0 };
    uint64_t RH[32] = { 0 };
    float F[32] = { 0 };
    float ACC = 0.0f;
    int FCC = 0;
    uint64_t HI = 0, LO = 0, HI1 = 0, LO1 = 0;
    uint8_t frame[240] __attribute__((aligned(16))) = { 0 };
    (void)ACC; (void)FCC; (void)HI; (void)LO; (void)HI1; (void)LO1;
    (void)RH;
    R[28] = EE_GP;
    R[29] = P4_H2G(frame) + 208;
    R[4] = (uint32_t)P4_H2G(arg0);
    R[29] = EE_S32((uint32_t)R[29] + -176);
    R[2] = EE_S32((uint32_t)0 + 3);
    EE_SD(EE_ADDR(R[29], 144), R[31]);
    { uint32_t a_ = EE_ADDR(R[29], 128); EE_SD(a_, R[23]); EE_SD(a_ + 8, RH[23]); }
    { uint32_t a_ = EE_ADDR(R[29], 112); EE_SD(a_, R[22]); EE_SD(a_ + 8, RH[22]); }
    { uint32_t a_ = EE_ADDR(R[29], 96); EE_SD(a_, R[21]); EE_SD(a_ + 8, RH[21]); }
    { uint32_t a_ = EE_ADDR(R[29], 80); EE_SD(a_, R[20]); EE_SD(a_ + 8, RH[20]); }
    { uint32_t a_ = EE_ADDR(R[29], 64); EE_SD(a_, R[19]); EE_SD(a_ + 8, RH[19]); }
    { uint32_t a_ = EE_ADDR(R[29], 48); EE_SD(a_, R[18]); EE_SD(a_ + 8, RH[18]); }
    { uint32_t a_ = EE_ADDR(R[29], 32); EE_SD(a_, R[17]); EE_SD(a_ + 8, RH[17]); }
    { uint32_t a_ = EE_ADDR(R[29], 16); EE_SD(a_, R[16]); EE_SD(a_ + 8, RH[16]); }
    EE_SF(EE_ADDR(R[29], 0), F[20]);
    R[3] = EE_LW(EE_ADDR(R[4], 12));
    R[21] = R[4] + 0;
    if (R[3] != R[2]) goto L_4b0bf0;
    R[2] = EE_LW(EE_ADDR(R[21], 4));
    R[5] = EE_LW(EE_ADDR(R[21], 8));
    R[4] = EE_LW(EE_ADDR(R[2], 4));
    R[3] = EE_LW(EE_ADDR(R[5], 0));
    R[2] = EE_LW(EE_ADDR(R[5], 4));
    R[3] = EE_S32((uint32_t)R[3] << 2);
    R[2] = EE_S32((uint32_t)R[2] + (uint32_t)R[3]);
    EE_SW(EE_ADDR(R[2], 0), R[4]);
    R[3] = EE_LW(EE_ADDR(R[21], 8));
    R[2] = EE_LW(EE_ADDR(R[3], 0));
    R[2] = EE_S32((uint32_t)R[2] + 1);
    EE_SW(EE_ADDR(R[3], 0), R[2]);
    R[2] = EE_LW(EE_ADDR(R[21], 4));
    R[5] = EE_LW(EE_ADDR(R[21], 8));
    R[4] = EE_LW(EE_ADDR(R[2], 0));
    R[3] = EE_LW(EE_ADDR(R[5], 0));
    R[2] = EE_LW(EE_ADDR(R[5], 4));
    R[4] = EE_LW(EE_ADDR(R[4], 4));
    R[3] = EE_S32((uint32_t)R[3] << 2);
    R[2] = EE_S32((uint32_t)R[2] + (uint32_t)R[3]);
    EE_SW(EE_ADDR(R[2], 0), R[4]);
    R[3] = EE_LW(EE_ADDR(R[21], 8));
    R[2] = EE_LW(EE_ADDR(R[3], 0));
    R[2] = EE_S32((uint32_t)R[2] + 1);
    EE_SW(EE_ADDR(R[3], 0), R[2]);
    R[2] = EE_LW(EE_ADDR(R[21], 4));
    R[5] = EE_LW(EE_ADDR(R[21], 8));
    R[4] = EE_LW(EE_ADDR(R[2], 0));
    R[3] = EE_LW(EE_ADDR(R[5], 0));
    R[2] = EE_LW(EE_ADDR(R[5], 4));
    R[4] = EE_LW(EE_ADDR(R[4], 0));
    R[3] = EE_S32((uint32_t)R[3] << 2);
    R[2] = EE_S32((uint32_t)R[2] + (uint32_t)R[3]);
    R[3] = EE_LW(EE_ADDR(R[4], 4));
    EE_SW(EE_ADDR(R[2], 0), R[3]);
    R[3] = EE_LW(EE_ADDR(R[21], 8));
    R[2] = EE_LW(EE_ADDR(R[3], 0));
    R[2] = EE_S32((uint32_t)R[2] + 1);
    EE_SW(EE_ADDR(R[3], 0), R[2]);
L_4b0be8:;
    R[2] = R[21] + 0;
    goto L_4b0dbc;
L_4b0bf0:;
    R[18] = EE_LW(EE_ADDR(R[21], 4));
    R[20] = 0 + 0;
    R[17] = EE_LW(EE_ADDR(R[18], 0));
    R[16] = EE_LW(EE_ADDR(R[17], 0));
L_4b0c00:;
    R[4] = R[21] + 0;
    R[5] = R[16] + 0;
    R[6] = R[18] + 0;
    R[7] = R[17] + 0;
    R[2] = EE_S32(p3c_004b0430((int32_t)R[4], (int32_t)R[5], (int32_t)R[6], (int32_t)R[7]));
    R[3] = EE_S32((uint32_t)0 + 1);
    if (R[2] != R[3]) goto L_4b0c2c;
    EE_SW(EE_ADDR(R[21], 4), R[18]);
    R[20] = R[17] + 0;
    goto L_4b0c40;
L_4b0c2c:;
    R[18] = R[17] + 0;
    R[2] = EE_LW(EE_ADDR(R[21], 4));
    R[17] = R[16] + 0;
    R[16] = EE_LW(EE_ADDR(R[16], 0));
    if (R[18] != R[2]) goto L_4b0c00;
L_4b0c40:;
    if (R[20] == 0) goto L_4b0be8;
    R[18] = EE_LW(EE_ADDR(R[21], 4));
    F[20] = ee_float((uint32_t)0);
    R[22] = EE_LW(EE_ADDR(R[18], 0));
    R[17] = EE_LW(EE_ADDR(R[22], 0));
    R[19] = EE_LW(EE_ADDR(R[17], 0));
    R[16] = 0 + 0;
    if (R[19] == R[18]) goto L_4b0ca0;
    R[23] = EE_S32((uint32_t)R[29] + 172);
L_4b0c68:;
    R[4] = R[21] + 0;
    R[5] = R[19] + 0;
    R[6] = R[18] + 0;
    R[7] = R[22] + 0;
    R[8] = R[17] + 0;
    R[2] = EE_S32(p3c_004b0560((int32_t)R[4], (int32_t)R[5], (int32_t)R[6], (int32_t)R[7], (int32_t)R[8]));
    R[3] = EE_S32((uint32_t)0 + 8);
    if (R[2] == R[3]) goto L_4b0ce0;
L_4b0c90:;
    R[19] = EE_LW(EE_ADDR(R[19], 0));
    if (R[19] != R[18]) goto L_4b0c68;
L_4b0ca0:;
    if (R[16] == 0) goto L_4b0da0;
    R[5] = R[20] + 0;
    R[6] = R[16] + 0;
    R[4] = R[21] + 0;
    R[2] = EE_S32(p3c_004b08c0((int32_t)R[4], (int32_t)R[5], (int32_t)R[6]));
    R[16] = R[2] + 0;
L_4b0cbc:;
    R[4] = R[16] + 0;
    p3c_004b0b10((int32_t)R[4]);
    R[4] = R[21] + 0;
    p3c_004b0b10((int32_t)R[4]);
    R[4] = R[16] + 0;
    EE_SW(EE_ADDR(R[16], 16), 0);
    R[2] = EE_S32(p3c_004b0360((int32_t)R[4]));
    goto L_4b0be8;
L_4b0ce0:;
    R[3] = EE_LW(EE_ADDR(R[18], 4));
    R[4] = EE_S32((uint32_t)R[29] + 168);
    R[2] = EE_LW(EE_ADDR(R[17], 4));
    R[5] = R[4] + 0;
    R[6] = EE_LW(EE_ADDR(R[21], 16));
    R[3] = EE_S32((uint32_t)R[3] << 3);
    R[2] = EE_S32((uint32_t)R[2] << 3);
    R[3] = EE_S32((uint32_t)R[6] + (uint32_t)R[3]);
    R[2] = EE_S32((uint32_t)R[6] + (uint32_t)R[2]);
    F[1] = EE_LF(EE_ADDR(R[3], 4));
    F[0] = EE_LF(EE_ADDR(R[2], 4));
    F[0] = F[1] - F[0];
    EE_SF(EE_ADDR(R[29], 168), F[0]);
    R[3] = EE_LW(EE_ADDR(R[17], 4));
    R[2] = EE_LW(EE_ADDR(R[18], 4));
    R[6] = EE_LW(EE_ADDR(R[21], 16));
    R[3] = EE_S32((uint32_t)R[3] << 3);
    R[2] = EE_S32((uint32_t)R[2] << 3);
    R[3] = EE_S32((uint32_t)R[6] + (uint32_t)R[3]);
    R[2] = EE_S32((uint32_t)R[6] + (uint32_t)R[2]);
    F[1] = EE_LF(EE_ADDR(R[3], 0));
    F[0] = EE_LF(EE_ADDR(R[2], 0));
    F[0] = F[1] - F[0];
    EE_SF(EE_ADDR(R[23], 0), F[0]);
    F[0] = p3c_004c6b20(P4_G2H(R[4]), (int32_t)R[5], P4_G2H(R[6]), P4_G2H(R[7]), (int32_t)R[8]);
    R[3] = EE_LW(EE_ADDR(R[19], 4));
    F[0] = EE_LF(EE_ADDR(R[23], 0));
    R[2] = EE_LW(EE_ADDR(R[17], 4));
    F[3] = EE_LF(EE_ADDR(R[29], 168));
    R[4] = EE_LW(EE_ADDR(R[21], 16));
    R[3] = EE_S32((uint32_t)R[3] << 3);
    R[2] = EE_S32((uint32_t)R[2] << 3);
    R[3] = EE_S32((uint32_t)R[4] + (uint32_t)R[3]);
    R[2] = EE_S32((uint32_t)R[4] + (uint32_t)R[2]);
    F[2] = EE_LF(EE_ADDR(R[2], 4));
    F[1] = EE_LF(EE_ADDR(R[3], 4));
    F[5] = EE_LF(EE_ADDR(R[2], 0));
    F[4] = EE_LF(EE_ADDR(R[3], 0));
    F[1] = F[2] - F[1];
    F[4] = F[5] - F[4];
    ACC = F[1] * F[0];
    F[0] = ACC + F[4] * F[3];
    FCC = F[0] <= F[20];
    if (FCC) goto L_4b0c90;
    F[20] = F[0];
    R[16] = R[19] + 0;
    goto L_4b0c90;
L_4b0da0:;
    R[5] = EE_LW(EE_ADDR(R[21], 4));
    R[2] = EE_LW(EE_ADDR(R[5], 0));
    R[6] = EE_LW(EE_ADDR(R[2], 0));
    R[4] = R[21] + 0;
    R[2] = EE_S32(p3c_004b08c0((int32_t)R[4], (int32_t)R[5], (int32_t)R[6]));
    R[16] = R[2] + 0;
    goto L_4b0cbc;
L_4b0dbc:;
    R[31] = EE_LD(EE_ADDR(R[29], 144));
    F[20] = EE_LF(EE_ADDR(R[29], 0));
    { uint32_t a_ = EE_ADDR(R[29], 128); R[23] = EE_LD(a_); RH[23] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 112); R[22] = EE_LD(a_); RH[22] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 96); R[21] = EE_LD(a_); RH[21] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 80); R[20] = EE_LD(a_); RH[20] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 64); R[19] = EE_LD(a_); RH[19] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 48); R[18] = EE_LD(a_); RH[18] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 32); R[17] = EE_LD(a_); RH[17] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 16); R[16] = EE_LD(a_); RH[16] = EE_LD(a_ + 8); }
    R[29] = EE_S32((uint32_t)R[29] + 176);
    return (int32_t)R[2];
}

static int32_t old_004b0df0(void * arg0)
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
    R[4] = (uint32_t)P4_H2G(arg0);
    R[29] = EE_S32((uint32_t)R[29] + -128);
    R[2] = EE_S32((uint32_t)0 + -1);
    EE_SD(EE_ADDR(R[29], 112), R[31]);
    { uint32_t a_ = EE_ADDR(R[29], 96); EE_SD(a_, R[22]); EE_SD(a_ + 8, RH[22]); }
    { uint32_t a_ = EE_ADDR(R[29], 80); EE_SD(a_, R[21]); EE_SD(a_ + 8, RH[21]); }
    { uint32_t a_ = EE_ADDR(R[29], 64); EE_SD(a_, R[20]); EE_SD(a_ + 8, RH[20]); }
    { uint32_t a_ = EE_ADDR(R[29], 48); EE_SD(a_, R[19]); EE_SD(a_ + 8, RH[19]); }
    { uint32_t a_ = EE_ADDR(R[29], 32); EE_SD(a_, R[18]); EE_SD(a_ + 8, RH[18]); }
    { uint32_t a_ = EE_ADDR(R[29], 16); EE_SD(a_, R[17]); EE_SD(a_ + 8, RH[17]); }
    { uint32_t a_ = EE_ADDR(R[29], 0); EE_SD(a_, R[16]); EE_SD(a_ + 8, RH[16]); }
    R[3] = EE_LW(EE_ADDR(R[4], 4));
    R[16] = R[4] + 0;
    if (R[3] != R[2]) goto L_4b0e34;
    R[4] = EE_LW(EE_ADDR(R[16], 0));
    R[2] = EE_S32(p3c_004c2090((int32_t)R[4], (int32_t)R[5], (int32_t)R[6], (int32_t)R[7], (int32_t)R[8], (int32_t)R[9], F[12]));
    R[21] = R[2] + 0;
    goto L_4b0e3c;
L_4b0e34:;
    R[2] = EE_LW(EE_ADDR(R[16], 0));
    R[21] = R[2] + 0;
L_4b0e3c:;
    R[3] = EE_S32((uint32_t)0 + -1);
    R[2] = EE_LW(EE_ADDR(R[16], 4));
    if (R[2] != R[3]) goto L_4b0e54;
    R[4] = EE_LW(EE_ADDR(R[16], 0));
    R[2] = EE_S32(p3c_004c2120((int32_t)R[4], (int32_t)R[5], (int32_t)R[6], (int32_t)R[7], (int32_t)R[8], (int32_t)R[9], F[12], F[13], F[14], F[15], F[16], F[17]));
L_4b0e54:;
    R[16] = EE_S32((uint32_t)R[2] + -1);
    R[22] = EE_S32(0x96u << 16);
    R[2] = EE_S32(0x96u << 16);
    R[3] = EE_S32(0x3u << 16);
    R[4] = EE_LW(EE_ADDR(R[2], -4712));
    R[22] = EE_S32((uint32_t)R[22] + 392);
    R[2] = EE_LW(EE_ADDR(R[22], 0));
    { uint32_t t_ = (uint32_t)R[2];
      R[5] = R[3] | 0x190u;
      R[2] = EE_S32(((int32_t (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5])); }
    R[18] = R[2] + 0;
    if (R[18] == 0) goto L_4b0e94;
    EE_SW(EE_ADDR(R[18], 0), 0);
    EE_SW(EE_ADDR(R[18], 4), 0);
    EE_SW(EE_ADDR(R[18], 16), 0);
    EE_SW(EE_ADDR(R[18], 12), 0);
L_4b0e94:;
    if (R[18] == 0) goto L_4b0edc;
    R[2] = EE_S32(0x3u << 16);
    R[5] = R[2] | 0x190u;
    R[2] = EE_S32(0x96u << 16);
    R[2] = EE_LW(EE_ADDR(R[2], 376));
    { uint32_t t_ = (uint32_t)R[2];
      R[4] = EE_S32((uint32_t)R[16] << 3);
      R[2] = EE_S32(((int32_t (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5])); }
    EE_SW(EE_ADDR(R[18], 16), R[2]);
    R[2] = EE_LW(EE_ADDR(R[18], 16));
    if (R[2] == 0) goto L_4b0edc;
    R[2] = (int64_t)0 < (int64_t)R[16];
    R[19] = 0 + 0;
    R[20] = 0 + 0;
    if (R[2] != 0) goto L_4b0ee4;
    EE_SW(EE_ADDR(R[18], 4), R[19]);
L_4b0ed8:;
    EE_SW(EE_ADDR(R[18], 12), R[16]);
L_4b0edc:;
    R[2] = R[18] + 0;
    goto L_4b0f70;
L_4b0ee4:;
    R[17] = 0 + 0;
L_4b0ee8:;
    R[2] = EE_S32(0x96u << 16);
    R[3] = EE_S32(0x3u << 16);
    R[4] = EE_LW(EE_ADDR(R[2], -4716));
    R[2] = EE_LW(EE_ADDR(R[22], 0));
    { uint32_t t_ = (uint32_t)R[2];
      R[5] = R[3] | 0x190u;
      R[2] = EE_S32(((int32_t (*)(int32_t, int32_t))P4_FN_G2H(t_))((int32_t)R[4], (int32_t)R[5])); }
    if (R[2] == 0) goto L_4b0f18;
    EE_SW(EE_ADDR(R[2], 0), 0);
    R[3] = EE_S32((uint32_t)0 + -1);
    EE_SW(EE_ADDR(R[2], 4), R[3]);
L_4b0f18:;
    EE_SW(EE_ADDR(R[2], 4), R[20]);
    R[3] = EE_LW(EE_ADDR(R[18], 16));
    F[1] = EE_LF(EE_ADDR(R[21], 4));
    F[0] = EE_LF(EE_ADDR(R[21], 8));
    R[3] = EE_S32((uint32_t)R[3] + (uint32_t)R[17]);
    EE_SF(EE_ADDR(R[3], 0), F[1]);
    EE_SF(EE_ADDR(R[3], 4), F[0]);
    if (R[19] == 0) goto L_4b0f68;
    R[3] = EE_LW(EE_ADDR(R[19], 0));
    EE_SW(EE_ADDR(R[2], 0), R[3]);
    EE_SW(EE_ADDR(R[19], 0), R[2]);
L_4b0f48:;
    R[19] = R[2] + 0;
    R[20] = EE_S32((uint32_t)R[20] + 1);
    R[21] = EE_S32((uint32_t)R[21] + 24);
    R[2] = (int64_t)R[20] < (int64_t)R[16];
    R[17] = EE_S32((uint32_t)R[17] + 8);
    if (R[2] != 0) goto L_4b0ee8;
    EE_SW(EE_ADDR(R[18], 4), R[19]);
    goto L_4b0ed8;
L_4b0f68:;
    EE_SW(EE_ADDR(R[2], 0), R[2]);
    goto L_4b0f48;
L_4b0f70:;
    R[31] = EE_LD(EE_ADDR(R[29], 112));
    { uint32_t a_ = EE_ADDR(R[29], 96); R[22] = EE_LD(a_); RH[22] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 80); R[21] = EE_LD(a_); RH[21] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 64); R[20] = EE_LD(a_); RH[20] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 48); R[19] = EE_LD(a_); RH[19] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 32); R[18] = EE_LD(a_); RH[18] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 16); R[17] = EE_LD(a_); RH[17] = EE_LD(a_ + 8); }
    { uint32_t a_ = EE_ADDR(R[29], 0); R[16] = EE_LD(a_); RH[16] = EE_LD(a_ + 8); }
    R[29] = EE_S32((uint32_t)R[29] + 128);
    return (int32_t)R[2];
}

static int fails, cases;
static uint32_t seed = 4321;

static uint32_t next(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static float unit(void)
{
    return (float)next() / 16777216.0f;
}

static void randomPolygon(float *v, int n)
{
    int shape = (int)(next() % 6);

    for (int i = 0; i < n; i++) {
        float angle = 6.2831853f * (float)i / (float)n;
        float radius = 100.0f;

        if (shape == 1) radius = 20.0f + 80.0f * unit();                          /* star-shaped */
        if (shape == 2) angle = 6.2831853f * unit();                               /* self-intersecting */
        v[2 * i] = radius * __builtin_cosf(angle);
        v[2 * i + 1] = radius * __builtin_sinf(angle);
        if (shape == 3) {                                                          /* grid points: collinear runs */
            v[2 * i] = (float)(next() % 5) * 10.0f;
            v[2 * i + 1] = (float)(next() % 5) * 10.0f;
        }
        if (shape == 4 && i > 0 && next() % 3 == 0) {                              /* a vertex repeated */
            v[2 * i] = v[2 * i - 2];
            v[2 * i + 1] = v[2 * i - 1];
        }
        if (shape == 5) {                                                          /* a reversed (clockwise) polygon */
            v[2 * i + 1] = -v[2 * i + 1];
        }
    }
}

typedef struct World {
    Pool nodes, polygons;
    uint32_t output[2];
    uint32_t indices[1024];
    int errorReported;
    int blocksLeft;     /* free-list and engine blocks not given back */
} World;

static void run(World *w, const float *vertices, int n, int useNew)
{
    static uint32_t path[2], slist[4], points[49 * 6];
    uint32_t polygon;

    memset(w, 0, sizeof *w);
    pools[0] = &w->nodes;
    pools[1] = &w->polygons;
    *(uint32_t *)0x0095ed94u = (uint32_t)(uintptr_t)&w->nodes;
    *(uint32_t *)0x0095ed98u = (uint32_t)(uintptr_t)&w->polygons;
    engineBlocks = 0;
    errorReported = 0;
    for (int i = 0; i <= n; i++) {
        memset(&points[6 * i], 0xEE, 24);
        memcpy(&points[6 * i + 1], &vertices[2 * (i % n)], 8);
    }
    if (n % 2 == 0) {
        slist[0] = (uint32_t)(uintptr_t)points;
        slist[1] = (uint32_t)n + 1u;
        path[0] = (uint32_t)(uintptr_t)slist;
        path[1] = 0xffffffffu;
    } else {
        path[0] = (uint32_t)(uintptr_t)points;
        path[1] = (uint32_t)n + 1u;
    }
    polygon = (uint32_t)(useNew ? func_004b0df0(path) : old_004b0df0(path));
    ((uint32_t *)(uintptr_t)polygon)[2] = (uint32_t)(uintptr_t)w->output;
    w->output[1] = (uint32_t)(uintptr_t)w->indices;
    if (useNew) {
        func_004b0b10((void *)(uintptr_t)polygon);
        func_004b0360((int32_t)polygon);
    } else {
        old_004b0b10((void *)(uintptr_t)polygon);
        old_004b0360((int32_t)polygon);
    }
    w->blocksLeft = engineBlocks + w->nodes.next - w->nodes.freeTop + w->polygons.next - w->polygons.freeTop;
    w->errorReported = errorReported;
}

/* The side and ear tests on their own: their results 2 and 4 (and 4 and 16) lead the triangulation the same way. */
static int sideTests(const float *vertices, int n)
{
    static uint32_t polygon[5], nodes[4][2];
    int bad = 0;

    polygon[4] = (uint32_t)(uintptr_t)vertices;
    for (int i = 0; i < 16; i++) {
        for (int k = 0; k < 4; k++) nodes[k][1] = next() % (uint32_t)n;
        bad |= func_004b0430(polygon, (int32_t)(uintptr_t)nodes[0], nodes[1], nodes[2]) != old_004b0430(polygon, (int32_t)(uintptr_t)nodes[0], nodes[1], nodes[2]);
        bad |= func_004b0560(polygon, (int32_t)(uintptr_t)nodes[0], nodes[1], nodes[2], (int32_t)(uintptr_t)nodes[3])
               != old_004b0560(polygon, (int32_t)(uintptr_t)nodes[0], nodes[1], nodes[2], (int32_t)(uintptr_t)nodes[3]);
    }
    return bad;
}

int main(void)
{
    static World world, newWorld;
    static float vertices[2 * 48];
    long triangles = 0;
    long newNormalizes = 0, oldNormalizes = 0, errorRuns = 0;

    if (mmap((void *)0x0095e000, 0x3000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) {
        fprintf(stderr, "triangulate_test: cannot map the retail addresses\n");
        return 2;
    }
    *(uint32_t *)0x00960188u = (uint32_t)(uintptr_t)poolAlloc;
    *(uint32_t *)0x0096018cu = (uint32_t)(uintptr_t)poolFree;
    *(uint32_t *)0x0096017cu = (uint32_t)(uintptr_t)engineFree;
    *(uint32_t *)0x00960178u = (uint32_t)(uintptr_t)engineMalloc;
    for (int round = 0; round < 20000; round++) {
        int n = 3 + (int)(next() % 46);

        randomPolygon(vertices, n);
        normalizes = 0;
        run(&world, vertices, n, 1);
        newWorld = world;
        newNormalizes += normalizes;
        normalizes = 0;
        run(&world, vertices, n, 0);
        oldNormalizes += normalizes;
        errorRuns += world.errorReported;
        cases++;
        if (newWorld.output[0] != world.output[0] || memcmp(newWorld.indices, world.indices, sizeof world.indices) != 0
            || newWorld.errorReported != world.errorReported || newWorld.blocksLeft != 0 || world.blocksLeft != 0 || sideTests(vertices, n)) {
            if (fails++ < 10)
                fprintf(stderr, "triangulate_test: FAIL round %d (%d vertices): %u / %u indices, %d / %d blocks left\n", round, n,
                        newWorld.output[0], world.output[0], newWorld.blocksLeft, world.blocksLeft);
        }
        triangles += newWorld.output[0] / 3;
    }
    printf("triangulate_test: %d polygons, %ld triangles, %d failed (normalizes %ld, the old code %ld; %ld polygons report a zero-length edge)\n", cases,
           triangles, fails, newNormalizes, oldNormalizes, errorRuns);
    return fails != 0;
}
