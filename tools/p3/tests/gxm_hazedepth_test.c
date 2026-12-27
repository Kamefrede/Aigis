/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_hazedepth_test.c -lm -o gxm_hazedepth_test && ./gxm_hazedepth_test
 * hazedepth.h: a segment's solids, the view of its box and the gate. gxm_hazedepth_broken.sh breaks each. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../src/render/gxm/cover.h"
#include "../../../src/render/gxm/hazedepth.h"

/* The solids of a frame's draws before the segment, as gxm.c walks them: a bit a draw. */
static unsigned solids(const GxmHazeDraw *d, unsigned count)
{
    unsigned found = 0;
    for (unsigned i = 0; i < count; i++) {
        const int is = gxm_haze_solid(&d[i]);
        if (is == GXM_HAZE_EMPTIED) found = 0;
        if (is >= GXM_HAZE_SOLID) found |= 1u << i;
    }
    return found;
}

/* A unit cube at x, y, depth 10 under a w = z camera: 1 when it lies outside the box of a 960 x 544 target. */
static int outside(float x, float y, const uint16_t box[4])
{
    const float clip[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float lo[3] = {-0.1f, -0.1f, -0.1f}, hi[3] = {0.1f, 0.1f, 0.1f}, rows[12] = {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, 10};
    float view[16];
    gxm_haze_view(clip, box, 960.0f, 544.0f, view);
    return gxm_box_outside(lo, hi, rows, view);
}

/* The same cube at depth z, its clip z / w being 1 - 1 / z: 1 when it lies wholly behind a layer at depth `layer`. */
static int behind(float z, float layer)
{
    const float clip[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1, 0, 0, 1, 0};
    const float lo[3] = {-0.1f, -0.1f, -0.1f}, hi[3] = {0.1f, 0.1f, 0.1f}, rows[12] = {1, 0, 0, 50, 0, 1, 0, -50, 0, 0, 1, z};
    float view[16];
    gxm_haze_behind_view(clip, 1.0f - 1.0f / layer, view);
    return gxm_box_outside(lo, hi, rows, view);
}

/* The pixels of one layer drawn again behind `times` solids of a half each, as the sum of what each adds. */
static float redrawn(const float (*solid)[4], int count, int times, const float box[4], float pixels)
{
    GxmHazeTiles tiles = {0};
    GxmHazeLayers layers = {0};
    gxm_haze_layers_add(&layers, box, pixels);
    gxm_haze_layers_sum(&layers);
    float again = 0.0f;
    for (int i = 0; i < times; i++) again += gxm_haze_tiles_add(&tiles, &layers, solid, count, 0.5f);
    return again;
}

static float between(float least, float most) { return least + (most - least) * (float)rand() / (float)RAND_MAX; }

/* Each tile holds of random layers what their boxes cover of it, worked out tile by tile. */
static void layers_by_tile(void)
{
    GxmHazeLayers layers = {0};
    static double want[GXM_HAZE_TILES_Y][GXM_HAZE_TILES_X];
    double all = 0;
    for (int i = 0; i < 400; i++) {
        const float x = between(-900, 1100), y = between(-600, 700), pixels = between(1, 1000);
        const float size = i % 3 == 0 ? 20.0f : 1500.0f, box[4] = {x, y, x + between(1, size), i % 5 == 0 ? 544.0f : y + between(1, size)};
        gxm_haze_layers_add(&layers, box, pixels);
        const double area = ((double)box[2] - box[0]) * ((double)box[3] - box[1]);
        if (area <= 0) continue;
        for (int r = 0; r < GXM_HAZE_TILES_Y; r++)
            for (int c = 0; c < GXM_HAZE_TILES_X; c++) {
                const double across = fmin(box[2], c * 32 + 32) - fmax(box[0], c * 32), down = fmin(box[3], r * 32 + 32) - fmax(box[1], r * 32);
                if (across > 0 && down > 0) want[r][c] += pixels * across * down / area, all += pixels * across * down / area;
            }
    }
    gxm_haze_layers_sum(&layers);
    for (int r = 0; r < GXM_HAZE_TILES_Y; r++)
        for (int c = 0; c < GXM_HAZE_TILES_X; c++) assert(fabs(layers.pixels[r][c] - want[r][c]) < all * 1e-5);
}

/* gxm_haze_fine against the smaller singular value itself. */
static void fine_by_values(void)
{
    int fine = 0;
    for (int i = 0; i < 100000; i++) {
        const float m[4] = {between(-9, 9), between(-9, 9), between(-9, 9), between(-9, 9)};
        const double squares = (double)m[0] * m[0] + (double)m[1] * m[1] + (double)m[2] * m[2] + (double)m[3] * m[3], det = (double)m[0] * m[3] - (double)m[1] * m[2];
        const double least = sqrt(fmax(0, (squares - sqrt(fmax(0, squares * squares - 4 * det * det))) / 2)), pixels = 2 + i % 3;
        if (fabs(least - pixels) < 1e-3) continue;
        assert(gxm_haze_fine(m[0], m[1], m[2], m[3], (float)pixels) == (least < pixels));
        fine += least < pixels;
    }
    assert(fine > 10000 && fine < 90000);
    assert(gxm_haze_fine(0, 0, 0, 0, 4) && gxm_haze_fine(1, 0, 0, 1, 4) && !gxm_haze_fine(5, 0, 0, -5, 4));
}

int main(void)
{
    const GxmHazeDraw clear = {1, 1, 1, 0}, colourClear = {1, 1, 0, 0}, rock = {1, 0, 1, 0}, water = {1, 0, 0, 0}, leaves = {1, 0, 1, 1}, shadow = {0, 0, 1, 0};
    const GxmHazeDraw frame[] = {clear, rock, water, leaves, shadow, colourClear, rock};
    /* The leaves hide a layer where their test passes: a summon's glow behind the Persona's tested robe. */
    assert(solids(frame, 7) == (1u << 1 | 1u << 3 | 1u << 6));
    assert(gxm_haze_solid(&leaves) == GXM_HAZE_TESTED && gxm_haze_solid(&rock) == GXM_HAZE_SOLID);
    /* What a later clear of the depth wiped hides nothing; another target's clear wipes nothing. */
    const GxmHazeDraw again[] = {rock, clear, rock}, other[] = {rock, {0, 1, 1, 0}, water};
    assert(solids(again, 3) == 1u << 2);
    assert(solids(other, 3) == 1u << 0);

    /* The whole target is the camera's own view; a box in its top right quarter sees x 0 to 10 and y 0 to 10 (up) at depth 10. */
    const uint16_t whole[4] = {0, 0, 960, 544}, quarter[4] = {480, 0, 960, 272};
    assert(!outside(-9.0f, -9.0f, whole) && !outside(9.0f, 9.0f, whole) && outside(11.0f, 0.0f, whole) && outside(0.0f, -11.0f, whole));
    assert(!outside(1.0f, 1.0f, quarter) && !outside(9.0f, 9.0f, quarter) && !outside(0.0f, 0.0f, quarter));
    assert(outside(-1.0f, 5.0f, quarter) && outside(5.0f, -1.0f, quarter) && outside(11.0f, 5.0f, quarter) && outside(5.0f, 11.0f, quarter));

    /* A solid behind every layer hides none, wherever it is on the screen; one before or across the farthest layer may. */
    assert(behind(11.0f, 10.0f) && behind(500.0f, 10.0f) && !behind(9.0f, 10.0f) && !behind(1.0f, 10.0f) && !behind(10.05f, 10.0f));

    /* A pixel of the nearer layers is a gain, a solid's draw and its indices a cost. */
    assert(gxm_haze_depth_gain(16.7e6f, 116, 62000) > 14.0e6f && gxm_haze_depth_gain(16.7e6f, 116, 62000) < 15.0e6f);
    assert(gxm_haze_depth_gain(3.4e6f, 1500, 0) < 1.0e6f && gxm_haze_depth_gain(3.4e6f, 0, 100000) < 1.0e6f);

    /* A floor 0.6 to 100 ahead, 1 below the eye: with a layer at 10 its nearer part shows only under the row 27 pixels below the middle. */
    const float clip[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1, 0, 0, 1, 0}, still[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    const float lo[3] = {-50, -1, 0.6f}, hi[3] = {50, -1, 100}, farLo[3] = {-50, -1, 11}, off[3] = {60, -1, 1}, offHi[3] = {70, 1, 5};
    float box[6][4];
    int count = gxm_haze_nearer_boxes(lo, hi, still, clip, 0.9f, 960, 544, box);
    assert(count > 0);
    for (int i = 0; i < count; i++) assert(box[i][1] > 299.0f && box[i][1] < 545.0f && box[i][3] < 544.5f && box[i][0] > -0.5f && box[i][2] < 960.5f);
    assert(gxm_haze_nearer_boxes(farLo, hi, still, clip, 0.9f, 960, 544, box) == 0 && gxm_haze_nearer_boxes(off, offHi, still, clip, 0.9f, 960, 544, box) == 0);

    /* Bounds across the farthest layer count by their share before it; bounds around the camera not at all. */
    assert(gxm_haze_nearer_share(5, 15, 10) == 0.5f && gxm_haze_nearer_share(5, 15, 20) == 1.0f && gxm_haze_nearer_share(5, 15, 4) == 0.0f);
    assert(gxm_haze_nearer_share(-1, 15, 10) == 0.0f && gxm_haze_nearer_share(5, 5, 10) == 1.0f);

    /* Two solids of a half each in the top left tile leave a quarter; a solid's own faces count once. */
    const float corner[2][4] = {{0, 0, 32, 32}, {0, 0, 20, 20}}, layer[4] = {-32, 0, 32, 32}, wide[4] = {0, 0, 64, 32};
    assert(redrawn(corner, 2, 1, corner[0], 1024) == 512.0f);
    assert(redrawn(corner, 1, 2, corner[0], 1024) == 768.0f && redrawn(corner, 1, 2, wide, 2048) == 768.0f && redrawn(corner, 1, 2, layer, 2048) == 768.0f);
    layers_by_tile();
    fine_by_values();

    /* gxm.c's own counts: l-kyoto-1710 is heavy with its smoke redrawn, e-yukari-3659 is not. */
    const GxmHazeFrame kyoto = {188, 1.52e6f, 5.94e6f, 0.52e6f, 17.09e6f, 16.99e6f}, yukari = {70, 2.08e6f, 6.37e6f, 1.04e6f, 4.57e6f, 0.85e6f};
    const GxmHazeFrame dreamfest = {165, 3.03e6f, 5.2e6f, 0.52e6f, 3.39e6f, 2.5e6f}; /* gpu-model.py's: 28.2 ms, estimated at 22.7 */
    GxmHazeHold one = {0}, two = {0}, three = {0};
    assert(gxm_haze_soft(&three, gxm_haze_frame_ns(&dreamfest)));
    assert(gxm_haze_soft(&one, gxm_haze_frame_ns(&kyoto)) && !gxm_haze_soft(&two, gxm_haze_frame_ns(&yukari)));

    /* Once soft, a frame just under the line stays soft; so does one far under it, until enough have come in a row. */
    for (int i = 0; i < 100; i++) assert(gxm_haze_soft(&one, 20.0e6f));
    for (unsigned i = 1; i < GXM_HAZE_CALM_FRAMES; i++) assert(gxm_haze_soft(&one, 18.0e6f));
    assert(gxm_haze_soft(&one, 20.0e6f));
    for (unsigned i = 1; i < GXM_HAZE_CALM_FRAMES; i++) assert(gxm_haze_soft(&one, 18.0e6f));
    assert(!gxm_haze_soft(&one, 18.0e6f) && !gxm_haze_soft(&one, 20.0e6f));

    /* Finer layers from one heavy frame on, for the frames after it, soft or not in between; then judged anew. */
    uint8_t held = 0;
    assert(!gxm_haze_finer_held(&held) && !gxm_haze_finer(&held, 20.9e6f) && !gxm_haze_finer_held(&held));
    assert(gxm_haze_finer(&held, GXM_HAZE_HEAVY_NS));
    for (unsigned i = 0; i < GXM_HAZE_CALM_FRAMES; i++) assert(gxm_haze_finer_held(&held));
    assert(!gxm_haze_finer_held(&held) && !gxm_haze_finer_held(&held));
    GxmHazeHold both = {.soft = 1, .finer = 7};
    for (unsigned i = 0; i < GXM_HAZE_CALM_FRAMES; i++) gxm_haze_soft(&both, 0.0f);
    assert(!both.soft && !both.calm && both.finer == 7);
    printf("gxm_hazedepth_test: ok\n");
    return 0;
}
