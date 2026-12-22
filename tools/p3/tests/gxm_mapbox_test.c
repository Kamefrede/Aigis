/* gxm_mapbox_test: every pixel of random triangles whose UV lies in 0..1 is inside gxm_map_box's box, the box is whole tiles, and it is
 * small when the map is.
 *   cc -std=c11 -O2 tools/p3/tests/gxm_mapbox_test.c -lm -o /tmp/t && /tmp/t */
#include <stdio.h>
#include <stdlib.h>

#include "../../../src/render/gxm/mapbox.h"

#define W 960
#define H 544

static float between(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }

/* 1 when the triangle shows UV 0..1 at the pixel centre: solves for the weights there, homogeneous (w may be negative at a vertex). */
static int shows(const GxmMapPoint t[3], int x, int y)
{
    const double nx = (x + 0.5) / W * 2.0 - 1.0, ny = 1.0 - (y + 0.5) / H * 2.0;
    double e[3][2], c[3], u = 0, v = 0, w = 0, sum = 0;
    for (int k = 0; k < 3; k++) {
        e[k][0] = t[k].pos[0] - nx * t[k].pos[3];
        e[k][1] = t[k].pos[1] - ny * t[k].pos[3];
    }
    for (int k = 0; k < 3; k++) {
        const double *p = e[(k + 1) % 3], *q = e[(k + 2) % 3];
        c[k] = p[0] * q[1] - p[1] * q[0];
        sum += c[k];
    }
    if (sum == 0) return 0;
    for (int k = 0; k < 3; k++) {
        c[k] /= sum;
        if (c[k] < 0) return 0;
        u += c[k] * t[k].uv[0];
        v += c[k] * t[k].uv[1];
        w += c[k] * t[k].pos[3];
    }
    return w > 0 && u >= 0 && u <= 1 && v >= 0 && v <= 1;
}

static int failures;

static void check(const GxmMapPoint t[3], long *shown, long *boxed)
{
    uint16_t box[4] = {W, H, 0, 0};
    gxm_map_box(t, W, H, box);
    if ((box[0] | box[1]) % 32 != 0 || (box[2] % 32 != 0 && box[2] != W) || (box[3] % 32 != 0 && box[3] != H)) {
        printf("not whole tiles: %u %u %u %u\n", box[0], box[1], box[2], box[3]);
        failures++;
    }
    if (box[2] > box[0]) *boxed += (long)(box[2] - box[0]) * (box[3] - box[1]);
    for (int y = 0; y < H; y += 3)
        for (int x = 0; x < W; x += 3) {
            if (!shows(t, x, y)) continue;
            *shown += 9;
            if (x >= box[0] && x < box[2] && y >= box[1] && y < box[3]) continue;
            if (failures++ < 5) printf("pixel %d %d shows the map outside %u %u %u %u\n", x, y, box[0], box[1], box[2], box[3]);
        }
}

int main(void)
{
    long shown = 0, boxed = 0;
    srand(7);
    for (int i = 0; i < 400; i++) {
        GxmMapPoint t[3];
        const float reach = i % 2 ? 6.0f : 1.5f, near = i % 4 < 2 ? 0.2f : -40.0f;
        for (int k = 0; k < 3; k++) {
            t[k].pos[3] = between(near, 100.0f);
            for (int a = 0; a < 3; a++) t[k].pos[a] = between(-2.0f, 2.0f) * fabsf(t[k].pos[3]);
            for (int a = 0; a < 2; a++) t[k].uv[a] = between(-reach, reach);
        }
        long own = 0, area = 0;
        check(t, &own, &area);
        shown += own;
        boxed += area;
    }
    if (shown == 0) printf("no triangle showed the map\n"), failures++;
    /* l-abyss-1020's plane under one character: 180 k pixels, 38 k in the box around its map. */
    const GxmMapPoint plane[3] = {{{33901.1641f, -2353.9336f, -100.0f, 100.0f}, {59.547f, -12.9686f}},
                                  {{33929.6836f, 20235.0996f, 18554.9023f, 18344.9062f}, {32.8135f, -58.6059f}},
                                  {{-4086.0312f, -2353.9297f, -99.9961f, 100.002f}, {-4.9936f, 5.935f}}};
    long own = 0, area = 0;
    check(plane, &own, &area);
    printf("the capture's plane: %ld pixels show the map, %ld in its box\n", own, area);
    if (own == 0 || area > 100000) printf("the box is not small\n"), failures++;
    printf(failures ? "gxm_mapbox_test: %d failed\n" : "gxm_mapbox_test: ok\n", failures);
    return failures != 0;
}
