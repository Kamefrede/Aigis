/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_pace_test.c -lm -o gxm_pace_test && ./gxm_pace_test
 * Frames whose work ends about a refresh's edge, on a game clock beside the screen's (pace.h). */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../../../src/render/gxm/pace.h"

static uint32_t sSeed = 5;
static double jitter(double most) { return sSeed = sSeed * 1664525u + 1013904223u, ((double)(sSeed >> 8) / 16777216.0 * 2.0 - 1.0) * most; }

/* Frames of `each` steps on a clock `rate` times the screen's, their work `work` refreshes long, give or take `noise`; returns those shown other than
 * `each` refreshes after the one before, by gxm_pace_show or at the first refresh they can be, and in *wait the mean refreshes from step to screen. */
static int uneven(int frames, int each, double rate, double work, double noise, int paced, double *wait)
{
    GxmPace pace = {0};
    int last = 0, count = 0;
    double sum = 0.0;
    for (int n = 0; n < frames; n++) {
        const double begins = 0.37 + (double)(n * each) / rate, ends = begins + work + jitter(noise);
        int ready = (int)floor(ends) + 1;
        if (n > 0 && ready <= last) ready = last + 1;
        const int shown = paced ? gxm_pace_show(&pace, (uint32_t)(n * each), ready) : ready;
        assert(shown >= ready && shown - ready <= GXM_PACE_REACH);
        if (n > 0 && shown - last != each) count++;
        last = shown;
        sum += shown - begins;
    }
    *wait = sum / frames;
    return count;
}

int main(void)
{
    double wait, plain;
    for (int each = 1; each <= 2; each++) {
        int worst = 0, before = 0;
        for (int k = 0; k < 40; k++) {
            const int now = uneven(3000, each, 1.0, 0.5 + 0.05 * k, 0.1, 1, &wait), was = uneven(3000, each, 1.0, 0.5 + 0.05 * k, 0.1, 0, &plain);
            assert(wait - plain < 2.1);
            worst = now > worst ? now : worst, before = was > before ? was : before;
        }
        assert(worst <= 3 && (each == 1 || before > 1000)); /* a frame every refresh queues behind the last, and stays even by itself */
        /* the game's clock a thousandth fast: a step has to give way each time the clocks part by a refresh, and not a burst of them */
        assert(uneven(9000, each, 1.001, 0.9, 0.1, 1, &wait) <= 9 * each * 3);
        assert(uneven(9000, each, 0.999, 0.9, 0.1, 1, &wait) <= 9 * each * 3);
    }

    /* a frame that comes late moves the next ones back, and 300 calm ones bring them forward */
    GxmPace p = {0};
    assert(gxm_pace_show(&p, 100, 50) == 51 && gxm_pace_show(&p, 102, 52) == 53 && gxm_pace_show(&p, 104, 56) == 56);
    int shown = 0;
    for (int n = 1; n <= GXM_PACE_CALM + 1; n++) shown = gxm_pace_show(&p, 104u + 2u * (uint32_t)n, 54 + 2 * n);
    assert(shown == 54 + 2 * (GXM_PACE_CALM + 1) + 1);
    /* a load, and a game clock set back */
    assert(gxm_pace_show(&p, 2000, 9000) == 9001 && gxm_pace_show(&p, 2002, 9002) == 9003);
    assert(gxm_pace_show(&p, 10, 9004) == 9005 && gxm_pace_show(&p, 12, 9006) == 9007);
    /* the steps wrap */
    p = (GxmPace){0};
    assert(gxm_pace_show(&p, 0xfffffffeu, 20) == 21 && gxm_pace_show(&p, 0u, 22) == 23);
    puts("gxm_pace_test: ok");
    return 0;
}
