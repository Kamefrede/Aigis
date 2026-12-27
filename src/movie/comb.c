/* comb: see comb.h. */
#include "comb.h"

#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON) && !defined(P4COMB_PLAIN)
#include <arm_neon.h>
#define COMB_NEON 1
#else
#define COMB_NEON 0
#endif

/* A pixel combs when it is this far outside the pixels above and below it. */
#define STEP 10
/* The test reads every fourth odd line: four lines, 64 pixels, of a tile. */
#define TEST_LINES 8
/* Combed pixels of 64 that make a tile combed, and the share of them that the odd lines of the picture before must take away. */
#define COMBED 10
#define CURE 4
/* The same for the tile's other 12 odd lines, which confirm it. */
#define COMBED_REST 20
#define CURE_REST 2
/* Confirmed tiles after which the picture is combed beyond doubt, and the rest need no second look. */
#define PROOF 16
/* Tiles the picture before must cure for each one it would comb. */
#define CURED_PER_HARMED 4
/* Combed pixels the picture before must take away over the whole picture: in a clean one a tile may win by chance, and the rest loses. */
#define GAIN 10
/* The mean of 16 pixels of an odd line must be this far (times 16) outside the lines around it to be a stripe... */
#define STRIPE (4 * 16)
/* ...and a tile's 16 odd lines must hold this many stripes of one sign more than of the other. Drawn patterns seldom do. */
#define STRIPES 12
/* Striped tiles that make a picture combed when the picture before cures nothing. */
#define STRIPED_TILES 12

/* Tiles counted at a time. */
#define GROUP 4

/* The combed pixels of GROUP tiles: with the picture's own odd lines, and with those of the picture before. */
typedef struct {
    uint8_t own[GROUP], woven[GROUP];
} Counts;

/* Adds the combed pixels of an odd line to the counts, given the even lines around it and the same line of the picture before. */
static void count_line(const uint8_t *above, const uint8_t *below, const uint8_t *own, const uint8_t *before, int groups, Counts *counts)
{
    for (int g = 0; g < groups; g++, above += GROUP * 16, below += GROUP * 16, own += GROUP * 16, before += GROUP * 16) {
#if COMB_NEON
        const uint8x16_t step = vdupq_n_u8(STEP);
        uint8x8_t n[GROUP], w[GROUP]; /* 255 (-1) for each combed pixel, two pixels in a lane */
        for (int t = 0; t < GROUP; t++) {
            const uint8x16_t a = vld1q_u8(above + t * 16), b = vld1q_u8(below + t * 16), o = vld1q_u8(own + t * 16), p = vld1q_u8(before + t * 16);
            const uint8x16_t low = vqsubq_u8(vminq_u8(a, b), step), high = vqaddq_u8(vmaxq_u8(a, b), step);
            const uint8x16_t out = vorrq_u8(vcltq_u8(o, low), vcgtq_u8(o, high)), out_before = vorrq_u8(vcltq_u8(p, low), vcgtq_u8(p, high));
            n[t] = vadd_u8(vget_low_u8(out), vget_high_u8(out));
            w[t] = vadd_u8(vget_low_u8(out_before), vget_high_u8(out_before));
        }
        const uint8x8_t n4 = vpadd_u8(vpadd_u8(n[0], n[1]), vpadd_u8(n[2], n[3])), w4 = vpadd_u8(vpadd_u8(w[0], w[1]), vpadd_u8(w[2], w[3]));
        uint8_t *const sum = (uint8_t *)&counts[g];
        vst1_u8(sum, vsub_u8(vld1_u8(sum), vpadd_u8(n4, w4)));
#else
        for (int x = 0; x < GROUP * 16; x++) {
            const int least = above[x] < below[x] ? above[x] : below[x], most = above[x] < below[x] ? below[x] : above[x];
            const int low = least > STEP ? least - STEP : 0, high = most + STEP < 255 ? most + STEP : 255;
            counts[g].own[x / 16] = (uint8_t)(counts[g].own[x / 16] + (own[x] < low || own[x] > high));
            counts[g].woven[x / 16] = (uint8_t)(counts[g].woven[x / 16] + (before[x] < low || before[x] > high));
        }
#endif
    }
}

/* The sum of every 16 pixels of a line. */
static void sum_line(const uint8_t *line, int tiles, int16_t *sum)
{
    for (int t = 0; t < tiles; t++) {
#if COMB_NEON
        const uint16x8_t pairs = vpaddlq_u8(vld1q_u8(line + t * 16));
        uint16x4_t s = vadd_u16(vget_low_u16(pairs), vget_high_u16(pairs));
        s = vpadd_u16(s, s);
        s = vpadd_u16(s, s);
        sum[t] = (int16_t)vget_lane_u16(s, 0);
#else
        int s = 0;
        for (int x = 0; x < 16; x++) s += line[t * 16 + x];
        sum[t] = (int16_t)s;
#endif
    }
}

/* Holds 16 pixels of an odd line between the lines above and below. */
static void hold16(const uint8_t *above, const uint8_t *below, const uint8_t *own, uint8_t *out)
{
#if COMB_NEON
    const uint8x16_t a = vld1q_u8(above), b = vld1q_u8(below);
    vst1q_u8(out, vminq_u8(vmaxq_u8(vld1q_u8(own), vminq_u8(a, b)), vmaxq_u8(a, b)));
#else
    for (int x = 0; x < 16; x++) {
        const uint8_t least = above[x] < below[x] ? above[x] : below[x], most = above[x] < below[x] ? below[x] : above[x];
        out[x] = own[x] < least ? least : own[x] > most ? most : own[x];
    }
#endif
}

/* The tiles whose odd lines are stripes. */
static int count_stripes(const P4CombPicture *now)
{
    const int columns = now->width / P4COMB_TILE_W, rows = now->height / P4COMB_TILE_H;
    int striped = 0;

    for (int r = 0; r < rows; r++) {
        int16_t sums[3][P4COMB_COLUMNS];
        int8_t balance[P4COMB_COLUMNS] = {0};
        const uint8_t *line = now->plane[0] + (size_t)r * P4COMB_TILE_H * now->stride[0];
        const int last = (r + 1) * P4COMB_TILE_H < now->height ? P4COMB_TILE_H : P4COMB_TILE_H - 1;

        sum_line(line, columns, sums[0]);
        for (int y = 1; y < last; y += 2) {
            int16_t *const above = sums[(y / 2) % 2 ? 2 : 0], *const below = sums[(y / 2) % 2 ? 0 : 2];
            sum_line(line + (size_t)y * now->stride[0], columns, sums[1]);
            sum_line(line + (size_t)(y + 1) * now->stride[0], columns, below);
            for (int c = 0; c < columns; c++) {
                const int least = above[c] < below[c] ? above[c] : below[c], most = above[c] < below[c] ? below[c] : above[c];
                balance[c] = (int8_t)(balance[c] + (sums[1][c] > most + STRIPE) - (sums[1][c] < least - STRIPE));
            }
        }
        for (int c = 0; c < columns; c++) striped += abs(balance[c]) >= STRIPES;
    }
    return striped;
}

/* Whether the odd lines of a tile that the test has not read are combed, and those of the picture before are not: a few lines agree by chance. */
static int rest_cured(const P4CombPicture *now, const P4CombPicture *before, int top, int column)
{
    const int stride = now->stride[0], x = column / GROUP * GROUP * P4COMB_TILE_W;
    Counts counts = {{0}, {0}};

    for (int y = top + 1; y < top + P4COMB_TILE_H && y + 1 < now->height; y += 2) {
        const uint8_t *line = now->plane[0] + (size_t)y * stride + x;
        if ((y - top) % TEST_LINES != 1)
            count_line(line - stride, line + stride, line, before->plane[0] + (size_t)y * before->stride[0] + x, 1, &counts);
    }
    const int own = counts.own[column % GROUP], woven = counts.woven[column % GROUP];
    return own >= COMBED_REST && woven * CURE_REST <= own;
}

P4CombKind p4comb_test(const P4CombPicture *now, const P4CombPicture *before)
{
    const int groups = now->width / (GROUP * P4COMB_TILE_W);
    const int stride = now->stride[0];
    int combed = 0, cured = 0, harmed = 0, gain = 0;

    if (now->width > P4COMB_MAX_WIDTH || now->height > P4COMB_MAX_HEIGHT) return P4COMB_NONE;
    for (int top = 0; top < now->height; top += P4COMB_TILE_H) {
        Counts counts[P4COMB_COLUMNS / GROUP] = {{{0}, {0}}};

        for (int y = top + 1; y < top + P4COMB_TILE_H && y + 1 < now->height; y += TEST_LINES) {
            const uint8_t *line = now->plane[0] + (size_t)y * stride;
            count_line(line - stride, line + stride, line, before->plane[0] + (size_t)y * before->stride[0], groups, counts);
        }
        for (int c = 0; c < groups * GROUP; c++) {
            const int own = counts[c / GROUP].own[c % GROUP], woven = counts[c / GROUP].woven[c % GROUP];
            gain += own - woven;
            combed += own >= COMBED;
            cured += own >= COMBED && woven * CURE <= own && (cured >= PROOF || rest_cured(now, before, top, c));
            harmed += woven >= COMBED && own * CURE <= woven;
        }
    }
    if (cured > harmed * CURED_PER_HARMED && gain >= GAIN) return P4COMB_WEAVE;
    return combed >= STRIPED_TILES && count_stripes(now) >= STRIPED_TILES ? P4COMB_FILL : P4COMB_NONE;
}

static void copy_plane(const P4CombPicture *from, int plane, const P4CombPicture *out)
{
    const int width = plane ? (from->width + 1) / 2 : from->width, height = plane ? (from->height + 1) / 2 : from->height;

    for (int y = 0; y < height; y++)
        memcpy(out->plane[plane] + (size_t)y * out->stride[plane], from->plane[plane] + (size_t)y * from->stride[plane], (size_t)width);
}

void p4comb_clean(const P4CombPicture *now, const P4CombPicture *before, int before_combed, P4CombKind kind, const P4CombPicture *out)
{
    const int weave = kind == P4COMB_WEAVE;
    /* The films' colour lines are a mix of both moments. The first combed picture of a pair becomes the moment of the picture before,
     * whose colours are whole. */
    const P4CombPicture *colours = weave && !before_combed ? before : now;

    for (int y = 0; y < now->height; y++) {
        const P4CombPicture *from = weave && y % 2 ? before : now;
        memcpy(out->plane[0] + (size_t)y * out->stride[0], from->plane[0] + (size_t)y * from->stride[0], (size_t)now->width);
    }
    copy_plane(colours, 1, out);
    copy_plane(colours, 2, out);
    if (weave) return;
    for (int y = 1; y + 1 < now->height; y += 2) {
        const uint8_t *line = now->plane[0] + (size_t)y * now->stride[0];
        for (int c = 0; c < now->width / P4COMB_TILE_W; c++) {
            const int x = c * P4COMB_TILE_W;
            hold16(line - now->stride[0] + x, line + now->stride[0] + x, line + x, out->plane[0] + (size_t)y * out->stride[0] + x);
        }
    }
}
