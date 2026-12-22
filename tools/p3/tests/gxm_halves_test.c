/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_halves_test.c -lm -o gxm_halves_test && ./gxm_halves_test
 * The bytes gxm.c's fragment programs store when they run in half floats, against the same arithmetic in floats, over every texel and colour
 * byte. A half has 11 significant bits; each result rounds to nearest, ties to even, once per operation. gxm_halves_broken.sh breaks it. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static double half(double x)
{
    if (x == 0.0) return 0.0;
    int exponent;
    frexp(x, &exponent);
    const double ulp = ldexp(1.0, (exponent < -13 ? -13 : exponent) - 11);
    return nearbyint(x / ulp) * ulp;
}

static double clamp(double x) { return x < 0.0 ? 0.0 : x > 1.0 ? 1.0 : x; }
static int stored(double x) { return (int)floor(clamp(x) * 255.0 + 0.5); }

/* The colours a vertex holds: a byte of 255, or the GS's byte of 128, which goes up to 1.99. */
static double colour(int byte, int gs) { return byte / (gs ? 128.0 : 255.0); }

static double lerp(double from, double to, double by, double (*rounds)(double)) { return rounds(from + rounds(by * rounds(to - from))); }
static double exact(double x) { return x; }

/* The most the fog's stored byte moves by, over every colour, fog colour and factor of a fogged program, its factor in halves too; and how far
 * its value does before the store, in levels. */
static double sFogFar;
static int fog_most(long *moved, long *of)
{
    int most = 0;
    for (int c = 0; c < 512; c++)
        for (int f = 0; f < 256; f += 5)
            for (int k = 0; k <= 1021; k++) {
                const double lit = c / 256.0, fog = f / 255.0, factor = k / 1021.0; /* no factor but 0 and 1 is a half's value */
                const double inHalves = lerp(half(fog), half(lit), half(factor), half), inFloats = lerp(fog, lit, factor, exact);
                const double far = fabs(inHalves - inFloats) * 255.0;
                if (far > sFogFar) sFogFar = far;
                const int off = abs(stored(inHalves) - stored(inFloats));
                if (off > most) most = off;
                *moved += off != 0, ++*of;
                if (k == 0) assert(stored(inHalves) == f);                      /* all fog: the fog colour's byte */
                if (k == 1021) assert(off == 0);                                /* none: the colour's */
            }
    return most;
}

static int sMoved[2], sMost;
static void compare(int kind, int halves, int floats)
{
    const int off = abs(halves - floats);
    sMoved[kind] += off != 0;
    if (off > sMost) sMost = off;
}

int main(void)
{
    assert(half(1.0) == 1.0 && half(1.0 + 1.0 / 2048.0) == 1.0 && half(1.0 + 3.0 / 2048.0) == 1.0 + 4.0 / 2048.0); /* ties go to even */
    assert(half(65504.0) == 65504.0 && half(ldexp(1.0, -24)) == ldexp(1.0, -24) && half(ldexp(1.0, -26)) == 0.0);

    for (int gs = 0; gs < 2; gs++)
        for (int t = 0; t < 256; t++)
            for (int c = 0; c < 256; c++) {
                /* textured: tex2D * col */
                const double texel = t / 255.0, vertex = colour(c, gs), product = half(half(texel) * half(vertex));
                compare(0, stored(product), stored(texel * vertex));
                if (t == 255) assert(stored(product) == stored(vertex));       /* a white texel leaves the colour's byte */
                if (vertex == 1.0) assert(stored(product) == t);               /* and a white colour the texel's */
                if (t == 0 || c == 0) assert(stored(product) == 0);
                if (!gs) assert((stored(product) == 255) == (stored(texel * vertex) == 255)); /* DATE's bit 7, a stored 255: alphas are over 255 */

                /* twice: saturate(tex2D * col), its colour then times 2 * its alpha, blended ONE. Its alpha here is high where the texel is low. */
                const double alpha = (255 - t) / 255.0;
                const double doubled = half(clamp(product) * half(2.0 * half(alpha)));
                compare(1, stored(doubled), stored(clamp(texel * vertex) * 2.0 * alpha));
                if (texel * vertex >= 1.0) assert(clamp(product) == 1.0); /* what the clamp cut in floats it cuts in halves */
            }
    assert(sMost == 1);

    /* The factor alone: 11 bits of 0..1, under a sixteenth of a level over a step of 1 in colour. */
    double factorFar = 0.0;
    for (int k = 0; k <= 100000; k++) factorFar = fmax(factorFar, fabs(half(k / 100000.0) - k / 100000.0) * 255.0);
    assert(factorFar < 0.0625);
    long fogged = 0, fogs = 0;
    assert(fog_most(&fogged, &fogs) == 1);
    assert(sFogFar < 0.5);
    printf("gxm_halves_test: of 131072 products each, %d textured and %d doubled bytes move, all by one level\n", sMoved[0], sMoved[1]);
    printf("gxm_halves_test: of %ld fogged bytes %ld move, all by one level; the value by %.3f of a level at most, the factor alone %.3f\n", fogs, fogged,
           sFogFar, factorFar);
    return 0;
}
