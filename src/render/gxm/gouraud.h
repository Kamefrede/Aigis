/* The GS interpolates a vertex colour straight across the screen, and only the texture coordinates (STQ) in perspective; the SGX interpolates
 * both in perspective. Over a triangle that runs away from the eye the two part: the school gate's sun beams, whose near end has alpha 0 and
 * whose far end is up to forty times as deep, showed their texture's rainbow over half the screen. A mesh whose colour parts by more than
 * GXM_GOURAUD_BEND_MOST levels is therefore projected on the CPU: cut where the original cuts it (p4viewcut.h), then, with no texture, divided by w, so that everything goes straight. With one it stays in perspective, for the
 * texture unit to take its coordinates as the SGX interpolates them, and its colour goes straight as (colour * w) / w, both in perspective. */
#ifndef P3_GXM_GOURAUD_H
#define P3_GXM_GOURAUD_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "im2d.h"
#include "../p4viewcut.h"

/* The most levels of 255 a mesh's colour may part from the GS's and still be drawn in perspective. A beam parts by 44 to 105. The wide soft
 * lights under this (a floor's glow, 9) change by no more than their own shading and would each cost the CPU their vertices. */
#define GXM_GOURAUD_BEND_MOST 16.0f

/* The most triangles of a mesh drawn so: the beams have 20 to 36, the full moon's shade 119. */
#define GXM_GOURAUD_TRIANGLES 128
/* The corners a triangle has at most once cut at the six planes, one more each. */
#define GXM_GOURAUD_CORNERS 9

/* The largest distance, as a share of the colour's range, between a colour gone straight across the screen and one in perspective, along a
 * side whose ends are `near` and `far` deep. */
static inline float gxm_gouraud_share(float near, float far)
{
    const float a = sqrtf(near), b = sqrtf(far);
    return (b - a) / (b + a);
}

/* How far apart two vertices' colours can be, a channel each: `scale` times the bytes' own distance over 255, and `step` more. */
typedef struct {
    float scale[4], step[4];
} GxmGouraudReach;

/* 1 when a side of the triangle may part by more than `most`, each side held against its own depths and step of colour: for the few whose
 * widest step of colour lies along another side than the deepest. */
static inline int gxm_gouraud_side_bends(const uint8_t *const colour[3], const float w[3], const GxmGouraudReach *reach, float most)
{
    for (int k = 0; k < 3; k++) {
        const int n = k == 2 ? 0 : k + 1;
#ifdef __ARM_NEON
        const uint8x8_t a = vreinterpret_u8_u32(vld1_dup_u32((const uint32_t *)(const void *)colour[k]));
        const uint8x8_t b = vreinterpret_u8_u32(vld1_dup_u32((const uint32_t *)(const void *)colour[n]));
        const float32x4_t apart = vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vabd_u8(a, b)))));
        const float32x4_t each = vaddq_f32(vmulq_n_f32(vmulq_f32(apart, vld1q_f32(reach->scale)), 1.0f / 255.0f), vld1q_f32(reach->step));
        const float32x2_t two = vmax_f32(vget_low_f32(each), vget_high_f32(each));
        const float range = vget_lane_f32(vpmax_f32(two, two), 0);
#else
        float range = 0.0f;
        for (int i = 0; i < 4; i++) range = gxm_maxf(range, (float)abs(colour[k][i] - colour[n][i]) * reach->scale[i] / 255.0f + reach->step[i]);
#endif
        const float near = w[k] < w[n] ? w[k] : w[n], far = w[k] < w[n] ? w[n] : w[k];
        if (range * gxm_gouraud_share(near, far) > most) return 1;
    }
    return 0;
}

/* 0 when no triangle can part by more than GXM_GOURAUD_BEND_MOST levels, seen from its corners' depths alone: a colour parts by at most the
 * triangle's range times gxm_gouraud_share of its nearest and farthest corners, and what a cut leaves of it lies between them.
 * `depth` is the clip matrix's w row over a position, `front` its z row and w row together, `range` the most a channel spans over a triangle,
 * 0 to 1; prelit, whose colours part by at most `reach`, tells each side's of a triangle not cut. Else the first triangle that may, from 1:
 * one not wholly in front of the eye does. */
static inline int gxm_gouraud_may_bend(const uint16_t *indices, uint32_t triangles, const float *positions, const float depth[4], const float front[4],
                                       float range, const uint8_t *prelit, const GxmGouraudReach *reach)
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
        if (!(near > 0.0f)) return (int)t + 1;
        if (far <= near * times) continue;
        if (prelit == NULL) return (int)t + 1;
        const float *const corner[3] = {a, b, c};
        const uint8_t *const colour[3] = {prelit + indices[0] * 4u, prelit + indices[1] * 4u, prelit + indices[2] * 4u};
        for (int k = 0; k < 3; k++) /* the near plane may cut it: that makes a side of its own */
            if (!(front[0] * corner[k][0] + front[1] * corner[k][1] + front[2] * corner[k][2] + front[3] > 1e-4f * far)) return (int)t + 1;
        if (gxm_gouraud_side_bends(colour, (const float[3]){p, q, r}, reach, most)) return (int)t + 1;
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

/* How far a corner is within a plane of p4viewcut.h, in clip space. */
static inline float gxm_gouraud_within(const GxmImVertex *v, int plane)
{
    const P4ViewPlane *p = &kP4ViewPlane[plane];
    return p->reach * v->pos[3] + p->side * v->pos[p->axis];
}

/* The planes of `planes` a corner is outside of. */
static inline unsigned gxm_gouraud_outside(const GxmImVertex *v, unsigned planes)
{
    unsigned outside = 0;
    for (int k = 0; k < P4_VIEW_PLANES; k++)
        if ((planes >> k & 1u) != 0 && !(gxm_gouraud_within(v, k) >= 0.0f)) outside |= 1u << k;
    return outside;
}

/* The corners a triangle cut at the planes `crossed` has at most. */
static inline int gxm_gouraud_most(unsigned crossed) { return 3 + __builtin_popcount(crossed); }

/* What the planes `crossed` leave of a clip-space triangle, as a polygon that is a fan from its first corner; returns its corners, 0 or 3 to
 * gxm_gouraud_most. A cut side is always walked from its end within, so two triangles that share it are cut at the same point. */
static inline int gxm_gouraud_cut(const GxmImVertex *a, const GxmImVertex *b, const GxmImVertex *c, unsigned crossed, GxmImVertex *out)
{
    const int most = gxm_gouraud_most(crossed);
    GxmImVertex polygon[2][GXM_GOURAUD_CORNERS] = {{*a, *b, *c}};
    int now = 0, count = 3;
    for (int plane = 0; plane < P4_VIEW_PLANES && count != 0; plane++) {
        if ((crossed >> plane & 1u) == 0) continue;
        const GxmImVertex *from = polygon[now];
        GxmImVertex *kept = polygon[now ^= 1];
        int left = 0;
        float here = gxm_gouraud_within(&from[0], plane);
        for (int k = 0; k < count && left < most; k++) { /* rounding must not leave it a corner more than it can have */
            const GxmImVertex *p = &from[k], *q = &from[k + 1 == count ? 0 : k + 1];
            const float there = gxm_gouraud_within(q, plane), last = here;
            here = there;
            if (last >= 0.0f) kept[left++] = *p;
            if ((last >= 0.0f) == (there >= 0.0f) || left == most) continue;
            const GxmImVertex *in = last >= 0.0f ? p : q, *beyond = last >= 0.0f ? q : p;
            const float inside = last >= 0.0f ? last : there, outside = last >= 0.0f ? there : last, t = inside / (inside - outside);
            GxmImVertex *cut = &kept[left++];
            for (int i = 0; i < 4; i++) {
                cut->pos[i] = in->pos[i] + t * (beyond->pos[i] - in->pos[i]);
                cut->col[i] = in->col[i] + t * (beyond->col[i] - in->col[i]);
            }
            for (int i = 0; i < 2; i++) cut->uv[i] = in->uv[i] + t * (beyond->uv[i] - in->uv[i]);
            if (plane == P4_VIEW_NEAR) cut->pos[2] = -cut->pos[3];
            cut->fog = in->fog;
        }
        count = left < 3 ? 0 : left;
    }
    for (int k = 0; k < count; k++) out[k] = polygon[now][k];
    return count;
}

#ifdef __ARM_NEON
/* A rigid mesh's vertices as the mesh program makes them (gxm.c mesh_program_source), their colour times the material's: bones the world's
 * rows, u the program's uniforms, clip the geometry's own clip rows; an array the geometry lacks NULL, and plain then its colour. */
typedef struct {
    const float *positions, *normals, *uv;
    const uint8_t *prelit;
    const float *bones, *u;
    float clip[4][4], plain[4];
} GxmGouraudMesh;

/* A byte over 255, to the bit: 257 / 65536 of it is exact, and what is left of 1 / 255 rounds the sum once. */
static inline float32x4_t gxm_gouraud_bytes(uint8x8_t bytes)
{
    const float32x4_t whole = vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(bytes))));
    return vaddq_f32(vmulq_n_f32(whole, 0x1.01p-8f), vmulq_n_f32(whole, 0x1.010102p-24f));
}

/* The vertices `which` in clip space, into out; returns 1 when all are in front of the near plane (z = -w). */
static inline int gxm_gouraud_corners(const GxmGouraudMesh *m, const uint16_t *which, uint32_t count, GxmImVertex *out)
{
    const float *u = m->u, *b = m->bones;
    const float32x4_t clipX = {m->clip[0][0], m->clip[1][0], m->clip[2][0], m->clip[3][0]}, clipY = {m->clip[0][1], m->clip[1][1], m->clip[2][1], m->clip[3][1]},
                      clipZ = {m->clip[0][2], m->clip[1][2], m->clip[2][2], m->clip[3][2]}, clipAt = {m->clip[0][3], m->clip[1][3], m->clip[2][3], m->clip[3][3]};
    const float32x4_t material = vld1q_f32(u + 36), one = vdupq_n_f32(1.0f), plain = vld1q_f32(m->plain);
    const int lit = u[19] > 0.5f;
    const float32x4_t ambient = vsetq_lane_f32(0.0f, vld1q_f32(u + 16), 3), light0 = vsetq_lane_f32(0.0f, vld1q_f32(u + 24), 3),
                      light1 = vsetq_lane_f32(0.0f, vld1q_f32(u + 32), 3);
    const float32x4_t world0 = {b[0], b[4], b[8], 0.0f}, world1 = {b[1], b[5], b[9], 0.0f}, world2 = {b[2], b[6], b[10], 0.0f};
    const float32x2_t towardX = {u[20], u[28]}, towardY = {u[21], u[29]}, towardZ = {u[22], u[30]}, none = vdup_n_f32(0.0f);
    const float32x2_t uvU = vld1_f32(u + 52), uvV = vld1_f32(u + 54), uvAt = vld1_f32(u + 56);
    const int shines = m->normals != NULL && (u[24] != 0.0f || u[25] != 0.0f || u[26] != 0.0f || u[32] != 0.0f || u[33] != 0.0f || u[34] != 0.0f);
    float32x2_t front = vdup_n_f32(0.0f);
    for (uint32_t k = 0; k < count; k++, out++) {
        const uint32_t v = which[k];
        const float *p = m->positions + v * 3u;
        const float32x2_t xy = vld1_f32(p);
        const float32x4_t moved = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(clipX, xy, 0), clipY, xy, 1), clipZ, vld1_dup_f32(p + 2), 0);
        const float32x4_t place = vaddq_f32(moved, clipAt);
        const float32x2_t zw = vget_high_f32(place);
        front = vmin_f32(front, vpadd_f32(zw, zw));
        float32x4_t colour = plain;
        if (m->prelit != NULL) colour = gxm_gouraud_bytes(vreinterpret_u8_u32(vld1_dup_u32((const uint32_t *)(const void *)(m->prelit + v * 4u))));
        if (lit) {
            colour = vaddq_f32(colour, ambient);
            if (shines) {
                const float *n = m->normals + v * 3u;
                const float32x2_t nxy = vld1_f32(n);
                const float32x4_t turned = vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(world0, nxy, 0), world1, nxy, 1), world2, vld1_dup_f32(n + 2), 0);
                const float32x2_t low = vget_low_f32(turned), high = vget_high_f32(turned), squares = vmul_f32(low, low);
                const float length = vget_lane_f32(vpadd_f32(squares, squares), 0) + vget_lane_f32(high, 0) * vget_lane_f32(high, 0);
                const float unit = 1.0f / sqrtf(gxm_maxf(length, 1e-12f));
                const float32x2_t along = vmla_lane_f32(vmla_lane_f32(vmul_lane_f32(towardX, low, 0), towardY, low, 1), towardZ, high, 0);
                const float32x2_t facing = vmax_f32(vmul_n_f32(vneg_f32(along), unit), none);
                colour = vmlaq_lane_f32(vmlaq_lane_f32(colour, light0, facing, 0), light1, facing, 1);
            }
            colour = vminq_f32(colour, one);
        }
        vst1q_f32(out->pos, place);
        vst1q_f32(out->col, vmulq_f32(colour, material));
        float32x2_t at = none;
        if (m->uv != NULL) {
            const float32x2_t uv = vld1_f32(m->uv + v * 2u);
            at = vadd_f32(vmla_lane_f32(vmul_lane_f32(uvU, uv, 0), uvV, uv, 1), uvAt);
        }
        vst1_f32(out->uv, at);
        out->fog = 1.0f;
    }
    return vget_lane_f32(front, 0) >= 0.0f;
}
#endif

/* Dividing the colour by w at every pixel costs a Vita 1.3 ns a pixel over the plain program (3.4 against 2.1), so triangles that
 * bend a little, or can be split into some that do, are drawn in the SGX's perspective instead, the GS's colour at each corner. */
#define GXM_GOURAUD_SPLIT_RATIO 10.0f /* the deepest side over its nearest depth worth splitting */
#define GXM_GOURAUD_SPLIT_DEPTH 4
#define GXM_GOURAUD_SPLIT_CORNERS (512u * 3u)

/* The levels one side's colour parts by. */
static inline float gxm_gouraud_side_bend(const GxmImVertex *p, const GxmImVertex *q)
{
    float range = 0.0f;
    for (int i = 0; i < 4; i++) range = gxm_maxf(range, fabsf(p->col[i] - q->col[i]));
    return 255.0f * range * gxm_gouraud_share(gxm_minf(p->pos[3], q->pos[3]), gxm_maxf(p->pos[3], q->pos[3]));
}

/* The point of a side where its depth is the geometric mean of its ends', which halves the bend best, with the GS's colour there. Taken from the
 * nearer end always, so that two triangles that share the side split it at the same point. */
static inline GxmImVertex gxm_gouraud_middle(const GxmImVertex *p, const GxmImVertex *q)
{
    const GxmImVertex *near = p->pos[3] <= q->pos[3] ? p : q, *far = near == p ? q : p;
    const float a = sqrtf(near->pos[3]), b = sqrtf(far->pos[3]), t = a / (a + b), screen = b / (a + b);
    GxmImVertex v = *near;
    for (int i = 0; i < 4; i++) v.pos[i] += t * (far->pos[i] - near->pos[i]), v.col[i] += screen * (far->col[i] - near->col[i]);
    for (int i = 0; i < 2; i++) v.uv[i] += t * (far->uv[i] - near->uv[i]);
    return v;
}

/* A triangle in front of the eye split until no side bends by more than GXM_GOURAUD_BEND_MOST, a side split or not by itself alone, so that
 * neighbours agree. Writes the corners at out + *count, at most `room` in all; returns 0 when that takes more room or depth. */
static inline int gxm_gouraud_split(const GxmImVertex *a, const GxmImVertex *b, const GxmImVertex *c, int depth, GxmImVertex *out, uint32_t *count, uint32_t room)
{
    const GxmImVertex *corner[3] = {a, b, c};
    int bends[3], sides = 0;
    for (int k = 0; k < 3; k++) sides += bends[k] = gxm_gouraud_side_bend(corner[k], corner[(k + 1) % 3]) > GXM_GOURAUD_BEND_MOST;
    if (sides == 0) {
        if (*count + 3u > room) return 0;
        out[*count] = *a, out[*count + 1u] = *b, out[*count + 2u] = *c;
        *count += 3u;
        return 1;
    }
    if (depth == 0) return 0;
    if (sides == 3) {
        const GxmImVertex ab = gxm_gouraud_middle(a, b), bc = gxm_gouraud_middle(b, c), ca = gxm_gouraud_middle(c, a);
        return gxm_gouraud_split(a, &ab, &ca, depth - 1, out, count, room) && gxm_gouraud_split(&ab, b, &bc, depth - 1, out, count, room) &&
               gxm_gouraud_split(&ca, &bc, c, depth - 1, out, count, room) && gxm_gouraud_split(&ab, &bc, &ca, depth - 1, out, count, room);
    }
    int first = 0; /* the side split first, and the other one after it when two are */
    while (sides == 1 ? !bends[first] : !(bends[first] && bends[(first + 1) % 3])) first++;
    const GxmImVertex *p = corner[first], *q = corner[(first + 1) % 3], *r = corner[(first + 2) % 3], pq = gxm_gouraud_middle(p, q);
    if (sides == 1) return gxm_gouraud_split(p, &pq, r, depth - 1, out, count, room) && gxm_gouraud_split(&pq, q, r, depth - 1, out, count, room);
    const GxmImVertex qr = gxm_gouraud_middle(q, r);
    return gxm_gouraud_split(&pq, q, &qr, depth - 1, out, count, room) && gxm_gouraud_split(p, &pq, r, depth - 1, out, count, room) &&
           gxm_gouraud_split(&pq, &qr, r, depth - 1, out, count, room);
}

/* The vertices with w a share of the largest, in 0..1: the same places on the screen, and a w and a colour times w that half floats hold
 * (kProjectedSource). */
static inline void gxm_gouraud_share_w(GxmImVertex *v, uint32_t count)
{
    float most = 0.0f;
    for (uint32_t k = 0; k < count; k++) most = gxm_maxf(most, v[k].pos[3]);
    const float scale = most > 0.0f ? 1.0f / most : 1.0f;
    for (uint32_t k = 0; k < count; k++, v++) {
#ifdef __ARM_NEON
        vst1q_f32(v->pos, vmulq_n_f32(vld1q_f32(v->pos), scale));
#else
        for (int i = 0; i < 4; i++) v->pos[i] *= scale;
#endif
        v->fog = 1.0f;
    }
}

/* The vertex on the screen: its position and texture coordinates over w, and 1 / w in the fog factor's place. */
static inline void gxm_gouraud_project(GxmImVertex *v)
{
    const float q = 1.0f / v->pos[3];
#ifdef __ARM_NEON
    vst1q_f32(v->pos, vmulq_n_f32(vld1q_f32(v->pos), q));
#else
    for (int i = 0; i < 3; i++) v->pos[i] *= q;
#endif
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
