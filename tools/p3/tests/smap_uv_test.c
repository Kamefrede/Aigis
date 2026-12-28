/* A picture of the minimap on the Vita's 960x544 shows, at every screen pixel, the texel the GS shows at that GS pixel (front/smap_uv.h):
 * a cell tile, on whole pixels, in all four quarter turns, for one cell and two by two; and a floor picture at each part of a pixel.
 *   cc -std=gnu11 -Isrc/render -Isrc/render/gxm -Iinclude tools/p3/tests/smap_uv_test.c -lm -o smap && ./smap */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "front/smap_uv.h"
#include "im2d.h"

static unsigned long pixels, wrong;

/* The GS's texel, in whole numbers of 1/16 texel: from the corner cut to 1/16 pixel to the whole pixel, and on a boundary the texel before
 * when q is no power of two. */
static int gs_texel(float from, float to, float t0, float t1, int pixel, int inexact)
{
    const int start = (int)floorf(from * 16.0f), length = (int)floorf(to * 16.0f) - start, texels = (int)lroundf((t1 - t0) * 16.0f);
    const int at = (int)lroundf(t0 * 16.0f) + (length == texels ? 1 : -1) * (pixel * 16 - start);
    return (int)floor(at / 16.0) - (inexact && at % 16 == 0);
}

static void tile(int width, int height, float u0, float v0, float u1, float v1, float texelsU, float texelsV, int turn, float q, int inexact, float x0, float y0)
{
    /* The corner (0 0, 1 0, 0 1, 1 1 in UV) at each screen corner, as Y_Misc_UpdateTmxDispProcTask places them. */
    static const int at[4][4] = {{0, 1, 2, 3}, {2, 0, 3, 1}, {3, 2, 1, 0}, {1, 3, 0, 2}};
    P4Sky2Vertex v[4];
    memset(v, 0, sizeof v);
    for (int i = 0; i < 4; i++) {
        v[i].x = x0 + (float)((at[turn][i] & 1) * width), v[i].y = y0 + (float)((at[turn][i] >> 1) * height);
        v[i].u = i & 1 ? u1 : u0, v[i].v = i & 2 ? v1 : v0, v[i].recipZ = q;
    }
    const P4Sky2Vertex was[4] = {v[0], v[1], v[2], v[3]};
    smap_uv(v, texelsU, texelsV, 0.0f);

    static const uint16_t order[4] = {0, 1, 2, 3};
    static const float white[4] = {1, 1, 1, 1};
    const GxmCanvas canvas = gxm_canvas(640.0f, 448.0f, 960, 544);
    GxmImVertex out[4];
    _Alignas(16) uint8_t scratch[4 * (sizeof(GxmImField) + 1)];
    gxm_im2d_vertices(out, (const uint8_t *)v, sizeof *v, 4, order, 4, GXM_IM_STRIP, 1, &canvas, white, scratch);
    const float left = floorf(x0 * 16.0f) / 16.0f, top = floorf(y0 * 16.0f) / 16.0f;
    for (int py = 0; py < 544; py++) {
        const int cy = (int)((2 * py + 1) * 448 / (2 * 544));
        if ((float)cy < top || (float)cy >= top + (float)height) continue;
        for (int px = 0; px < 960; px++) {
            const int cx = (int)((2 * px + 1) * 640 / (2 * 960));
            if ((float)cx < left || (float)cx >= left + (float)width) continue;
            const double nx = (px + 0.5) / 480.0 - 1.0, ny = 1.0 - (py + 0.5) / 272.0;
            for (int axis = 0; axis < 2; axis++) {
                const float texels = axis ? texelsV : texelsU;
                /* The coordinate is linear in x and y: 0 and 1 share a side, as do 0 and 2. */
                const double ax = out[1].pos[0] - out[0].pos[0], ay = out[1].pos[1] - out[0].pos[1], bx = out[2].pos[0] - out[0].pos[0],
                             by = out[2].pos[1] - out[0].pos[1], det = ax * by - ay * bx, dx = nx - out[0].pos[0], dy = ny - out[0].pos[1];
                const double s = (dx * by - dy * bx) / det, t = (dy * ax - dx * ay) / det;
                const double shown = (out[0].uv[axis] + s * (out[1].uv[axis] - out[0].uv[axis]) + t * (out[2].uv[axis] - out[0].uv[axis])) * texels;
                const P4Sky2Vertex *a = &was[0], *b = &was[axis ? 2 : 1];
                const int alongX = b->x != a->x;
                const int gs = gs_texel(alongX ? a->x : a->y, alongX ? b->x : b->y, (axis ? a->v : a->u) * texels, (axis ? b->v : b->u) * texels,
                                        alongX ? cx : cy, inexact);
                pixels++;
                wrong += (int)floor(shown) != gs;
            }
        }
    }
}

int main(void)
{
    static const float q[2] = {1.0f / 10.0f, 0.5f}; /* 10: the game's near plane, inexact; 0.5: exact */
    for (int k = 0; k < 2; k++) {
        for (int turn = 0; turn < 4; turn++)
            for (int at = 0; at < 34; at++) {
                tile(0x13, 0x13, 0.03125f, 0.03125f, 0.625f, 0.625f, 32.0f, 32.0f, turn, q[k], !k, (float)(40 + at), (float)(300 + at));
                tile(0x25, 0x25, 0.015625f, 0.015625f, 0.59375f, 0.59375f, 64.0f, 64.0f, turn, q[k], !k, (float)(40 + at), (float)(300 + at));
            }
        for (int part = 0; part < 64; part++) { /* finer than the GS's 1/16, which cuts them */
            const float x = 41.0f + (float)part / 64.0f, y = 303.0f + (float)(part * 5 % 64) / 64.0f;
            tile(107, 115, 0.0f, 0.0f, 107.0f / 128.0f, 115.0f / 128.0f, 128.0f, 128.0f, 0, q[k], !k, x, y);
            tile(36, 32, 0.0f, 0.0f, 36.0f / 32.0f, 1.0f, 32.0f, 32.0f, 0, q[k], !k, x, y); /* smap/s034_014: v's corners are exact */
        }
    }
    printf("smap_uv: %lu of %lu samples show another texel than the GS\n", wrong, pixels);
    return wrong != 0;
}
