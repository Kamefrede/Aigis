/* The Vita's inline VU0 helpers (include/p4pc/vu0_neon.h) against the out-of-line ones of src/vu0.c, bit for bit, on random and edge
 * values, every mask, broadcast and kind of destination. The host stands in for NEON: denormals flushed, rounding to nearest, and the
 * three NEON builtins written in C.
 *
 * Build and run (from the repository root):
 *   clang -O1 -ffp-contract=off -fno-strict-aliasing -DP4PC_NATIVE_FLOAT -Iinclude tools/p3/tests/vu0_neon_test.c src/vu0.c -o vu0_neon_test -lm \
 *     && ./vu0_neon_test
 * Exit 0 = the same bits, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xmmintrin.h>

#include "p4pc/vu0.h"

typedef float host_f __attribute__((vector_size(16)));
typedef int32_t host_i __attribute__((vector_size(16)));

static host_f host_min(host_f a, host_f b)
{
    return (host_f)_mm_min_ps((__m128)a, (__m128)b);
}

static host_f host_max(host_f a, host_f b)
{
    return (host_f)_mm_max_ps((__m128)a, (__m128)b);
}

static host_i host_cvt(host_f x)
{
    host_i r;
    int l;
    for (l = 0; l < 4; l++)
        r[l] = x[l] != x[l] ? 0 : x[l] >= 2147483648.0f ? INT32_MAX : x[l] <= -2147483648.0f ? INT32_MIN : (int32_t)x[l];
    return r;
}

#define __builtin_neon_vminq_v(a, b, type) host_min((host_f)(a), (host_f)(b))
#define __builtin_neon_vmaxq_v(a, b, type) host_max((host_f)(a), (host_f)(b))
#define __builtin_neon_vcvtq_s32_v(a, type) host_cvt((host_f)(a))
#include "p4pc/vu0_neon.h"

static uint32_t seed = 1;

static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static uint32_t value(void)
{
    static const uint32_t edges[] = {0, 0x80000000, 1, 0x80000001, 0x007FFFFF, 0x807FFFFF, 0x00800000, 0x80800000, 0x3F800000, 0xBF800000,
                                     0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00000, 0xFFC00001, 0x4F000000, 0xCF000000};
    const uint32_t r = rnd();
    if (r % 4 == 0)
        return edges[rnd() % (sizeof edges / sizeof edges[0])];
    return r % 4 == 1 ? rnd() : (rnd() & 0x807FFFFFu) | (100u + rnd() % 56u) << 23;
}

static P4Vu0State before, expected;
static int failures;

static void begin(void)
{
    p4pc_vu0 = before;
}

static void end_expected(void)
{
    expected = p4pc_vu0;
    p4pc_vu0 = before;
}

static void check(const char *op, int dst, unsigned mask, int bc)
{
    if (memcmp(&expected, &p4pc_vu0, sizeof expected) != 0 && failures++ < 10)
        printf("%s: dst %d mask %u bc %d differs\n", op, dst, mask, bc);
}

#define SAME(op, ...) (begin(), p4_vu0_##op##_s(__VA_ARGS__), end_expected(), p4_vu0_##op##_n(__VA_ARGS__), check(#op, dst, mask, bc))

int main(void)
{
    int trial;
    _mm_setcsr(_mm_getcsr() | 0x8040); /* flush to zero, denormals are zero */
    p4pc_vu0_simd_init(1);
    for (trial = 0; trial < 400000; trial++) {
        const unsigned mask = 1 + rnd() % 15;
        const int bc = (int)(rnd() % 5) - 1, s = (int)(rnd() % 32), t = (int)(rnd() % 32), dst = (int)(rnd() % 33);
        int r, l;
        before = p4pc_vu0;
        for (r = 1; r < 33; r++)
            for (l = 0; l < 4; l++)
                (r == P4_VU_ACC ? &before.acc : &before.vf[r])->u[l] = value();
        do {
            const uint32_t q = value();
            memcpy(&before.q, &q, sizeof q);
        } while (before.q != before.q);
        SAME(mul, dst, mask, s, t, bc);
        SAME(add, dst, mask, s, t, bc);
        SAME(sub, dst, mask, s, t, bc);
        SAME(madd, dst, mask, s, t, bc);
        SAME(msub, dst, mask, s, t, bc);
        SAME(mulq, dst, mask, s);
        SAME(move, dst, mask, s);
        SAME(itof, dst, mask, s);
        SAME(ftoi, dst, mask, s);
        SAME(opmula, s, t);
        SAME(opmsub, dst, s, t);
    }
    printf("vu0_neon_test: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
