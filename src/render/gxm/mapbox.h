/* Where a triangle can show a clamped texture whose edge texels have alpha 0 (the field's shadow maps): the part of it with UV in 0..1.
 * Every other fragment samples an edge texel. Apart from gxm.c so that a host test reaches it (tools/p3/tests/gxm_mapbox_test.c). */
#ifndef P3_GXM_MAPBOX_H
#define P3_GXM_MAPBOX_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "cover.h"

#define GXM_MAPBOX_TILE 32 /* the region clip works in whole tiles */

typedef struct { float pos[4], uv[2]; } GxmMapPoint;

/* `in` cut to the half where coordinate `axis` of uv is at least 0 (sign 1) or at most 1 (sign -1). Position and UV are both linear over the
 * triangle in clip space. */
static inline int gxm_map_cut(const GxmMapPoint *in, int count, int axis, float sign, GxmMapPoint *out)
{
    const float edge = sign > 0.0f ? 0.0f : 1.0f;
    int n = 0;
    for (int i = 0; i < count; i++) {
        const GxmMapPoint *a = &in[(i + count - 1) % count], *b = &in[i];
        const float da = (a->uv[axis] - edge) * sign, db = (b->uv[axis] - edge) * sign;
        if ((da >= 0.0f) != (db >= 0.0f)) {
            const float t = da / (da - db);
            for (int k = 0; k < 4; k++) out[n].pos[k] = a->pos[k] + t * (b->pos[k] - a->pos[k]);
            for (int k = 0; k < 2; k++) out[n].uv[k] = a->uv[k] + t * (b->uv[k] - a->uv[k]);
            out[n++].uv[axis] = edge;
        }
        if (db >= 0.0f) out[n++] = *b;
    }
    return n;
}

/* Grows box (x0, y0, x1, y1, ends exclusive, whole tiles; the ends may pass the target's) by the triangle's part with UV in 0..1 on a
 * width x height target, with a pixel to spare. A part reaching w 0 may be anywhere: the whole target. Start from an empty box, x0 y0
 * at the target's size and x1 y1 at 0. */
static inline void gxm_map_box(const GxmMapPoint triangle[3], unsigned width, unsigned height, uint16_t box[4])
{
    GxmMapPoint a[8], b[8];
    memcpy(a, triangle, 3 * sizeof *a);
    int count = gxm_map_cut(a, 3, 0, 1.0f, b);
    count = gxm_map_cut(b, count, 0, -1.0f, a);
    count = gxm_map_cut(a, count, 1, 1.0f, b);
    count = gxm_map_cut(b, count, 1, -1.0f, a);
    const float size[2] = {(float)width, (float)height};
    for (int i = 0; i < count; i++) {
        const float *p = a[i].pos;
        const float at[2] = {(p[0] / p[3] + 1.0f) * 0.5f * size[0], (1.0f - p[1] / p[3]) * 0.5f * size[1]};
        if (!(p[3] > 1e-3f) || !isfinite(at[0] + at[1])) {
            box[0] = box[1] = 0;
            box[2] = (uint16_t)width;
            box[3] = (uint16_t)height;
            return;
        }
        for (int k = 0; k < 2; k++) {
            const float lo = gxm_minf(gxm_maxf(gxm_floorf(at[k]) - 1.0f, 0.0f), size[k]), hi = gxm_minf(gxm_maxf(gxm_ceilf(at[k]) + 1.0f, 0.0f), size[k]);
            const unsigned first = (unsigned)lo & ~(GXM_MAPBOX_TILE - 1u), end = ((unsigned)hi + GXM_MAPBOX_TILE - 1u) & ~(GXM_MAPBOX_TILE - 1u);
            if (first < box[k]) box[k] = (uint16_t)first;
            if (end > box[k + 2]) box[k + 2] = (uint16_t)end;
        }
    }
}

#endif
