/* Fog computed per vertex: the fragment colour lerp(F, T * C, f), for texel T, vertex colour C, fog colour F and factor f, is
 * T * (C * f) + F * (1 - f): a product and a sum of two vertex outputs. Interpolating C * f is not multiplying the interpolated C and f:
 * over a triangle the two part by the covariance of C and f under the pixel's weights, at most a quarter of the range of C times the range
 * of f there. This bounds that, in levels of 255, from facts of the bucket's triangles found once. */
#ifndef P3GXM_FOG_H
#define P3GXM_FOG_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "cover.h"

/* The most levels a mesh's pixel may move. */
#define GXM_FOG_BEND_MOST 1.0f

/* Over a bucket's triangles, the largest of: the triangle's extent along each axis; that times the range of its prelit colour (the widest
 * channel, 0 to 1); that times the range of each coordinate of its normals. And the least prelit colour per channel. */
typedef struct {
    float extent[3], colour[3], normal[3][3];
    float least[3];
    uint32_t read; /* the triangles it holds for (gxm_fog_bend_more) */
} GxmFogBend;

/* Finite numbers alone, so without gxm_maxf's care for a NaN: the loop below runs over every triangle of a fogged mesh. */
static inline float gxm_fog_most(float a, float b) { return a > b ? a : b; }
static inline float gxm_fog_least(float a, float b) { return a < b ? a : b; }
static inline float gxm_fog_range(float a, float b, float c) { return gxm_fog_most(a, gxm_fog_most(b, c)) - gxm_fog_least(a, gxm_fog_least(b, c)); }

/* Takes in the triangles from b->read up to `to`; b is all 0 before the first. normals and prelit may be NULL: the geometry is not lit, or
 * has no colour of its own. */
static inline void gxm_fog_bend_more(GxmFogBend *b, const uint16_t *indices, uint32_t to, const float *positions, const float *normals, const uint8_t *prelit)
{
    if (b->read == 0)
        for (int c = 0; c < 3; c++) b->least[c] = prelit != NULL ? 1.0f : 0.0f;
    for (; b->read < to; b->read++) {
        const uint32_t t = b->read;
        const uint16_t *v = indices + t * 3u;
        float extent[3], colour = 0.0f;
        for (int a = 0; a < 3; a++) {
            extent[a] = gxm_fog_range(positions[v[0] * 3u + a], positions[v[1] * 3u + a], positions[v[2] * 3u + a]);
            b->extent[a] = gxm_fog_most(b->extent[a], extent[a]);
        }
        for (int c = 0; prelit != NULL && c < 3; c++) {
            const float p[3] = {prelit[v[0] * 4u + c] / 255.0f, prelit[v[1] * 4u + c] / 255.0f, prelit[v[2] * 4u + c] / 255.0f};
            colour = gxm_fog_most(colour, gxm_fog_range(p[0], p[1], p[2]));
            b->least[c] = gxm_fog_least(b->least[c], gxm_fog_least(p[0], gxm_fog_least(p[1], p[2])));
        }
        for (int a = 0; a < 3; a++) {
            b->colour[a] = gxm_fog_most(b->colour[a], colour * extent[a]);
            for (int i = 0; normals != NULL && i < 3; i++) {
                const float range = gxm_fog_range(normals[v[0] * 3u + i], normals[v[1] * 3u + i], normals[v[2] * 3u + i]);
                b->normal[i][a] = gxm_fog_most(b->normal[i][a], range * extent[a]);
            }
        }
    }
}

/* The most levels a pixel of a rigid mesh moves, placed by rows and seen through clip, fogged from clip w start to end, its vertex colour
 * times material. light, when lit: the mesh uniforms u[4] to u[8], the ambient light, then each directional light's direction (p4gl_rigidlight.h)
 * and colour, none negative; the vertex colour is min(prelit + light, 1). NULL: the prelit colour. INFINITY where no bound is known. */
static inline float gxm_fog_bend_levels(const GxmFogBend *b, const float rows[12], const float clip[16], float start, float end,
                                        const float *light, const float material[3])
{
    if (!(end - start > 1e-3f)) return INFINITY;
    float through[3], reach = 0.0f, prelit = 0.0f, facing[2] = {0.0f, 0.0f};
    for (int a = 0; a < 3; a++) {
        through[a] = fabsf(clip[12] * rows[a] + clip[13] * rows[4 + a] + clip[14] * rows[8 + a]) / (end - start);
        reach += through[a] * b->extent[a];
        prelit += through[a] * b->colour[a];
    }
    if (light != NULL) {
        for (int l = 0; l < 2; l++) {
            const float *at = light + 4 + l * 8;
            for (int i = 0; i < 3; i++) {
                const float toward = fabsf(at[0] * rows[i] + at[1] * rows[4 + i] + at[2] * rows[8 + i]); /* in the mesh's own space */
                const float turn = through[0] * b->normal[i][0] + through[1] * b->normal[i][1] + through[2] * b->normal[i][2];
                facing[l] += toward * turn;
            }
        }
    }
    float most = 0.0f;
    for (int c = 0; c < 3; c++) {
        float change = prelit;
        if (light != NULL) {
            for (int l = 0; l < 2; l++)
                if (light[8 + l * 8 + c] > 0.0f) change += light[8 + l * 8 + c] * facing[l];
            change = gxm_minf(change, reach * gxm_maxf(1.0f - (b->least[c] + light[c]), 0.0f)); /* what the light can still add */
        }
        most = gxm_maxf(most, material[c] * change);
    }
    return most * (255.0f / 4.0f) * 1.01f;
}

#endif
