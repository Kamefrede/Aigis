/* The GS interpolates a vertex colour straight across the screen, and only the texture coordinates (STQ) in perspective; the SGX interpolates
 * both in perspective. Over a triangle that runs away from the eye the two part: the school gate's sun beams, whose near end has alpha 0 and
 * whose far end is up to forty times as deep, showed their texture's rainbow over half the screen. A mesh whose colour parts by more than
 * GXM_GOURAUD_BEND_MOST levels is therefore projected on the CPU: cut at the near plane as the front half cuts it (p4gl_atomic.c
 * clip_near_prepare), then divided by w, so that everything goes straight, with the texture coordinates over w and 1 / w beside them for the
 * texture unit to divide. */
#ifndef P3_GXM_GOURAUD_H
#define P3_GXM_GOURAUD_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "im2d.h"

/* The most levels of 255 a mesh's colour may part from the GS's and still be drawn in perspective. A beam parts by 44 to 105. The wide soft
 * lights under this (a floor's glow, 9) change by no more than their own shading and would each cost the CPU their vertices. */
#define GXM_GOURAUD_BEND_MOST 16.0f

/* The most triangles of a mesh drawn so: the beams have 20 to 36, the full moon's shade 119. */
#define GXM_GOURAUD_TRIANGLES 128
/* What a triangle becomes at most: cut at the near plane, two. */
#define GXM_GOURAUD_CORNERS 6

/* The largest distance, as a share of the colour's range, between a colour gone straight across the screen and one in perspective, along a
 * side whose ends are `near` and `far` deep. */
static inline float gxm_gouraud_share(float near, float far)
{
    const float a = sqrtf(near), b = sqrtf(far);
    return (b - a) / (b + a);
}

#ifdef __ARM_NEON
static inline uint8x8_t gxm_gouraud_colour(const uint8_t *prelit, uint32_t vertex)
{
    return vreinterpret_u8_u32(vld1_dup_u32((const uint32_t *)(const void *)(prelit + vertex * 4u)));
}
#endif

/* The widest range of a channel, alpha too, over one of the triangles, 0 to 1; prelit NULL: the geometry has no colours. */
static inline float gxm_gouraud_range(const uint16_t *indices, uint32_t triangles, const uint8_t *prelit)
{
#ifdef __ARM_NEON
    uint8x8_t widest = vdup_n_u8(0);
    for (uint32_t t = 0; prelit != NULL && t < triangles; t++) {
        const uint8x8_t a = gxm_gouraud_colour(prelit, indices[t * 3u]), b = gxm_gouraud_colour(prelit, indices[t * 3u + 1u]),
                        c = gxm_gouraud_colour(prelit, indices[t * 3u + 2u]);
        widest = vmax_u8(widest, vsub_u8(vmax_u8(vmax_u8(a, b), c), vmin_u8(vmin_u8(a, b), c)));
    }
    uint8_t channel[8];
    vst1_u8(channel, widest);
    int most = 0;
    for (int i = 0; i < 4; i++) most = channel[i] > most ? channel[i] : most;
#else
    int most = 0;
    for (uint32_t t = 0; prelit != NULL && t < triangles; t++) {
        const uint8_t *a = prelit + indices[t * 3u] * 4u, *b = prelit + indices[t * 3u + 1u] * 4u, *c = prelit + indices[t * 3u + 2u] * 4u;
        for (int i = 0; i < 4; i++) {
            const int high = a[i] > b[i] ? (a[i] > c[i] ? a[i] : c[i]) : (b[i] > c[i] ? b[i] : c[i]);
            const int low = a[i] < b[i] ? (a[i] < c[i] ? a[i] : c[i]) : (b[i] < c[i] ? b[i] : c[i]);
            if (high - low > most) most = high - low;
        }
    }
#endif
    return (float)most / 255.0f;
}

/* 1 when a side of the triangle may part by more than `most`, each side held against its own depths and step of colour: for the few whose widest step of colour lies along another side than the deepest. */
static inline int gxm_gouraud_side_bends(const uint8_t *const colour[3], const float w[3], float scale, float step, float most)
{
    for (int k = 0; k < 3; k++) {
        const int n = k == 2 ? 0 : k + 1;
        int range = 0;
        for (int i = 0; i < 4; i++) {
            const int apart = abs(colour[k][i] - colour[n][i]);
            range = apart > range ? apart : range;
        }
        const float near = w[k] < w[n] ? w[k] : w[n], far = w[k] < w[n] ? w[n] : w[k];
        if (((float)range * scale / 255.0f + step) * gxm_gouraud_share(near, far) > most) return 1;
    }
    return 0;
}

/* 0 when no triangle can part by more than GXM_GOURAUD_BEND_MOST levels, seen from its corners' depths alone: a colour parts by at most the
 * triangle's range times gxm_gouraud_share of its nearest and farthest corners, and what the near plane leaves of it lies between them.
 * `depth` is the clip matrix's w row over a position, `front` its z row and w row together, `range` the most a channel spans over a triangle,
 * 0 to 1; prelit, when two colours part by at most `scale` times the vertices' own and `step`, tells each side's of a triangle not cut. 1 for a triangle not wholly in front of the eye. */
static inline int gxm_gouraud_may_bend(const uint16_t *indices, uint32_t triangles, const float *positions, const float depth[4], const float front[4],
                                       float range, const uint8_t *prelit, float scale, float step)
{
    const float most = GXM_GOURAUD_BEND_MOST * 0.999f / 255.0f; /* the depths are rounded, and so are the levels they are held against */
    if (range <= most) return 0;
    const float share = most / range, apart = (1.0f + share) / (1.0f - share), times = apart * apart; /* gxm_gouraud_share without its roots */
    for (uint32_t t = 0; t < triangles; t++, indices += 3) {
        const float *a = positions + indices[0] * 3u, *b = positions + indices[1] * 3u, *c = positions + indices[2] * 3u;
        const float p = depth[0] * a[0] + depth[1] * a[1] + depth[2] * a[2] + depth[3];
        const float q = depth[0] * b[0] + depth[1] * b[1] + depth[2] * b[2] + depth[3];
        const float r = depth[0] * c[0] + depth[1] * c[1] + depth[2] * c[2] + depth[3];
        const float low = p < q ? p : q, high = p < q ? q : p, near = low < r ? low : r, far = high > r ? high : r;
        if (!(near > 0.0f)) return 1;
        if (far <= near * times) continue;
        if (prelit == NULL) return 1;
        const float *const corner[3] = {a, b, c};
        const uint8_t *const colour[3] = {prelit + indices[0] * 4u, prelit + indices[1] * 4u, prelit + indices[2] * 4u};
        for (int k = 0; k < 3; k++) /* the near plane may cut it: that makes a side of its own */
            if (!(front[0] * corner[k][0] + front[1] * corner[k][1] + front[2] * corner[k][2] + front[3] > 1e-4f * far)) return 1;
        if (gxm_gouraud_side_bends(colour, (const float[3]){p, q, r}, scale, step, most)) return 1;
    }
    return 0;
}

/* The levels a triangle's colour parts by, its corners in front of the eye. */
static inline float gxm_gouraud_bend(const GxmImVertex *a, const GxmImVertex *b, const GxmImVertex *c)
{
    const GxmImVertex *corner[4] = {a, b, c, a};
    float most = 0.0f;
    for (int k = 0; k < 3; k++) {
        const GxmImVertex *p = corner[k], *q = corner[k + 1];
        float range = 0.0f;
        for (int i = 0; i < 4; i++) range = gxm_maxf(range, fabsf(p->col[i] - q->col[i]));
        if (range * 255.0f <= most) continue;
        most = gxm_maxf(most, 255.0f * range * gxm_gouraud_share(gxm_minf(p->pos[3], q->pos[3]), gxm_maxf(p->pos[3], q->pos[3])));
    }
    return most;
}

/* A clip-space triangle's part in front of the near plane (z = -w) as triangles; returns its corners, 0, 3 or 6. A cut side is always walked
 * from its end in front, so two triangles that share it are cut at the same point. */
static inline int gxm_gouraud_near(const GxmImVertex *a, const GxmImVertex *b, const GxmImVertex *c, GxmImVertex out[GXM_GOURAUD_CORNERS])
{
    if (a->pos[2] + a->pos[3] >= 0.0f && b->pos[2] + b->pos[3] >= 0.0f && c->pos[2] + c->pos[3] >= 0.0f) {
        out[0] = *a, out[1] = *b, out[2] = *c;
        return 3;
    }
    const GxmImVertex *corner[4] = {a, b, c, a};
    GxmImVertex kept[4];
    int count = 0;
    for (int k = 0; k < 3; k++) {
        const GxmImVertex *p = corner[k], *q = corner[k + 1];
        const float here = p->pos[2] + p->pos[3], there = q->pos[2] + q->pos[3];
        if (here >= 0.0f) kept[count++] = *p;
        if ((here >= 0.0f) == (there >= 0.0f)) continue;
        const GxmImVertex *front = here >= 0.0f ? p : q, *behind = here >= 0.0f ? q : p;
        const float inside = here >= 0.0f ? here : there, outside = here >= 0.0f ? there : here, t = inside / (inside - outside);
        GxmImVertex *cut = &kept[count++];
        for (int i = 0; i < 4; i++) {
            cut->pos[i] = front->pos[i] + t * (behind->pos[i] - front->pos[i]);
            cut->col[i] = front->col[i] + t * (behind->col[i] - front->col[i]);
        }
        for (int i = 0; i < 2; i++) cut->uv[i] = front->uv[i] + t * (behind->uv[i] - front->uv[i]);
        cut->pos[2] = -cut->pos[3];
        cut->fog = front->fog;
    }
    if (count < 3) return 0;
    for (int k = 0; k < 3; k++) out[k] = kept[k];
    if (count == 3) return 3;
    out[3] = kept[0], out[4] = kept[2], out[5] = kept[3];
    return 6;
}

/* The vertex on the screen: its position and texture coordinates over w, and 1 / w in the fog factor's place (kProjectedSource). */
static inline void gxm_gouraud_project(GxmImVertex *v)
{
    const float q = 1.0f / v->pos[3];
    for (int i = 0; i < 3; i++) v->pos[i] *= q;
    v->pos[3] = 1.0f;
    v->uv[0] *= q, v->uv[1] *= q;
    v->fog = q;
}

/* A light ray (raycut.h) is a quad of two triangles, corners 0 to 3 at (s, t) = (0, 0), (1, 0), (0, 1), (1, 1) with depths w, that share the
 * diagonal from 0 to 3 (`rising`) or from 1 to 2; its colour goes from one at t = 0 to another at t = 1. How far the GS's colour has gone at
 * (s, t): straight across the screen over the triangle there. */
static inline float gxm_gouraud_ray_far(const float w[4], int rising, float s, float t)
{
    float share[4] = {0}; /* of each corner, in the ray's own plane */
    if (rising) {
        share[0] = 1.0f - gxm_maxf(s, t), share[3] = gxm_minf(s, t);
        share[s >= t ? 1 : 2] = fabsf(s - t);
    } else {
        const float past = s + t - 1.0f;
        share[1] = past > 0.0f ? 1.0f - t : s, share[2] = past > 0.0f ? 1.0f - s : t;
        share[past > 0.0f ? 3 : 0] = fabsf(past);
    }
    const float near = share[0] * w[0] + share[1] * w[1], far = share[2] * w[2] + share[3] * w[3];
    return far / (near + far);
}

/* A triangle of a ray's shape, its corners at (s, t), cut along the ray's diagonal, where the GS's colour turns; returns the corners, 3 to 9. */
#define GXM_GOURAUD_RAY_CORNERS 9
static inline int gxm_gouraud_ray_cut(const float *a, const float *b, const float *c, int rising, float out[GXM_GOURAUD_RAY_CORNERS][2])
{
    const float *corner[3] = {a, b, c};
    float side[3];
    int alone = -1;
    for (int k = 0; k < 3; k++) side[k] = rising ? corner[k][0] - corner[k][1] : corner[k][0] + corner[k][1] - 1.0f;
    for (int k = 0; k < 3; k++) {
        const float next = side[(k + 1) % 3], last = side[(k + 2) % 3];
        if ((side[k] > 0.0f && next <= 0.0f && last <= 0.0f && (next < 0.0f || last < 0.0f)) ||
            (side[k] < 0.0f && next >= 0.0f && last >= 0.0f && (next > 0.0f || last > 0.0f))) alone = k;
    }
    if (alone < 0) {
        for (int k = 0; k < 3; k++) out[k][0] = corner[k][0], out[k][1] = corner[k][1];
        return 3;
    }
    const float *p = corner[alone];
    float cut[2][2];
    for (int k = 0; k < 2; k++) {
        const int other = (alone + 1 + k) % 3;
        /* from the end above the diagonal, so that both triangles at a side cut it at one point */
        const float *high = side[alone] > 0.0f ? p : corner[other], *low = side[alone] > 0.0f ? corner[other] : p;
        const float above = gxm_maxf(side[alone], side[other]), below = gxm_minf(side[alone], side[other]), t = above / (above - below);
        for (int i = 0; i < 2; i++) cut[k][i] = high[i] + t * (low[i] - high[i]);
    }
    const float *q = corner[(alone + 1) % 3], *r = corner[(alone + 2) % 3];
    const float *order[GXM_GOURAUD_RAY_CORNERS] = {p, cut[0], cut[1], cut[0], q, r, cut[0], r, cut[1]};
    for (int k = 0; k < GXM_GOURAUD_RAY_CORNERS; k++) out[k][0] = order[k][0], out[k][1] = order[k][1];
    return GXM_GOURAUD_RAY_CORNERS;
}

#endif
