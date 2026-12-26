/* Which texels a 2D rectangle reads above 1x (src/render/p4gl_packsample.h), walked along one axis as the rect-cell shaders walk it.
 *
 * A texture pack image must be read at the screen pixel (its detail reaches the screen) and never outside the span between the PS2's first and last sample of
 * the rectangle (a picture cut out of a sheet takes nothing from its neighbour). The game's own pictures keep one sample per PS2 pixel.
 *
 * Build and run (from the repository root):
 *   cc -Isrc/render tools/p3/tests/pack_sample_test.c -lm -o pack_sample_test && ./pack_sample_test */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "p4gl_packsample.h"

static int sFail;

/* p4CellSample() of the header, identity canvas */
static double cellSample(int cell, double view, double native)
{
    return view == native ? cell : (cell + 0.5) * view / native - 0.5;
}

/* the position one screen pixel reads for a rectangle of cells [c0, c1) */
static double position(int pixel, int scale, int c0, int c1, int mode)
{
    double p;

    if (mode == P4GL_UV_PS2_PIXEL) return cellSample(pixel / scale, 640, 640);
    p = (pixel + 0.5) / scale - 0.5;
    if (mode == P4GL_UV_PACK_IMAGE) p = fmin(fmax(p, cellSample(c0, 640, 640)), cellSample(c1 - 1, 640, 640));
    return p;
}

/* A cut-out of `texels` original texels at `u0` of a sheet, drawn over `cells` PS2 pixels; `half` is the game's half-texel offset on its coordinates;
 * the pack image holds `pack` texels per original texel. */
static void rect(const char *name, int scale, int u0, int texels, int cells, double half, int pack, int packImage)
{
    const int c0 = 10, c1 = c0 + cells, mode = p4gl_uv_sampling(0, packImage);
    const double step = (double)texels / cells;
    const double first = u0 + half, last = u0 + half + (cells - 1) * step; /* the PS2's own first and last sample */
    static char read[4096];
    int distinct = 0, outside = 0, notPs2 = 0, inSpan = 0;

    memset(read, 0, sizeof read);
    for (int pixel = c0 * scale; pixel < c1 * scale; pixel++) {
        const double u = u0 + half + (position(pixel, scale, c0, c1, mode) - c0) * step;
        const double ps2 = u0 + half + (cellSample(pixel / scale, 640, 640) - c0) * step;
        const int texel = (int)floor(u * pack + 1e-7);

        if (u < first - 1e-9 || u > last + 1e-9) outside++;
        if (fabs(u - ps2) > 1e-9) notPs2++;
        if (texel >= 0 && texel < 4096 && !read[texel]) read[texel] = 1, distinct++;
    }
    for (int texel = (int)ceil(first * pack); texel <= (int)floor(last * pack); texel++) inSpan++;
    if (!packImage) {
        if (notPs2) sFail = 1, printf("FAIL %s x%d: the game's own picture left the PS2's samples at %d pixels\n", name, scale, notPs2);
        return;
    }
    /* as many of the pack image's texels as the pixels can show */
    {
        const double perPixel = step * pack / scale; /* pack texels between two screen pixels */
        const int want = (int)((perPixel <= 1.0 ? inSpan : inSpan / perPixel) * 0.9);

        if (distinct < want) sFail = 1, printf("FAIL %s x%d: %d texels of the pack image read, %d can be shown\n", name, scale, distinct, want);
    }
    if (outside) sFail = 1, printf("FAIL %s x%d: %d pixels read outside the PS2's own span\n", name, scale, outside);
}

int main(void)
{
    if (p4gl_uv_sampling(1, 0) != P4GL_UV_SCREEN_PIXEL || p4gl_uv_sampling(1, 1) != P4GL_UV_SCREEN_PIXEL)
        sFail = 1, printf("FAIL a frame copy is no longer read at the screen pixel\n");
    for (int scale = 2; scale <= 8; scale++) {
        for (int packImage = 0; packImage <= 1; packImage++) {
            rect("1:1 cut-out, half-texel coordinates", scale, 40, 32, 32, 0.5, 4, packImage);
            rect("1:1 cut-out, whole coordinates", scale, 40, 32, 32, 0.0, 4, packImage);
            rect("window edge stretched", scale, 40, 4, 40, 0.5, 4, packImage);
            rect("picture drawn smaller", scale, 0, 512, 448, 0.0, 4, packImage);
        }
    }
    printf("%s\n", sFail ? "pack_sample_test: FAILED" : "pack_sample_test: all checks passed");
    return sFail;
}
