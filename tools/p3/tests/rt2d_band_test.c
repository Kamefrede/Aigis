/* The bands of the cut-ins in 16:9 (render/rt2d_band.h): a band across the whole canvas keeps its width and grows in height by the same factor, and every other
 * fill, and every fill of the 4:3 layout, is left alone. The rectangles are those of the game's cut-ins.
 *   cc -std=gnu11 -Isrc/render -Iinclude tools/p3/tests/rt2d_band_test.c -lm -o rt2d_band && ./rt2d_band */
#include <stdio.h>
#include <string.h>
#include "rt2d_band.h"

static int failed;

static void check(int ok, const char *what)
{
    if (!ok) printf("FAIL %s\n", what), failed = 1;
}

/* The rectangle's corners in strip order, from corner `start`, clockwise or not. */
static void corners(P4Sky2Vertex v[4], float x0, float y0, float x1, float y1, int start, int clockwise)
{
    static const int strip[4] = {0, 3, 1, 2};
    memset(v, 0, 4 * sizeof *v);
    for (int i = 0; i < 4; i++) {
        const int c = (start + (clockwise ? strip[i] : 4 - strip[i])) & 3;
        v[i].x = c == 1 || c == 2 ? x1 : x0, v[i].y = c >= 2 ? y1 : y0;
    }
}

/* 1 when the rectangle is a band in every order of its corners, 0 when in none; its other values must then stay. */
static int is_band(float x0, float y0, float x1, float y1, float scale)
{
    int bands = 0;
    for (int order = 0; order < 8; order++) {
        P4Sky2Vertex v[4], before[4];
        corners(v, x0, y0, x1, y1, order & 3, order >> 2);
        memcpy(before, v, sizeof v);
        const int band = rt2d_band(v, scale);
        bands += band;
        if (!band) {
            check(memcmp(before, v, sizeof v) == 0, "a fill that is no band is left alone");
            continue;
        }
        for (int i = 0; i < 4; i++) {
            const float middle = 0.5f * (y0 + y1);
            check(v[i].x == before[i].x, "a band keeps its width");
            check(fabsf(v[i].y - (middle + (before[i].y - middle) / scale)) < 1e-3f, "it grows evenly about its middle");
        }
    }
    check(bands == 0 || bands == 8, "the order of the corners changes the answer");
    return bands == 8;
}

int main(void)
{
    check(is_band(-9, 240, 645, 361, 0.75f), "the eye band");
    check(is_band(-9, 303, 645, 308, 0.75f), "the band as it opens");
    check(!is_band(-9, 240, 645, 361, 1.0f), "4:3");
    check(!is_band(-655, 304, 0, 309, 0.75f), "the band slides in, first frame");
    check(!is_band(-365, 303, 289, 308, 0.75f), "the band slides in, second frame");
    check(!is_band(-117, -74, 692, 496, 0.75f), "All-Out Attack plate while it zooms");
    check(!is_band(-8, -11, 656, 454, 0.75f), "All-Out Attack plate of one member");
    check(!is_band(2, 5, 614, 435, 0.75f), "All-Out Attack plate at rest");
    check(!is_band(25, 29, 603, 376, 0.75f), "event cut-in plate");
    check(!is_band(0, 0, 640, 448, 0.75f), "full-screen backing");
    check(!is_band(-118, 220, 760, 848, 0.75f), "shutter from the bottom");
    if (!failed) printf("rt2d band: ok\n");
    return failed;
}
