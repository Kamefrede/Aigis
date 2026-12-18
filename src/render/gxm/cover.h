/* Which pixels of its target a draw can reach (gxm.c's alpha reads and mesh culling), as pure functions so a host test reaches them
 * (tools/p3/tests/gxm_cover_test.c). */
#ifndef P3_GXM_COVER_H
#define P3_GXM_COVER_H

#include <math.h>
#include <string.h>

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

#endif
