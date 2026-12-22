/* testpair.h: a mesh whose alpha test's failing fragments still write colour (ALPHA_TEST_TWO_PASS, FB_ONLY) in fewer and cheaper passes
 * than a passing half with depth and a failing half without, each shading every pixel with a discard.
 *
 * By triangle: where every texel in reach of a triangle passes, it is one draw with no test, writing depth; where every one fails, one
 * draw writing none. By group: a run of triangles none of which can hide a later one of the run gives every fragment the depth test it had
 * from the depth before the run, so its colour is one draw with no test and no depth write, and its depth comes after: the triangles that
 * pass by the ISP alone, the tested ones by a program that writes no colour. The groups follow the bucket's order, so between groups
 * nothing changes.
 *
 * Triangle T cannot hide the later triangle L, seen from the eye, when L lies wholly on the eye's side of T's plane, or T wholly beyond L's:
 * where a pixel's ray meets both, L is the nearer. Each is a fact of the geometry but for the side of the plane the eye is on, so four bits
 * a pair are kept (GxmPairHides) and the frame reads those of its eye. Two triangles of one plane that overlap have none of the four. */
#ifndef P3_GXM_TESTPAIR_H
#define P3_GXM_TESTPAIR_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "alphatest.h"
#include "cover.h"

#define GXM_PAIR_TRIANGLES 256u /* the most a bucket has for its pairs to be kept: 32 KB of bits */
#define GXM_PAIR_WORDS (GXM_PAIR_TRIANGLES / 32u)
#define GXM_PAIR_GROUPS 48u /* more and the mesh stays a pair of passes: each group is up to three draws */
#define GXM_PAIR_DRAW_PIXELS 2048.0f /* a draw more costs the vertex phase 2 us and the render thread as much again: this many pixels' saving */
#define GXM_PAIR_FLAT 1e-5f /* of the bucket's size: how far off a plane a corner still lies on it */

enum { GXM_PAIR_TESTED, GXM_PAIR_PASSES, GXM_PAIR_FAILS };      /* a triangle's fragments, and a group of one kind alone */
enum { GXM_PAIR_APART = 3, GXM_PAIR_BOTH };                     /* a group: colour once, then depth; or the two halves */
enum { GXM_PAIR_NEAR_FRONT, GXM_PAIR_NEAR_BACK, GXM_PAIR_FAR_FRONT, GXM_PAIR_FAR_BACK, GXM_PAIR_FACTS };

typedef struct {
    uint32_t triangles, words;
    uint32_t made; /* the triangles whose facts are known: `triangles` when done (gxm_pair_hides_more) */
    float flat;    /* how far off a plane a corner still lies on it */
    float (*plane)[4]; /* per triangle, its normal and offset; a normal of 0 has no area */
    uint32_t *clear;   /* per later triangle, per fact, a bit for each earlier one it shows cannot hide it */
} GxmPairHides;

typedef struct {
    uint32_t first, end; /* triangles */
    uint8_t kind;
} GxmPairGroup;

static inline int gxm_mini(int a, int b) { return a < b ? a : b; }

/* Widens range to the least and the most of count texels: 16 at a time, the last 16 over those before. A new bucket's large triangles read some
 * hundred thousand texels in one frame. */
static inline void gxm_pair_row(const uint8_t *texel, int count, uint8_t range[2])
{
#ifdef __ARM_NEON
    if (count >= 16) {
        uint8x16_t least = vld1q_u8(texel + count - 16), most = least;
        for (int x = 0; x + 16 < count; x += 16) {
            const uint8x16_t some = vld1q_u8(texel + x);
            least = vminq_u8(least, some), most = vmaxq_u8(most, some);
        }
        uint8x8_t low = vpmin_u8(vget_low_u8(least), vget_high_u8(least)), high = vpmax_u8(vget_low_u8(most), vget_high_u8(most));
        low = vpmin_u8(low, low), high = vpmax_u8(high, high);
        low = vpmin_u8(low, low), high = vpmax_u8(high, high);
        const uint8_t lowest = vget_lane_u8(low, 0) < vget_lane_u8(low, 1) ? vget_lane_u8(low, 0) : vget_lane_u8(low, 1);
        const uint8_t highest = vget_lane_u8(high, 0) > vget_lane_u8(high, 1) ? vget_lane_u8(high, 0) : vget_lane_u8(high, 1);
        if (lowest < range[0]) range[0] = lowest;
        if (highest > range[1]) range[1] = highest;
        return;
    }
#endif
    for (int x = 0; x < count; x++) {
        if (texel[x] < range[0]) range[0] = texel[x];
        if (texel[x] > range[1]) range[1] = texel[x];
    }
}

/* The least and the most texel alpha a sample at uv within the box of three corners can read, wrapped, filtered or not. Returns the texels read. */
static inline uint32_t gxm_pair_texels(const uint8_t *alpha, int w, int h, const float *a, const float *b, const float *c, uint8_t range[2])
{
    const float *uv[3] = {a, b, c};
    const int size[2] = {w, h};
    int from[2], count[2];
    for (int k = 0; k < 2; k++) {
        const float lo = gxm_minf(uv[0][k], gxm_minf(uv[1][k], uv[2][k])) * (float)size[k], hi = gxm_maxf(uv[0][k], gxm_maxf(uv[1][k], uv[2][k])) * (float)size[k];
        from[k] = 0;
        count[k] = size[k];
        if (!(lo > -1e6f && hi < 1e6f) || hi - lo > (float)size[k]) continue;
        const int first = (int)gxm_floorf(lo - 0.5625f), last = (int)gxm_floorf(hi - 0.4375f) + 1;
        if (last - first + 1 >= size[k]) continue;
        from[k] = ((first % size[k]) + size[k]) % size[k];
        count[k] = last - first + 1;
    }
    range[0] = 255;
    range[1] = 0;
    for (int y = 0; y < count[1]; y++) {
        const uint8_t *row = alpha + (from[1] + y) % h * w;
        const int right = gxm_mini(count[0], w - from[0]);
        gxm_pair_row(row + from[0], right, range);
        gxm_pair_row(row, count[0] - right, range);
        if (range[0] == 0 && range[1] == 255) return (uint32_t)((y + 1) * count[0]);
    }
    return (uint32_t)(count[0] * count[1]);
}

/* What the test does to every fragment whose texel alpha is in range[0] to range[1] and vertex alpha in range[2] to range[3], 0 to 255, its
 * material's alpha 0 to 1. */
static inline uint8_t gxm_pair_class(uint32_t test1, const uint8_t range[4], float material)
{
    const GxmAlphaTest t = gxm_alpha_test(test1, 1, (float)range[0] / 255.0f * ((float)range[2] / 255.0f * material),
                                          (float)range[1] / 255.0f * ((float)range[3] / 255.0f * material));
    return t.onePass == ONE_PASS_CANNOT_FAIL ? GXM_PAIR_PASSES : t.onePass == ONE_PASS_CANNOT_PASS ? GXM_PAIR_FAILS : GXM_PAIR_TESTED;
}

static inline float gxm_pair_side(const float plane[4], const float *p) { return plane[0] * p[0] + plane[1] * p[1] + plane[2] * p[2] + plane[3]; }

/* Two triangles of one plane share no area: a side of one has the other wholly beyond it. */
static inline int gxm_pair_apart(const float *a[3], const float *b[3], const float normal[3], float flat)
{
    for (int turn = 0; turn < 2; turn++) {
        const float **t = turn ? b : a, **o = turn ? a : b;
        for (int k = 0; k < 3; k++) {
            const float *p = t[k], *q = t[(k + 1) % 3], *r = t[(k + 2) % 3];
            const float d[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};
            float n[3] = {d[1] * normal[2] - d[2] * normal[1], d[2] * normal[0] - d[0] * normal[2], d[0] * normal[1] - d[1] * normal[0]};
            const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (length == 0.0f) return 0;
            const float own = n[0] * (r[0] - p[0]) + n[1] * (r[1] - p[1]) + n[2] * (r[2] - p[2]), sign = own > 0.0f ? 1.0f : -1.0f;
            int beyond = 1;
            for (int c = 0; c < 3; c++)
                beyond &= sign * (n[0] * (o[c][0] - p[0]) + n[1] * (o[c][1] - p[1]) + n[2] * (o[c][2] - p[2])) <= flat * length;
            if (beyond) return 1;
        }
    }
    return 0;
}

/* The planes of a bucket's triangles in the order they are drawn, none of their facts yet; its arrays are one block at `plane`, freed with
 * free(). triangles 0: too many, or no memory. */
static inline GxmPairHides gxm_pair_hides_begin(const uint16_t *index, uint32_t triangles, const float *positions)
{
    GxmPairHides h = {0};
    if (triangles == 0 || triangles > GXM_PAIR_TRIANGLES) return h;
    const uint32_t words = (triangles + 31u) / 32u;
    h.plane = calloc(triangles, sizeof *h.plane + GXM_PAIR_FACTS * words * sizeof *h.clear);
    if (h.plane == NULL) return h;
    h.clear = (uint32_t *)(h.plane + triangles);
    h.triangles = triangles;
    h.words = words;
    float lo[3], hi[3], size = 0.0f;
    memcpy(lo, positions + index[0] * 3u, sizeof lo);
    memcpy(hi, lo, sizeof hi);
    for (uint32_t i = 0; i < triangles * 3u; i++)
        for (int c = 0; c < 3; c++) {
            lo[c] = gxm_minf(lo[c], positions[index[i] * 3u + (uint32_t)c]);
            hi[c] = gxm_maxf(hi[c], positions[index[i] * 3u + (uint32_t)c]);
        }
    for (int c = 0; c < 3; c++) size = gxm_maxf(size, hi[c] - lo[c]);
    h.flat = size * GXM_PAIR_FLAT;
    for (uint32_t t = 0; t < triangles; t++) {
        const float *a = positions + index[t * 3u] * 3u, *b = positions + index[t * 3u + 1u] * 3u, *c = positions + index[t * 3u + 2u] * 3u;
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length == 0.0f) continue;
        for (int k = 0; k < 3; k++) h.plane[t][k] = n[k] / length;
        h.plane[t][3] = -(h.plane[t][0] * a[0] + h.plane[t][1] * a[1] + h.plane[t][2] * a[2]);
    }
    return h;
}

/* The facts of the next triangles against those before them, until `most` comparisons are passed; returns how many it made. A comparison is
 * some 150 instructions and a bucket has up to 32,640, so a frame of the game makes a share of them. */
static inline uint32_t gxm_pair_hides_more(GxmPairHides *h, const uint16_t *index, const float *positions, uint32_t most)
{
    const uint32_t words = h->words;
    const float flat = h->flat;
    uint32_t compared = 0;
    for (; h->made < h->triangles && compared < most; h->made++) {
        const uint32_t l = h->made;
        const float *later[3] = {positions + index[l * 3u] * 3u, positions + index[l * 3u + 1u] * 3u, positions + index[l * 3u + 2u] * 3u};
        uint32_t *clear = h->clear + l * GXM_PAIR_FACTS * words;
        for (uint32_t t = 0; t < l; t++, compared++) {
            const float *earlier[3] = {positions + index[t * 3u] * 3u, positions + index[t * 3u + 1u] * 3u, positions + index[t * 3u + 2u] * 3u};
            float least[2] = {INFINITY, INFINITY}, most[2] = {-INFINITY, -INFINITY}; /* L's corners off T's plane, T's off L's */
            for (int c = 0; c < 3; c++) {
                const float off[2] = {gxm_pair_side(h->plane[t], later[c]), gxm_pair_side(h->plane[l], earlier[c])};
                for (int k = 0; k < 2; k++) {
                    least[k] = gxm_minf(least[k], off[k]);
                    most[k] = gxm_maxf(most[k], off[k]);
                }
            }
            const int facts[GXM_PAIR_FACTS] = {least[0] >= -flat, most[0] <= flat, most[1] <= flat, least[1] >= -flat};
            const int coplanar = (facts[0] && facts[1]) || (facts[2] && facts[3]);
            if (coplanar && !gxm_pair_apart(earlier, later, h->plane[t], flat)) continue;
            for (int f = 0; f < GXM_PAIR_FACTS; f++)
                if (facts[f]) clear[(uint32_t)f * words + t / 32u] |= 1u << (t % 32u);
        }
    }
    return compared;
}

/* The eye of a clip matrix (rows x, y, z, w over a point's x, y, z, 1), where x, y and w are 0; *turn the sign of a triangle's winding on
 * the screen (counter-clockwise with y up is 1) seen from the front of its plane. 0 for a projection with no eye. */
static inline int gxm_pair_eye(const float clip[4][4], float eye[3], int *turn)
{
    const float *x = clip[0], *y = clip[1], *w = clip[3];
    const float yw[3] = {y[1] * w[2] - y[2] * w[1], y[2] * w[0] - y[0] * w[2], y[0] * w[1] - y[1] * w[0]};
    const float wx[3] = {w[1] * x[2] - w[2] * x[1], w[2] * x[0] - w[0] * x[2], w[0] * x[1] - w[1] * x[0]};
    const float xy[3] = {x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
    const float det = x[0] * yw[0] + x[1] * yw[1] + x[2] * yw[2];
    const float lengths = sqrtf((x[0] * x[0] + x[1] * x[1] + x[2] * x[2]) * (y[0] * y[0] + y[1] * y[1] + y[2] * y[2]) * (w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
    if (!(fabsf(det) > 1e-4f * lengths)) return 0;
    for (int c = 0; c < 3; c++) eye[c] = -(x[3] * yw[c] + y[3] * wx[c] + w[3] * xy[c]) / det;
    *turn = det < 0.0f ? 1 : -1;
    return 1;
}

/* The bucket's groups for this eye, into group; 0 when more than GXM_PAIR_GROUPS. `kind` is each triangle's class (NULL: all tested), hides
 * NULL (or eye NULL) when nothing shows what hides what: then only triangles of one class share a group. drawn: the winding, times `turn`,
 * the culling keeps, 0 both. */
static inline uint32_t gxm_pair_groups(const GxmPairHides *hides, const uint8_t *kind, uint32_t triangles, const float *eye, int turn, int drawn,
                                       GxmPairGroup group[GXM_PAIR_GROUPS])
{
    const int proven = hides != NULL && hides->triangles == triangles && eye != NULL;
    uint32_t front[GXM_PAIR_WORDS] = {0}, writes[GXM_PAIR_WORDS] = {0}, count = 0;
    int open = 1;
    for (uint32_t t = 0; t < triangles; t++) {
        const uint8_t own = kind != NULL ? kind[t] : GXM_PAIR_TESTED;
        int seen = 1, inFront = 0;
        if (proven) {
            inFront = gxm_pair_side(hides->plane[t], eye) > 0.0f;
            if (inFront) front[t / 32u] |= 1u << (t % 32u);
            const float *n = hides->plane[t];
            seen = (n[0] != 0.0f || n[1] != 0.0f || n[2] != 0.0f) && (drawn == 0 || (inFront ? turn : -turn) == drawn);
        }
        GxmPairGroup *g = count != 0 ? &group[count - 1u] : NULL;
        if (!seen && g != NULL) { /* it draws no pixel, so it goes with any group */
            g->end = t + 1u;
            continue;
        }
        uint32_t hidden = 0;
        if (seen && proven && g != NULL) {
            const uint32_t *nearFront = hides->clear + t * GXM_PAIR_FACTS * hides->words, *nearBack = nearFront + hides->words;
            const uint32_t *far = nearFront + (inFront ? GXM_PAIR_FAR_FRONT : GXM_PAIR_FAR_BACK) * hides->words;
            for (uint32_t k = 0; k < hides->words; k++)
                hidden |= writes[k] & ~((front[k] & nearFront[k]) | (~front[k] & nearBack[k]) | far[k]);
        }
        const int alike = g != NULL && g->kind == own;
        const int joins = g != NULL && (alike || g->kind == GXM_PAIR_BOTH + own || (proven && open && hidden == 0));
        open &= hidden == 0; /* depth after colour still holds for the group; one of a kind alone does without */
        if (!joins) {
            if (count == GXM_PAIR_GROUPS) return 0;
            g = &group[count++];
            *g = (GxmPairGroup){t, t, own == GXM_PAIR_TESTED ? (proven ? GXM_PAIR_APART : GXM_PAIR_BOTH) : own};
            memset(writes, 0, sizeof writes);
            open = 1;
        }
        if (seen && proven && own != g->kind) g->kind = GXM_PAIR_APART;
        g->end = t + 1u;
        if (seen && proven && own != GXM_PAIR_FAILS) writes[t / 32u] |= 1u << (t % 32u);
    }
    return count;
}

#ifdef __ARM_NEON
/* The pixels of a width x height target the triangle covers, at most: its area, or its box's on the target; 0 for one that reaches behind
 * the near plane. column: the clip matrix's. The corners go together, corner 2 twice, over reciprocals two Newton steps close. */
static inline float gxm_pair_pixels(const float32x4_t column[4], const float *const corner[3], float width, float height)
{
    float32x4_t v[3];
    for (int c = 0; c < 3; c++) {
        const float32x2_t xy = vld1_f32(corner[c]), z = vld1_dup_f32(corner[c] + 2);
        v[c] = vaddq_f32(vmlaq_lane_f32(vmlaq_lane_f32(vmulq_lane_f32(column[0], xy, 0), column[1], xy, 1), column[2], z, 0), column[3]);
    }
    const float32x4x2_t even = vzipq_f32(v[0], v[2]), odd = vzipq_f32(v[1], v[2]);
    const float32x4x2_t xy = vzipq_f32(even.val[0], odd.val[0]), zw = vzipq_f32(even.val[1], odd.val[1]);
    const float32x4_t w = zw.val[1];
    const uint32x4_t shown = vandq_u32(vcgtq_f32(w, vdupq_n_f32(0.0f)), vcgeq_f32(vaddq_f32(zw.val[0], w), vdupq_n_f32(0.0f)));
    const uint32x2_t all = vand_u32(vget_low_u32(shown), vget_high_u32(shown));
    if ((vget_lane_u32(all, 0) & vget_lane_u32(all, 1)) == 0) return 0.0f;
    float32x4_t over = vrecpeq_f32(w);
    over = vmulq_f32(over, vrecpsq_f32(w, over));
    over = vmulq_f32(over, vrecpsq_f32(w, over));
    const float32x4_t one = vdupq_n_f32(1.0f);
    const float32x4_t x = vmulq_n_f32(vaddq_f32(vmulq_f32(xy.val[0], over), one), 0.5f * width);
    const float32x4_t y = vmulq_n_f32(vsubq_f32(one, vmulq_f32(xy.val[1], over)), 0.5f * height);
    const float32x2_t x01 = vget_low_f32(x), x22 = vget_high_f32(x), y01 = vget_low_f32(y), y22 = vget_high_f32(y);
    const float target[2] = {width, height};
    const float32x2_t size = vld1_f32(target), none = vdup_n_f32(0.0f);
    const float32x2_t low = vpmin_f32(vmin_f32(x01, x22), vmin_f32(y01, y22)), high = vpmax_f32(vmax_f32(x01, x22), vmax_f32(y01, y22));
    const float32x2_t side = vmax_f32(vsub_f32(vmin_f32(high, size), vmax_f32(low, none)), none);
    const float32x2_t dx = vsub_f32(x01, x22), dy = vsub_f32(y01, y22); /* corners 0 and 1 from corner 2 */
    const float whole = 0.5f * fabsf(vget_lane_f32(dx, 0) * vget_lane_f32(dy, 1) - vget_lane_f32(dx, 1) * vget_lane_f32(dy, 0));
    const float box = vget_lane_f32(side, 0) * vget_lane_f32(side, 1);
    return whole < box ? whole : box;
}
#else
static inline float gxm_pair_pixels(const float clip[4][4], const float *const corner[3], float width, float height)
{
    float at[3][2], lo[2] = {width, height}, hi[2] = {0.0f, 0.0f};
    for (uint32_t c = 0; c < 3u; c++) {
        const float *p = corner[c];
        float v[4];
        for (int r = 0; r < 4; r++) v[r] = clip[r][0] * p[0] + clip[r][1] * p[1] + clip[r][2] * p[2] + clip[r][3];
        if (!(v[3] > 0.0f) || v[2] < -v[3]) return 0.0f;
        at[c][0] = (v[0] / v[3] + 1.0f) * 0.5f * width;
        at[c][1] = (1.0f - v[1] / v[3]) * 0.5f * height;
        for (int a = 0; a < 2; a++) {
            lo[a] = gxm_minf(lo[a], at[c][a]);
            hi[a] = gxm_maxf(hi[a], at[c][a]);
        }
    }
    const float box = gxm_maxf(gxm_minf(hi[0], width) - gxm_maxf(lo[0], 0.0f), 0.0f) * gxm_maxf(gxm_minf(hi[1], height) - gxm_maxf(lo[1], 0.0f), 0.0f);
    const float whole = 0.5f * fabsf((at[1][0] - at[0][0]) * (at[2][1] - at[0][1]) - (at[2][0] - at[0][0]) * (at[1][1] - at[0][1]));
    return gxm_minf(whole, box);
}
#endif

/* The groups save more than their draws over the pair's two cost: the pixels of the groups that are no pair, a triangle's at most its box's
 * on a width x height target, against GXM_PAIR_DRAW_PIXELS for each. */
static inline int gxm_pair_worth(const GxmPairGroup *group, uint32_t groups, const uint8_t *kind, const uint16_t *index, const float *positions,
                                 const float clip[4][4], float width, float height)
{
    uint32_t draws = 0;
    for (uint32_t k = 0; k < groups; k++) {
        uint32_t has[3] = {0, 0, 0};
        for (uint32_t t = group[k].first; t < group[k].end; t++) has[kind[t]] = 1;
        draws += group[k].kind == GXM_PAIR_BOTH ? 2u : group[k].kind == GXM_PAIR_APART ? 1u + has[GXM_PAIR_PASSES] + has[GXM_PAIR_TESTED] : 1u;
    }
    if (draws <= 2u) return 1;
    const float needs = (float)(draws - 2u) * GXM_PAIR_DRAW_PIXELS;
    float area = 0.0f;
#ifdef __ARM_NEON
    float32x4_t seen[4];
    for (int c = 0; c < 4; c++) {
        const float column[4] = {clip[0][c], clip[1][c], clip[2][c], clip[3][c]};
        seen[c] = vld1q_f32(column);
    }
#else
    const float (*seen)[4] = clip;
#endif
    for (uint32_t k = 0; k < groups; k++) {
        if (group[k].kind == GXM_PAIR_BOTH) continue;
        for (uint32_t t = group[k].first; t < group[k].end; t++) {
            const uint16_t *own = index + t * 3u;
            const float *const corner[3] = {positions + own[0] * 3u, positions + own[1] * 3u, positions + own[2] * 3u};
            area += gxm_pair_pixels(seen, corner, width, height);
            if (area >= needs) return 1;
        }
    }
    return 0;
}

#endif
