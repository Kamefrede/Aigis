/* SPDX-License-Identifier: MIT */
/* pin-sha256 ddd0ea492652133a (a prefix of the sha256 of src/rwclean/rwc_vu0.c in config/rwclean_pin.txt: cmake/p3/064-rwclean.cmake refuses to configure when the pin's row moved on)
 * The Persona 3 port's variant of Izanagi's RenderWare clean layer file src/rwclean/rwc_vu0.c (pin 11f56303d0; docs/p3/RWCLEAN.md,
 * docs/p3/OVERHEAD-PLAN.md section 6 row 8). The build compiles this file instead of the pin's (cmake/p3/064-rwclean.cmake, tools/p3/rwclean_x64_gen.py); the pin's file is still
 * the one `rwclean_bind.py check` verifies, so a pin move that changes it is seen.
 *
 * What is the same: every function, its signature and its `// FUN_xxxxxxxx` marker, the exact emulation (rwcVuTransformSlow), the native route and the test that takes it
 * (rwcVuNativeMatrix, rwcVuTransform: the pin's text), the words stored to the caller's memory (matrix rows, the padding words, vectors), and the memory the routines read
 * (the array forms read one vector past the last, as retail does).
 *
 * What is not stored any more: the VU0 register file's leftovers that no code reads. The pin's providers leave the port's registers (p4pc_vu0) as retail's VU0 routines do, and that
 * is the largest cost of the VU0 emulation (rwcVuLoadRow: 30-40% of the samples of the VU0 category, OVERHEAD-PLAN.md section 2). The audit (docs/p3/OVERHEAD-PLAN.md row 8):
 *   - static: every code that runs VU0 helpers in the build (the decomp's effect and battle code, the generated translations of retail 0x00357dd0..0x00358410 and 0x00329890, the
 *     library's matrix routine; tools/p3/vu0_live.py) writes a register lane before it reads it, without a call in between, except vf10, vf11 and vf12 (and vf2, which no provider
 *     writes): so vf1-vf9, vf13 and the accumulator's lanes cannot reach a reader, whichever route the game takes;
 *   - run time: a counting build (-DP4PC_VU0_COUNT: the pin's stores plus a taint per lane, include/p4pc/vu0.h) over the story and facility routes reads those lanes 0 times, and the
 *     lanes that remain (vf10-vf12 xyz of a matrix product) are the ones kept below;
 *   - the check build (-DP4PC_VU0_CHECK) runs the pin's code beside this one on every call and compares the memory results and every register lane that is kept: 0 mismatches.
 * Kept: vf10-vf12's x, y, z (the product's rows 1-3: later code that does not load them first would see them), and the padding words read from vf10-vf12's w. Not stored: vf1-vf9, vf13,
 * the accumulator, vf4-vf6 of the transforms (and vf9's w, the flags word of the slot version, which no code reads). `-DP4PC_VU0_FULL_EFFECTS` (and the counting build) restores the pin's
 * stores. */
#include "rwc.h"
#include "p4pc/vu0.h"

#if defined(P4PC_VU0_COUNT) && !defined(P4PC_VU0_FULL_EFFECTS)
#define P4PC_VU0_FULL_EFFECTS 1
#endif

#ifdef P4PC_VU0_COUNT
/* src/vu0.c: the audit's taint marks (include/p4pc/vu0.h) */
void p4pc_vu0_cnt_wrote(int id, int reg, unsigned lanes);
void p4pc_vu0_cnt_call(int id);
#endif
#ifdef P4PC_VU0_CHECK
/* src/vu0.c */
void p4pc_vu0_check_note(const char *what, int bad, const void *a, const void *b);
#endif

/* ---------------------------------------------------------------- the pin's helpers (rwc_vu0.c, unchanged) */

#if defined(P4PC_VU0_FULL_EFFECTS) || defined(P4PC_VU0_CHECK)
/* A matrix row with the word after it (flags or padding), as the VU's quadword load reads it. */
static void rwcVuLoadRow(int reg, const RwV3d *row)
{
    const RwUInt32 *w = (const RwUInt32 *)row;

    p4pc_vu0.vf[reg].u[0] = w[0];
    p4pc_vu0.vf[reg].u[1] = w[1];
    p4pc_vu0.vf[reg].u[2] = w[2];
    p4pc_vu0.vf[reg].u[3] = w[3];
}

static void rwcVuLoadVector(int reg, const RwV3d *v)
{
    const RwUInt32 *w = (const RwUInt32 *)v;

    p4pc_vu0.vf[reg].u[0] = w[0];
    p4pc_vu0.vf[reg].u[1] = w[1];
    p4pc_vu0.vf[reg].u[2] = w[2];
    p4pc_vu0.vf[reg].u[3] = 0;
}
#endif

static void rwcVuSetXyz(P4Vu0Reg *reg, RwReal x, RwReal y, RwReal z)
{
    reg->u[0] = rwcBits(x);
    reg->u[1] = rwcBits(y);
    reg->u[2] = rwcBits(z);
}

/* One input through m: out = (right * x + up * y + at * z) [+ pos], acc = the sum before its last term. This is the exact emulation, one double-precision
 * operation per VU0 operation with the operand rules and the clamps of rwc.h; rwcVuTransform below takes the same result from the host's own instructions
 * whenever that is provably identical. */
static __attribute__((noinline)) void rwcVuTransformSlow(RwV3d *out, RwV3d *acc, RwReal x, RwReal y, RwReal z, const RwMatrix *m, int point)
{
    RwV3d s;

    s.x = rwcVuMadd(rwcVuMul(m->right.x, x), m->up.x, y);
    s.y = rwcVuMadd(rwcVuMul(m->right.y, x), m->up.y, y);
    s.z = rwcVuMadd(rwcVuMul(m->right.z, x), m->up.z, y);
    if (point) {
        s.x = rwcVuMadd(s.x, m->at.x, z);
        s.y = rwcVuMadd(s.y, m->at.y, z);
        s.z = rwcVuMadd(s.z, m->at.z, z);
        out->x = rwcVuMadd(s.x, m->pos.x, 1.0f);
        out->y = rwcVuMadd(s.y, m->pos.y, 1.0f);
        out->z = rwcVuMadd(s.z, m->pos.z, 1.0f);
    } else {
        out->x = rwcVuMadd(s.x, m->at.x, z);
        out->y = rwcVuMadd(s.y, m->at.y, z);
        out->z = rwcVuMadd(s.z, m->at.z, z);
    }
    *acc = s;
}

/* The native route. With the thread in the EE float mode (round toward zero, denormals and their results flushed to zero: the host's own mode for game
 * code, include/p4pc/hostmath.h) a float multiply is the exact product truncated, and a float add is the exact sum truncated: the very values the double-precision
 * operations above reach through rwcVuMul and rwcVuMadd (a double holds a float product exactly; truncating the double sum to double and then to float is
 * truncating the exact sum to float; the flush of a result below the smallest normal float is the converting instruction's own, so the clamps of p4_vu0_fixup
 * never fire). What the host cannot do is read an operand with an all-ones exponent as the largest float: the route is taken only when no operand has one.
 * Lanes go through vector instructions on purpose: the mirror's EE float rewrite turns every scalar float add into the EE FPU's guard-bit adder, which is
 * not the VU0's, and leaves vector arithmetic alone. (tests/rwc_vu0_fast_test.c compares both routes bit for bit.) */
typedef float RwcVuV4 __attribute__((vector_size(16), aligned(4), may_alias));

/* Native floats (P4_EE_FLOAT=OFF, include/p4pc/native_float.h): the native route always. Its tests (no operand with an all-ones exponent, the thread in the
 * EE float mode) only decide where the host's instructions equal the EE's arithmetic, which these builds do not emulate. */
#ifdef P4PC_NATIVE_FLOAT
#define RWC_VU_EE_TEST(test) 1
#else
#define RWC_VU_EE_TEST(test) (test)

/* The thread's float mode is the EE's: round toward zero, flush to zero, denormals are zero. */
static inline int rwcVuNativeMode(void)
{
#if defined(__SSE2__)
    return (__builtin_ia32_stmxcsr() & 0xE040u) == 0xE040u;
#elif defined(__aarch64__)
    unsigned long fpcr;

    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    return (fpcr & ((3ul << 22) | (1ul << 24))) == ((3ul << 22) | (1ul << 24));
#else
    return 0;
#endif
}
#endif

/* Bit 31 of the result is set when v has an all-ones exponent (infinity or NaN), clear for every other float. */
static inline RwUInt32 rwcVuMaxExp(RwReal v)
{
    return (rwcBits(v) & 0x7F800000u) + 0x00800000u;
}

/* 1 when m can go through the native route: the EE mode and no entry with an all-ones exponent. */
static inline int rwcVuNativeMatrix(const RwMatrix *m)
{
#ifdef P4PC_NATIVE_FLOAT
    (void)m;
    return 1;
#else
    const RwUInt32 f = rwcVuMaxExp(m->right.x) | rwcVuMaxExp(m->right.y) | rwcVuMaxExp(m->right.z) | rwcVuMaxExp(m->up.x) | rwcVuMaxExp(m->up.y) | rwcVuMaxExp(m->up.z) |
                       rwcVuMaxExp(m->at.x) | rwcVuMaxExp(m->at.y) | rwcVuMaxExp(m->at.z) | rwcVuMaxExp(m->pos.x) | rwcVuMaxExp(m->pos.y) | rwcVuMaxExp(m->pos.z);

    return (f & 0x80000000u) == 0 && rwcVuNativeMode();
#endif
}

/* rwcVuTransformSlow's result; native is rwcVuNativeMatrix(m), checked by the caller once for many inputs. */
static inline __attribute__((always_inline)) void rwcVuTransform(RwV3d *out, RwV3d *acc, RwReal x, RwReal y, RwReal z, const RwMatrix *m, int point, int native)
{
    if (native && RWC_VU_EE_TEST(((rwcVuMaxExp(x) | rwcVuMaxExp(y) | rwcVuMaxExp(z)) & 0x80000000u) == 0)) {
        /* The matrix may sit at any 4-byte aligned address (a local of the game's code that the callers laid out as plain floats): launder the pointer so that the compiler,
         * which takes an RwMatrix to be 16-byte aligned, does not fold these loads into aligned vector memory operands. */
        const char *mp = (const char *)m;
        RwcVuV4 right, up, at, pos;

        __asm__("" : "+r"(mp));
        right = *(const RwcVuV4 *)(const void *)(mp + __builtin_offsetof(RwMatrix, right));
        up = *(const RwcVuV4 *)(const void *)(mp + __builtin_offsetof(RwMatrix, up));
        at = *(const RwcVuV4 *)(const void *)(mp + __builtin_offsetof(RwMatrix, at));
        pos = *(const RwcVuV4 *)(const void *)(mp + __builtin_offsetof(RwMatrix, pos));
        const RwcVuV4 vx = {x, x, x, x}, vy = {y, y, y, y}, vz = {z, z, z, z};
        RwcVuV4 s = right * vx + up * vy;
        RwcVuV4 r;

        if (point) {
            s = s + at * vz;
            r = s + pos;
        } else {
            r = s + at * vz;
        }
        acc->x = s[0];
        acc->y = s[1];
        acc->z = s[2];
        out->x = r[0];
        out->y = r[1];
        out->z = r[2];
        return;
    }
    rwcVuTransformSlow(out, acc, x, y, z, m, point);
}

/* ---------------------------------------------------------------- the providers without the dead stores */

/* Fused native routes. The pin's rwcVuTransform decides per input (the matrix test and one test of the input's x, y, z), loads the matrix's rows again for every input and moves each
 * result through memory. These routes test the operands once with vector instructions and keep the rows and results in registers; the arithmetic is the pin's, lane for lane in the
 * same order (right * x + up * y, then + at * z, then + pos for a point): the same values bit for bit whenever the native route is taken, and when any operand has an all-ones
 * exponent (or the thread is not in the EE float mode) every input goes through rwcVuTransformSlow, the exact emulation the native route equals wherever it applies. */
typedef RwUInt32 RwcVuU4 __attribute__((vector_size(16)));

#define RWC_VU_SPLAT(v, lane) __builtin_shufflevector((v), (v), (lane), (lane), (lane), (lane))

/* A 16-byte load from any 4-byte aligned address (the matrices are laid out by the game's code as plain floats): the pointer is laundered as in rwcVuTransform so that no aligned
 * vector load is assumed. */
static inline RwcVuV4 rwcVuLoad4(const char *p)
{
    RwcVuV4 v;

    __builtin_memcpy(&v, p, sizeof v);
    return v;
}

/* Bit 31 of the x, y and z lanes is set where the float has an all-ones exponent (rwcVuMaxExp, four at a time); the w lane (a flags or padding word) is not looked at. */
static inline RwcVuU4 rwcVuExpFlags(RwcVuV4 v)
{
    const RwcVuU4 u = (RwcVuU4)v;

    return ((u & 0x7F800000u) + 0x00800000u) & (RwcVuU4){0x80000000u, 0x80000000u, 0x80000000u, 0u};
}

static inline int rwcVuNoMaxExp(RwcVuU4 flags)
{
    return __builtin_reduce_or(flags) == 0;
}

/* x * right + y * up + z * at (+ pos): one row of a product, or one point, in the pin's operation order. */
static inline RwcVuV4 rwcVuRow(RwcVuV4 x, RwcVuV4 y, RwcVuV4 z, RwcVuV4 right, RwcVuV4 up, RwcVuV4 at)
{
    RwcVuV4 s = right * x + up * y;

    return s + at * z;
}

/* dst = a * b; the caller writes dst's flags and decides what else is left over. The words read (a's and b's rows, the padding words of vf10-vf12) and the words written (the
 * rows' xyz, the three padding words, vf10-vf12's xyz) are the pin's; dst may be a or b: every read comes before the first store to dst. */
static void rwcVu0MatrixProductLean(RwMatrix *dst, const RwMatrix *a, const RwMatrix *b)
{
    const char *ap = (const char *)a, *bp = (const char *)b;
    const RwUInt32 pad1 = p4pc_vu0.vf[10].u[3], pad2 = p4pc_vu0.vf[11].u[3], pad3 = p4pc_vu0.vf[12].u[3];
    RwcVuV4 R, U, A, P, a0, a1, a2, a3, r0, r1, r2, r3;

    __asm__("" : "+r"(ap), "+r"(bp));
    R = rwcVuLoad4(bp + __builtin_offsetof(RwMatrix, right));
    U = rwcVuLoad4(bp + __builtin_offsetof(RwMatrix, up));
    A = rwcVuLoad4(bp + __builtin_offsetof(RwMatrix, at));
    P = rwcVuLoad4(bp + __builtin_offsetof(RwMatrix, pos));
    a0 = rwcVuLoad4(ap + __builtin_offsetof(RwMatrix, right));
    a1 = rwcVuLoad4(ap + __builtin_offsetof(RwMatrix, up));
    a2 = rwcVuLoad4(ap + __builtin_offsetof(RwMatrix, at));
    a3 = rwcVuLoad4(ap + __builtin_offsetof(RwMatrix, pos));
    if (RWC_VU_EE_TEST(rwcVuNoMaxExp(rwcVuExpFlags(R) | rwcVuExpFlags(U) | rwcVuExpFlags(A) | rwcVuExpFlags(P) | rwcVuExpFlags(a0) | rwcVuExpFlags(a1) | rwcVuExpFlags(a2) | rwcVuExpFlags(a3)) &&
        rwcVuNativeMode())) {
        r0 = rwcVuRow(RWC_VU_SPLAT(a0, 0), RWC_VU_SPLAT(a0, 1), RWC_VU_SPLAT(a0, 2), R, U, A);
        r1 = rwcVuRow(RWC_VU_SPLAT(a1, 0), RWC_VU_SPLAT(a1, 1), RWC_VU_SPLAT(a1, 2), R, U, A);
        r2 = rwcVuRow(RWC_VU_SPLAT(a2, 0), RWC_VU_SPLAT(a2, 1), RWC_VU_SPLAT(a2, 2), R, U, A);
        r3 = rwcVuRow(RWC_VU_SPLAT(a3, 0), RWC_VU_SPLAT(a3, 1), RWC_VU_SPLAT(a3, 2), R, U, A) + P;
    } else {
        RwV3d t[4], acc;

        rwcVuTransformSlow(&t[0], &acc, a0[0], a0[1], a0[2], b, 0);
        rwcVuTransformSlow(&t[1], &acc, a1[0], a1[1], a1[2], b, 0);
        rwcVuTransformSlow(&t[2], &acc, a2[0], a2[1], a2[2], b, 0);
        rwcVuTransformSlow(&t[3], &acc, a3[0], a3[1], a3[2], b, 1);
        r0 = (RwcVuV4){t[0].x, t[0].y, t[0].z, 0.0f};
        r1 = (RwcVuV4){t[1].x, t[1].y, t[1].z, 0.0f};
        r2 = (RwcVuV4){t[2].x, t[2].y, t[2].z, 0.0f};
        r3 = (RwcVuV4){t[3].x, t[3].y, t[3].z, 0.0f};
    }
    __builtin_memcpy(&p4pc_vu0.vf[10], &r1, 12);
    __builtin_memcpy(&p4pc_vu0.vf[11], &r2, 12);
    __builtin_memcpy(&p4pc_vu0.vf[12], &r3, 12);
    __builtin_memcpy(&dst->right, &r0, 12);
    __builtin_memcpy(&dst->up, &r1, 12);
    dst->pad1 = pad1;
    __builtin_memcpy(&dst->at, &r2, 12);
    dst->pad2 = pad2;
    __builtin_memcpy(&dst->pos, &r3, 12);
    dst->pad3 = pad3;
}

/* One input through m, for the single forms: the result and nothing else (retail leaves vf4/vf5 and the accumulator behind; no code reads them). */
static void rwcVuTransformOneLean(RwV3d *out, const RwV3d *in, const RwMatrix *m, int point)
{
    const char *mp = (const char *)m;
    const RwReal x = in->x, y = in->y, z = in->z;
    RwcVuV4 R, U, A, P, r;

    __asm__("" : "+r"(mp));
    R = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, right));
    U = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, up));
    A = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, at));
    P = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, pos));
    if (RWC_VU_EE_TEST(rwcVuNoMaxExp(rwcVuExpFlags(R) | rwcVuExpFlags(U) | rwcVuExpFlags(A) | rwcVuExpFlags(P)) && ((rwcVuMaxExp(x) | rwcVuMaxExp(y) | rwcVuMaxExp(z)) & 0x80000000u) == 0 &&
        rwcVuNativeMode())) {
        const RwcVuV4 vx = {x, x, x, x}, vy = {y, y, y, y}, vz = {z, z, z, z};

        r = rwcVuRow(vx, vy, vz, R, U, A);
        if (point)
            r = r + P;
        __builtin_memcpy(out, &r, 12);
    } else {
        RwV3d t, acc;

        rwcVuTransformSlow(&t, &acc, x, y, z, m, point);
        *out = t;
    }
}

/* The array forms: retail loads the next vector before it stores the current result (so it reads in[count], and in[0] even for an empty array, and out[i] may overlap in[i + 1]);
 * the matrix is loaded once, before the first result is stored. */
static void rwcVuTransformManyLean(RwV3d *out, const RwV3d *in, RwInt32 count, const RwMatrix *m, int point)
{
    const char *mp = (const char *)m;
    RwInt32 i;
    RwV3d cur;
    RwcVuV4 R, U, A, P;
    int native;

    __asm__("" : "+r"(mp));
    R = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, right));
    U = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, up));
    A = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, at));
    P = rwcVuLoad4(mp + __builtin_offsetof(RwMatrix, pos));
    native = RWC_VU_EE_TEST(rwcVuNoMaxExp(rwcVuExpFlags(R) | rwcVuExpFlags(U) | rwcVuExpFlags(A) | rwcVuExpFlags(P)) && rwcVuNativeMode());
    cur = in[0];
    for (i = 0; i < count; i++) {
        RwV3d next = (i + 1 < count) ? in[i + 1] : cur;   /* the last iteration has no next vector to keep alive: no read of in[count] */

        if (native && RWC_VU_EE_TEST(((rwcVuMaxExp(cur.x) | rwcVuMaxExp(cur.y) | rwcVuMaxExp(cur.z)) & 0x80000000u) == 0)) {
            const RwcVuV4 vx = {cur.x, cur.x, cur.x, cur.x}, vy = {cur.y, cur.y, cur.y, cur.y}, vz = {cur.z, cur.z, cur.z, cur.z};
            RwcVuV4 r = rwcVuRow(vx, vy, vz, R, U, A);

            if (point)
                r = r + P;
            __builtin_memcpy(&out[i], &r, 12);
        } else {
            RwV3d t, acc;

            rwcVuTransformSlow(&t, &acc, cur.x, cur.y, cur.z, m, point);
            out[i] = t;
        }
        cur = next;
    }
}

/* ---------------------------------------------------------------- the pin's providers (the register effects of the audit and the check build) */

#if defined(P4PC_VU0_FULL_EFFECTS) || defined(P4PC_VU0_CHECK)
static void rwcVu0MatrixProductFull(RwMatrix *dst, const RwMatrix *a, const RwMatrix *b)
{
    RwMatrix ra = *a, rb = *b;
    RwV3d r[4], acc;
    const int native = rwcVuNativeMatrix(b); /* b's words are rb's: dst is written only below */
    int i;

    rwcVuLoadRow(1, &ra.right); rwcVuLoadRow(2, &ra.up); rwcVuLoadRow(3, &ra.at); rwcVuLoadRow(4, &ra.pos);
    rwcVuLoadRow(5, &rb.right); rwcVuLoadRow(6, &rb.up); rwcVuLoadRow(7, &rb.at); rwcVuLoadRow(8, &rb.pos);
    rwcVuTransform(&r[0], &acc, ra.right.x, ra.right.y, ra.right.z, &rb, 0, native);
    rwcVuTransform(&r[1], &acc, ra.up.x, ra.up.y, ra.up.z, &rb, 0, native);
    rwcVuTransform(&r[2], &acc, ra.at.x, ra.at.y, ra.at.z, &rb, 0, native);
    rwcVuTransform(&r[3], &acc, ra.pos.x, ra.pos.y, ra.pos.z, &rb, 1, native);
    for (i = 0; i < 4; i++)
        rwcVuSetXyz(&p4pc_vu0.vf[9 + i], r[i].x, r[i].y, r[i].z);
    rwcVuSetXyz(&p4pc_vu0.acc, acc.x, acc.y, acc.z);
    dst->right = r[0];
    dst->up = r[1];
    dst->pad1 = p4pc_vu0.vf[10].u[3];
    dst->at = r[2];
    dst->pad2 = p4pc_vu0.vf[11].u[3];
    dst->pos = r[3];
    dst->pad3 = p4pc_vu0.vf[12].u[3];
}

static void rwcVuTransformOneFull(RwV3d *out, const RwV3d *in, const RwMatrix *m, int point)
{
    int reg = point ? 5 : 4;
    RwV3d r, acc;

    rwcVuLoadRow(1, &m->right); rwcVuLoadRow(2, &m->up); rwcVuLoadRow(3, &m->at);
    if (point)
        rwcVuLoadRow(4, &m->pos);
    rwcVuLoadVector(reg, in);
    rwcVuTransform(&r, &acc, p4pc_vu0.vf[reg].f[0], p4pc_vu0.vf[reg].f[1], p4pc_vu0.vf[reg].f[2], m, point, rwcVuNativeMatrix(m));
    rwcVuSetXyz(&p4pc_vu0.vf[reg], r.x, r.y, r.z);
    rwcVuSetXyz(&p4pc_vu0.acc, acc.x, acc.y, acc.z);
    *out = r;
}

static void rwcVuTransformManyFull(RwV3d *out, const RwV3d *in, RwInt32 count, const RwMatrix *m, int point)
{
    RwInt32 i;
    RwV3d r, acc;
    const int native = rwcVuNativeMatrix(m);

    rwcVuLoadRow(1, &m->right); rwcVuLoadRow(2, &m->up); rwcVuLoadRow(3, &m->at);
    if (point)
        rwcVuLoadRow(4, &m->pos);
    rwcVuLoadVector(5, &in[0]);
    for (i = 0; i < count; i++) {
        RwReal x = p4pc_vu0.vf[5].f[0], y = p4pc_vu0.vf[5].f[1], z = p4pc_vu0.vf[5].f[2];

        rwcVuLoadVector(5, &in[i + 1]);
        rwcVuTransform(&r, &acc, x, y, z, m, point, native);
        rwcVuSetXyz(&p4pc_vu0.vf[6], r.x, r.y, r.z);
        rwcVuSetXyz(&p4pc_vu0.acc, acc.x, acc.y, acc.z);
        out[i] = r;
    }
}

/* The registers the pin's providers leave that the lean ones do not (everything else must be the same bytes in both builds' register files). */
#define RWC_VU_ALL 15u
#define RWC_VU_XYZ 14u
static unsigned rwcVuDroppedLanes(int reg, int what)
{
    /* what: 0 = matrix product, 1 = matrix multiply slot (adds vf13 and vf9's w), 2 = transform of a point (vf1-vf5, acc), 3 = a vector (vf1-vf4, acc), 4/5 = the arrays (vf1-vf6, acc) */
    switch (what) {
    case 0:
    case 1:
        if (reg >= 1 && reg <= 9)
            return RWC_VU_ALL;
        if (reg == 13)
            return what == 1 ? RWC_VU_ALL : 0;
        if (reg == 32)
            return RWC_VU_XYZ;
        return 0;
    case 2:
        return (reg >= 1 && reg <= 5) ? RWC_VU_ALL : reg == 32 ? RWC_VU_XYZ : 0;
    case 3:
        return (reg >= 1 && reg <= 4) ? RWC_VU_ALL : reg == 32 ? RWC_VU_XYZ : 0;
    default:
        return (reg >= 1 && reg <= 6) ? RWC_VU_ALL : reg == 32 ? RWC_VU_XYZ : 0;
    }
}
#endif

#ifdef P4PC_VU0_COUNT
/* The pin's stores, as taint marks: every lane the provider wrote is now its leftover. */
static void rwcVuMarkMatrixProduct(void)
{
    int i;

    for (i = 1; i <= 8; i++)
        p4pc_vu0_cnt_wrote(1, i, RWC_VU_ALL);
    for (i = 9; i <= 12; i++)
        p4pc_vu0_cnt_wrote(1, i, RWC_VU_XYZ);
    p4pc_vu0_cnt_wrote(1, 32, RWC_VU_XYZ);
    p4pc_vu0_cnt_call(1);
}

static void rwcVuMarkTransform(int id, int rows, int reg, int arrays)
{
    int i;

    for (i = 1; i <= rows; i++)
        p4pc_vu0_cnt_wrote(id, i, RWC_VU_ALL);
    p4pc_vu0_cnt_wrote(id, reg, RWC_VU_ALL); /* the loaded vector (w = 0) and then its result's xyz: all four lanes are the leftover */
    if (arrays)
        p4pc_vu0_cnt_wrote(id, 6, RWC_VU_XYZ);
    p4pc_vu0_cnt_wrote(id, 32, RWC_VU_XYZ);
    p4pc_vu0_cnt_call(id);
}
#endif

#ifdef P4PC_VU0_CHECK
/* Runs the pin's code beside the lean one: the memory it writes and every register lane that is kept must be the same. The lean run's registers are the ones the game goes on with. */
static int rwcVuStateDiff(const P4Vu0State *x, const P4Vu0State *y, int what)
{
    int reg, lane, bad = 0;

    for (reg = 0; reg < 33; reg++) {
        const P4Vu0Reg *rx = reg == 32 ? &x->acc : &x->vf[reg];
        const P4Vu0Reg *ry = reg == 32 ? &y->acc : &y->vf[reg];
        unsigned dropped = rwcVuDroppedLanes(reg, what);

        for (lane = 0; lane < 4; lane++)
            if (!((dropped >> (3 - lane)) & 1u) && rx->u[lane] != ry->u[lane])
                bad++;
    }
    return bad;
}

static int rwcVuBytesDiff(const void *x, const void *y, int n)
{
    const unsigned char *a = (const unsigned char *)x, *b = (const unsigned char *)y;
    int i, bad = 0;

    for (i = 0; i < n; i++)
        bad += a[i] != b[i];
    return bad;
}
#endif

/* ---------------------------------------------------------------- the entry points */

/* dst = a * b with its register effects; the caller writes dst's flags and decides vf13/vf9.w. */
void rwcVu0MatrixProduct(RwMatrix *dst, const RwMatrix *a, const RwMatrix *b)
{
#if defined(P4PC_VU0_CHECK)
    RwMatrix ain = *a, bin = *b, ref = *dst;
    P4Vu0State pre = p4pc_vu0, post, refpost;
    int bad;

    rwcVu0MatrixProductLean(dst, a, b);
    post = p4pc_vu0;
    p4pc_vu0 = pre;
    rwcVu0MatrixProductFull(&ref, &ain, &bin);
    refpost = p4pc_vu0;
    p4pc_vu0 = post;
    bad = rwcVuBytesDiff(dst, &ref, (int)sizeof(RwMatrix)) + rwcVuStateDiff(&post, &refpost, 0);
    p4pc_vu0_check_note("matrix product", bad, dst, &ref);
#elif defined(P4PC_VU0_FULL_EFFECTS)
    rwcVu0MatrixProductFull(dst, a, b);
#ifdef P4PC_VU0_COUNT
    rwcVuMarkMatrixProduct();
#endif
#else
    rwcVu0MatrixProductLean(dst, a, b);
#endif
}

/* dst = a * b: each row of a transformed by b, the position row as a point. */
// FUN_00402390
void rwcVu0MatrixMultiply(RwMatrix *dst, const RwMatrix *a, const RwMatrix *b)
{
#if defined(P4PC_VU0_CHECK)
    RwMatrix ain = *a, bin = *b, ref = *dst;
    P4Vu0State pre = p4pc_vu0, post, refpost;
    int bad;

    rwcVu0MatrixProductLean(dst, a, b);
    post = p4pc_vu0;
    p4pc_vu0 = pre;
    rwcVuLoadRow(13, &ref.right);
    rwcVu0MatrixProductFull(&ref, &ain, &bin);
    p4pc_vu0.vf[9].u[3] = p4pc_vu0.vf[13].u[3];
    refpost = p4pc_vu0;
    p4pc_vu0 = post;
    bad = rwcVuBytesDiff(dst, &ref, (int)sizeof(RwMatrix)) + rwcVuStateDiff(&post, &refpost, 1);
    p4pc_vu0_check_note("matrix multiply slot", bad, dst, &ref);
#elif defined(P4PC_VU0_FULL_EFFECTS)
    rwcVuLoadRow(13, &dst->right);
    rwcVu0MatrixProductFull(dst, a, b);
    p4pc_vu0.vf[9].u[3] = p4pc_vu0.vf[13].u[3];
#ifdef P4PC_VU0_COUNT
    rwcVuMarkMatrixProduct();
    p4pc_vu0_cnt_wrote(6, 13, RWC_VU_ALL);
    p4pc_vu0_cnt_wrote(6, 9, 1u);
    p4pc_vu0_cnt_call(6);
#endif
#else
    rwcVu0MatrixProductLean(dst, a, b);
#endif
}

static void rwcVuTransformOne(RwV3d *out, const RwV3d *in, const RwMatrix *m, int point)
{
#if defined(P4PC_VU0_CHECK)
    RwV3d iin = *in, ref;
    RwMatrix min = *m;
    P4Vu0State pre = p4pc_vu0, post, refpost;
    int bad;

    rwcVuTransformOneLean(out, in, m, point);
    post = p4pc_vu0;
    p4pc_vu0 = pre;
    rwcVuTransformOneFull(&ref, &iin, &min, point);
    refpost = p4pc_vu0;
    p4pc_vu0 = post;
    bad = rwcVuBytesDiff(out, &ref, (int)sizeof(RwV3d)) + rwcVuStateDiff(&post, &refpost, point ? 2 : 3);
    p4pc_vu0_check_note(point ? "transform point" : "transform vector", bad, out, &ref);
#elif defined(P4PC_VU0_FULL_EFFECTS)
    rwcVuTransformOneFull(out, in, m, point);
#ifdef P4PC_VU0_COUNT
    rwcVuMarkTransform(point ? 2 : 3, point ? 4 : 3, point ? 5 : 4, 0);
#endif
#else
    rwcVuTransformOneLean(out, in, m, point);
#endif
}

static void rwcVuTransformMany(RwV3d *out, const RwV3d *in, RwInt32 count, const RwMatrix *m, int point)
{
#if defined(P4PC_VU0_CHECK)
    RwV3d ref[256];
    RwV3d inc[257];
    RwMatrix min = *m;
    P4Vu0State pre = p4pc_vu0, post, refpost;
    int bad, n = count > 256 ? 256 : count < 0 ? 0 : count;
    int i;

    if (count > 256 || (out < in + count + 1 && in < out + count)) { /* too long to shadow, or the buffers overlap: the lean routine alone */
        rwcVuTransformManyLean(out, in, count, m, point);
        return;
    }
    for (i = 0; i <= n; i++)
        inc[i] = in[i];
    rwcVuTransformManyLean(out, in, count, m, point);
    post = p4pc_vu0;
    p4pc_vu0 = pre;
    rwcVuTransformManyFull(ref, inc, count, &min, point);
    refpost = p4pc_vu0;
    p4pc_vu0 = post;
    bad = rwcVuBytesDiff(out, ref, (int)sizeof(RwV3d) * n) + rwcVuStateDiff(&post, &refpost, point ? 4 : 5);
    p4pc_vu0_check_note(point ? "transform points" : "transform vectors", bad, out, ref);
#elif defined(P4PC_VU0_FULL_EFFECTS)
    rwcVuTransformManyFull(out, in, count, m, point);
#ifdef P4PC_VU0_COUNT
    rwcVuMarkTransform(point ? 4 : 5, point ? 4 : 3, 5, 1);
#endif
#else
    rwcVuTransformManyLean(out, in, count, m, point);
#endif
}

// FUN_00402410
RwV3d *rwcVu0TransformPoint(RwV3d *out, const RwV3d *in, const RwMatrix *m)
{
    rwcVuTransformOne(out, in, m, 1);
    return out;
}

// FUN_00402470
RwV3d *rwcVu0TransformPoints(RwV3d *out, const RwV3d *in, RwInt32 count, const RwMatrix *m)
{
    rwcVuTransformMany(out, in, count, m, 1);
    return out;
}

// FUN_00402510
RwV3d *rwcVu0TransformVector(RwV3d *out, const RwV3d *in, const RwMatrix *m)
{
    rwcVuTransformOne(out, in, m, 0);
    return out;
}

// FUN_00402570
RwV3d *rwcVu0TransformVectors(RwV3d *out, const RwV3d *in, RwInt32 count, const RwMatrix *m)
{
    rwcVuTransformMany(out, in, count, m, 0);
    return out;
}
