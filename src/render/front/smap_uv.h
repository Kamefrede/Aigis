/* The texel a minimap cell tile shows at each GS pixel, for a renderer that samples between GS pixels (draw_packet.c). */
#ifndef P3_FRONT_SMAP_UV_H
#define P3_FRONT_SMAP_UV_H

#include <stdint.h>
#include "../p4gl.h"

/* A tile draws one texel a GS pixel, whole pixels and whole texels, so the GS samples every pixel on a texel's boundary: S = u * q, rounded
 * toward zero, falls below it where a product of the axis is inexact and the pixel shows the texel before (p4gl_im2d.c im2d_gs_nearest_uv,
 * which has the retail evidence), else the texel after. On a target larger than the canvas a GS pixel's screen pixels are sampled up to
 * half a GS pixel before its sample and less than half after (gxm/im2d.h), so half a texel puts them all inside that one texel. The
 * 1/64 keeps a sample at the GS pixel's own edge in it: on 960x544 no other sample is nearer than 1/17 to an edge. */
static inline void smap_uv(P4Sky2Vertex *v, int32_t n, float texelsU, float texelsV)
{
    for (int axis = 0; axis < 2; axis++) {
        const float texels = axis ? texelsV : texelsU;
        int inexact = 0, falls = 0;

        for (int32_t i = 0; i < n; i++) {
            const float c = axis ? v[i].v : v[i].u;
            const double product = (double)c * (double)v[i].recipZ;

            inexact |= (double)(float)product != product;
            for (int32_t k = 0; k < i; k++) {
                const float along = c - (axis ? v[k].v : v[k].u), x = v[i].x - v[k].x, y = v[i].y - v[k].y;

                /* A quarter turn makes the coordinate follow one screen axis alone; an edge along that axis gives its direction. */
                falls |= along != 0.0f && (x == 0.0f || y == 0.0f) && along * (x + y) < 0.0f;
            }
        }
        const float shift = (inexact ? -0.5f : 0.5f) + (falls ? -1.0f : 1.0f) / 64.0f;
        for (int32_t i = 0; i < n; i++) *(axis ? &v[i].v : &v[i].u) += shift / texels;
    }
}

#endif
