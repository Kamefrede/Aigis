/* The part of a textured quad that shows (gxm.c cut_quad), as pure functions so a host test reaches them (tools/p3/tests/gxm_quadcut_test.c).
 *
 * A spell's petals and glints are each one quad, most of whose texels have alpha 0. The quad's shape is its texture's alpha bands (support.h),
 * joined two and two until few are left, as triangles without a crack: bands that touch share every point on their common line. A shape is
 * found once per texture and rectangle, and its vertices made once per geometry, so a draw costs the CPU no more than whether to take it. */
#ifndef P3_GXM_QUADCUT_H
#define P3_GXM_QUADCUT_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "cover.h"
#include "support.h"

/* More than 8 bands save Frolic's petals and glints under 0.05 ms, and 16 cost more than they save (gpu-model.py). */
#define GXM_QUAD_BANDS 8
#define GXM_QUAD_POINTS (4 * GXM_QUAD_BANDS)
#define GXM_QUAD_INDICES (3 * 6 * GXM_QUAD_BANDS)
/* A shape with more than this share of its rectangle is not worth its vertices. */
#define GXM_QUAD_MAX_SHARE 0.9f
/* What a pixel left out saves and a vertex costs (gpu-model.py: a textured blended fragment, a lit and fogged vertex). */
#define GXM_QUAD_PIXEL_NS 1.9f
#define GXM_QUAD_VERTEX_NS 100.0f

typedef struct {
    GxmSupportBand uv;   /* the rectangle */
    float share;         /* the shape's part of it */
    int points, indices; /* 0: nothing shows */
    float at[GXM_QUAD_POINTS][2]; /* from (0, 0) at (u0, v0) to (1, 1) at (u1, v1) */
    uint16_t index[GXM_QUAD_INDICES]; /* every triangle turns from +u to +v */
} GxmQuadShape;

static inline float gxm_quad_size(const GxmSupportBand *b) { return (b->u1 - b->u0) * (b->v1 - b->v0); }

/* The band over a and the one after it. */
static inline GxmSupportBand gxm_quad_both(const GxmSupportBand *a, const GxmSupportBand *b)
{
    return (GxmSupportBand){gxm_minf(a->u0, b->u0), a->v0, gxm_maxf(a->u1, b->u1), b->v1};
}

/* Joins neighbours at the least added area until at most `most` are left; returns how many. */
static inline int gxm_quad_fewer(GxmSupportBand *band, int count, int most)
{
    if (count <= most) return count;
    float *added = malloc((size_t)count * sizeof *added); /* by joining a band with its next */
    int *next = malloc((size_t)count * sizeof *next), left = count;
#define GXM_QUAD_ADDED(a, b) (both = gxm_quad_both(&band[a], &band[b]), gxm_quad_size(&both) - gxm_quad_size(&band[a]) - gxm_quad_size(&band[b]))
    GxmSupportBand both;
    for (int k = 0; k < count; k++) {
        next[k] = k + 1;
        added[k] = k + 1 < count ? GXM_QUAD_ADDED(k, k + 1) : INFINITY;
    }
    for (; left > most; left--) {
        int best = 0, before = -1;
        for (int k = 0, last = -1; next[k] < count; last = k, k = next[k])
            if (k == 0 || added[k] < added[best]) best = k, before = last;
        const int gone = next[best];
        band[best] = gxm_quad_both(&band[best], &band[gone]);
        next[best] = next[gone];
        added[best] = next[best] < count ? GXM_QUAD_ADDED(best, next[best]) : INFINITY;
        if (before >= 0) added[before] = GXM_QUAD_ADDED(before, best);
    }
#undef GXM_QUAD_ADDED
    for (int k = 0, out = 0; k < count; k = next[k]) band[out++] = band[k];
    free(added);
    free(next);
    return left;
}

/* A texture's bands, and the same joined to half as many, a quarter and so on to one, each cut holding all the finer one's: a small sprite's
 * bands cost the CPU more than the pixels between the fewer ones cost the GPU. */
#define GXM_BAND_CUTS 7
typedef struct {
    GxmSupportBand *band; /* every cut's, one after another; the first cut's are the texture's own */
    int cuts;
    uint16_t first[GXM_BAND_CUTS], count[GXM_BAND_CUTS];
    float area[GXM_BAND_CUTS]; /* the share of the unit square a cut's bands hold, what they join included */
    GxmSupportBand hull;       /* the rectangle that holds them */
} GxmBandCuts;

/* The cuts of `count` bands, at least one; band: room for twice as many. */
static inline void gxm_band_cuts(GxmSupportBand *band, int count, GxmBandCuts *c)
{
    *c = (GxmBandCuts){.band = band, .hull = band[0]};
    int first = 0;
    for (;; c->cuts++) {
        float area = 0.0f;
        for (int k = first; k < first + count; k++) area += gxm_quad_size(&band[k]);
        c->first[c->cuts] = (uint16_t)first, c->count[c->cuts] = (uint16_t)count, c->area[c->cuts] = area;
        if (c->cuts == 0)
            for (int k = 1; k < count; k++) c->hull = gxm_quad_both(&c->hull, &band[k]);
        if (count == 1 || c->cuts + 1 == GXM_BAND_CUTS) break;
        memcpy(band + first + count, band + first, (size_t)count * sizeof *band);
        first += count;
        count = gxm_quad_fewer(band + first, count, count / 2);
    }
    c->cuts++;
}

/* The pixels a band costs: 71 render-thread instructions at 4.645 ns, against 1.9 ns for a textured blended pixel. */
#define GXM_BAND_PIXELS 174.0f

/* The cut that costs a sprite of `pixels` least, the finer of two alike. */
static inline int gxm_band_cut(const GxmBandCuts *c, float pixels)
{
    int best = 0;
    float least = INFINITY;
    for (int k = 0; k < c->cuts; k++) {
        const float cost = c->area[k] * pixels + (float)c->count[k] * GXM_BAND_PIXELS;
        if (cost < least) least = cost, best = k;
    }
    return best;
}

/* The bands of `count`, top to bottom, that can reach the target, a pixel to spare; returns how many, the first in *first. map, growV:
 * gxm_support_map's. */
static inline uint32_t gxm_bands_shown(const float map[6], float growV, const GxmSupportBand *band, uint32_t count, float width, float height, uint32_t *first)
{
    const float size[2] = {width, height};
    float low = -INFINITY, high = INFINITY;
    for (int k = 0; k < 2; k++) {
        const float at = map[k * 3], u = map[k * 3 + 1], v = map[k * 3 + 2];
        if (!(fabsf(v) > 1e-3f)) continue;
        const float from = (-1.0f - at - gxm_maxf(u, 0.0f)) / v, to = (size[k] + 1.0f - at - gxm_minf(u, 0.0f)) / v;
        low = gxm_maxf(low, gxm_minf(from, to)), high = gxm_minf(high, gxm_maxf(from, to));
    }
    uint32_t from = 0;
    while (count > 0 && band[from].v1 + growV < low) from++, count--;
    while (count > 0 && band[from + count - 1u].v0 - growV > high) count--;
    *first = from;
    return count;
}

/* The points of the shape on the line v that lie from u0 to u1, left to right, into out. */
static inline int gxm_quad_line(const GxmQuadShape *s, const float (*place)[2], float v, float u0, float u1, uint16_t out[4])
{
    int count = 0;
    for (int k = 0; k < s->points; k++) {
        if (place[k][1] != v || place[k][0] < u0 || place[k][0] > u1) continue;
        int at = count++;
        for (; at > 0 && place[out[at - 1]][0] > place[k][0]; at--) out[at] = out[at - 1];
        out[at] = (uint16_t)k;
    }
    return count;
}

/* The shape of a texture's alpha bands (top to bottom, none over another) inside uv. */
static inline void gxm_quad_shape(const GxmSupportBand *bands, int count, const GxmSupportBand *uv, GxmQuadShape *s)
{
    GxmSupportBand *own = malloc((size_t)(count > 0 ? count : 1) * sizeof *own);
    int kept = 0;
    for (int k = 0; k < count; k++) {
        const GxmSupportBand b = {gxm_maxf(bands[k].u0, uv->u0), gxm_maxf(bands[k].v0, uv->v0), gxm_minf(bands[k].u1, uv->u1), gxm_minf(bands[k].v1, uv->v1)};
        if (b.u0 < b.u1 && b.v0 < b.v1) own[kept++] = b;
    }
    kept = gxm_quad_fewer(own, kept, GXM_QUAD_BANDS);
    *s = (GxmQuadShape){.uv = *uv};
    float place[GXM_QUAD_POINTS][2], area = 0.0f;
    for (int k = 0; k < kept; k++) {
        const float corner[4][2] = {{own[k].u0, own[k].v0}, {own[k].u1, own[k].v0}, {own[k].u0, own[k].v1}, {own[k].u1, own[k].v1}};
        for (int c = 0; c < 4; c++) {
            int p = 0;
            while (p < s->points && (place[p][0] != corner[c][0] || place[p][1] != corner[c][1])) p++;
            if (p < s->points) continue;
            place[p][0] = corner[c][0], place[p][1] = corner[c][1];
            s->points++;
        }
        area += gxm_quad_size(&own[k]);
    }
    for (int k = 0; k < kept; k++) {
        uint16_t top[4], bottom[4];
        const int tops = gxm_quad_line(s, place, own[k].v0, own[k].u0, own[k].u1, top), bottoms = gxm_quad_line(s, place, own[k].v1, own[k].u0, own[k].u1, bottom);
        for (int i = 0, j = 0; i < tops - 1 || j < bottoms - 1;) {
            uint16_t *t = &s->index[s->indices];
            s->indices += 3;
            if (j == bottoms - 1 || (i < tops - 1 && place[top[i + 1]][0] <= place[bottom[j + 1]][0])) {
                t[0] = top[i], t[1] = top[i + 1], t[2] = bottom[j];
                i++;
            } else {
                t[0] = bottom[j], t[1] = top[i], t[2] = bottom[j + 1];
                j++;
            }
        }
    }
    for (int k = 0; k < s->points; k++) {
        s->at[k][0] = (place[k][0] - uv->u0) / (uv->u1 - uv->u0);
        s->at[k][1] = (place[k][1] - uv->v0) / (uv->v1 - uv->v0);
    }
    s->share = area / gxm_quad_size(uv);
    free(own);
}

/* Whether a quad of corners at, at + across, at + along and at + both, seen through clip on a width by height target, is worth cutting to
 * share of it by a mesh of `points`, by the pixels it can cover there: 0 also when a corner is not before the eye, or outside w from[0] to from[1]: the vertex program's fog
 * factor stops at 0 and 1, so past either end a cut quad's would not be the whole one's. */
static inline int gxm_quad_worth(const float clip[4][4], const float at[3], const float across[3], const float along[3], const float from[2],
                                 float width, float height, float share, int points)
{
    float x[4], y[4];
    float row[3][3];
    static const uint8_t used[3] = {0, 1, 3};
    for (int r = 0; r < 3; r++) {
        const float *c = clip[used[r]];
        row[r][0] = c[0] * at[0] + c[1] * at[1] + c[2] * at[2] + c[3];
        row[r][1] = c[0] * across[0] + c[1] * across[1] + c[2] * across[2];
        row[r][2] = c[0] * along[0] + c[1] * along[1] + c[2] * along[2];
    }
    for (int k = 0; k < 4; k++) {
        const float s = (float)(k & 1), t = (float)(k >> 1), w = row[2][0] + s * row[2][1] + t * row[2][2];
        if (!(w > 0.0f && w >= from[0] && w <= from[1])) return 0;
        const float over = 0.5f / w;
        x[k] = (row[0][0] + s * row[0][1] + t * row[0][2]) * over * width;
        y[k] = (row[1][0] + s * row[1][1] + t * row[1][2]) * over * height;
    }
    const float area = 0.5f * fabsf((x[3] - x[0]) * (y[2] - y[1]) - (y[3] - y[0]) * (x[2] - x[1]));
    float seen[2]; /* the target's part of the box round it */
    const float *axis[2] = {x, y}, half[2] = {0.5f * width, 0.5f * height};
    for (int a = 0; a < 2; a++) {
        const float *p = axis[a];
        const float lo = gxm_minf(gxm_minf(p[0], p[1]), gxm_minf(p[2], p[3])), hi = gxm_maxf(gxm_maxf(p[0], p[1]), gxm_maxf(p[2], p[3]));
        seen[a] = gxm_maxf(gxm_minf(hi, half[a]) - gxm_maxf(lo, -half[a]), 0.0f);
    }
    return gxm_minf(area, seen[0] * seen[1]) * (1.0f - share) * GXM_QUAD_PIXEL_NS >= (float)points * GXM_QUAD_VERTEX_NS;
}

#endif
