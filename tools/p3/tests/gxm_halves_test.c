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
    printf("gxm_halves_test: of 131072 products each, %d textured and %d doubled bytes move, all by one level\n", sMoved[0], sMoved[1]);
    return 0;
}
