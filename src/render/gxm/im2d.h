/* Im2D vertices from canvas pixels to clip space on a target larger than the canvas (gxm.c add_im), as pure functions so a host test
 * reaches them (tools/p3/tests/gxm_im2d_test.c, which holds the scalar code they must match). Each written float has the bits that code
 * gave, except that a -0 may be +0, for finite input whose texture coordinates and colours are 0 or at least 2^-60 in size: NEON
 * flushes a subnormal to 0. */
#ifndef P3_GXM_IM2D_H
#define P3_GXM_IM2D_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "cover.h"
#include "support.h"

typedef struct {
    float pos[4], col[4], uv[2], fog;
} GxmImVertex;

#ifdef __ARM_NEON
typedef uint32x4_t GxmBits;
static inline GxmFour gxm_four_load(const float *p) { return vld1q_f32(p); }
static inline void gxm_four_store(float *p, GxmFour a) { vst1q_f32(p, a); }
static inline void gxm_four_store_low(float *p, GxmFour a) { vst1_f32(p, vget_low_f32(a)); }
static inline GxmFour gxm_four_all(float a) { return vdupq_n_f32(a); }
#define gxm_four_get(a, k) vgetq_lane_f32(a, k)
#define gxm_four_dup(a, k) ((k) < 2 ? vdupq_lane_f32(vget_low_f32(a), (k) & 1) : vdupq_lane_f32(vget_high_f32(a), (k) & 1))
static inline GxmFour gxm_four_mul(GxmFour a, GxmFour b) { return vmulq_f32(a, b); }
/* The VFP's division, a lane at a time. */
static inline GxmFour gxm_four_over(GxmFour a, float by)
{
    return gxm_four(gxm_four_get(a, 0) / by, gxm_four_get(a, 1) / by, gxm_four_get(a, 2) / by, gxm_four_get(a, 3) / by);
}
static inline GxmFour gxm_four_min(GxmFour a, GxmFour b) { return vminq_f32(a, b); }
static inline GxmFour gxm_four_max(GxmFour a, GxmFour b) { return vmaxq_f32(a, b); }
/* Towards zero; a float of 2^23 or more is whole already, and past an int32. */
static inline GxmFour gxm_four_trunc(GxmFour a)
{
    return vbslq_f32(vcagtq_f32(vdupq_n_f32(8388608.0f), a), vcvtq_f32_s32(vcvtq_s32_f32(a)), a);
}
/* 1.0 in each lane where a < b, or a >= b, else 0, by the bits of b - a as an integer: above 0 for a positive float alone. GCC makes a
 * float compare of vectors four of the VFP's, as NEON's flushes subnormals. */
static inline GxmFour gxm_four_ones(uint32x4_t mask) { return vreinterpretq_f32_u32(vandq_u32(mask, vreinterpretq_u32_f32(vdupq_n_f32(1.0f)))); }
static inline GxmFour gxm_four_less(GxmFour a, GxmFour b) { return gxm_four_ones(vcgtq_s32(vreinterpretq_s32_f32(vsubq_f32(b, a)), vdupq_n_s32(0))); }
static inline GxmFour gxm_four_atleast(GxmFour a, GxmFour b) { return gxm_four_ones(vcleq_s32(vreinterpretq_s32_f32(vsubq_f32(b, a)), vdupq_n_s32(0))); }
static inline GxmBits gxm_four_differ(GxmFour a, GxmFour b) { return veorq_u32(vreinterpretq_u32_f32(a), vreinterpretq_u32_f32(b)); }
static inline GxmBits gxm_bits_or(GxmBits a, GxmBits b) { return vorrq_u32(a, b); }
static inline int gxm_bits_any(GxmBits a)
{
    const uint32x2_t half = vorr_u32(vget_low_u32(a), vget_high_u32(a));
    return vget_lane_u32(vpmax_u32(half, half), 0) != 0;
}
/* Lanes 2 3 0 1, and 1 0 3 2. */
static inline GxmFour gxm_four_halves(GxmFour a) { return vextq_f32(a, a, 2); }
static inline GxmFour gxm_four_pairs(GxmFour a) { return vrev64q_f32(a); }
/* a0 a1 b0 b1, and a2 a3 b2 b3. */
static inline GxmFour gxm_four_lows(GxmFour a, GxmFour b) { return vcombine_f32(vget_low_f32(a), vget_low_f32(b)); }
static inline GxmFour gxm_four_highs(GxmFour a, GxmFour b) { return vcombine_f32(vget_high_f32(a), vget_high_f32(b)); }
/* a0 b0 a1 b1, then a2 b2 a3 b3. */
typedef float32x4x2_t GxmFours;
static inline GxmFours gxm_four_zip(GxmFour a, GxmFour b) { return vzipq_f32(a, b); }
#else
typedef struct { uint32_t at[4]; } GxmBits;
typedef struct { GxmFour val[2]; } GxmFours;
#define GXM_EACH(expression)                                                                                                                         \
    GxmFour r;                                                                                                                                       \
    for (int k = 0; k < 4; k++) r.at[k] = (expression);                                                                                              \
    return r
static inline GxmFour gxm_four_load(const float *p) { GXM_EACH(p[k]); }
static inline void gxm_four_store(float *p, GxmFour a) { memcpy(p, a.at, 16); }
static inline void gxm_four_store_low(float *p, GxmFour a) { memcpy(p, a.at, 8); }
static inline GxmFour gxm_four_all(float a) { GXM_EACH(a); }
#define gxm_four_get(a, k) ((a).at[k])
#define gxm_four_dup(a, k) gxm_four_all((a).at[k])
static inline GxmFour gxm_four_mul(GxmFour a, GxmFour b) { GXM_EACH(a.at[k] * b.at[k]); }
static inline GxmFour gxm_four_over(GxmFour a, float by) { GXM_EACH(a.at[k] / by); }
static inline GxmFour gxm_four_min(GxmFour a, GxmFour b) { GXM_EACH(a.at[k] < b.at[k] ? a.at[k] : b.at[k]); }
static inline GxmFour gxm_four_max(GxmFour a, GxmFour b) { GXM_EACH(a.at[k] > b.at[k] ? a.at[k] : b.at[k]); }
static inline GxmFour gxm_four_trunc(GxmFour a) { GXM_EACH(fabsf(a.at[k]) < 8388608.0f ? (float)(int32_t)a.at[k] : a.at[k]); }
static inline GxmFour gxm_four_less(GxmFour a, GxmFour b) { GXM_EACH(a.at[k] < b.at[k] ? 1.0f : 0.0f); }
static inline GxmFour gxm_four_atleast(GxmFour a, GxmFour b) { GXM_EACH(a.at[k] >= b.at[k] ? 1.0f : 0.0f); }
static inline GxmFour gxm_four_halves(GxmFour a) { GXM_EACH(a.at[k ^ 2]); }
static inline GxmFour gxm_four_pairs(GxmFour a) { GXM_EACH(a.at[k ^ 1]); }
static inline GxmFour gxm_four_lows(GxmFour a, GxmFour b) { GXM_EACH(k < 2 ? a.at[k] : b.at[k - 2]); }
static inline GxmFour gxm_four_highs(GxmFour a, GxmFour b) { GXM_EACH(k < 2 ? a.at[k + 2] : b.at[k]); }
#undef GXM_EACH
static inline GxmFours gxm_four_zip(GxmFour a, GxmFour b)
{
    return (GxmFours){{gxm_four(a.at[0], b.at[0], a.at[1], b.at[1]), gxm_four(a.at[2], b.at[2], a.at[3], b.at[3])}};
}
static inline GxmBits gxm_four_differ(GxmFour a, GxmFour b)
{
    GxmBits x, y;
    memcpy(&x, &a, sizeof x);
    memcpy(&y, &b, sizeof y);
    for (int k = 0; k < 4; k++) x.at[k] ^= y.at[k];
    return x;
}
static inline GxmBits gxm_bits_or(GxmBits a, GxmBits b)
{
    for (int k = 0; k < 4; k++) a.at[k] |= b.at[k];
    return a;
}
static inline int gxm_bits_any(GxmBits a) { return (a.at[0] | a.at[1] | a.at[2] | a.at[3]) != 0; }
#endif

/* A canvas and its target, in vectors. The sizes are whole, below 4,096. */
typedef struct {
    GxmFour size;           /* the target's width and height in pixels, and one over each */
    GxmFour cellX, cellY;   /* 2 * pixels, cells, 2 * cells, 1 / (2 * cells) along each axis: gxm_four_edge */
    GxmFour over;           /* 256, 1 / 255, 65536, 1 / 65535 */
} GxmCanvas;

static inline GxmCanvas gxm_canvas(float canvasW, float canvasH, int pixelsW, int pixelsH)
{
    const float w = (float)pixelsW, h = (float)pixelsH;
    return (GxmCanvas){gxm_four(w, h, 1.0f / w, 1.0f / h), gxm_four(2.0f * w, canvasW, 2.0f * canvasW, 1.0f / (2.0f * canvasW)),
                       gxm_four(2.0f * h, canvasH, 2.0f * canvasH, 1.0f / (2.0f * canvasH)), gxm_four(256.0f, 1.0f / 255.0f, 65536.0f, 1.0f / 65535.0f)};
}

/* p over 255, and over 65,535, to the bit, as support.h's GXM_OVER_HALF. What the near quotient leaves of p is exact with no split: near
 * times the power of two is exact, p less that is near its negative, so both subtractions are of floats within twice each other. */
#define GXM_OVER_ONE_LESS(name, k)                                                                                                                   \
    static inline GxmFour name(GxmFour p, GxmFour over)                                                                                              \
    {                                                                                                                                                \
        const GxmFour near = gxm_four_times(p, over, (k) + 1);                                                                                       \
        return gxm_four_plus(near, gxm_four_add(gxm_four_minus(p, near, over, k), near), over, (k) + 1);                                             \
    }
GXM_OVER_ONE_LESS(gxm_over_255, 0)
GXM_OVER_ONE_LESS(gxm_over_65535, 2)
#undef GXM_OVER_ONE_LESS

/* The target pixel edge of the GS pixels from each x on, as p4gl_im2d.c draws its exact rectangles on a target larger than the canvas
 * (kExactVertexSource pixelEdge): the first of `pixels` pixels whose centre lies in GS pixel ceil(x) or past it; an edge on the target's
 * border moves one pixel out (P4_X_OVER). Every edge sits between pixels, never on a centre. Every product is a whole number below 2^24, so
 * exact, and the near quotient truncates to the ceiling or one less: tried for every GS pixel of every canvas of 16 to 1,024 on 960 and
 * 544. */
static inline GxmFour gxm_four_edge(GxmFour x, GxmFour cell, GxmFour pixels)
{
    const GxmFour clamped = gxm_four_min(gxm_four_max(x, gxm_four_all(-4096.0f)), gxm_four_all(4096.0f));
    const GxmFour whole = gxm_four_trunc(clamped), up = gxm_four_add(whole, gxm_four_less(whole, clamped));
    const GxmFour numerator = gxm_four_sub(gxm_four_times(up, cell, 0), gxm_four_dup(cell, 1));
    GxmFour edge = gxm_four_trunc(gxm_four_times(numerator, cell, 3));
    edge = gxm_four_add(edge, gxm_four_less(gxm_four_times(edge, cell, 2), numerator));
    return gxm_four_add(gxm_four_sub(edge, gxm_four_atleast(gxm_four_all(0.0f), edge)), gxm_four_atleast(edge, pixels));
}

/* The GS's 12.4 position. */
static inline GxmFour gxm_four_subpixel(GxmFour x)
{
    const GxmFour scaled = gxm_four_mul(x, gxm_four_all(16.0f)), whole = gxm_four_trunc(scaled);
    return gxm_four_mul(gxm_four_sub(whole, gxm_four_less(scaled, whole)), gxm_four_all(0.0625f));
}

/* Four vertices: the GS position, how far the vertex moves from its pixel's centre (canvas pixels), and clip space. */
typedef struct {
    GxmFour gx, gy, shiftX, shiftY, x, y, z;
} GxmImFour;

static inline GxmImFour gxm_im2d_four(const float *const f[4], const GxmCanvas *c)
{
    const GxmFours even = gxm_four_zip(gxm_four_load(f[0]), gxm_four_load(f[2])), odd = gxm_four_zip(gxm_four_load(f[1]), gxm_four_load(f[3]));
    const GxmFours xy = gxm_four_zip(even.val[0], odd.val[0]), zw = gxm_four_zip(even.val[1], odd.val[1]);
    const GxmFour one = gxm_four_all(1.0f), half = gxm_four_all(0.5f);
    GxmImFour r;
    r.gx = gxm_four_subpixel(xy.val[0]);
    r.gy = gxm_four_subpixel(xy.val[1]);
    const GxmFour ex = gxm_four_edge(r.gx, c->cellX, gxm_four_dup(c->size, 0)), ey = gxm_four_edge(r.gy, c->cellY, gxm_four_dup(c->size, 1));
    const GxmFour w = gxm_over_half_width(ex, c->size), h = gxm_over_half_height(ey, c->size);
    r.x = gxm_four_sub(gxm_four_add(w, w), one);
    r.y = gxm_four_sub(one, gxm_four_add(h, h));
    r.shiftX = gxm_four_sub(gxm_over_half_width(gxm_four_times(ex, c->cellX, 1), c->size), gxm_four_add(r.gx, half));
    r.shiftY = gxm_four_sub(gxm_over_half_height(gxm_four_times(ey, c->cellY, 1), c->size), gxm_four_add(r.gy, half));
    /* The GS Z kept off the far plane; larger is nearer. */
    const GxmFour near = gxm_over_65535(gxm_four_min(gxm_four_max(zw.val[0], gxm_four_all(0.0f)), gxm_four_all(65535.0f)), c->over);
    const GxmFour far = gxm_four_mul(gxm_four_sub(one, near), gxm_four_all(0.999f));
    r.z = gxm_four_sub(gxm_four_add(far, far), one);
    return r;
}

static inline void gxm_im2d_positions(GxmImVertex *out, const GxmImFour *p)
{
    const GxmFours xy = gxm_four_zip(p->x, p->y), zw = gxm_four_zip(p->z, gxm_four_all(1.0f));
    gxm_four_store(out[0].pos, gxm_four_lows(xy.val[0], zw.val[0]));
    gxm_four_store(out[1].pos, gxm_four_highs(xy.val[0], zw.val[0]));
    gxm_four_store(out[2].pos, gxm_four_lows(xy.val[1], zw.val[1]));
    gxm_four_store(out[3].pos, gxm_four_highs(xy.val[1], zw.val[1]));
}

/* The smallest alpha so far, or -1 once one is below 0. */
static inline float gxm_alpha_min(float least, float alpha) { return least < 0.0f || !(alpha >= 0.0f) ? -1.0f : alpha < least ? alpha : least; }

/* A strip of four vertices that is a rectangle along the axes with one colour and one depth, u the same down each side and v along the top
 * and bottom: most text and sprites (503 of the 551 strips of date94-1070). u changes with x alone and v with y alone, so of the gradients
 * gxm_im2d_field solves only u's by x and v's by y are not 0, and its second triangle's are the first's to the bit: the same two lengths
 * and differences, signs apart. Returns 0, with nothing written, for any other strip. */
static inline int gxm_im2d_rectangle(GxmImVertex *out, const float *const f[4], const GxmCanvas *canvas, GxmFour material, float *alphaMin)
{
    const GxmFours even = gxm_four_zip(gxm_four_load(f[0] + 4), gxm_four_load(f[2] + 4)), odd = gxm_four_zip(gxm_four_load(f[1] + 4), gxm_four_load(f[3] + 4));
    const GxmFours uv = gxm_four_zip(even.val[0], odd.val[0]);
    GxmFour u = uv.val[0], v = uv.val[1];
    const GxmFour colour = gxm_four_load(f[0] + 8);
    const GxmImFour p = gxm_im2d_four(f, canvas);
    GxmBits other = gxm_bits_or(gxm_four_differ(p.gx, gxm_four_halves(p.gx)), gxm_four_differ(p.gy, gxm_four_pairs(p.gy)));
    other = gxm_bits_or(other, gxm_bits_or(gxm_four_differ(u, gxm_four_halves(u)), gxm_four_differ(v, gxm_four_pairs(v))));
    other = gxm_bits_or(other, gxm_bits_or(gxm_four_differ(p.z, gxm_four_dup(p.z, 0)), gxm_four_differ(colour, gxm_four_load(f[1] + 8))));
    other = gxm_bits_or(other, gxm_bits_or(gxm_four_differ(colour, gxm_four_load(f[2] + 8)), gxm_four_differ(colour, gxm_four_load(f[3] + 8))));
    if (gxm_bits_any(other)) return 0;

    const float width = gxm_four_get(p.gx, 1) - gxm_four_get(p.gx, 0), height = gxm_four_get(p.gy, 2) - gxm_four_get(p.gy, 0), area = width * height;
    if (!(fabsf(area) < 1.0f / 256.0f)) {
        const float perX = (f[1][4] - f[0][4]) * height / area, perY = (f[2][5] - f[0][5]) * width / area;
        const GxmFour per = gxm_four(perX, perY, 0.0f, 0.0f);
        u = gxm_four_plus(u, p.shiftX, per, 0);
        v = gxm_four_plus(v, p.shiftY, per, 1);
    }
    gxm_im2d_positions(out, &p);
    const GxmFours moved = gxm_four_zip(u, v);
    const GxmFour uvs[4] = {moved.val[0], gxm_four_halves(moved.val[0]), moved.val[1], gxm_four_halves(moved.val[1])};
    const GxmFour drawn = gxm_four_mul(gxm_over_255(colour, canvas->over), material);
    for (int k = 0; k < 4; k++) {
        gxm_four_store(out[k].col, drawn);
        gxm_four_store_low(out[k].uv, uvs[k]);
        out[k].fog = 1.0f;
    }
    *alphaMin = gxm_alpha_min(1.0f, gxm_four_get(drawn, 3));
    return 1;
}

/* A vertex as it was before it moved: its colour; u, v and depth; its GS position and its shift. */
typedef struct {
    float col[4], uvz[4], at[4];
} GxmImField;

/* A mesh's triangles: a list, a strip, or a fan as the GL front half numbers one. */
typedef enum { GXM_IM_LIST, GXM_IM_STRIP, GXM_IM_FAN } GxmImShape;

/* The vertices that gxm_four_edge moved by their shift take the depth, colour and texture coordinates their first triangle with an area has
 * where they now lie, so a pixel's attributes stay those at its centre's canvas position and only the coverage moves: a texture sampled
 * where the moved vertex was shifted the HUD's text and sprites by up to a GS pixel. Exact for a draw whose attributes are affine across
 * its triangles (a sprite, a flat or linear fill); a vertex in no triangle with an area keeps its own. An attribute that is the same at
 * all three corners has no gradient, so colour and depth are solved only where one of them changes. done: a zeroed byte a vertex. */
static inline void gxm_im2d_field(GxmImVertex *out, const GxmImField *was, uint8_t *done, const uint16_t *order, uint32_t count, GxmImShape shape)
{
    const uint32_t triangles = shape == GXM_IM_LIST ? count / 3 : count > 2 ? count - 2 : 0, step = shape == GXM_IM_LIST ? 3 : 1;
    for (uint32_t t = 0; t < triangles; t++) {
        const uint16_t *corner = order + t * step;
        const uint32_t k[3] = {shape == GXM_IM_FAN ? order[0] : corner[0], corner[1], corner[2]};
        if (done[k[0]] & done[k[1]] & done[k[2]]) continue;
        const GxmImField *a = &was[k[0]], *b = &was[k[1]], *c = &was[k[2]];
        const GxmFour at = gxm_four_load(a->at), e1 = gxm_four_sub(gxm_four_load(b->at), at), e2 = gxm_four_sub(gxm_four_load(c->at), at);
        const float det = gxm_four_get(e1, 0) * gxm_four_get(e2, 1) - gxm_four_get(e1, 1) * gxm_four_get(e2, 0);
        if (fabsf(det) < 1.0f / 256.0f) continue;
        const GxmFour col = gxm_four_load(a->col), col1 = gxm_four_load(b->col), col2 = gxm_four_load(c->col);
        const GxmFour uvz = gxm_four_load(a->uvz), d1 = gxm_four_sub(gxm_four_load(b->uvz), uvz), d2 = gxm_four_sub(gxm_four_load(c->uvz), uvz);
        const GxmFour byX = gxm_four_minus(gxm_four_times(d1, e2, 1), d2, e1, 1), byY = gxm_four_minus(gxm_four_times(d2, e1, 0), d1, e2, 0);
        GxmFour perX = gxm_four(gxm_four_get(byX, 0) / det, gxm_four_get(byX, 1) / det, 0.0f, 0.0f);
        GxmFour perY = gxm_four(gxm_four_get(byY, 0) / det, gxm_four_get(byY, 1) / det, 0.0f, 0.0f);
        const int varied = gxm_bits_any(gxm_bits_or(gxm_four_differ(col, col1), gxm_four_differ(col, col2))) || a->uvz[2] != b->uvz[2] || a->uvz[2] != c->uvz[2];
        GxmFour colX = gxm_four_all(0.0f), colY = colX;
        if (varied) {
            const GxmFour c1 = gxm_four_sub(col1, col), c2 = gxm_four_sub(col2, col);
            colX = gxm_four_over(gxm_four_minus(gxm_four_times(c1, e2, 1), c2, e1, 1), det);
            colY = gxm_four_over(gxm_four_minus(gxm_four_times(c2, e1, 0), c1, e2, 0), det);
            perX = gxm_four(gxm_four_get(perX, 0), gxm_four_get(perX, 1), gxm_four_get(byX, 2) / det, 0.0f);
            perY = gxm_four(gxm_four_get(perY, 0), gxm_four_get(perY, 1), gxm_four_get(byY, 2) / det, 0.0f);
        }
        for (int j = 0; j < 3; j++) {
            if (done[k[j]]) continue;
            done[k[j]] = 1;
            const GxmImField *from = &was[k[j]];
            GxmImVertex *to = &out[k[j]];
            const GxmFour shift = gxm_four_load(from->at);
            const GxmFour moved = gxm_four_plus(gxm_four_plus(gxm_four_load(from->uvz), perX, shift, 2), perY, shift, 3);
            gxm_four_store_low(to->uv, moved);
            if (!varied) continue;
            to->pos[2] = gxm_four_get(moved, 2);
            gxm_four_store(to->col, gxm_four_plus(gxm_four_plus(gxm_four_load(from->col), colX, shift, 2), colY, shift, 3));
        }
    }
}

/* A scratch for gxm_im2d_vertices, and the vertices it writes: both hold count rounded up to four. */
static inline uint32_t gxm_im2d_room(uint32_t count) { return (count + 3u) & ~3u; }
static inline size_t gxm_im2d_scratch(uint32_t count) { return gxm_im2d_room(count) * (sizeof(GxmImField) + 1u); }

/* The count vertices at in, stride bytes apart (P4Sky2Vertex: canvas x and y, GS Z, u and v from the fifth float, colour 0..255 from the
 * ninth), as clip space on canvas's target, their colours times material. order: the vertex of each of the indexCount corners. Returns the
 * smallest alpha of the drawn colours, at most 1, or -1 when one is below 0. */
static inline float gxm_im2d_vertices(GxmImVertex *out, const uint8_t *in, size_t stride, uint32_t count, const uint16_t *order, uint32_t indexCount,
                                      GxmImShape shape, int inOrder, const GxmCanvas *canvas, const float material[4], void *scratch)
{
    const GxmFour tint = gxm_four_load(material);
    float alphaMin = 1.0f;
    if (shape == GXM_IM_STRIP && count == 4 && indexCount == 4 && inOrder) {
        const float *const f[4] = {(const float *)in, (const float *)(in + stride), (const float *)(in + 2 * stride), (const float *)(in + 3 * stride)};
        if (gxm_im2d_rectangle(out, f, canvas, tint, &alphaMin)) return alphaMin;
    }
    GxmImField *was = scratch;
    uint8_t *done = (uint8_t *)(was + gxm_im2d_room(count));
    memset(done, 0, count);
    for (uint32_t i = 0; i < count; i += 4) {
        const float *f[4];
        for (uint32_t k = 0; k < 4; k++) f[k] = (const float *)(in + (i + k < count ? i + k : count - 1) * stride);
        const GxmImFour p = gxm_im2d_four(f, canvas);
        gxm_im2d_positions(&out[i], &p);
        const GxmFours at = gxm_four_zip(p.gx, p.gy), shift = gxm_four_zip(p.shiftX, p.shiftY);
        gxm_four_store(was[i].at, gxm_four_lows(at.val[0], shift.val[0]));
        gxm_four_store(was[i + 1].at, gxm_four_highs(at.val[0], shift.val[0]));
        gxm_four_store(was[i + 2].at, gxm_four_lows(at.val[1], shift.val[1]));
        gxm_four_store(was[i + 3].at, gxm_four_highs(at.val[1], shift.val[1]));
        for (uint32_t k = 0; k < 4; k++) {
            GxmImVertex *o = &out[i + k];
            GxmImField *w = &was[i + k];
            const GxmFour col = gxm_over_255(gxm_four_load(f[k] + 8), canvas->over);
            gxm_four_store(o->col, col);
            gxm_four_store(w->col, col);
            w->uvz[0] = o->uv[0] = f[k][4];
            w->uvz[1] = o->uv[1] = f[k][5];
            w->uvz[2] = o->pos[2];
            w->uvz[3] = 0.0f;
            o->fog = 1.0f;
        }
    }
    gxm_im2d_field(out, was, done, order, indexCount, shape);
    for (uint32_t i = 0; i < count; i++) {
        const GxmFour drawn = gxm_four_mul(gxm_four_load(out[i].col), tint);
        gxm_four_store(out[i].col, drawn);
        alphaMin = gxm_alpha_min(alphaMin, gxm_four_get(drawn, 3));
    }
    return alphaMin;
}

#endif
