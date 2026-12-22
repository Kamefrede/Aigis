/* Where a texture can give a fragment any alpha, and where that lands on screen (gxm.c's alpha-support clipping), as pure functions so a
 * host test reaches them (tools/p3/tests/gxm_support_test.c).
 *
 * A bilinear sample at texel position s = u * w - 0.5 reads texels floor(s) and floor(s) + 1 (and the same in t); the sample's alpha is 0
 * when all four have alpha 0, whatever the weights. The texture's support is the convex hull of every sample position some texel with
 * alpha can reach, in UV units: the texels outside [0, w) as wrap, clamp or mirror address them (each only moves a tap one texel past an
 * edge, so taking every mode's texel at once serves them all), over the UVs [-0.5 / w, 1 + 0.5 / w] (and likewise v). Point sampling reads
 * one of the two texels, so the hull holds it too. A UV outside that range is not covered: the caller checks its draw's.
 *
 * A draw grows the hull by a few pixels on its target. Grown by an axis-aligned rectangle in UV (half-sizes a and b, from the draw's
 * texture-coordinate gradients), the hull becomes its outline: each hull edge moved out to the rectangle corner its outward normal points
 * to, with the rectangle's own corners where the normal turns past an axis. The corners each outline vertex takes are fixed by the hull
 * alone, so gxm_cells_support works them out once per texture and a draw only adds a and b and maps the points.
 *
 * gxm_alpha_bands keeps the same samples as rectangles of UV, one per run of sample-cell rows: a union, not a hull, so a texture's
 * concave edges stay out. Each band grows by the same a and b. It takes the largest texel alpha that counts as none (dead): an Im3D
 * fragment's alpha is the GS's whole value (alphatest.h gxm_gs_alpha), 0 wherever the sample's alpha times the vertex alpha is under one
 * step (gxm_dead_alpha), and a bilinear sample's alpha is at most its four taps' largest. */
#ifndef P3_GXM_SUPPORT_H
#define P3_GXM_SUPPORT_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "alphatest.h"
#include "cover.h"

#define GXM_SUPPORT_MAX 64
/* A hull covering more of the texture than this keeps too little out to pay for its stencil draw. */
#define GXM_SUPPORT_MAX_AREA 0.9f

/* An outline vertex: a hull vertex in UV and the rectangle corner (-1 or 1 on each axis) a draw moves it by. */
typedef struct {
    float u, v;
    int8_t su, sv;
} GxmSupportVertex;

static inline float gxm_support_cross(const float *o, const float *a, const float *b)
{
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
}

/* The rectangle corners in the order an outward normal meets them turning counter-clockwise: (+, -), (+, +), (-, +), (-, -). */
static inline int gxm_support_corner(int su, int sv) { return su > 0 ? (sv < 0 ? 0 : 1) : (sv > 0 ? 2 : 3); }

/* The largest texel alpha (a doubled byte, as GXM reads it) that gives every fragment of an Im3D draw whose vertex alpha is at most
 * vertexAlpha the GS's alpha 0, with 1/16 of a step to spare for the float error of the GPU's filter and product; 255 when every texel's
 * does. */
static inline int gxm_dead_alpha(float vertexAlpha)
{
    /* gxm_gs_alpha is 0 under one step. The alpha of level + 1 grows with the level (vertexAlpha >= 0), so the levels at 0 are a prefix: its end by
     * a division, and from there to where the comparison itself turns. */
    #define GXM_DEAD_LEVEL(level) (((float)((level) + 1) / 255.0f * vertexAlpha + 1.0f / 16.0f / 128.0f) * 128.0f + 1.0f / 256.0f < 1.0f)
    const float end = (1.0f - 1.0f / 256.0f - 1.0f / 16.0f) / 128.0f * 255.0f;
    int dead = vertexAlpha * 255.0f > end ? (int)(end / vertexAlpha) : 255;
    while (dead < 255 && GXM_DEAD_LEVEL(dead)) dead++;
    while (dead > 0 && !GXM_DEAD_LEVEL(dead - 1)) dead--;
    #undef GXM_DEAD_LEVEL
    return dead;
}

/* The longest run of texel values that are all dead, first to first + span: a block of texels inside it needs no look at the palette. */
typedef struct { uint8_t first, span, known; } GxmDeadValues;

static inline GxmDeadValues gxm_dead_values(const uint8_t *palette, int depth, int dead)
{
    GxmDeadValues longest = {0, 0, 0};
    const int values = depth == 8 ? 256 : 16;
    for (int first = 0; first < values;) {
        int end = first;
        while (end < values && palette[end * 4 + 3] <= dead) end++;
        if (end - first > longest.span + (longest.known ? 1 : 0)) longest = (GxmDeadValues){(uint8_t)first, (uint8_t)(end - first - 1), 1};
        first = end + 1;
    }
    return longest;
}

/* How many of a row's texels from x up (or, back, from x down) are dead for sure, by whole blocks. */
static inline int gxm_dead_blocks(const uint8_t *row, int depth, int w, GxmDeadValues dead, int x, int back)
{
    int count = 0;
#ifdef __ARM_NEON
    if (!dead.known) return 0;
    const uint8x16_t first = vdupq_n_u8(dead.first), span = vdupq_n_u8(dead.span), low = vdupq_n_u8(15);
    const int block = depth == 8 ? 16 : 32;
    if (depth != 8 && ((back ? x + 1 : x) & 1)) return 0;
    for (; back ? x - count - block + 1 >= 0 : x + count + block <= w; count += block) {
        const int at = back ? x - count - block + 1 : x + count;
        const uint8x16_t texels = vld1q_u8(row + (depth == 8 ? at : at / 2));
        uint8x16_t alive;
        if (depth == 8) alive = vcgtq_u8(vsubq_u8(texels, first), span);
        else alive = vorrq_u8(vcgtq_u8(vsubq_u8(vandq_u8(texels, low), first), span), vcgtq_u8(vsubq_u8(vshrq_n_u8(texels, 4), first), span));
        const uint32x4_t words = vreinterpretq_u32_u8(alive);
        const uint32x2_t half = vorr_u32(vget_low_u32(words), vget_high_u32(words));
        if (vget_lane_u32(vpmax_u32(half, half), 0) != 0) break;
    }
#else
    (void)row, (void)depth, (void)w, (void)dead, (void)x, (void)back;
#endif
    return count;
}

/* The sample cells of a P8 or P4 texture (palette entries RGBA, as GXM reads them; texels rows of w or w / 2 bytes, a P4 byte's low nibble
 * first) where some texel with alpha above dead can reach a sample. Sample cell (cx, cy): the samples with floor(s) = cx and floor(t) = cy, at u * w in
 * [cx + 0.5, cx + 1.5]. A cell's rows are cy and cy + 1, and past an edge both the wrapped row and the clamped one; its columns any of the
 * rows' span with one more on the left, and across the edge when the span touches it. Cell row cy (-1 to h - 1) spans columns lo[cy + 1]
 * to hi[cy + 1]; hi[cy + 1] is -2 when it holds none. lo and hi hold h + 1 entries. */
static inline void gxm_alpha_cells(const uint8_t *palette, const uint8_t *texels, int depth, int w, int h, int dead, int *lo, int *hi)
{
    const int rowBytes = depth == 8 ? w : w / 2;
    int *first = malloc((size_t)(h + h) * sizeof *first), *last = first + h;
    const GxmDeadValues values = gxm_dead_values(palette, depth, dead);
    for (int y = 0; y < h; y++) {
        const uint8_t *row = texels + y * rowBytes;
#define GXM_SUPPORT_ALPHA(x) palette[(depth == 8 ? row[x] : (x) % 2 == 0 ? row[(x) / 2] & 15u : row[(x) / 2] >> 4) * 4 + 3]
        int x = gxm_dead_blocks(row, depth, w, values, 0, 0);
        while (x < w && GXM_SUPPORT_ALPHA(x) <= dead) x++;
        first[y] = x;
        x = first[y] == w ? w - 1 : w - 1 - gxm_dead_blocks(row, depth, w, values, w - 1, 1);
        while (x >= first[y] && GXM_SUPPORT_ALPHA(x) <= dead) x--;
        last[y] = first[y] == w ? -1 : x;
#undef GXM_SUPPORT_ALPHA
    }
    for (int cy = -1; cy < h; cy++) {
        const int rows[4] = {cy < 0 ? h - 1 : cy, cy < 0 ? 0 : cy, cy + 1 < h ? cy + 1 : 0, cy + 1 < h ? cy + 1 : h - 1};
        int l = w, r = -1;
        for (int k = 0; k < 4; k++) {
            if (first[rows[k]] < l) l = first[rows[k]];
            if (last[rows[k]] > r) r = last[rows[k]];
        }
        lo[cy + 1] = r < 0 ? 0 : r == w - 1 ? -1 : l - 1;
        hi[cy + 1] = r < 0 ? -2 : l == 0 ? w - 1 : r;
    }
    free(first);
}

/* The support's outline of a w by h texture whose alpha cells above 0 are lo and hi (gxm_alpha_cells) into outline, counter-clockwise (in u
 * right, v up), and the hull's area in the unit square into *area. Returns the outline's vertex count, or 0 when no hull is worth clipping
 * to: every texel's alpha 0 (left to the draw as it is), more than GXM_SUPPORT_MAX outline vertices, or more than GXM_SUPPORT_MAX_AREA of
 * the unit square. */
static inline int gxm_cells_support(const int *lo, const int *hi, int w, int h, GxmSupportVertex *outline, float *area)
{
    float (*point)[2] = malloc((size_t)(h + 2) * 2 * sizeof *point);
    float (*chain)[2] = malloc((size_t)(h + 2) * 4 * sizeof *chain);
    int count = 0, points = 0;
    /* The hull of the cells' rectangles is that of their corners: at each row boundary v = (b - 0.5) / h, the leftmost and rightmost corner
     * of the cell rows above and below it. In order of v, then u: the order the monotone chain needs, with u and v swapped. */
    for (int b = 0; b <= h + 1; b++) {
        int l = w, r = -2;
        for (int k = b - 1; k <= b; k++) {
            if (k < 0 || k > h || hi[k] < -1) continue;
            if (lo[k] < l) l = lo[k];
            if (hi[k] > r) r = hi[k];
        }
        if (r < -1) continue;
        const float v = ((float)b - 0.5f) / (float)h;
        point[points][0] = v;
        point[points++][1] = ((float)l + 0.5f) / (float)w;
        point[points][0] = v;
        point[points++][1] = ((float)r + 1.5f) / (float)w;
    }
    *area = 0.0f;
    int n = 0;
    if (points > 0) {
        /* Andrew's monotone chain on (v, u): the lower then the upper hull, collinear points dropped; counter-clockwise in (v, u), so
         * clockwise in (u, v), and read back reversed below. */
        for (int pass = 0; pass < 2; pass++) {
            const int start = n;
            for (int k = 0; k < points; k++) {
                const float *p = point[pass == 0 ? k : points - 1 - k];
                while (n - start >= 2 && gxm_support_cross(chain[n - 2], chain[n - 1], p) <= 0.0f) n--;
                chain[n][0] = p[0];
                chain[n++][1] = p[1];
            }
            n--;
        }
        for (int k = 0; k < n - 1 - k; k++) {
            float swap[2] = {chain[k][0], chain[k][1]};
            chain[k][0] = chain[n - 1 - k][0];
            chain[k][1] = chain[n - 1 - k][1];
            chain[n - 1 - k][0] = swap[0];
            chain[n - 1 - k][1] = swap[1];
        }
        for (int k = 0; k < n; k++) {
            const float v = chain[k][0];
            chain[k][0] = chain[k][1];
            chain[k][1] = v;
        }
        for (int k = 1; k + 1 < n; k++) *area += gxm_support_cross(chain[0], chain[k], chain[k + 1]) * 0.5f;
    }
    if (n >= 3 && *area <= GXM_SUPPORT_MAX_AREA) {
        /* Edge k runs from hull vertex k to k + 1, its outward normal (dv, -du). Along an edge parallel to an axis the rectangle's whole
         * side faces out: the edge starts at the side's first corner and ends at its last. At a hull vertex the outline runs from the
         * last edge's end corner to the next edge's start corner through the rectangle corners between them. */
        static const int8_t cornerU[4] = {1, 1, -1, -1}, cornerV[4] = {-1, 1, 1, -1};
        GxmSupportVertex *all = malloc((size_t)n * 6 * sizeof *all);
        int at = 0, previous = -1;
        for (int k = 0; k <= n; k++) {
            const float *p = chain[k % n], *q = chain[(k + 1) % n];
            const float du = q[0] - p[0], dv = q[1] - p[1];
            const int nu = dv > 0.0f ? 1 : dv < 0.0f ? -1 : 0, nv = du < 0.0f ? 1 : du > 0.0f ? -1 : 0;
            const int start = gxm_support_corner(nu != 0 ? nu : du > 0.0f ? -1 : 1, nv != 0 ? nv : dv > 0.0f ? -1 : 1);
            const int end = gxm_support_corner(nu != 0 ? nu : du > 0.0f ? 1 : -1, nv != 0 ? nv : dv > 0.0f ? 1 : -1);
            for (int c = previous; previous >= 0 && c != start;) {
                c = (c + 1) % 4;
                all[at++] = (GxmSupportVertex){p[0], p[1], cornerU[c], cornerV[c]};
            }
            if (k == n) break; /* back at hull vertex 0, whose start the outline opened with */
            if (previous < 0) all[at++] = (GxmSupportVertex){p[0], p[1], cornerU[start], cornerV[start]};
            all[at++] = (GxmSupportVertex){q[0], q[1], cornerU[end], cornerV[end]};
            previous = end;
        }
        /* the walk at vertex 0 ended on the first point again */
        at--;
        if (at <= GXM_SUPPORT_MAX) {
            for (int k = 0; k < at; k++) outline[k] = all[k];
            count = at;
        }
        free(all);
    }
    free(chain);
    free(point);
    return count;
}

/* A draw's map from UV to its target's pixels, p = (x0 + xu u + xv v, y0 + yu u + yv v) in map[0..5] as {x0, xu, xv, y0, yu, yv}, fitted
 * through its largest triangle, and the half-sizes a and b of the UV rectangle that holds every UV within `margin` pixels, plus how far
 * the draw's attribute field strays from the map, of the hull. screen and uv are the vertices' target pixels and texture coordinates as
 * the GPU interpolates them; corner holds each triangle's three vertex indices. Returns 0 when the draw cannot be clipped: a UV past the
 * support's range, a field with no inverse or straying more than a pixel from affine. */
static inline int gxm_support_map(int texW, int texH, const float (*screen)[2], const float (*uv)[2], const uint16_t (*corner)[3], int triangles,
                                  float margin, float map[6], float *a, float *b)
{
    int best = -1;
    float bestArea = 0.0f;
    for (int t = 0; t < triangles; t++) {
        const float area = fabsf(gxm_support_cross(screen[corner[t][0]], screen[corner[t][1]], screen[corner[t][2]]));
        const float duv = fabsf(gxm_support_cross(uv[corner[t][0]], uv[corner[t][1]], uv[corner[t][2]]));
        if (area > bestArea && duv > 1e-9f) {
            best = t;
            bestArea = area;
        }
    }
    if (best < 0) return 0;
    /* UV to pixels through the largest triangle: p = p0 + (p1 - p0) s + (p2 - p0) t where uv - uv0 = (uv1 - uv0) s + (uv2 - uv0) t. */
    const float *p0 = screen[corner[best][0]], *p1 = screen[corner[best][1]], *p2 = screen[corner[best][2]];
    const float *q0 = uv[corner[best][0]], *q1 = uv[corner[best][1]], *q2 = uv[corner[best][2]];
    const float du1 = q1[0] - q0[0], dv1 = q1[1] - q0[1], du2 = q2[0] - q0[0], dv2 = q2[1] - q0[1];
    const float det = du1 * dv2 - du2 * dv1;
    const float xu = ((p1[0] - p0[0]) * dv2 - (p2[0] - p0[0]) * dv1) / det, xv = ((p2[0] - p0[0]) * du1 - (p1[0] - p0[0]) * du2) / det;
    const float yu = ((p1[1] - p0[1]) * dv2 - (p2[1] - p0[1]) * dv1) / det, yv = ((p2[1] - p0[1]) * du1 - (p1[1] - p0[1]) * du2) / det;
    const float x0 = p0[0] - xu * q0[0] - xv * q0[1], y0 = p0[1] - yu * q0[0] - yv * q0[1];
    /* Another triangle's field differs from this map by an affine function, largest at a vertex: the vertex's own distance from the map
     * (|dx| + |dy|, at least the distance). */
    float stray = 0.0f;
    const float uLow = -0.5f / (float)texW, uHigh = 1.0f + 0.5f / (float)texW, vLow = -0.5f / (float)texH, vHigh = 1.0f + 0.5f / (float)texH;
    for (int t = 0; t < triangles; t++)
        for (int k = 0; k < 3; k++) {
            const float *p = screen[corner[t][k]], *q = uv[corner[t][k]];
            if (q[0] < uLow || q[0] > uHigh || q[1] < vLow || q[1] > vHigh) return 0;
            stray = gxm_maxf(stray, fabsf(x0 + xu * q[0] + xv * q[1] - p[0]) + fabsf(y0 + yu * q[0] + yv * q[1] - p[1]));
        }
    if (stray > 1.0f) return 0;
    /* A disc of radius `grow` pixels spans m * |grad u| <= m * (|du/dx| + |du/dy|) in u, likewise in v; the UV gradients are the map's
     * inverse: du/dx = yv / J, du/dy = -xv / J, dv/dx = -yu / J, dv/dy = xu / J. */
    const float grow = margin + stray, jacobian = fabsf(xu * yv - xv * yu);
    *a = grow * (fabsf(yv) + fabsf(xv)) / jacobian;
    *b = grow * (fabsf(yu) + fabsf(xu)) / jacobian;
    const float m[6] = {x0, xu, xv, y0, yu, yv};
    for (int k = 0; k < 6; k++) map[k] = m[k];
    return 1;
}

/* The pixels of a draw's target where its texture can give a fragment any alpha: the support outline grown as gxm_support_map says, mapped
 * from UV to the target, into out (count vertices, a convex polygon). Returns 0 when the draw cannot be clipped (gxm_support_map). */
static inline int gxm_support_polygon(const GxmSupportVertex *outline, int count, int texW, int texH, const float (*screen)[2], const float (*uv)[2],
                                      const uint16_t (*corner)[3], int triangles, float margin, float (*out)[2])
{
    float map[6], a, b;
    if (!gxm_support_map(texW, texH, screen, uv, corner, triangles, margin, map, &a, &b)) return 0;
    for (int k = 0; k < count; k++) {
        const float u = outline[k].u + (float)outline[k].su * a, v = outline[k].v + (float)outline[k].sv * b;
        out[k][0] = map[0] + map[1] * u + map[2] * v;
        out[k][1] = map[3] + map[4] * u + map[5] * v;
    }
    return count;
}

/* A rectangle of UV, u0 to u1 by v0 to v1. */
typedef struct {
    float u0, v0, u1, v1;
} GxmSupportBand;

/* A w by h texture's sample cells lo and hi (gxm_alpha_cells) as rectangles of UV: each run of cell rows that span the same columns, top to
 * bottom, into band (h + 1 at most), and their area in the unit square into *area. Unlike the hull, the bands keep the texture's concave
 * edges out. Returns how many; 0 when the cells hold no texel. */
static inline int gxm_cells_bands(const int *lo, const int *hi, int w, int h, GxmSupportBand *band, float *area)
{
    int count = 0;
    *area = 0.0f;
    for (int k = 0; k <= h; k++) {
        if (hi[k] < -1) continue;
        const float u0 = ((float)lo[k] + 0.5f) / (float)w, u1 = ((float)hi[k] + 1.5f) / (float)w;
        const float v0 = ((float)k - 0.5f) / (float)h, v1 = ((float)k + 0.5f) / (float)h;
        if (count > 0 && band[count - 1].v1 == v0 && band[count - 1].u0 == u0 && band[count - 1].u1 == u1) band[count - 1].v1 = v1;
        else band[count++] = (GxmSupportBand){u0, v0, u1, v1};
        *area += (u1 - u0) * (v1 - v0);
    }
    return count;
}

/* The bands (gxm_cells_bands) of the sample cells where a texel with alpha above dead can reach a sample. */
static inline int gxm_alpha_bands(const uint8_t *palette, const uint8_t *texels, int depth, int w, int h, int dead, GxmSupportBand *band,
                                  float *area)
{
    int *lo = malloc((size_t)(2 * (h + 1)) * sizeof *lo), *hi = lo + h + 1;
    gxm_alpha_cells(palette, texels, depth, w, h, dead, lo, hi);
    const int count = gxm_cells_bands(lo, hi, w, h, band, area);
    free(lo);
    return count;
}

/* Four floats, a lane for each corner of a cell. */
#ifdef __ARM_NEON
typedef float32x4_t GxmFour;
static inline GxmFour gxm_four(float a, float b, float c, float d) { return (float32x4_t){a, b, c, d}; }
static inline GxmFour gxm_four_add(GxmFour a, GxmFour b) { return vaddq_f32(a, b); }
static inline GxmFour gxm_four_sub(GxmFour a, GxmFour b) { return vsubq_f32(a, b); }
/* The top 12 of each significand's 24 bits. */
static inline GxmFour gxm_four_top(GxmFour a) { return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(a), vdupq_n_u32(0xfffff000u))); }
/* a times lane k of by, and sum plus or minus that: ARMv7's VMLA and VMLS round the product, as the two operations do. */
#define GXM_LANE(op, by, k, ...) ((k) < 2 ? op(__VA_ARGS__, vget_low_f32(by), (k) & 1) : op(__VA_ARGS__, vget_high_f32(by), (k) & 1))
#define gxm_four_times(a, by, k) GXM_LANE(vmulq_lane_f32, by, k, a)
#define gxm_four_plus(sum, a, by, k) GXM_LANE(vmlaq_lane_f32, by, k, sum, a)
#define gxm_four_minus(sum, a, by, k) GXM_LANE(vmlsq_lane_f32, by, k, sum, a)
#else
typedef struct { float at[4]; } GxmFour;
static inline GxmFour gxm_four(float a, float b, float c, float d) { return (GxmFour){{a, b, c, d}}; }
static inline GxmFour gxm_four_add(GxmFour a, GxmFour b)
{
    for (int k = 0; k < 4; k++) a.at[k] += b.at[k];
    return a;
}
static inline GxmFour gxm_four_sub(GxmFour a, GxmFour b)
{
    for (int k = 0; k < 4; k++) a.at[k] -= b.at[k];
    return a;
}
static inline GxmFour gxm_four_top(GxmFour a)
{
    uint32_t bits[4];
    memcpy(bits, a.at, sizeof bits);
    for (int k = 0; k < 4; k++) bits[k] &= 0xfffff000u;
    memcpy(a.at, bits, sizeof bits);
    return a;
}
static inline GxmFour gxm_four_times(GxmFour a, GxmFour by, int lane)
{
    for (int k = 0; k < 4; k++) a.at[k] *= by.at[lane];
    return a;
}
static inline GxmFour gxm_four_plus(GxmFour sum, GxmFour a, GxmFour by, int lane) { return gxm_four_add(sum, gxm_four_times(a, by, lane)); }
static inline GxmFour gxm_four_minus(GxmFour sum, GxmFour a, GxmFour by, int lane) { return gxm_four_sub(sum, gxm_four_times(a, by, lane)); }
#endif

/* Where a run's cells go: x and y at UV (0, 0) in pixels, their slopes (x by u, x by v, y by u, y by v), and half the target's width and
 * height with one over each. In vectors, so a loop over the cells holds them in registers. */
typedef struct {
    GxmFour x0, y0, slope, half;
} GxmCellClip;

/* map: gxm_support_map's. */
static inline GxmCellClip gxm_cell_clip(const float map[6], float halfW, float halfH)
{
    return (GxmCellClip){gxm_four(map[0], map[0], map[0], map[0]), gxm_four(map[3], map[3], map[3], map[3]), gxm_four(map[1], map[2], map[4], map[5]),
                         gxm_four(halfW, halfH, 1.0f / halfW, 1.0f / halfH)};
}

/* p over lane `by` of half, to the bit, for a divisor of at most 12 significant bits (half a target's size): NEON has no division, and the
 * VFP's takes 15 cycles a lane. p times the inverse is within two units of the last place of the quotient. What that leaves of p is exact in
 * floats, as each half of its significand times the divisor fits 24 bits, and the part of a unit it adds is never near enough to a half
 * to round the other way: a quotient by such a number is at least one over twice the divisor's significand from one. */
#define GXM_OVER_HALF(name, by)                                                                                                                      \
    static inline GxmFour name(GxmFour p, GxmFour half)                                                                                              \
    {                                                                                                                                                \
        const GxmFour near = gxm_four_times(p, half, (by) + 2), top = gxm_four_top(near);                                                            \
        return gxm_four_plus(near, gxm_four_minus(gxm_four_minus(p, top, half, by), gxm_four_sub(near, top), half, by), half, (by) + 2);              \
    }
GXM_OVER_HALF(gxm_over_half_width, 0)
GXM_OVER_HALF(gxm_over_half_height, 1)
#undef GXM_OVER_HALF

/* The clip-space x and y of a cell's corners at (u, v): pixels / size * 2 - 1 to the bit, as doubling commutes with rounding. */
static inline GxmFour gxm_cell_x(const GxmCellClip *c, GxmFour u, GxmFour v)
{
    const GxmFour pixels = gxm_four_plus(gxm_four_plus(c->x0, u, c->slope, 0), v, c->slope, 1);
    return gxm_four_sub(gxm_over_half_width(pixels, c->half), gxm_four(1.0f, 1.0f, 1.0f, 1.0f));
}
static inline GxmFour gxm_cell_y(const GxmCellClip *c, GxmFour u, GxmFour v)
{
    const GxmFour pixels = gxm_four_plus(gxm_four_plus(c->y0, u, c->slope, 2), v, c->slope, 3);
    return gxm_four_sub(gxm_four(1.0f, 1.0f, 1.0f, 1.0f), gxm_over_half_height(pixels, c->half));
}

/* at, as an address the compiler knows nothing of: a run of loads or stores that each move one register on. GCC would give each its own address
 * register, 14 for a band's four corners, and spill the rest. */
static inline float *gxm_moved(float *at)
{
    __asm__("" : "+r"(at));
    return at;
}
static inline const float *gxm_moved_on(const float *at)
{
    __asm__("" : "+r"(at));
    return at;
}

/* Two floats, and a mask for each. */
#ifdef __ARM_NEON
typedef float32x2_t GxmTwo;
typedef uint32x2_t GxmMask;
static inline GxmTwo gxm_two(float a, float b) { return vset_lane_f32(b, vdup_n_f32(a), 1); }
static inline GxmTwo gxm_two_load(const float *at) { return vld1_f32(at); }
static inline void gxm_two_store(float *at, GxmTwo a) { vst1_f32(at, a); }
static inline GxmTwo gxm_two_add(GxmTwo a, GxmTwo b) { return vadd_f32(a, b); }
static inline GxmTwo gxm_two_sub(GxmTwo a, GxmTwo b) { return vsub_f32(a, b); }
static inline GxmTwo gxm_two_min(GxmTwo a, GxmTwo b) { return vmin_f32(a, b); }
static inline GxmTwo gxm_two_max(GxmTwo a, GxmTwo b) { return vmax_f32(a, b); }
/* (a0, b0), (a1, b1) and (a0, a1, b0, b1). */
static inline GxmTwo gxm_two_firsts(GxmTwo a, GxmTwo b) { return vtrn_f32(a, b).val[0]; }
static inline GxmTwo gxm_two_seconds(GxmTwo a, GxmTwo b) { return vtrn_f32(a, b).val[1]; }
/* a's lane 0, or 1, twice. */
static inline GxmTwo gxm_two_first(GxmTwo a) { return vdup_lane_f32(a, 0); }
static inline GxmTwo gxm_two_second(GxmTwo a) { return vdup_lane_f32(a, 1); }
/* at[0] and at[2], then at[1] and at[3]. */
static inline void gxm_two_split(const float *at, GxmTwo *evens, GxmTwo *odds)
{
    const float32x2x2_t both = vld2_f32(at);
    *evens = both.val[0], *odds = both.val[1];
}
/* Whether a's lane 0 is less than b's, and b's lane 1 less than a's: by the bits of the difference, its sign turned in lane 1. */
static inline GxmMask gxm_two_outside(GxmTwo a, GxmTwo b)
{
    const uint32x2_t turn = vset_lane_u32(1u << 31, vdup_n_u32(0), 1);
    return vcgt_s32(vreinterpret_s32_u32(veor_u32(vreinterpret_u32_f32(vsub_f32(b, a)), turn)), vdup_n_s32(0));
}
/* a where the mask is set, or is not, else 0. */
static inline GxmTwo gxm_two_where(GxmMask m, GxmTwo a) { return vreinterpret_f32_u32(vand_u32(vreinterpret_u32_f32(a), m)); }
static inline GxmTwo gxm_two_unless(GxmMask m, GxmTwo a) { return vreinterpret_f32_u32(vbic_u32(vreinterpret_u32_f32(a), m)); }
static inline GxmFour gxm_two_beside(GxmTwo a, GxmTwo b) { return vcombine_f32(a, b); }
#else
typedef struct { float at[2]; } GxmTwo;
typedef struct { int at[2]; } GxmMask;
static inline GxmTwo gxm_two(float a, float b) { return (GxmTwo){{a, b}}; }
static inline GxmTwo gxm_two_load(const float *at) { return gxm_two(at[0], at[1]); }
static inline void gxm_two_store(float *at, GxmTwo a) { at[0] = a.at[0], at[1] = a.at[1]; }
static inline GxmTwo gxm_two_add(GxmTwo a, GxmTwo b) { return gxm_two(a.at[0] + b.at[0], a.at[1] + b.at[1]); }
static inline GxmTwo gxm_two_sub(GxmTwo a, GxmTwo b) { return gxm_two(a.at[0] - b.at[0], a.at[1] - b.at[1]); }
static inline GxmMask gxm_two_less(GxmTwo a, GxmTwo b) { return (GxmMask){{a.at[0] < b.at[0], a.at[1] < b.at[1]}}; }
static inline GxmTwo gxm_two_pick(GxmMask m, GxmTwo a, GxmTwo b) { return gxm_two(m.at[0] ? a.at[0] : b.at[0], m.at[1] ? a.at[1] : b.at[1]); }
static inline GxmTwo gxm_two_min(GxmTwo a, GxmTwo b) { return gxm_two_pick(gxm_two_less(a, b), a, b); }
static inline GxmTwo gxm_two_max(GxmTwo a, GxmTwo b) { return gxm_two_pick(gxm_two_less(a, b), b, a); }
static inline GxmTwo gxm_two_firsts(GxmTwo a, GxmTwo b) { return gxm_two(a.at[0], b.at[0]); }
static inline GxmTwo gxm_two_seconds(GxmTwo a, GxmTwo b) { return gxm_two(a.at[1], b.at[1]); }
static inline GxmTwo gxm_two_first(GxmTwo a) { return gxm_two(a.at[0], a.at[0]); }
static inline GxmTwo gxm_two_second(GxmTwo a) { return gxm_two(a.at[1], a.at[1]); }
static inline void gxm_two_split(const float *at, GxmTwo *evens, GxmTwo *odds) { *evens = gxm_two(at[0], at[2]), *odds = gxm_two(at[1], at[3]); }
static inline GxmMask gxm_two_outside(GxmTwo a, GxmTwo b) { return (GxmMask){{a.at[0] < b.at[0], b.at[1] < a.at[1]}}; }
static inline GxmTwo gxm_two_where(GxmMask m, GxmTwo a) { return gxm_two(m.at[0] ? a.at[0] : 0.0f, m.at[1] ? a.at[1] : 0.0f); }
static inline GxmTwo gxm_two_unless(GxmMask m, GxmTwo a) { return gxm_two(m.at[0] ? 0.0f : a.at[0], m.at[1] ? 0.0f : a.at[1]); }
static inline GxmFour gxm_two_beside(GxmTwo a, GxmTwo b) { return gxm_four(a.at[0], a.at[1], b.at[0], b.at[1]); }
#endif

/* A layer's bands (gxm_alpha_bands) as one triangle strip that covers each pixel of them once, for a draw that blends without a stencil mark.
 * Quads of the bands do not: where one band is wider than the next, a corner of one lies on the other's side, and once the GPU has rounded
 * both to its sub-pixels a pixel centre between them is in neither or in both. In a strip every edge has two triangles of the same vertices.
 * It takes each band's top and bottom edge, u0 then u1, and between two bands a seam a quarter of a texel high from one's edge to the
 * other's. At each end the seam lies in the narrower band, so the wider keeps all of its own; what the seam adds is in no band, where the
 * draw's alpha is 0. A gap between two bands is part of their seam. The seam is high enough that rounding cannot turn it over while a texel
 * spans a pixel or more. The strip opens and closes with a vertex three times, so strips laid end to end are one strip.
 * For count bands, count + 1 calls of four vertices: gxm_strip_open, gxm_strip_between each two bands, gxm_strip_close. */
typedef struct {
    GxmTwo growU, growV, seam; /* (-a, a) and (-b, b) of gxm_support_map's growth; a quarter of a texel's v, twice */
    GxmTwo u, v;               /* the u0 and u1 of the band last taken, grown, and its v0 and v1 */
} GxmStrip;

static inline void gxm_strip_take(GxmStrip *s, const GxmSupportBand *band)
{
    GxmTwo u;
    gxm_two_split(&band->u0, &u, &s->v);
    s->u = gxm_two_min(gxm_two_max(gxm_two_add(u, s->growU), gxm_two(0.0f, 0.0f)), gxm_two(1.0f, 1.0f));
}

/* The band's v0 and v1 grown, for the layer's first and last edge. */
static inline GxmTwo gxm_strip_ends(const GxmStrip *s)
{
    return gxm_two_min(gxm_two_max(gxm_two_add(s->v, s->growV), gxm_two(0.0f, 0.0f)), gxm_two(1.0f, 1.0f));
}

/* first: the layer's first band; growU and growV: gxm_support_map's a and b; texH: its texture's height. */
static inline GxmStrip gxm_strip_open(const GxmSupportBand *first, float growU, float growV, int texH, GxmFour *u, GxmFour *v)
{
    const float seam = 0.25f / (float)texH;
    GxmStrip s = {.growU = gxm_two(-growU, growU), .growV = gxm_two(-growV, growV), .seam = gxm_two(seam, seam)};
    gxm_strip_take(&s, first);
    const GxmTwo ends = gxm_strip_ends(&s), top = gxm_two_firsts(ends, ends);
    *u = gxm_two_beside(gxm_two_firsts(s.u, s.u), s.u);
    *v = gxm_two_beside(top, top);
    return s;
}

/* The bottom edge of the band last taken and the top edge of `next`. */
static inline void gxm_strip_between(GxmStrip *s, const GxmSupportBand *next, GxmFour *u, GxmFour *v)
{
    const GxmTwo aboveU = s->u, bottom = gxm_two_second(s->v);
    gxm_strip_take(s, next);
    const GxmTwo top = gxm_two_first(s->v);
    const GxmMask wider = gxm_two_outside(aboveU, s->u); /* at u0 and at u1, whether the band above reaches farther out */
    *u = gxm_two_beside(aboveU, s->u);
    *v = gxm_two_beside(gxm_two_sub(bottom, gxm_two_unless(wider, s->seam)), gxm_two_add(top, gxm_two_where(wider, s->seam)));
}

static inline void gxm_strip_close(const GxmStrip *s, GxmFour *u, GxmFour *v)
{
    const GxmTwo ends = gxm_strip_ends(s), bottom = gxm_two_seconds(ends, ends);
    *u = gxm_two_beside(s->u, gxm_two_seconds(s->u, s->u));
    *v = gxm_two_beside(bottom, bottom);
}

#endif
