/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_subtract_test.c -lm -o gxm_subtract_test && ./gxm_subtract_test
 * alphatest.h GXM_GS_SUBTRACT_ALPHA against the GS's own whole-number blend. gxm_subtract_broken.sh breaks it. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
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
    printf("gxm_subtract_test: ok, the GS's level at %d of %d\n", exact, all);
    return 0;
}
