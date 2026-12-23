/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_cells_test.c -lm -o gxm_cells_test && ./gxm_cells_test
 * A batched layer's cells (support.h gxm_strip_open) blend without a stencil mark, so each pixel must lie in exactly one of them: random bands
 * through random maps, rasterised as a GPU does, corners rounded to its sub-pixels, a centre on an edge by the top-left rule. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../../../src/render/gxm/quadcut.h"

#define WIDTH 480
#define HEIGHT 272
#define ROWS 64
#define LAYERS 2000
#define BROKEN_LAYERS 100

/* The cells as gxm.c haze_cells draws them, and what each part of the rule prevents. */
enum { STRIP, QUADS, NO_SEAM_HEIGHT, SEAM_IN_WIDER, CUT_SHORT, SHOWN_SHORT, VARIANTS };
static const char *const kVariant[VARIANTS] = {"strip", "a quad a band", "seams of no height", "seams in the wider band", "a cut without its last band", "the first band on the target left out"};

typedef struct { int64_t x, y; } Point;

static uint32_t sSeed;
static float uniform(float low, float high)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return low + (high - low) * (float)(sSeed >> 8) / 16777216.0f;
}
static int below(int n) { return (int)uniform(0.0f, (float)n - 0.001f); }

static int64_t edge(Point a, Point b, Point p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }

static int inside(Point a, Point b, Point p)
{
    const int64_t e = edge(a, b, p);
    return e > 0 || (e == 0 && (b.y < a.y || (b.y == a.y && b.x > a.x)));
}

static void draw(uint8_t *covered, Point a, Point b, Point c, int sub)
{
    if (edge(a, b, c) == 0) return;
    if (edge(a, b, c) < 0) {
        const Point swap = b;
        b = c, c = swap;
    }
    const int64_t x0 = a.x < b.x ? (a.x < c.x ? a.x : c.x) : (b.x < c.x ? b.x : c.x), x1 = a.x > b.x ? (a.x > c.x ? a.x : c.x) : (b.x > c.x ? b.x : c.x);
    const int64_t y0 = a.y < b.y ? (a.y < c.y ? a.y : c.y) : (b.y < c.y ? b.y : c.y), y1 = a.y > b.y ? (a.y > c.y ? a.y : c.y) : (b.y > c.y ? b.y : c.y);
    for (int64_t y = y0 < 0 ? 0 : y0 / sub; y < HEIGHT && y * sub <= y1; y++)
        for (int64_t x = x0 < 0 ? 0 : x0 / sub; x < WIDTH && x * sub <= x1; x++) {
            const Point p = {x * sub + sub / 2, y * sub + sub / 2};
            covered[y * WIDTH + x] = (uint8_t)(covered[y * WIDTH + x] + (inside(a, b, p) && inside(b, c, p) && inside(c, a, p)));
        }
}

/* A texture's rows as bands: runs of rows of one width, some of no alpha between them. */
static uint32_t random_bands(int w, int h, GxmSupportBand *band)
{
    int lo[ROWS + 1], hi[ROWS + 1];
    int left = below(w), right = left + below(w - left);
    for (int k = 0; k <= h; k++) {
        if (below(3) == 0) left = below(w), right = left + below(w - left);
        lo[k] = left - 1;
        hi[k] = below(8) == 0 ? -2 : right;
    }
    float area;
    return (uint32_t)gxm_cells_bands(lo, hi, w, h, band, &area);
}

/* (u, v) lies in a band and in the layer's rectangle. */
static int in_layer(const GxmSupportBand *band, uint32_t count, const GxmSupportBand *rectangle, double u, double v)
{
    if (u < rectangle->u0 || u > rectangle->u1 || v < rectangle->v0 || v > rectangle->v1) return 0;
    for (uint32_t k = 0; k < count; k++)
        if (u >= band[k].u0 && u <= band[k].u1 && v >= band[k].v0 && v <= band[k].v1) return 1;
    return 0;
}

/* The pixels of a random layer that its cells cover more than once, or not at all though they lie in it by more than
 * rounding moves its outline (where its alpha is 0), on a grid of sub units a pixel. */
static long wrong_pixels(int variant, int sub)
{
    static uint8_t covered[WIDTH * HEIGHT];
    memset(covered, 0, sizeof covered);
    const int w = 8 << below(4), h = 8 << below(4); /* a GS texture's */
    GxmSupportBand band[ROWS + 1];
    const uint32_t count = random_bands(w, h, band);
    if (count == 0) return 0;

    const GxmSupportBand rectangle = {0.0f, 0.0f, 1.0f, 1.0f};
    const float texel = uniform(1.0f, 24.0f), stretch = uniform(0.7f, 1.4f), depthW = uniform(1.0f, 900.0f);
    const float angle = below(4) == 0 ? (float)below(4) * 1.5707963f : uniform(0.0f, 6.2831853f), mirror = below(2) ? -1.0f : 1.0f;
    const float centreX = uniform(0.0f, WIDTH), centreY = uniform(0.0f, HEIGHT);
    float screen[4][2], uv[4][2] = {{rectangle.u0, rectangle.v0}, {rectangle.u1, rectangle.v0}, {rectangle.u1, rectangle.v1}, {rectangle.u0, rectangle.v1}};
    for (int k = 0; k < 4; k++) {
        const float across = (uv[k][0] - 0.5f) * (float)w * texel * mirror, down = (uv[k][1] - 0.5f) * (float)h * texel * stretch;
        screen[k][0] = centreX + across * cosf(angle) - down * sinf(angle);
        screen[k][1] = centreY + across * sinf(angle) + down * cosf(angle);
    }
    const uint16_t corner[2][3] = {{0, 1, 2}, {0, 2, 3}};
    float map[6], growth[2];
    assert(gxm_support_map(w, h, (const float (*)[2])screen, (const float (*)[2])uv, corner, 2, 0.5f, map, &growth[0], &growth[1]));

    /* What gxm.c fit_strip draws of them: a cut, and of that the bands on the target. */
    GxmSupportBand cutBand[(ROWS + 1) * 2];
    memcpy(cutBand, band, count * sizeof *band);
    GxmBandCuts cuts;
    gxm_band_cuts(cutBand, (int)count, &cuts);
    const int cut = variant == STRIP || variant >= CUT_SHORT ? below(cuts.cuts) : 0;
    const GxmSupportBand *drawn = cutBand + cuts.first[cut];
    uint32_t from = 0, bands = cuts.count[cut];
    if (variant == CUT_SHORT && bands > 1) bands--;
    if (variant == STRIP || variant >= CUT_SHORT) bands = gxm_bands_shown(map, growth[1], drawn, bands, WIDTH, HEIGHT, &from);
    if (variant == SHOWN_SHORT && bands > 1) from++, bands--;
    drawn += from;

    const GxmCellClip clip = gxm_cell_clip(map, WIDTH * 0.5f, HEIGHT * 0.5f);
    static Point strip[(ROWS + 2) * 4];
    GxmStrip walk;
    for (uint32_t k = 0; bands > 0 && k <= bands; k++) {
        GxmFour u, v;
        if (k == 0) walk = gxm_strip_open(&drawn[0], growth[0], growth[1], h, &u, &v);
        else if (k == bands) gxm_strip_close(&walk, &u, &v);
        else {
            if (variant == NO_SEAM_HEIGHT || variant == QUADS) walk.seam = gxm_two(0.0f, 0.0f);
            if (variant == SEAM_IN_WIDER) walk.seam = gxm_two(-0.25f / (float)h, -0.25f / (float)h);
            gxm_strip_between(&walk, &drawn[k], &u, &v);
        }
        const GxmFour x = gxm_cell_x(&clip, u, v), y = gxm_cell_y(&clip, u, v);
        for (int i = 0; i < 4; i++) {
            const float clipX = x.at[i] * depthW, clipY = y.at[i] * depthW;
            strip[k * 4 + (uint32_t)i].x = llround(((double)clipX / depthW + 1.0) * 0.5 * WIDTH * sub);
            strip[k * 4 + (uint32_t)i].y = llround((1.0 - (double)clipY / depthW) * 0.5 * HEIGHT * sub);
        }
    }
    /* Triangles 4k + 2 and 4k + 3 are band k's, 4k and 4k + 1 the seam's before it. */
    for (uint32_t t = 0; bands > 0 && t + 2 < (bands + 1) * 4; t++)
        if (variant != QUADS || t % 4 >= 2) draw(covered, strip[t], strip[t + 1], strip[t + 2], sub);

    const double jacobian = (double)map[1] * map[5] - (double)map[2] * map[4];
    const double marginU = 1.5 / sub * hypot(map[5], map[2]) / fabs(jacobian), marginV = 1.5 / sub * hypot(map[4], map[1]) / fabs(jacobian);
    long wrong = 0;
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            const int times = covered[y * WIDTH + x];
            if (times == 1) continue;
            const double dx = x + 0.5 - map[0], dy = y + 0.5 - map[3];
            const double u = (dx * map[5] - dy * map[2]) / jacobian, v = (dy * map[1] - dx * map[4]) / jacobian;
            wrong += times > 1 || (in_layer(band, count, &rectangle, u - marginU, v) && in_layer(band, count, &rectangle, u + marginU, v) &&
                                   in_layer(band, count, &rectangle, u, v - marginV) && in_layer(band, count, &rectangle, u, v + marginV));
        }
    return wrong;
}

int main(void)
{
    static const int grid[] = {16, 256}; /* a coarse GPU's sub-pixels a side, and Direct3D's */
    for (int g = 0; g < 2; g++)
        for (int variant = 0; variant < VARIANTS; variant++) {
            const int layers = variant == STRIP ? LAYERS : BROKEN_LAYERS;
            long wrong = 0;
            sSeed = 1;
            for (int layer = 0; layer < layers; layer++) wrong += wrong_pixels(variant, grid[g]);
            printf("1/%d pixel, %s: %ld wrong pixels in %d layers\n", grid[g], kVariant[variant], wrong, layers);
            fflush(stdout);
            assert(variant == STRIP ? wrong == 0 : wrong > 0);
        }
    return 0;
}
