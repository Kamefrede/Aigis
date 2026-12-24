/* The inline square root of a P4_EE_FLOAT=OFF build (tools/ee_float_cc.py, mode `sqrtnear`) against the EE's (p4pc_ee_sqrt_bits, include/p4pc/eefloat.h), bit for bit, on a thread
 * that rounds toward zero (the game's) and on one that rounds to nearest. tools/p3/tests/ee_sqrt_inline.sh builds and runs it.
 *
 * Every mantissa at an even and at an odd exponent, which is every root there is but for its power of two; one million random operands of either sign; the edges. The retail sqrtf
 * (func_0052c398, src/platform/ee_libm.c) is integer code and must give the same roots, with zero as it is and FLT_MAX for a negative number. No operand has the exponent 255: no
 * operation of a game thread makes one. */
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "p4pc/eefloat.h"
#include "p4pc/hostmath.h"

float sqrt_unit(float a);
float sqrt_unit_helper(float a);
float sqrt_unit_game(float a);
float func_0052c398(float a);

static uint64_t rng = 0xD1B54A32D192ED03ull;
static unsigned long fails;

static uint32_t next32(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}

static uint32_t bits(float f)
{
    uint32_t u;

    memcpy(&u, &f, sizeof u);
    return u;
}

static float flt(uint32_t u)
{
    float f;

    memcpy(&f, &u, sizeof f);
    return f;
}

static void expect(const char *what, uint32_t a, float got, uint32_t want)
{
    if (bits(got) != want && fails++ < 12) {
        fprintf(stderr, "ee_sqrt_inline_test: %s(%08x) = %08x, expected %08x\n", what, (unsigned)a, (unsigned)bits(got), (unsigned)want);
    }
}

static void check(uint32_t a)
{
    const uint32_t want = p4pc_ee_sqrt_bits(a);
    const int zero = (a & 0x7F800000u) == 0u;
    const int negative = !zero && (a & 0x80000000u) != 0u;

    expect("sqrt", a, sqrt_unit(flt(a)), want);
    expect("p4pc_ee_sqrt", a, sqrt_unit_helper(flt(a)), want);
    expect("sqrtf of a game unit", a, sqrt_unit_game(flt(a)), want);
    if (!zero || (a & 0x7FFFFFu) == 0u) {
        expect("func_0052c398", a, func_0052c398(flt(a)), zero ? a : negative ? bits(FLT_MAX) : want);
    }
}

static void check_all(void)
{
    static const uint32_t edge[] = {0x00000000u, 0x80000000u, 0x00000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80800000u, 0x3F800000u, 0xBF800000u, 0x3F7FFFFFu,
                                    0x3F800001u, 0x40000000u, 0x7F000000u, 0x7F7FFFFFu, 0xFF7FFFFFu};

    for (unsigned i = 0; i < sizeof edge / sizeof edge[0]; i++) {
        check(edge[i]);
    }
    for (uint32_t a = 0x3F800000u; a < 0x40800000u; a++) {
        check(a);
    }
    for (unsigned long i = 0; i < 1000000ul; i++) {
        check((next32() & 0x807FFFFFu) | ((next32() % 255u) << 23));
    }
}

int main(void)
{
#if defined(__SSE__)
    _mm_setcsr(_mm_getcsr() | 0x8040u);     /* flush to zero, denormals are zero, still to nearest */
    check_all();
#endif
    if (!p4pc_fpu_ee_mode()) {
        fprintf(stderr, "ee_sqrt_inline_test: no EE float mode on this target\n");
        return 1;
    }
    check_all();
    printf("ee_sqrt_inline_test: %s (%lu differences)\n", fails == 0 ? "ok" : "FAIL", fails);
    return fails != 0;
}
