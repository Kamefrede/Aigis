/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_drawnagain_test.c -o gxm_drawnagain_test -lm && ./gxm_drawnagain_test
 * What gxm.c leaves out of a mesh drawn again and again, as the October bosses' personas are: the passing half of an alpha test nothing
 * passes (alphatest.h), the recorded triangle order of an environment pass (indices.h gxm_adds_in_any_order), and the pixels of a DATE seed
 * past a rigid shadow's own box (cover.h gxm_box_seen). Each against the pixels the full draw leaves. gxm_drawnagain_broken.sh breaks it. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/alphatest.h"
#include "../../../src/render/gxm/cover.h"
#include "../../../src/render/gxm/indices.h"

static uint32_t sSeed = 1;
static uint32_t random_below(uint32_t n)
{
    sSeed ^= sSeed << 13, sSeed ^= sSeed >> 17, sSeed ^= sSeed << 5;
    return sSeed % n;
}
static float random_in(float lo, float hi) { return lo + (hi - lo) * (float)random_below(1u << 20) / (float)(1u << 20); }

typedef struct {
    int colour, alpha, depth;
} Pixel;

/* One fragment of a draw blended (Cs - Cd) * As + Cd, tested as the GS tests it or as the decision t says. */
static Pixel tested(Pixel p, int colour, uint32_t gsAlpha, int depth, int depthWrite, uint32_t test1, const GxmAlphaTest *t)
{
    const float a = gsAlpha >= 128u ? 1.0f : (float)(2u * gsAlpha) / 255.0f;
    const uint32_t atst = (test1 >> 1) & 7u, afail = (test1 >> 12) & 3u, ref = (test1 >> 4) & 255u;
    int writesColour = 1, writesAlpha = 1, writesDepth = depthWrite;
    if (t == NULL) {
        const int passes = atst == 5u ? gsAlpha >= ref : gsAlpha > ref;
        if (!passes) writesColour = afail != 0u, writesAlpha = afail == 1u, writesDepth = 0;
    } else if (t->mode == ALPHA_TEST_OFF) {
        if (t->noDepthWrite) writesDepth = 0;
        if (t->onePass == ONE_PASS_CANNOT_PASS && t->failRgbOnly) writesAlpha = 0;
    } else {
        const int passes = a >= t->threshold;
        if (!passes) writesColour = t->mode == ALPHA_TEST_TWO_PASS, writesAlpha = writesColour && !t->failRgbOnly, writesDepth = 0;
    }
    if (writesColour) p.colour += (int)((float)(colour - p.colour) * a);
    if (writesAlpha) p.alpha = (int)gsAlpha;
    if (writesDepth) p.depth = depth;
    return p;
}

static void random_tests(void)
{
    unsigned left = 0;
    for (unsigned round = 0; round < 2000000; round++) {
        static const uint32_t fails[3] = {0, 1, 3};
        const uint32_t test1 = 1u | (5u + random_below(2)) << 1 | random_below(256) << 4 | fails[random_below(3)] << 12;
        const uint32_t least = random_below(129), most = least + random_below(129 - least), alpha = least + random_below(most - least + 1);
        const float bound[2] = {least >= 128u ? 1.0f : (float)(2u * least) / 255.0f, most >= 128u ? 1.0f : (float)(2u * most) / 255.0f};
        const int depthWrite = (int)random_below(2);
        const GxmAlphaTest t = gxm_alpha_test(test1, depthWrite, bound[0], bound[1]);
        const Pixel before = {(int)random_below(256), 200, 7};
        const int colour = (int)random_below(256);
        const Pixel gs = tested(before, colour, alpha, 9, depthWrite, test1, NULL), drawn = tested(before, colour, alpha, 9, depthWrite, test1, &t);
        assert(memcmp(&gs, &drawn, sizeof gs) == 0);
        left += t.onePass == ONE_PASS_CANNOT_PASS && t.failRgbOnly;
    }
    printf("gxm_drawnagain_test: %u tests drawn once that write RGB alone\n", left);
    assert(left > 100000);
}

/* Fragments of one pixel, added in two orders. */
static void random_orders(void)
{
    enum { MOST = 6 };
    unsigned free_ = 0, shows = 0;
    for (unsigned round = 0; round < 500000; round++) {
        const int count = 2 + (int)random_below(MOST - 1), depthWrite = (int)random_below(2), opaque = (int)random_below(2);
        int colour[MOST], alpha[MOST], depth[MOST], least = 255;
        for (int i = 0; i < count; i++) {
            colour[i] = (int)random_below(120), depth[i] = (int)random_below(8), alpha[i] = opaque ? 255 : (int)random_below(256);
            if (alpha[i] < least) least = alpha[i];
        }
        Pixel after[2];
        const Pixel before = {(int)random_below(256), 100, 6};
        const int from = (int)random_below((uint32_t)count);
        for (int order = 0; order < 2; order++) {
            Pixel p = before;
            for (int k = 0; k < count; k++) {
                const int i = order ? (from + count - k) % count : k;
                if (depth[i] > p.depth) continue; /* LESS_EQUAL */
                p.colour = p.colour + colour[i] > 255 ? 255 : p.colour + colour[i];
                p.alpha = alpha[i];
                if (depthWrite) p.depth = depth[i];
            }
            after[order] = p;
        }
        const int same = memcmp(&after[0], &after[1], sizeof after[0]) == 0;
        if (gxm_adds_in_any_order(depthWrite, (float)least / 255.0f)) {
            assert(same);
            free_++;
        }
        shows += !same;
    }
    printf("gxm_drawnagain_test: %u draws in any order, %u whose order shows\n", free_, shows);
    assert(free_ > 50000 && shows > 50000);
}

/* Points of a box past the near plane (z >= -w), placed and seen in floats as the vertex program does it: each within the box's bounds, give or take the pixel that
 * gxm.c box_edge adds (here a thousandth of one). The bounds reach no further than the farthest corners. */
static void random_boxes(void)
{
    unsigned seenBoxes = 0, behind = 0, cut = 0, empty = 0;
    for (unsigned round = 0; round < 100000; round++) {
        float lo[3], hi[3], rows[12], clip[16];
        for (int k = 0; k < 3; k++) lo[k] = random_in(-300.0f, 300.0f), hi[k] = lo[k] + (random_below(4) ? random_in(0.0f, 300.0f) : 0.0f);
        for (int k = 0; k < 12; k++) rows[k] = k % 4 == 3 ? random_in(-500.0f, 500.0f) : random_in(-1.0f, 1.0f);
        if (random_below(2)) for (int k = 4; k < 7; k++) rows[k] = 0.0f; /* flattened, as a shadow */
        for (int k = 0; k < 16; k++) clip[k] = k % 4 == 3 ? random_in(-900.0f, 900.0f) : random_in(-1.5f, 1.5f);
        clip[15] = random_in(0.0f, 4000.0f);
        const float plane = random_in(1.0f, 200.0f), far = random_below(4) ? 1.0f : 0.0f; /* as gxm_camera_matrix: z is w's row but for its constant */
        const int camera = random_below(4) != 0; /* else a plane at any angle, near which the rounding moves the cut far */
        if (camera) for (int k = 8; k < 12; k++) clip[k] = far * clip[k + 4] + (k == 11 ? -(1.0f + far) * plane : 0.0f);
        float seen[4], reach[4] = {INFINITY, INFINITY, -INFINITY, -INFINITY}, nearest = INFINITY;
        const int bounded = gxm_box_seen(lo, hi, rows, clip, seen);
        unsigned clipped = 0, shown = 0;
        float corner[8][4];
        for (int v = 0; v < 52; v++) {
            float g[3], world[3], at[4];
            for (int k = 0; k < 3; k++) g[k] = v < 8 ? (v >> k & 1 ? hi[k] : lo[k]) : gxm_minf(random_in(lo[k], hi[k]), hi[k]);
            for (int r = 0; r < 3; r++) world[r] = rows[r * 4] * g[0] + rows[r * 4 + 1] * g[1] + rows[r * 4 + 2] * g[2] + rows[r * 4 + 3];
            for (int r = 0; r < 4; r++) at[r] = clip[r * 4] * world[0] + clip[r * 4 + 1] * world[1] + clip[r * 4 + 2] * world[2] + clip[r * 4 + 3];
            if (v < 8) memcpy(corner[v], at, sizeof at);
            if (v >= 40) { /* where an edge of the box crosses the plane */
                static const int edge[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
                const float *a = corner[edge[v - 40][0]], *b = corner[edge[v - 40][1]], da = a[2] + a[3], db = b[2] + b[3];
                if ((da < 0.0f) == (db < 0.0f)) continue;
                for (int k = 0; k < 4; k++) at[k] = a[k] + da / (da - db) * (b[k] - a[k]);
            } else if (at[2] + at[3] < 0.0f) {
                clipped += v < 8;
                continue;
            }
            shown++;
            nearest = gxm_minf(nearest, at[3]);
            if (!bounded) continue;
            const float x = at[0] / at[3], y = at[1] / at[3];
            assert(x >= seen[0] && x <= seen[2] && y >= seen[1] && y <= seen[3]);
            reach[0] = gxm_minf(reach[0], x), reach[1] = gxm_minf(reach[1], y), reach[2] = gxm_maxf(reach[2], x), reach[3] = gxm_maxf(reach[3], y);
        }
        assert(nearest > 0.0f || !bounded);
        assert(nearest < 1.0f || bounded);
        behind += !bounded;
        empty += bounded && seen[0] > seen[2];
        if (!bounded || nearest < 100.0f || shown == 0 || (clipped != 0 && !camera)) continue;
        cut += clipped != 0;
        for (int k = 0; k < 4; k++) assert(fabsf(seen[k] - reach[k]) < 2e-3f * (1.0f + fabsf(reach[k])));
        seenBoxes++;
    }
    printf("gxm_drawnagain_test: %u boxes bounded, %u of them cut by the near plane, %u wholly before it, %u at or behind the eye\n", seenBoxes, cut, empty, behind);
    assert(seenBoxes > 10000 && cut > 500 && empty > 1000 && behind > 300);
}

int main(void)
{
    random_tests();
    random_orders();
    random_boxes();
    return 0;
}
