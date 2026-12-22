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

/* 1 when the pixel's centre lies in the convex polygon, its edges included. */
static int centre_in(float (*at)[2], int count, int px, int py)
{
    int left = 0, right = 0;
    for (int k = 0; k < count; k++) {
        const float *a = at[k], *b = at[(k + 1) % count];
        const double cross = ((double)b[0] - a[0]) * (py + 0.5 - a[1]) - ((double)b[1] - a[1]) * (px + 0.5 - a[0]);
        left |= cross > 0.0;
        right |= cross < 0.0;
    }
    return !(left && right);
}

static void holds(void)
{
    enum { W = 64, H = 32 };
    unsigned held = 0, spilt = 0;
    for (int n = 0; n < 60000; n++) {
        /* A triangle or a parallelogram around the target, and a box on it: often the whole target, or the polygon's own bounds. */
        const int count = below(2) ? 3 : 4;
        float at[4][2];
        for (int k = 0; k < 3; k++) at[k][0] = (float)below(W * 8) / 4.0f - W / 2.0f, at[k][1] = (float)below(H * 8) / 4.0f - H / 2.0f;
        for (int a = 0; a < 2; a++) at[3][a] = at[0][a] + at[2][a] - at[1][a];
        Vertex v[4] = {0};
        float lo[2] = {W, H}, hi[2] = {0, 0};
        for (int k = 0; k < count; k++) {
            v[k].pos[0] = at[k][0] / W * 2.0f - 1.0f;
            v[k].pos[1] = 1.0f - at[k][1] / H * 2.0f;
            v[k].pos[3] = 1.0f;
            const float size[2] = {W, H};
            for (int a = 0; a < 2; a++) {
                const float on = fminf(fmaxf(at[k][a], 0.0f), size[a]);
                lo[a] = fminf(lo[a], on), hi[a] = fmaxf(hi[a], on);
            }
        }
        uint16_t box[4] = {0, 0, W, H};
        if (below(4)) {
            for (int a = 0; a < 2; a++) box[a] = (uint16_t)floorf(lo[a]), box[a + 2] = (uint16_t)ceilf(hi[a]);
            const uint32_t side = below(8);
            if (side < 2 && box[side] < box[side + 2]) box[side]++;
            else if (side >= 2 && side < 4 && box[side] > box[side - 2]) box[side]--;
        }
        const int all = lo[0] >= box[0] && lo[1] >= box[1] && hi[0] <= box[2] && hi[1] <= box[3];
        const int result = gxm_box_holds(box, v, sizeof *v, (uint32_t)count, W, H);
        assert(result == all);
        if (!result) {
            spilt++;
            continue;
        }
        held++;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (x < box[0] || x >= box[2] || y < box[1] || y >= box[3]) assert(!centre_in(at, count, x, y) || lo[0] >= hi[0] || lo[1] >= hi[1]);
    }
    assert(held > 10000 && spilt > 5000);
}

int main(void)
{
    outside();
    holds();
    puts("gxm_screen_test: ok");
    return 0;
}
