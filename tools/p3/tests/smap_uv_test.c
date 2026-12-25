/* A minimap cell tile on the Vita's 960x544 shows, at every screen pixel, the texel the GS shows at that GS pixel: with inexact u * q the
 * one before the boundary (front/smap_uv.h), in all four quarter turns, for a one-cell and a two-by-two tile.
 *   cc -std=gnu11 -Isrc/render -Isrc/render/gxm -Iinclude tools/p3/tests/smap_uv_test.c -lm -o smap && ./smap */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "front/smap_uv.h"
#include "im2d.h"

static unsigned long pixels, wrong;

static void tile(int size, float u0, float u1, float texels, int turn, float q, int x0, int y0)
{
    /* The corner (0 0, 1 0, 0 1, 1 1 in UV) at each screen corner, as Y_Misc_UpdateTmxDispProcTask places them. */
    static const int at[4][4] = {{0, 1, 2, 3}, {2, 0, 3, 1}, {3, 2, 1, 0}, {1, 3, 0, 2}};
    P4Sky2Vertex v[4];
    memset(v, 0, sizeof v);
    for (int i = 0; i < 4; i++) {
        v[i].x = (float)(x0 + (at[turn][i] & 1) * size), v[i].y = (float)(y0 + (at[turn][i] >> 1) * size);
        v[i].u = i & 1 ? u1 : u0, v[i].v = i & 2 ? u1 : u0, v[i].recipZ = q;
    }
    const P4Sky2Vertex was[4] = {v[0], v[1], v[2], v[3]};
    const int inexact = (double)(float)((double)u1 * q) != (double)u1 * q || (double)(float)((double)u0 * q) != (double)u0 * q;
    smap_uv(v, 4, texels, texels);

    static const uint16_t order[4] = {0, 1, 2, 3};
    static const float white[4] = {1, 1, 1, 1};
    const GxmCanvas canvas = gxm_canvas(640.0f, 448.0f, 960, 544);
    GxmImVertex out[4];
    _Alignas(16) uint8_t scratch[4 * (sizeof(GxmImField) + 1)];
    gxm_im2d_vertices(out, (const uint8_t *)v, sizeof *v, 4, order, 4, GXM_IM_STRIP, 1, &canvas, white, scratch);
    for (int py = 0; py < 544; py++) {
        const int cy = (int)((2 * py + 1) * 448 / (2 * 544));
        if (cy < y0 || cy >= y0 + size) continue;
        for (int px = 0; px < 960; px++) {
            const int cx = (int)((2 * px + 1) * 640 / (2 * 960));
            if (cx < x0 || cx >= x0 + size) continue;
            const double nx = (px + 0.5) / 480.0 - 1.0, ny = 1.0 - (py + 0.5) / 272.0;
            for (int axis = 0; axis < 2; axis++) {
                /* The coordinate is linear in x and y: 0 and 1 share a side, as do 0 and 2. */
                const double ax = out[1].pos[0] - out[0].pos[0], ay = out[1].pos[1] - out[0].pos[1], bx = out[2].pos[0] - out[0].pos[0],
                             by = out[2].pos[1] - out[0].pos[1], det = ax * by - ay * bx, dx = nx - out[0].pos[0], dy = ny - out[0].pos[1];
                const double s = (dx * by - dy * bx) / det, t = (dy * ax - dx * ay) / det;
                const double shown = (out[0].uv[axis] + s * (out[1].uv[axis] - out[0].uv[axis]) + t * (out[2].uv[axis] - out[0].uv[axis])) * texels;
                const int alongX = was[axis ? 2 : 1].x != was[0].x;
                const double from = alongX ? was[0].x : was[0].y, to = alongX ? was[axis ? 2 : 1].x : was[axis ? 2 : 1].y;
                const double gs = (u0 + ((alongX ? cx : cy) - from) / (to - from) * (u1 - u0)) * texels;
                pixels++;
                wrong += (int)floor(shown) != (int)lround(gs) - inexact;
            }
        }
    }
}

int main(void)
{
    static const float q[2] = {1.0f / 10.0f, 0.5f}; /* 10: the game's near plane, inexact; 0.5: exact */
    for (int k = 0; k < 2; k++)
        for (int turn = 0; turn < 4; turn++)
            for (int at = 0; at < 34; at++) {
                tile(0x13, 0.03125f, 0.625f, 32.0f, turn, q[k], 40 + at, 300 + at);
                tile(0x25, 0.015625f, 0.59375f, 64.0f, turn, q[k], 40 + at, 300 + at);
            }
    printf("smap_uv: %lu of %lu samples show another texel than the GS\n", wrong, pixels);
    return wrong != 0;
}
