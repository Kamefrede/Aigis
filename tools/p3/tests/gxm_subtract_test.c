/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_subtract_test.c -lm -o gxm_subtract_test && ./gxm_subtract_test
 * alphatest.h GXM_GS_SUBTRACT_ALPHA against the GS's own whole-number blend. gxm_subtract_broken.sh breaks it. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/alphatest.h"

/* What the GS takes off Cd for ALPHA 0x42: Cd - (((0 - Cs) * As >> 7) + Cd), an arithmetic shift. */
static int gs_takes(int cs, int as) { return -((-cs * as) >> 7); }

/* What the blend takes off: Cs * alpha in floats, the result rounded to nearest. */
static int blend_takes(int cd, int cs, float a)
{
    const float alpha = (float)GXM_GS_SUBTRACT_ALPHA(a);
    const float left = (float)cd / 255.0f - (float)cs / 255.0f * (alpha > 1.0f ? 1.0f : alpha);
    return cd - (int)floorf((left < 0.0f ? 0.0f : left) * 255.0f + 0.5f);
}

/* A half float: 11 significant bits, to nearest, ties to even. */
static double half(double x)
{
    if (x == 0.0) return 0.0;
    int exponent;
    frexp(x, &exponent);
    const double ulp = ldexp(1.0, (exponent < -13 ? -13 : exponent) - 11);
    return nearbyint(x / ulp) * ulp;
}

/* The alpha of the program in halves (GXM_GS_SUBTRACT_ALPHA_SCALED) from a texel's and a vertex's alpha byte. */
static double alpha_in_halves(int texel, int vertex)
{
    const double product = half(half(texel / 255.0) * half(vertex / 255.0 * 128.0));
    return half(half(floor(product) + 0.25) * 0.0078125);
}

int main(void)
{
    /* Every colour and whole alpha: nothing at As 0, and never more than the GS or less by over a level. */
    int exact = 0, all = 0;
    for (int cs = 0; cs < 256; cs++)
        for (int as = 0; as <= 128; as++) {
            const int takes = blend_takes(255, cs, (float)as / 128.0f), gs = gs_takes(cs, as);
            assert(as != 0 || takes == 0);
            assert(takes == gs || takes == gs - 1);
            exact += takes == gs;
            all++;
        }
    assert(exact * 4 > all * 3);

    /* A layer under one step takes nothing, however close, and forty of them take nothing: the float blend took a level each. */
    int cd = 150;
    for (int layer = 0; layer < 40; layer++) cd -= blend_takes(cd, 245, 0.99f / 128.0f);
    assert(cd == 150);

    /* A doubled CLUT alpha p, 2p / 255, is p; a fraction of a step over a whole alpha is that alpha. */
    for (int p = 1; p < 128; p++) {
        assert(GXM_GS_SUBTRACT_ALPHA((float)(2 * p) / 255.0f) == GXM_GS_SUBTRACT_ALPHA((float)p / 128.0f));
        assert(GXM_GS_SUBTRACT_ALPHA(((float)p + 0.9f) / 128.0f) == GXM_GS_SUBTRACT_ALPHA((float)p / 128.0f));
    }

    /* The fragment program gets the same arithmetic. */
    assert(strcmp(GXM_TEXT(GXM_GS_SUBTRACT_ALPHA(c.a)), "((floor((c.a) * 128.0f + 0.00390625f) + 0.25f) * 0.0078125f)") == 0);
    /* In halves, over every texel and vertex alpha: the same step or the one next to it, and nothing where the float form gives nothing. */
    int moved = 0, movedDoubled = 0;
    for (int texel = 0; texel < 256; texel++)
        for (int vertex = 0; vertex < 256; vertex++) {
            const float a = (float)texel / 255.0f * ((float)vertex / 255.0f);
            const int step = (int)floorf((float)GXM_GS_SUBTRACT_ALPHA(a) * 128.0f), inHalves = (int)floor(alpha_in_halves(texel, vertex) * 128.0);
            assert(abs(inHalves - step) <= 1);
            assert(step != 0 || alpha_in_halves(texel, vertex) == 0.25 * 0.0078125);
            moved += inHalves != step;
            movedDoubled += inHalves != step && (texel % 2 == 0 || texel == 255); /* a texel alpha a doubled CLUT one can have */
        }
    assert(moved == 592 && movedDoubled == 282);
    assert(strcmp(GXM_GS_SUBTRACT_ALPHA_SCALED, "(floor(c.a) + 0.25h) * 0.0078125h") == 0 && strcmp(GXM_SUBTRACT_SCALED_ALPHA, "128.0f") == 0);
    printf("gxm_subtract_test: ok, the GS's level at %d of %d; in halves %d of 65536 alphas one step off, %d of the CLUTs'\n", exact, all, moved,
           movedDoubled);
    return 0;
}
