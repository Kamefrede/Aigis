/* Which pixels of its target a draw can reach (gxm.c's alpha reads), as pure functions so a host test reaches them
 * (tools/p3/tests/gxm_cover_test.c). */
#ifndef P3_GXM_COVER_H
#define P3_GXM_COVER_H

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

#endif
