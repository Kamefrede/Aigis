/* The inline division of a P4_EE_FLOAT=OFF build (tools/ee_float_cc.py, mode `divnear`) against the EE's (p4pc_ee_div_bits, include/p4pc/eefloat.h), bit for bit,
 * on a thread that rounds toward zero (the game's) and on one that rounds to nearest (there but for quotients out of range, which such a thread makes Inf). tools/p3/tests/ee_div_inline.sh builds and runs it.
 *
 * One million random pairs in each mode, a third of them with a quotient that should be whole or is next to one, and the edges: zero, denormals, the ends of the range. No operand has the exponent
 * 255: no operation of a game thread makes one. The case a player met: the field gun swing of The Answer is 44 frames (1.4666667 s at 1/30 s), and 43.999996
 * left the hero in the swing for ever. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "p4pc/eefloat.h"
#include "p4pc/hostmath.h"

float div_unit(float a, float b);
float div_unit_by_30(float a);
float div_unit_by_16(float a);
unsigned frames_unit(float time, float frame_duration);

static uint64_t rng = 0xD1B54A32D192ED03ull;
static unsigned long fails;
static int clamps = 1;   /* does this thread's narrowing stop at FLT_MAX, as the EE's? */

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

static void check(const char *what, uint32_t a, uint32_t b, float got)
{
    const uint32_t want = p4pc_ee_div_bits(a, b);

    if (!clamps && (want & 0x7FFFFFFFu) == 0x7F7FFFFFu) {
        return;
    }
    if (bits(got) != want && fails++ < 12) {
        fprintf(stderr, "ee_div_inline_test: %s(%08x, %08x) = %08x, expected %08x\n", what, (unsigned)a, (unsigned)b, (unsigned)bits(got), (unsigned)want);
    }
}

static uint32_t operand(int any_exponent)
{
    const uint32_t r = next32();

    return (r & 0x807FFFFFu) | ((any_exponent ? next32() % 255u : 100u + next32() % 56u) << 23);
}

static void check_pairs(void)
{
    static const uint32_t edge[] = {0x00000000u, 0x80000000u, 0x00000001u, 0x007FFFFFu, 0x00800000u, 0x80800000u, 0x3F800000u, 0xBF800000u,
                                    0x3F7FFFFFu, 0x40000000u, 0x01000000u, 0x7F000000u, 0x7F7FFFFFu, 0xFF7FFFFFu};
    const unsigned edges = sizeof edge / sizeof edge[0];

    for (unsigned i = 0; i < edges * edges; i++) {
        check("div", edge[i / edges], edge[i % edges], div_unit(flt(edge[i / edges]), flt(edge[i % edges])));
    }
    for (unsigned long i = 0; i < 1000000ul; i++) {
        const uint32_t b = operand(i % 3 == 0);
        uint32_t a = operand(i % 3 == 0);

        if (i % 3 == 2) {
            a = bits(flt(b) * (float)(1u + next32() % 4096u)) + next32() % 3u - 1u;
        }
        check("div", a, b, div_unit(flt(a), flt(b)));
        check("div by 30", a, bits(30.0f), div_unit_by_30(flt(a)));
        check("div by 16", a, bits(16.0f), div_unit_by_16(flt(a)));
    }
}

int main(void)
{
    volatile float swing = 1.4666667f;
    volatile float frame_duration = 1.0f / 30.0f;

#if defined(__SSE__)
    _mm_setcsr(_mm_getcsr() | 0x8040u);     /* flush to zero, denormals are zero, still to nearest */
    clamps = 0;
    check_pairs();
    clamps = 1;
#endif
    if (!p4pc_fpu_ee_mode()) {
        fprintf(stderr, "ee_div_inline_test: no EE float mode on this target\n");
        return 1;
    }
    check_pairs();
    if (frames_unit(swing, frame_duration) != 44u) {
        fprintf(stderr, "ee_div_inline_test: the gun swing of The Answer has %u frames, expected 44\n", frames_unit(swing, frame_duration));
        fails++;
    }
    printf("ee_div_inline_test: %s (%lu differences)\n", fails == 0 ? "ok" : "FAIL", fails);
    return fails != 0;
}
