/* The texel a picture of the minimap (smap.h) shows at each GS pixel, for a renderer that samples between GS pixels (draw_packet.c, p4gl_im2d.c). */
#ifndef P3_FRONT_SMAP_UV_H
#define P3_FRONT_SMAP_UV_H

#include <math.h>
#include <stdint.h>
#include "../p4gl.h"

/* The four corners of a picture drawn a texel a GS pixel, along the axes. The GS samples a pixel at its whole coordinate, from a corner cut
 * to 1/16 pixel, so every pixel lies the same part of a texel past a texel's boundary: none for a cell tile, any for a floor picture, which
 * follows the hero. On the boundary itself S = u * q, rounded toward zero, falls below it unless q is a power of two, and the pixel
 * shows the texel before (retail in PCSX2: on Thebel 2F an upright tile and a turned one meet without an overlap, and an upright tile's first
 * column is empty). The corners' own products say nothing: smap/s034_014 has v 0 and 1, both exact, and shows the texel before too.
 * On a target larger than the canvas a GS pixel's screen pixels are sampled up to half a GS pixel before its sample and less than half after
 * (gxm/im2d.h): the middle of the GS's texel at the GS's sample puts them all inside that texel. The 1/64 keeps a sample at the GS pixel's
 * own edge in it: on 960x544 no other sample is nearer than 1/17 to an edge. bias: the texels the renderer's shader adds itself. */
static inline void smap_uv(P4Sky2Vertex v[4], float texelsU, float texelsV, float bias)
{
    int exponent;
    const int inexact = frexpf(v[0].recipZ, &exponent) != 0.5f;

    for (int axis = 0; axis < 2; axis++) {
        const float texels = axis ? texelsV : texelsU, first = axis ? v[0].v : v[0].u;
        float direction = 1.0f, corner = 0.0f;

        for (int i = 0; i < 4; i++) {
            const float c = axis ? v[i].v : v[i].u, x = v[i].x - v[0].x, y = v[i].y - v[0].y;

            /* A quarter turn makes the coordinate follow one screen axis alone; the edge along that axis gives its direction. */
            if (c != first && (x == 0.0f || y == 0.0f)) {
                direction = (c - first) * (x + y) < 0.0f ? -1.0f : 1.0f;
                corner = y == 0.0f ? v[0].x : v[0].y;
            }
        }
        const float at = first * texels - direction * floorf(corner * 16.0f) / 16.0f, past = at - floorf(at);
        const float shift = (past == 0.0f && inexact ? -0.5f : 0.5f - past) + direction / 64.0f - bias;
        for (int i = 0; i < 4; i++) *(axis ? &v[i].v : &v[i].u) += shift / texels;
    }
}

#endif
