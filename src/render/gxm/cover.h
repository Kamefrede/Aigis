/* Which pixels of its target a draw can reach (gxm.c's alpha reads and mesh culling), as pure functions so a host test reaches them
 * (tools/p3/tests/gxm_cover_test.c). */
#ifndef P3_GXM_COVER_H
#define P3_GXM_COVER_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* newlib's fminf and fmaxf, NaN rules included, inline: newlib's are calls that classify both operands (two more calls), and they were a
 * sixth of the boss's render-thread instructions (Vita3K block counts, bossfine-2819: 1.13 of 7.22 M a flip). */
static inline float gxm_minf(float x, float y) { return x != x ? y : y != y ? x : x < y ? x : y; }
static inline float gxm_maxf(float x, float y) { return x != x ? y : y != y ? x : x > y ? x : y; }

/* A triangle whose three vertices lie at or beyond three corners of the target (clip x and y each -1 or below, or 1 or above, w 1). Its
 * vertex beyond the corner opposite the one it misses keeps both its other edges outside the target, so it covers every pixel of the
 * target on its side of its third edge, the diagonal joining the two corners next to the one it misses. */
typedef struct {
    unsigned missing;  /* the corner it misses: bit 0 x > 0, bit 1 y > 0 */
    float ends[2][2];  /* the diagonal: its vertices at corners missing ^ 1 and missing ^ 2 */
} GxmCornerTriangle;

/* 1 and *out when the triangle with vertices p[0..2] (clip x, y, z, w) is a corner triangle. */
static inline int gxm_corner_triangle(const float *const p[3], GxmCornerTriangle *out)
{
    const float *at[4] = {NULL, NULL, NULL, NULL};
    unsigned seen = 0;
    for (int k = 0; k < 3; k++) {
        if (p[k][3] != 1.0f || (p[k][0] > -1.0f && p[k][0] < 1.0f) || (p[k][1] > -1.0f && p[k][1] < 1.0f)) return 0;
        const unsigned corner = (unsigned)(p[k][0] >= 1.0f) | (unsigned)(p[k][1] >= 1.0f) << 1;
        seen |= 1u << corner;
        at[corner] = p[k];
    }
    if (__builtin_popcount(seen) != 3) return 0;
    out->missing = (unsigned)__builtin_ctz(15u & ~seen);
    memcpy(out->ends[0], at[out->missing ^ 1u], sizeof out->ends[0]);
    memcpy(out->ends[1], at[out->missing ^ 2u], sizeof out->ends[1]);
    return 1;
}

/* 1 when corner triangles a and b cover the whole target together: they miss opposite corners and share their diagonal, vertex for vertex,
 * so the rasteriser's fill rule gives each pixel on it to exactly one of them. */
static inline int gxm_corner_triangles_cover(const GxmCornerTriangle *a, const GxmCornerTriangle *b)
{
    if ((a->missing ^ b->missing) != 3u) return 0;
    const int same = memcmp(a->ends[0], b->ends[0], sizeof a->ends[0]) == 0 && memcmp(a->ends[1], b->ends[1], sizeof a->ends[1]) == 0;
    const int swapped = memcmp(a->ends[0], b->ends[1], sizeof a->ends[0]) == 0 && memcmp(a->ends[1], b->ends[0], sizeof a->ends[1]) == 0;
    return same || swapped;
}

/* 1 when every point of the box [lo, hi] in geometry space lands beyond one side plane of the view (clip x or y past w or -w), placed by
 * rows (3 x 4, geometry to world, as gxm.c's bone palette) and seen through clip (4 x 4 rows, world to clip): a triangle within it has no
 * pixel, whatever the GPU clips it against, since clipping keeps a point within the convex hull of its triangle's vertices. Each corner must
 * clear the plane by more than the rounding of the two transforms here and in the vertex program: 1e-5 of the sum of the magnitudes of
 * their terms, some 40 float32 rounding steps of each. */
static inline int gxm_box_outside(const float lo[3], const float hi[3], const float rows[12], const float clip[16])
{
    unsigned outside = 15u; /* bit 2a: clip axis a (x, y) past +w; bit 2a + 1: past -w */
    for (unsigned c = 0; c < 8u && outside != 0u; c++) {
        const float g[3] = {(c & 1u) ? hi[0] : lo[0], (c & 2u) ? hi[1] : lo[1], (c & 4u) ? hi[2] : lo[2]};
        float world[3], size[3];
        for (int r = 0; r < 3; r++) {
            world[r] = rows[r * 4 + 3];
            size[r] = fabsf(rows[r * 4 + 3]);
            for (int k = 0; k < 3; k++) {
                world[r] += rows[r * 4 + k] * g[k];
                size[r] += fabsf(rows[r * 4 + k] * g[k]);
            }
        }
        float at[3], magnitude[3];
        const int axis[3] = {0, 1, 3};
        for (int a = 0; a < 3; a++) {
            const float *row = clip + axis[a] * 4;
            at[a] = row[3];
            magnitude[a] = fabsf(row[3]);
            for (int k = 0; k < 3; k++) {
                at[a] += row[k] * world[k];
                magnitude[a] += fabsf(row[k]) * size[k];
            }
        }
        for (int a = 0; a < 2; a++) {
            const float slack = 1e-5f * (magnitude[a] + magnitude[2]);
            if (!(at[a] - at[2] > slack)) outside &= ~(1u << (2 * a));
            if (!(-at[a] - at[2] > slack)) outside &= ~(2u << (2 * a));
        }
    }
    return outside != 0u;
}

/* Where a skinned bucket's vertices can go: per bone that moves one of them (weight other than 0), the sphere around their geometry-space
 * positions; and the range of their weight sums (weightMin -1: a negative weight, which no sphere bounds). */
typedef struct {
    float centre[3], radius;
    uint32_t bone;
} GxmBoneSphere;
typedef struct {
    GxmBoneSphere *sphere;
    uint32_t count;
    float weightMin, weightMax;
} GxmBucketBones;

/* The bounds of the vertices `indices` name (repeats allowed), with four bone indices and weights per vertex; a bone index of `bones` or
 * past it has weight 0, as gxm.c mesh_vertices builds the vertices. The radius is the half diagonal of the bone's box, plus the rounding of
 * its centre and root. */
static inline GxmBucketBones gxm_bucket_bones(const float *positions, const uint8_t *boneIndices, const float *boneWeights, uint32_t bones,
                                              const uint16_t *indices, uint32_t count)
{
    GxmBucketBones b = {NULL, 0, INFINITY, -INFINITY};
    float(*lo)[3] = malloc(bones * sizeof *lo), (*hi)[3] = malloc(bones * sizeof *hi);
    for (uint32_t i = 0; i < bones; i++)
        for (int c = 0; c < 3; c++) lo[i][c] = INFINITY, hi[i][c] = -INFINITY;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t v = indices[i];
        float sum = 0.0f;
        for (int k = 0; k < 4; k++) {
            const uint8_t bone = boneIndices[v * 4 + k];
            const float w = bone < bones ? boneWeights[v * 4 + k] : 0.0f;
            sum += w;
            if (w < 0.0f) b.weightMin = -1.0f;
            if (w == 0.0f) continue;
            for (int c = 0; c < 3; c++) {
                lo[bone][c] = gxm_minf(lo[bone][c], positions[v * 3 + c]);
                hi[bone][c] = gxm_maxf(hi[bone][c], positions[v * 3 + c]);
            }
        }
        if (b.weightMin >= 0.0f) b.weightMin = gxm_minf(b.weightMin, sum);
        b.weightMax = gxm_maxf(b.weightMax, sum);
    }
    b.sphere = malloc(bones * sizeof *b.sphere);
    for (uint32_t i = 0; i < bones; i++) {
        if (lo[i][0] > hi[i][0]) continue;
        GxmBoneSphere *s = &b.sphere[b.count++];
        float r2 = 0.0f, size = 0.0f;
        for (int c = 0; c < 3; c++) {
            s->centre[c] = 0.5f * (lo[i][c] + hi[i][c]);
            const float half = 0.5f * (hi[i][c] - lo[i][c]);
            r2 += half * half;
            size += fabsf(s->centre[c]) + half;
        }
        s->radius = sqrtf(r2) + 1e-5f * size;
        s->bone = i;
    }
    free(lo);
    free(hi);
    return b;
}

/* 1 when every point the bucket's vertices can reach lands beyond one side plane of the view (clip x or y past w or -w), skinned by the
 * palette (3 x 4 rows per bone, as gxm.c builds it) and seen through clip (4 x 4 rows). The vertex program puts a vertex at
 * sum of w_k B_k g: with s its weight sum, s times a mix of the B_k g, each within bone k's sphere placed by B_k; a plane's signed distance
 * is linear, so its least is s times the least over the placed spheres, at an end of the weight sums' range. Each must clear the plane by
 * more than 1e-5 of the magnitudes of the terms, as gxm_box_outside. */
static inline int gxm_spheres_outside(const GxmBucketBones *b, const float *palette, const float clip[16])
{
    if (b->weightMin < 0.0f || b->count == 0) return 0;
    float row[4][4]; /* plane 2a: clip axis a past +w; plane 2a + 1: past -w; outside where row . (world, 1) > 0 */
    for (int p = 0; p < 4; p++)
        for (int k = 0; k < 4; k++) row[p][k] = (p & 1 ? -clip[(p >> 1) * 4 + k] : clip[(p >> 1) * 4 + k]) - clip[12 + k];
    float least[4] = {INFINITY, INFINITY, INFINITY, INFINITY}, magnitude[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    unsigned outside = 15u;
    for (uint32_t i = 0; i < b->count && outside != 0u; i++) {
        const GxmBoneSphere *s = &b->sphere[i];
        const float *m = palette + s->bone * 12u;
        float world[3], size[3];
        for (int r = 0; r < 3; r++) {
            world[r] = m[r * 4 + 3];
            size[r] = fabsf(m[r * 4 + 3]);
            for (int k = 0; k < 3; k++) {
                world[r] += m[r * 4 + k] * s->centre[k];
                size[r] += fabsf(m[r * 4 + k]) * (fabsf(s->centre[k]) + s->radius);
            }
        }
        for (int p = 0; p < 4; p++) {
            if (!(outside & 1u << p)) continue;
            float at = 0.0f, length2 = 0.0f, terms = 0.0f;
            for (int k = 0; k < 3; k++) {
                at += row[p][k] * world[k];
                terms += fabsf(row[p][k]) * size[k];
                const float through = row[p][0] * m[k] + row[p][1] * m[4 + k] + row[p][2] * m[8 + k];
                length2 += through * through;
            }
            least[p] = gxm_minf(least[p], at - s->radius * sqrtf(length2));
            magnitude[p] = gxm_maxf(magnitude[p], terms);
            const float reach = gxm_minf(b->weightMin * least[p], b->weightMax * least[p]) + row[p][3];
            if (!(reach > 1e-5f * (b->weightMax * magnitude[p] + fabsf(row[p][3])))) outside &= ~(1u << p);
        }
    }
    return outside != 0u;
}

#endif
