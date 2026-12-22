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
 * channel, 0 to 1); that times the range of each coordinate of its unit normals. And the least prelit colour per channel. */
typedef struct {
    float extent[3], colour[3], normal[3][3];
    float least[3];
} GxmFogBend;

static inline float gxm_fog_range(float a, float b, float c) { return gxm_maxf(a, gxm_maxf(b, c)) - gxm_minf(a, gxm_minf(b, c)); }

/* normals and prelit may be NULL: the geometry is not lit, or has no colour of its own. */
static inline GxmFogBend gxm_fog_bend(const uint16_t *indices, uint32_t triangles, const float *positions, const float *normals, const uint8_t *prelit)
{
    GxmFogBend b;
    memset(&b, 0, sizeof b);
    for (int c = 0; c < 3; c++) b.least[c] = prelit != NULL ? 1.0f : 0.0f;
    for (uint32_t t = 0; t < triangles; t++) {
        const uint16_t *v = indices + t * 3u;
        float extent[3], unit[3][3] = {{0}}, colour = 0.0f;
        for (int a = 0; a < 3; a++) {
            extent[a] = gxm_fog_range(positions[v[0] * 3u + a], positions[v[1] * 3u + a], positions[v[2] * 3u + a]);
            b.extent[a] = gxm_maxf(b.extent[a], extent[a]);
        }
        for (int c = 0; prelit != NULL && c < 3; c++) {
            const float p[3] = {prelit[v[0] * 4u + c] / 255.0f, prelit[v[1] * 4u + c] / 255.0f, prelit[v[2] * 4u + c] / 255.0f};
            colour = gxm_maxf(colour, gxm_fog_range(p[0], p[1], p[2]));
            b.least[c] = gxm_minf(b.least[c], gxm_minf(p[0], gxm_minf(p[1], p[2])));
        }
        for (int k = 0; normals != NULL && k < 3; k++) {
            const float *n = normals + v[k] * 3u;
            const float length2 = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
            const float scale = length2 > 0.0f ? 1.0f / sqrtf(length2) : 0.0f;
            for (int i = 0; i < 3; i++) unit[k][i] = n[i] * scale;
        }
        for (int a = 0; a < 3; a++) {
            b.colour[a] = gxm_maxf(b.colour[a], colour * extent[a]);
            for (int i = 0; i < 3; i++) b.normal[i][a] = gxm_maxf(b.normal[i][a], gxm_fog_range(unit[0][i], unit[1][i], unit[2][i]) * extent[a]);
        }
    }
    return b;
}

/* The most levels a pixel of a rigid mesh moves, placed by rows and seen through clip, fogged from clip w start to end, its vertex colour
 * times material. light, when lit: the mesh uniforms u[4] to u[8], the ambient light, then each directional light's direction and colour,
 * none negative; the vertex colour is min(prelit + light, 1). NULL: the prelit colour, doubled at most (MV_PRELIT_SCALE rounds
 * 255 / 128 of a byte to a byte, which moves two bytes apart by at most twice their difference). INFINITY where no bound is known. */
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
        /* The vertex program's normal is the unit one turned only when the placing scales every way alike. */
        float along[3][3];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) along[i][j] = rows[i] * rows[j] + rows[4 + i] * rows[4 + j] + rows[8 + i] * rows[8 + j];
        const float size2 = along[0][0], slack = 1e-3f * size2;
        const int turned = size2 > 0.0f && fabsf(along[1][1] - size2) <= slack && fabsf(along[2][2] - size2) <= slack &&
                           fabsf(along[0][1]) <= slack && fabsf(along[0][2]) <= slack && fabsf(along[1][2]) <= slack;
        for (int l = 0; l < 2; l++) {
            const float *at = light + 4 + l * 8;
            for (int i = 0; i < 3; i++) {
                const float toward = turned ? fabsf(at[0] * rows[i] + at[1] * rows[4 + i] + at[2] * rows[8 + i]) / sqrtf(size2) : INFINITY;
                const float turn = through[0] * b->normal[i][0] + through[1] * b->normal[i][1] + through[2] * b->normal[i][2];
                if (turn > 0.0f) facing[l] += toward * turn;
            }
        }
    }
    float most = 0.0f;
    for (int c = 0; c < 3; c++) {
        float change = 2.0f * prelit;
        if (light != NULL) {
            change = prelit;
            for (int l = 0; l < 2; l++)
                if (light[8 + l * 8 + c] > 0.0f) change += light[8 + l * 8 + c] * facing[l];
            change = gxm_minf(change, reach * gxm_maxf(1.0f - (b->least[c] + light[c]), 0.0f)); /* what the light can still add */
        }
        most = gxm_maxf(most, material[c] * change);
    }
    return most * (255.0f / 4.0f) * 1.01f;
}

#endif
