/* cc -std=c11 -O2 -Wall -Wextra -Werror -Isrc/render/gxm tools/p3/tests/gxm_lastframe_test.c -lm -o gxm_lastframe_test && ./gxm_lastframe_test
 * The blur at the start of a battle, fed back flip after flip as the captures of encounter 0x1b4 draw it: the frame presented last, then
 * itself 1.025 times as large by an alpha of 24, then added by an alpha of 5 (RenderWare bytes). The GS's integers against lastframe.h's
 * offsets under each way a Vita may blend: the colour as a float or as a byte, its two products rounded together or each on its own. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "lastframe.h"

enum { SIZE = 512, FLIPS = 40 };
enum { FLOATS, BYTES, PRODUCTS, WAYS };

static double level(double v) { return v <= 0.0 ? 0.0 : v >= 255.0 ? 255.0 : floor(v + 0.5); }

/* One channel of a pixel: s blended onto d by GS ALPHA 0x44, or 0x48 when added. */
static int gs(int s, int d, int alpha, int added)
{
    const int out = ((added ? s : s - d) * (alpha * 128 / 255) >> 7) + d;
    return out > 255 ? 255 : out;
}

static int vita(double s, int d, int alpha, int added, int way)
{
    float a = (float)alpha / 255.0f;
    const double offset = gxm_last_frame_offset(&a) * 255.0;
    double by = a, from = fmax(s + offset, 0.0);
    if (way != FLOATS) from = level(from), by = level(by * 255.0) / 255.0;
    const double source = from * by, kept = added ? d : d * (1.0 - by);
    return (int)level(way == PRODUCTS ? level(source) + level(kept) : source + kept);
}

/* A row across the picture: flat parts of every level, edges, and fine stripes. */
static int picture(int x) { return x % 64 < 32 ? x / 2 : x % 64 < 48 ? 255 - x / 2 : (x * 37) & 255; }

/* The row after the flips; way -1 is the GS. */
static void blur(int *row, int way)
{
    int next[SIZE];
    for (int x = 0; x < SIZE; x++) row[x] = picture(x);
    for (int flip = 0; flip < FLIPS; flip++) {
        for (int x = 0; x < SIZE; x++) {
            const double at = (x + 0.5 - SIZE / 2) / 1.025 + SIZE / 2 - 0.5;
            const int left = (int)at, sixteenths = (int)((at - left) * 16.0), right = left + 1 < SIZE ? left + 1 : left;
            if (way < 0) {
                const int s = row[left] + ((row[right] - row[left]) * sixteenths >> 4);
                next[x] = gs(s, gs(s, row[x], 24, 0), 5, 1);
            } else {
                const double s = row[left] + (row[right] - row[left]) * (at - left);
                next[x] = vita(s, vita(s, row[x], 24, 0, way), 5, 1, way);
            }
        }
        for (int x = 0; x < SIZE; x++) row[x] = next[x];
    }
}

int main(void)
{
    /* a frame blended onto itself stays as it is, whatever the alpha, as the GS leaves it */
    for (int alpha = 0; alpha < 256; alpha++)
        for (int c = 0; c < 256; c++) {
            assert(gs(c, c, alpha, 0) == c);
            for (int way = FLOATS; way <= BYTES; way++) assert(vita(c, c, alpha, 0, way) == c);
        }
    /* no blend is brighter than the GS's by more than the level its rounding can add */
    for (int alpha = 0; alpha < 256; alpha++)
        for (int s = 0; s < 256; s++)
            for (int d = 0; d < 256; d += 5)
                for (int added = 0; added < 2; added++) assert(abs(vita(s, d, alpha, added, FLOATS) - gs(s, d, alpha, added)) <= 1);

    int original[SIZE], row[SIZE];
    blur(original, -1);
    for (int way = FLOATS; way < WAYS; way++) {
        double off = 0.0, bias = 0.0;
        blur(row, way);
        for (int x = 0; x < SIZE; x++) off += abs(row[x] - original[x]), bias += row[x] - original[x];
        off /= SIZE, bias /= SIZE;
        printf("gxm_lastframe_test: after %d flips, blend %d: %.1f levels from the GS's, %+.1f on average\n", FLIPS, way, off, bias);
        assert(off < (way == PRODUCTS ? 12.0 : 5.0) && fabs(bias) < 5.0);
    }
    return 0;
}
