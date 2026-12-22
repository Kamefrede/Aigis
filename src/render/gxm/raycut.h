/* The part of a light ray that shows (gxm.c cut_rays), as pure functions so a host test reaches them (tools/p3/tests/gxm_raycut_test.c).
 *
 * A ray is a quad over a rectangle of UV holding one beam of its texture, most of it empty. Its shape is the convex hull of the rectangle's
 * samples that can give a fragment the GS's alpha 1 or more, at most GXM_RAY_CORNERS corners, found once per texture and rectangle. The
 * texture repeats, so the rectangle's last half texel in v blends the last row with the first: where that row is wider than the beam's end,
 * a strip of its own holds it, sharing the hull's points on their common line, so no pixel there is missed or drawn twice. */
#ifndef P3_GXM_RAYCUT_H
#define P3_GXM_RAYCUT_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "cover.h"
#include "support.h"

#define GXM_RAY_CORNERS 6
#define GXM_RAY_POINTS (GXM_RAY_CORNERS + 4)
#define GXM_RAY_INDICES (3 * (GXM_RAY_POINTS - 2))
/* A shape with more than this share of its rectangle is not worth its corners. */
#define GXM_RAY_MAX_SHARE 0.9f
/* The most triangles of a mesh of rays. */
#define GXM_RAY_TRIANGLES 128

typedef struct {
    GxmSupportBand uv; /* the rectangle */
    int fades;         /* its quads have alpha 0 at v0 */
    float share;       /* the shape's part of the rectangle; over GXM_RAY_MAX_SHARE: draw the quads whole */
    int points, indices; /* 0: nothing shows */
    float at[GXM_RAY_POINTS][2]; /* from (0, 0) at (u0, v0) to (1, 1) at (u1, v1) */
    uint16_t index[GXM_RAY_INDICES];
} GxmRayShape;

static inline float gxm_ray_area(const float (*p)[2], int count)
{
    float twice = 0.0f;
    for (int k = 2; k < count; k++) twice += gxm_support_cross(p[0], p[k - 1], p[k]);
    return fabsf(twice) * 0.5f;
}

/* The convex hull of the spans left[k] to right[k] on the lines v = y0 + k (none where left > right), in out, which holds 2 * lines points:
 * up the right side and down the left one, collinear points left out. */
static inline int gxm_ray_hull(const float *left, const float *right, int y0, int lines, float (*out)[2])
{
    int count = 0;
    for (int side = 0; side < 2; side++) {
        const int start = count;
        for (int i = 0; i < lines; i++) {
            const int k = side == 0 ? i : lines - 1 - i;
            if (left[k] > right[k]) continue;
            const float p[2] = {side == 0 ? right[k] : left[k], (float)(y0 + k)};
            while (count - start >= 2 && gxm_support_cross(out[count - 2], out[count - 1], p) <= 0.0f) count--;
            memcpy(out[count++], p, sizeof p);
        }
    }
    return count;
}

/* The hull with at most `most` corners: the side whose two neighbours, made longer, meet at the least added area goes, again and again, while
 * their meeting point lies in the rectangle x0 to x1, y0 to y1. Returns the corners left. */
static inline int gxm_ray_fewer(float (*p)[2], int count, int most, float x0, float y0, float x1, float y1)
{
    while (count > most) {
        int drop = -1;
        float least = 0.0f, meet[2] = {0.0f, 0.0f};
        for (int k = 0; k < count; k++) {
            const float *a = p[(k + count - 1) % count], *b = p[k], *c = p[(k + 1) % count], *d = p[(k + 2) % count];
            const float ux = b[0] - a[0], uy = b[1] - a[1], vx = c[0] - d[0], vy = c[1] - d[1], det = ux * vy - uy * vx;
            if (fabsf(det) < 1e-6f) continue;
            const float s = ((c[0] - b[0]) * vy - (c[1] - b[1]) * vx) / det, t = ((c[0] - b[0]) * uy - (c[1] - b[1]) * ux) / det;
            if (s < 0.0f || t < 0.0f) continue;
            float m[2] = {b[0] + s * ux, b[1] + s * uy};
            if (fabsf(m[1] - y1) < 1.0f / 1024.0f) m[1] = y1; /* exactly on the seam, where the strip takes it over */
            if (m[0] < x0 || m[0] > x1 || m[1] < y0 || m[1] > y1) continue;
            const float added = fabsf(gxm_support_cross(b, m, c)) * 0.5f;
            if (drop >= 0 && added >= least) continue;
            drop = k;
            least = added;
            memcpy(meet, m, sizeof m);
        }
        if (drop < 0) break;
        memcpy(p[drop], meet, sizeof meet);
        const int gone = (drop + 1) % count;
        memmove(p[gone], p[gone + 1], (size_t)(count - 1 - gone) * sizeof *p);
        count--;
    }
    return count;
}

/* The shape of the rays over uv, a rectangle inside the unit square whose v0 and v1 are whole texels, of a w by h texture with these texel
 * alphas (doubled, a byte each). A sample between texels is taken as the largest of the four around it, half a texel more on every side for
 * the GPU's rounding of a fragment's coordinates; with fades, under the vertex alpha of a quad whose alpha goes from 0 at v0 to 1 at v1. */
static inline void gxm_ray_shape(const uint8_t *alpha, int w, int h, const GxmSupportBand *uv, int fades, GxmRayShape *shape)
{
    const float x0 = uv->u0 * (float)w, x1 = uv->u1 * (float)w;
    const int y0 = (int)(uv->v0 * (float)h), y1 = (int)(uv->v1 * (float)h), lines = y1 - y0 + 1;
    const int from = (int)floorf(x0 - 0.5f), to = (int)ceilf(x1 - 0.5f), seam = y1 - 1;
    memset(shape, 0, sizeof *shape);
    shape->uv = *uv;
    shape->fades = fades;
    float *left = malloc((size_t)lines * 2 * sizeof *left), *right = left + lines;
    float (*hull)[2] = malloc((size_t)lines * 4 * sizeof *hull), (*whole)[2] = hull + lines * 2;
    for (int k = 0; k < lines; k++) left[k] = x1 + 1.0f, right[k] = x0 - 1.0f;
    float endLeft = x1 + 1.0f, endRight = x0 - 1.0f; /* of the samples past the seam */
    int live = 0, hullCount = 0;
    for (int cy = y0 - 1; cy < y1; cy++) {
        /* The samples from cy + 0.5 to cy + 1.5. */
        const float fade = fades ? gxm_minf((float)(cy - y0) + 1.5f, (float)(y1 - y0)) / (float)(y1 - y0) : 1.0f;
        const int dead = gxm_dead_alpha(fade);
        const uint8_t *a = alpha + (cy + h) % h * w, *b = alpha + (cy + 1) % h * w;
#define GXM_RAY_LIVE(x) (a[((x) + w) % w] > dead || b[((x) + w) % w] > dead)
        int first = from, last = to;
        while (first <= last && !GXM_RAY_LIVE(first)) first++;
        while (last > first && !GXM_RAY_LIVE(last)) last--;
#undef GXM_RAY_LIVE
        if (cy == seam) hullCount = gxm_ray_hull(left, right, y0, lines - 1, hull);
        if (first > last) continue;
        live = 1;
        const float l = gxm_maxf(x0, (float)(first - 1)), r = gxm_minf(x1, (float)(last + 2));
        for (int y = cy < y0 ? y0 : cy; y <= cy + 2 && y <= y1; y++) {
            left[y - y0] = gxm_minf(left[y - y0], l);
            right[y - y0] = gxm_maxf(right[y - y0], r);
        }
        if (cy + 2 > seam) endLeft = gxm_minf(endLeft, l), endRight = gxm_maxf(endRight, r);
    }
    if (live) {
        int wholeCount = gxm_ray_hull(left, right, y0, lines, whole);
        wholeCount = gxm_ray_fewer(whole, wholeCount, GXM_RAY_CORNERS, x0, (float)y0, x1, (float)y1);
        const float wholeArea = gxm_ray_area(whole, wholeCount);
        hullCount = gxm_ray_fewer(hull, hullCount, GXM_RAY_CORNERS, x0, (float)y0, x1, (float)seam);
        /* The hull's corners on the seam, right to left: the order of its side there. */
        int on[2] = {-1, -1}, onCount = 0;
        for (int k = 0; k < hullCount && onCount < 2; k++)
            if (hull[k][1] == (float)seam) on[onCount++] = k;
        if (onCount == 2 && hull[on[0]][0] < hull[on[1]][0]) { const int swap = on[0]; on[0] = on[1]; on[1] = swap; }
        if (onCount > 0) endLeft = gxm_minf(endLeft, hull[on[onCount - 1]][0]), endRight = gxm_maxf(endRight, hull[on[0]][0]);
        const float hullArea = gxm_ray_area(hull, hullCount), endArea = endRight > endLeft ? endRight - endLeft : 0.0f;
        const int apart = hullCount >= 3 && hullCount <= GXM_RAY_CORNERS && endArea > 0.0f && hullArea + endArea < 0.98f * wholeArea;
        const float (*body)[2] = apart ? hull : whole;
        const int corners = apart ? hullCount : wholeCount;
        const float all = (x1 - x0) * (float)(y1 - y0);
        shape->share = corners <= GXM_RAY_CORNERS ? (apart ? hullArea + endArea : wholeArea) / all : 1.0f;
        if (corners <= GXM_RAY_CORNERS) {
            memcpy(shape->at, body, (size_t)corners * sizeof *body);
            shape->points = corners;
            for (int k = 2; k < corners; k++) {
                shape->index[shape->indices++] = 0;
                shape->index[shape->indices++] = (uint16_t)(k - 1);
                shape->index[shape->indices++] = (uint16_t)k;
            }
        }
        if (apart && corners <= GXM_RAY_CORNERS) {
            /* A fan from the strip's lower left corner: its lower right one, then along the seam from the right, through the hull's points. */
#define GXM_RAY_POINT(x, y) (shape->at[shape->points][0] = (x), shape->at[shape->points][1] = (y), (uint16_t)shape->points++)
            uint16_t around[5];
            int count = 0;
            const uint16_t corner = GXM_RAY_POINT(endLeft, (float)y1);
            around[count++] = GXM_RAY_POINT(endRight, (float)y1);
            if (onCount == 0 || hull[on[0]][0] != endRight) around[count++] = GXM_RAY_POINT(endRight, (float)seam);
            for (int k = 0; k < onCount; k++) around[count++] = (uint16_t)on[k];
            if (onCount == 0 || hull[on[onCount - 1]][0] != endLeft) around[count++] = GXM_RAY_POINT(endLeft, (float)seam);
#undef GXM_RAY_POINT
            for (int k = 1; k < count; k++) {
                shape->index[shape->indices++] = corner;
                shape->index[shape->indices++] = around[k - 1];
                shape->index[shape->indices++] = around[k];
            }
        }
        for (int k = 0; k < shape->points; k++) {
            shape->at[k][0] = (shape->at[k][0] - x0) / (x1 - x0);
            shape->at[k][1] = (shape->at[k][1] - (float)y0) / (float)(y1 - y0);
        }
    }
    free(left);
    free(hull);
}

/* Triangles a and b as the halves of a parallelogram whose colour is a plane over it and whose UV a rectangle inside the unit square, its v
 * on whole texels of a texture h high: its corners at (u0, v0), (u1, v0), (u0, v1) and (u1, v1), or 0. */
static inline int gxm_ray_quad(const uint16_t *a, const uint16_t *b, const float (*pos)[3], const float (*uv)[2], const uint8_t (*colour)[4], int h,
                               uint16_t corner[4], GxmSupportBand *rect)
{
    int own = -1, shared = 0;
    for (int k = 0; k < 3; k++) {
        if (b[k] == a[0] || b[k] == a[1] || b[k] == a[2]) shared++;
        else own = k;
    }
    if (shared != 2 || own < 0) return 0;
    const uint16_t v[4] = {a[0], a[1], a[2], b[own]};
    GxmSupportBand r = {uv[v[0]][0], uv[v[0]][1], uv[v[0]][0], uv[v[0]][1]};
    for (int k = 1; k < 4; k++) {
        r.u0 = gxm_minf(r.u0, uv[v[k]][0]), r.u1 = gxm_maxf(r.u1, uv[v[k]][0]);
        r.v0 = gxm_minf(r.v0, uv[v[k]][1]), r.v1 = gxm_maxf(r.v1, uv[v[k]][1]);
    }
    if (!(r.u0 >= 0.0f && r.v0 >= 0.0f && r.u1 <= 1.0f && r.v1 <= 1.0f && r.u0 < r.u1 && r.v0 < r.v1)) return 0;
    if (r.v0 * (float)h != floorf(r.v0 * (float)h) || r.v1 * (float)h != floorf(r.v1 * (float)h)) return 0;
    uint16_t *at = corner;
    int seen = 0, places[4];
    for (int k = 0; k < 4; k++) {
        const float x = uv[v[k]][0], y = uv[v[k]][1];
        if ((x != r.u0 && x != r.u1) || (y != r.v0 && y != r.v1)) return 0;
        places[k] = (x == r.u1) | (y == r.v1) << 1;
        at[places[k]] = v[k];
        seen |= 1 << places[k];
    }
    if (seen != 15) return 0;
    /* b's own corner lies opposite the one it leaves out: the two triangles share a diagonal, not a side. */
    int alone = 0;
    while (v[alone] == b[0] || v[alone] == b[1] || v[alone] == b[2]) alone++;
    if ((places[alone] ^ places[3]) != 3) return 0;
    float off = 0.0f, across = 0.0f;
    for (int c = 0; c < 3; c++) {
        off += fabsf((pos[at[0]][c] - pos[at[1]][c]) - (pos[at[2]][c] - pos[at[3]][c]));
        across += fabsf(pos[at[0]][c] - pos[at[3]][c]);
    }
    if (!(off <= across * (1.0f / 65536.0f))) return 0;
    if (colour != NULL)
        for (int c = 0; c < 4; c++)
            if (colour[at[0]][c] != colour[at[1]][c] || colour[at[2]][c] != colour[at[3]][c]) return 0;
    *rect = r;
    return 1;
}

/* The sides of a mesh's quads, by where their ends are. */
#define GXM_RAY_SIDES 1024
typedef struct {
    uint32_t key[GXM_RAY_SIDES]; /* 0: free */
} GxmRaySides;

static inline uint32_t gxm_ray_place(const float *p)
{
    const float at[3] = {p[0] + 0.0f, p[1] + 0.0f, p[2] + 0.0f}; /* -0 as 0 */
    uint32_t bits[3];
    memcpy(bits, at, sizeof bits);
    uint32_t mix = (bits[0] * 0x9e3779b1u ^ bits[1]) * 0x85ebca77u;
    mix = (mix ^ mix >> 15 ^ bits[2]) * 0xc2b2ae3du;
    return mix ^ mix >> 13;
}

/* Adds the sides of the quad of corners a, b, c, d in turn; 1 when a quad before it has one of them, and cutting either alone could open a
 * crack between the two. Two sides of one key count as one side: the mesh is then drawn whole for nothing, never cut wrongly. */
static inline int gxm_ray_joined(GxmRaySides *sides, const float *a, const float *b, const float *c, const float *d)
{
    const uint32_t place[4] = {gxm_ray_place(a), gxm_ray_place(b), gxm_ray_place(c), gxm_ray_place(d)};
    for (int k = 0; k < 4; k++) {
        const uint32_t p = place[k], q = place[(k + 1) % 4], key = (p + q) | 1u;
        uint32_t slot = key >> 22;
        for (; sides->key[slot] != 0; slot = (slot + 1) % GXM_RAY_SIDES)
            if (sides->key[slot] == key) return 1;
        sides->key[slot] = key;
    }
    return 0;
}

/* What cut_rays does with a mesh's next ray, its corners from gxm_ray_quad. Unlit: alpha 0 at both ends, so it draws nothing and no crack can
 * open beside it. A spell's unlit rays all lie on one point, and their sides are not added. Joined: the mesh stays whole. */
enum { GXM_RAY_UNLIT, GXM_RAY_LIT, GXM_RAY_JOINED };
static inline int gxm_ray_next(GxmRaySides *sides, const float (*position)[3], const uint8_t (*colour)[4], const uint16_t corner[4])
{
    if (colour[corner[0]][3] == 0 && colour[corner[2]][3] == 0) return GXM_RAY_UNLIT;
    return gxm_ray_joined(sides, position[corner[0]], position[corner[1]], position[corner[3]], position[corner[2]]) ? GXM_RAY_JOINED : GXM_RAY_LIT;
}

#endif
