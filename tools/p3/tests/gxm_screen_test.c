/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_screen_test.c -lm -o gxm_screen_test && ./gxm_screen_test */
#include <assert.h>
#include <stdio.h>
#include "../../../src/render/gxm/cover.h"

static uint32_t sSeed = 1;
static uint32_t below(uint32_t n)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return (sSeed >> 8) % n;
}

typedef struct {
    float pos[4], other[3];
} Vertex;

/* 1 when a point of the triangle, on a fine grid of it, lies strictly inside the view's sides. */
static int point_inside(const Vertex v[3])
{
    enum { STEPS = 24 };
    for (int a = 0; a <= STEPS; a++)
        for (int b = 0; a + b <= STEPS; b++) {
            double p[4];
            for (int k = 0; k < 4; k++) p[k] = (a * (double)v[0].pos[k] + b * (double)v[1].pos[k] + (STEPS - a - b) * (double)v[2].pos[k]) / STEPS;
            if (fabs(p[0]) < p[3] && fabs(p[1]) < p[3]) return 1;
        }
    return 0;
}

static void outside(void)
{
    /* A quad moved over the view: outside exactly while its near side is at or past an edge. */
    for (int axis = 0; axis < 2; axis++)
        for (int at = -40; at <= 40; at++) {
            Vertex v[4] = {0};
            for (int k = 0; k < 4; k++) {
                v[k].pos[axis] = (float)at / 16.0f + (k & 1 ? 0.5f : 0.0f);
                v[k].pos[!axis] = k & 2 ? 0.5f : -0.5f;
                v[k].pos[3] = 1.0f;
            }
            assert(gxm_clip_outside(v, sizeof *v, 4) == (at >= 16 || at + 8 <= -16));
        }
    /* Vertices past different sides, a triangle around the view, and the last vertex the one inside. */
    const Vertex around[3] = {{{-9, -9, 0, 1}, {0}}, {{9, -9, 0, 1}, {0}}, {{0, 9, 0, 1}, {0}}};
    assert(!gxm_clip_outside(around, sizeof *around, 3));
    const Vertex last[3] = {{{2, 0, 0, 1}, {0}}, {{3, 0, 0, 1}, {0}}, {{0, 0, 0, 1}, {0}}};
    assert(!gxm_clip_outside(last, sizeof *last, 3) && gxm_clip_outside(last, sizeof *last, 2));
    unsigned out = 0, in = 0;
    for (int n = 0; n < 200000; n++) {
        Vertex v[3] = {0};
        for (int k = 0; k < 3; k++) {
            for (int c = 0; c < 2; c++) v[k].pos[c] = ((float)below(4001) - 2000.0f) / 500.0f;
            v[k].pos[3] = below(4) ? 1.0f : ((float)below(2001) - 500.0f) / 500.0f; /* behind the camera too */
        }
        if (gxm_clip_outside(v, sizeof *v, 3)) out++, assert(!point_inside(v));
        else in++;
    }
    assert(out > 20000 && in > 20000);
}

int main(void)
{
    outside();
    puts("gxm_screen_test: ok");
    return 0;
}
